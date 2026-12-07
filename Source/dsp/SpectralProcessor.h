#pragma once

// Spectral stage (STFT phase vocoder) applied to the wet sound:
//   SPECTRAL FREEZE  : captures the spectrum of the tail and holds it forever (stationary, slowly shimmering drone)
//   SPECTRAL SHIFT   : moves every partial by -12..+12 semitones (inside the reverb's colour, not a dry pitch shift)
//   SPECTRAL SPREAD  : smears energy across neighbouring frequencies and over time + scatters phases (frequency diffusion)
// FFT ~43 ms (2048 at 48 kHz, scaled with the sample rate), 4x overlap, Hann windows. It only exists in the wet
// path, so the plugin reports no latency: the spectral tail simply starts ~32 ms later (like a little pre-delay).
// Everything is allocated in prepare(); a frame is computed every hop on the audio thread (no allocation, no lock).
#include "DspCore.h"
#include <juce_dsp/juce_dsp.h>

namespace sd::dsp
{
    class SpectralProcessor
    {
    public:
        static constexpr int overlap = 4;

        void prepare (double sampleRate)
        {
            sr = sampleRate;
            order = sr <= 50000.0 ? 11 : (sr <= 100000.0 ? 12 : 13);
            size = 1 << order;
            hop = size / overlap;
            bins = size / 2 + 1;
            fft = std::make_unique<juce::dsp::FFT> (order);
            window.resize ((size_t) size);
            for (int i = 0; i < size; ++i)
                window[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * pi * (float) i / (float) size);
            // Hann analysis x Hann synthesis at 4x overlap sums to 1.5.
            outScale = 1.0f / 1.5f;
            frame.assign ((size_t) size * 2, 0.0f);
            spreadCoef.assign ((size_t) bins, 0.0f);
            const float keep = spread;
            spread = -1.0f;
            setParameters (freezeOn, 12.0f * std::log2 (ratio), keep);
            for (auto& c : chans)
            {
                c.inFifo.assign ((size_t) size, 0.0f);
                c.outAccum.assign ((size_t) size * 2, 0.0f);
                c.outFifo.assign ((size_t) size, 0.0f);
                for (auto* v : { &c.lastPhase, &c.sumPhase, &c.magS, &c.frozen, &c.synMag, &c.synFreq })
                    v->assign ((size_t) bins, 0.0f);
            }
            clear();
        }

        void clear()
        {
            for (auto& c : chans)
            {
                for (auto* v : { &c.inFifo, &c.outAccum, &c.outFifo, &c.lastPhase, &c.sumPhase, &c.magS, &c.frozen })
                    std::fill (v->begin(), v->end(), 0.0f);
            }
            rover = latency();
            freezeAmt = 0.0f;
            wasFrozen = false;
        }

        int latency() const { return size - hop; }

        // Per-block settings. blur / spread 0..1, shift in semitones.
        void setParameters (bool freeze, float shiftSemitones, float spread01)
        {
            freezeOn = freeze;
            ratio = std::pow (2.0f, std::clamp (shiftSemitones, -12.0f, 12.0f) / 12.0f);
            const float s = std::clamp (spread01, 0.0f, 1.0f);
            if (s != spread && ! spreadCoef.empty())
                for (int k = 0; k < bins; ++k)
                {
                    const float widthBins = 0.25f * s * (float) std::max (k, 2);
                    spreadCoef[(size_t) k] = widthBins > 0.0f ? std::exp (-1.0f / widthBins) : 0.0f;
                }
            spread = s;
        }

        void process (float& l, float& r)
        {
            auto& a = chans[0];
            auto& b = chans[1];
            a.inFifo[(size_t) rover] = l;
            b.inFifo[(size_t) rover] = r;
            l = a.outFifo[(size_t) (rover - latency())];
            r = b.outFifo[(size_t) (rover - latency())];
            if (++rover >= size)
            {
                rover = latency();
                // Freeze fades in / out over ~150 ms; the spectrum is captured when it is switched on.
                const float hopSeconds = (float) hop / (float) sr;
                const float coef = std::exp (-hopSeconds / 0.15f);
                const float target = freezeOn ? 1.0f : 0.0f;
                const bool capture = freezeOn && ! wasFrozen;
                wasFrozen = freezeOn;
                freezeAmt = target + coef * (freezeAmt - target);
                if (std::abs (freezeAmt - target) < 1.0e-3f)
                    freezeAmt = target;
                processFrame (a, capture);
                processFrame (b, capture);
            }
        }

    private:
        struct Channel
        {
            std::vector<float> inFifo, outFifo, outAccum;
            std::vector<float> lastPhase, sumPhase, magS, frozen, synMag, synFreq;
        };

        void processFrame (Channel& c, bool capture)
        {
            const float twoPi = 2.0f * pi;
            const float expct = twoPi * (float) hop / (float) size;

            for (int i = 0; i < size; ++i)
                frame[(size_t) i] = c.inFifo[(size_t) i] * window[(size_t) i];
            std::fill (frame.begin() + size, frame.end(), 0.0f);
            fft->performRealOnlyForwardTransform (frame.data(), true);

            // Analysis: magnitude + true frequency (in bins) of each bin.
            const float timeBlur = 0.9f * spread;   // magnitudes smoothed over frames
            std::fill (c.synMag.begin(), c.synMag.end(), 0.0f);
            std::fill (c.synFreq.begin(), c.synFreq.end(), 0.0f);
            for (int k = 0; k < bins; ++k)
            {
                const float re = frame[(size_t) (2 * k)], im = frame[(size_t) (2 * k + 1)];
                const float mag = std::sqrt (re * re + im * im);
                const float ph = std::atan2 (im, re);
                float d = ph - c.lastPhase[(size_t) k] - (float) k * expct;
                c.lastPhase[(size_t) k] = ph;
                d -= twoPi * std::round (d / twoPi);
                const float trueBin = (float) k + d * (float) overlap / twoPi;

                auto& ms = c.magS[(size_t) k];
                ms = mag + timeBlur * (ms - mag);
                if (capture)
                    c.frozen[(size_t) k] = ms;

                const float useMag = ms + freezeAmt * (c.frozen[(size_t) k] - ms);
                const float frozenFreq = (float) k + 0.35f * (rng.next() - 0.5f);
                const float useFreq = trueBin + freezeAmt * (frozenFreq - trueBin);

                const int target = (int) std::lround ((float) k * ratio);
                if (target >= 0 && target < bins)
                {
                    c.synMag[(size_t) target] += useMag;
                    c.synFreq[(size_t) target] = useFreq * ratio;
                }
            }

            // Spread across neighbouring frequencies: forward + backward one-pole blur whose width grows with
            // frequency (constant-Q: up to ~1/4 of the frequency at 100 %), energy preserving.
            if (spread > 0.0f)
            {
                float acc = c.synMag[0];
                for (int k = 1; k < bins; ++k)
                {
                    const float coef = spreadCoef[(size_t) k];
                    acc = c.synMag[(size_t) k] + coef * (acc - c.synMag[(size_t) k]);
                    c.synMag[(size_t) k] = acc;
                }
                for (int k = bins - 2; k >= 0; --k)
                {
                    const float coef = spreadCoef[(size_t) k];
                    acc = c.synMag[(size_t) k] + coef * (acc - c.synMag[(size_t) k]);
                    c.synMag[(size_t) k] = acc;
                }
            }

            // Synthesis: accumulate phase from the (shifted) frequencies; SPREAD scatters phases.
            const float scatter = pi * spread * spread;
            for (int k = 0; k < bins; ++k)
            {
                const float f = c.synMag[(size_t) k] > 0.0f ? c.synFreq[(size_t) k] : (float) k;
                auto& sp = c.sumPhase[(size_t) k];
                sp += twoPi * f / (float) overlap + scatter * (rng.next() - 0.5f);
                sp -= twoPi * std::floor (sp / twoPi);
                frame[(size_t) (2 * k)] = c.synMag[(size_t) k] * std::cos (sp);
                frame[(size_t) (2 * k + 1)] = c.synMag[(size_t) k] * std::sin (sp);
            }
            fft->performRealOnlyInverseTransform (frame.data());

            for (int i = 0; i < size; ++i)
                c.outAccum[(size_t) i] += frame[(size_t) i] * window[(size_t) i] * outScale;
            for (int i = 0; i < hop; ++i)
                c.outFifo[(size_t) i] = c.outAccum[(size_t) i];
            std::copy (c.outAccum.begin() + hop, c.outAccum.begin() + hop + size, c.outAccum.begin());
            std::copy (c.inFifo.begin() + hop, c.inFifo.end(), c.inFifo.begin());
        }

        double sr = 48000.0;
        int order = 11, size = 2048, hop = 512, bins = 1025, rover = 0;
        std::unique_ptr<juce::dsp::FFT> fft;
        std::vector<float> window, frame, spreadCoef;
        std::array<Channel, 2> chans;
        float outScale = 1.0f, ratio = 1.0f, spread = 0.0f, freezeAmt = 0.0f;
        bool freezeOn = false, wasFrozen = false;
        Lcg rng { 999u };
    };
}
