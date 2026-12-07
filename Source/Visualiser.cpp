#include "Visualiser.h"
#include "LookAndFeel.h"

namespace sd::ui
{
    namespace
    {
        float rnd (float s) { const float x = std::sin (s * 12.9898f) * 43758.5453f; return x - std::floor (x); }
        float smoothTo (float current, float target, float dt, float attack, float release)
        {
            const float tau = target > current ? attack : release;
            return current + (target - current) * (1.0f - std::exp (-dt / tau));
        }
        constexpr float minFreq = 20.0f, freqSpan = 1000.0f;   // 20 Hz .. 20 kHz
        float bandFreq (float b) { return minFreq * std::pow (freqSpan, b / (float) Membrane::numBands); }
    }

    Membrane::Membrane (SpectralDimensionProcessor& p) : proc (p)
    {
        bandDb.fill (-120.0f);
        setInterceptsMouseClicks (false, false);
        startTimerHz (30);
    }

    Membrane::~Membrane() { stopTimer(); }

    void Membrane::timerCallback()
    {
        update (1.0f / 30.0f);
        repaint();
    }

    float Membrane::param (const char* id) const { return proc.apvts.getRawParameterValue (id)->load(); }

    void Membrane::update (float dt)
    {
        // 1. Real wet signal -> spectrum
        const int got = proc.pullWetSamples (pullBuffer.data(), (int) pullBuffer.size());
        for (int i = 0; i < got; ++i)
        {
            ring[(size_t) ringPos] = pullBuffer[(size_t) i];
            ringPos = (ringPos + 1) % fftSize;
        }
        freshSamples += got;
        if (got > 0)
            computeSpectrum (dt);
        else
            for (auto& b : bandDb)
                b = juce::jmax (-120.0f, b - 40.0f * dt);

        // 2. Measured levels (when the host stops processing, everything settles back to rest)
        const bool live = got > 0;
        const float inDb = juce::Decibels::gainToDecibels (live ? proc.getInputLevel() : 0.0f, -120.0f);
        const float wetDb = juce::Decibels::gainToDecibels (live ? proc.getWetLevel() : 0.0f, -120.0f);
        inNorm = smoothTo (inNorm, juce::jlimit (0.0f, 1.0f, (inDb + 60.0f) / 54.0f), dt, 0.04f, 0.3f);
        wetNorm = smoothTo (wetNorm, juce::jlimit (0.0f, 1.0f, (wetDb + 66.0f) / 60.0f), dt, 0.08f, 0.5f);
        lfo = proc.getLfoValue();
        for (int l = 0; l < SpectralDimensionProcessor::numLines; ++l)
        {
            const float e = live ? proc.getLineEnergy (l) : 0.0f;
            const float target = juce::jlimit (0.0f, 1.0f, (10.0f * std::log10 (e + 1.0e-12f) + 72.0f) / 62.0f);
            lineNorm[(size_t) l] = smoothTo (lineNorm[(size_t) l], target, dt, 0.05f, 0.4f);
        }

        // 3. Ripples = input onsets, delayed by the pre-delay, fading with the real decay time
        const bool freeze = param (sd::id::freeze) > 0.5f, infinity = param (sd::id::infinity) > 0.5f;
        sinceOnset += dt;
        if (inDb > inFollower + 6.0f && inDb > -50.0f && sinceOnset > 0.1f)
        {
            auto& r = ripples[(size_t) nextRipple];
            nextRipple = (nextRipple + 1) % (int) ripples.size();
            r.radius = 0.0f;
            r.alpha = 1.0f;
            r.wait = param (sd::id::predelay) * 0.001f;
            r.inward = param (sd::id::reverseOn) > 0.5f;
            sinceOnset = 0.0f;
        }
        inFollower = juce::jmax (inDb, inFollower - 25.0f * dt);

        const int mode = juce::roundToInt (param (sd::id::mode));
        const float decay = sd::dsp::ReverbEngine::effectiveDecay (mode, param (sd::id::decay));
        const float tau = juce::jlimit (0.25f, 4.0f, decay * 0.35f);
        const float speed = 0.9f / (0.4f + param (sd::id::size));
        for (auto& r : ripples)
        {
            if (r.alpha <= 0.0f)
                continue;
            if (r.wait > 0.0f)
            {
                r.wait -= dt;
                continue;
            }
            r.radius += dt * speed;
            r.alpha *= std::exp (-dt / tau);
            if (r.alpha < 0.02f || r.radius > 1.2f)
                r.alpha = 0.0f;
        }

        // 4. Motion: speed from MODULATION, frozen by FREEZE, amber when the space is held
        frozen = smoothTo (frozen, freeze ? 1.0f : 0.0f, dt, 0.3f, 0.3f);
        warm = smoothTo (warm, (freeze || infinity) ? 1.0f : 0.0f, dt, 0.25f, 0.4f);
        time += dt * (0.25f + 1.2f * param (sd::id::modulation)) * (1.0f - 0.95f * frozen);
    }

    void Membrane::computeSpectrum (float dt)
    {
        std::fill (fftData.begin(), fftData.end(), 0.0f);
        for (int i = 0; i < fftSize; ++i)
            fftData[(size_t) i] = ring[(size_t) ((ringPos + i) % fftSize)];
        window.multiplyWithWindowingTable (fftData.data(), (size_t) fftSize);
        fft.performFrequencyOnlyForwardTransform (fftData.data());

        const double sr = proc.getSampleRate() > 0.0 ? proc.getSampleRate() : 48000.0;
        const float binPerHz = (float) (fftSize / sr), nyquist = (float) (sr * 0.5);
        const float norm = 1.0f / ((float) fftSize * 0.25f);   // Hann: a full-scale sine reads 0 dB
        for (int b = 0; b < numBands; ++b)
        {
            const float f0 = bandFreq ((float) b), f1 = bandFreq ((float) b + 1.0f), fc = std::sqrt (f0 * f1);
            float db = -120.0f;
            if (f1 < nyquist)
            {
                const float k0 = f0 * binPerHz, k1 = f1 * binPerHz;
                float mag = 0.0f;
                if (k1 - k0 < 1.0f)
                {
                    const float k = fc * binPerHz;
                    const int ki = (int) k;
                    const float frac = k - (float) ki;
                    mag = fftData[(size_t) ki] * (1.0f - frac) + fftData[(size_t) ki + 1] * frac;
                }
                else
                {
                    for (int k = (int) k0; k <= (int) std::ceil (k1) && k < fftSize / 2; ++k)
                        mag = juce::jmax (mag, fftData[(size_t) k]);
                }
                db = 20.0f * std::log10 (mag * norm + 1.0e-9f) + 3.0f * std::log2 (fc / 1000.0f);   // +3 dB/oct: pink reads flat
            }
            auto& v = bandDb[(size_t) b];
            v = db > v ? v + 0.6f * (db - v) : juce::jmax (db, v - 45.0f * dt);
        }
    }

    juce::Path Membrane::membranePath (float cx, float cy, float rx, float amp, float rough, float k, float crush) const
    {
        juce::Path p;
        const int points = crush > 0.01f ? 16 + (int) ((1.0f - crush) * 64.0f) : 144;
        const float step = rx * (0.015f + 0.07f * crush);
        for (int i = 0; i <= points; ++i)
        {
            const float a = (float) i / (float) points * juce::MathConstants<float>::twoPi;
            float r = rx * (1.0f + amp * (0.5f * std::sin (a * 3.0f + time * 0.9f + k)
                                        + 0.3f * std::sin (a * 5.0f - time * 1.3f + k * 2.0f)
                                        + 0.4f * std::sin (a * 2.0f + time * 0.4f)
                                        + rough * std::sin (a * 11.0f + time * 2.1f + k)));
            if (crush > 0.01f)
                r = std::round (r / step) * step;
            const float x = cx + std::cos (a) * r, y = cy + std::sin (a) * r;
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        p.closeSubPath();
        return p;
    }

    void Membrane::paint (juce::Graphics& g)
    {
        using namespace colours;
        auto area = getLocalBounds().toFloat();
        const float w = area.getWidth(), h = area.getHeight();

        // Frame
        {
            juce::ColourGradient bg (juce::Colour (0xff111511), area.getCentreX(), h * 0.4f, background, 0.0f, 0.0f, true);
            g.setGradientFill (bg);
            g.fillRoundedRectangle (area, 10.0f);
            g.setColour (mint.withAlpha (0.08f));
            g.drawRoundedRectangle (area.reduced (0.5f), 10.0f, 1.0f);
        }
        juce::Graphics::ScopedSaveState clip (g);
        {
            juce::Path rounded;
            rounded.addRoundedRectangle (area, 10.0f);
            g.reduceClipRegion (rounded);
        }

        const auto accent = mint.interpolatedWith (amber, warm);
        const float size = param (sd::id::size), density = param (sd::id::density), diffusion = param (sd::id::diffusion);
        const float modulation = param (sd::id::modulation), modSize = param (sd::id::modSize), modDiff = param (sd::id::modDiff);
        const float crush = param (sd::id::crushOn) > 0.5f ? param (sd::id::crush) : 0.0f;
        const float shimmer = param (sd::id::shimmerOn) > 0.5f ? param (sd::id::shimmer) : 0.0f;

        // Drifting particles (speed follows the motion of the space)
        for (int i = 0; i < 46; ++i)
        {
            const float fi = (float) i;
            const float y = std::fmod (rnd (fi + 1.0f) * h - time * 14.0f * (0.3f + rnd (fi + 2.0f)) + h * 100.0f, h);
            const float x = rnd (fi + 3.0f) * w, r = 1.0f + rnd (fi + 4.0f) * 1.8f;
            g.setColour (accent.withAlpha (0.05f + 0.09f * rnd (fi + 7.0f) + 0.08f * wetNorm));
            g.fillEllipse (x - r, y - r, r * 2.0f, r * 2.0f);
        }

        // ---- Spectrum of the real wet signal (bottom band)
        const auto spec = juce::Rectangle<float> (14.0f, h * 0.7f, w - 28.0f, h * 0.3f - 18.0f);
        const auto xOf = [&] (float f) { return spec.getX() + spec.getWidth() * std::log (f / minFreq) / std::log (freqSpan); };
        {
            const float lowCut = param (sd::id::lowCut), highCut = param (sd::id::highCut);
            g.setColour (juce::Colours::black.withAlpha (0.3f));
            g.fillRect (spec.withRight (xOf (lowCut)));
            g.fillRect (spec.withLeft (xOf (highCut)));
            g.setColour (amber.withAlpha (0.25f));
            g.drawVerticalLine ((int) xOf (lowCut), spec.getY(), spec.getBottom());
            g.drawVerticalLine ((int) xOf (highCut), spec.getY(), spec.getBottom());

            g.setColour (soft.withAlpha (0.22f));
            for (float f : { 100.0f, 1000.0f, 10000.0f })
            {
                const float x = xOf (f);
                g.drawVerticalLine ((int) x, spec.getBottom() - 4.0f, spec.getBottom());
                drawSpaced (g, f < 1000.0f ? "100" : f < 10000.0f ? "1k" : "10k", { x + 3.0f, spec.getBottom() - 11.0f, 30.0f, 11.0f },
                            juce::Justification::centredLeft, 7.0f, 0.1f);
            }

            juce::Path curve, fill;
            for (int b = 0; b < numBands; ++b)
            {
                const float x = spec.getX() + spec.getWidth() * ((float) b + 0.5f) / (float) numBands;
                const float norm = juce::jlimit (0.0f, 1.0f, (bandDb[(size_t) b] + 96.0f) / 84.0f);
                const float y = spec.getBottom() - spec.getHeight() * norm;
                if (b == 0) { curve.startNewSubPath (x, y); fill.startNewSubPath (x, spec.getBottom()); }
                else curve.lineTo (x, y);
                fill.lineTo (x, y);
            }
            fill.lineTo (spec.getRight(), spec.getBottom());
            fill.closeSubPath();
            g.setGradientFill (juce::ColourGradient (accent.withAlpha (0.2f), 0.0f, spec.getY(), accent.withAlpha (0.0f), 0.0f, spec.getBottom(), false));
            g.fillPath (fill);
            g.setColour (accent.withAlpha (0.12f));
            g.strokePath (curve, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (accent.withAlpha (0.7f));
            g.strokePath (curve, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // ---- The membrane (the space itself)
        const float cx = w * 0.5f, cy = h * 0.36f;
        const float maxOuter = juce::jmin (w * 0.36f, h * 0.33f - 4.0f);
        const float breath = 1.0f + 0.12f * wetNorm + 0.015f * std::sin (time * 1.7f);
        const float outer = maxOuter * (0.42f + 0.58f * size) * breath;
        const int layers = 2 + juce::roundToInt (density * 4.0f);
        // Kept small so the rings stay round; they ripple more with modulation and less diffusion.
        const float amp = 0.008f + 0.04f * modulation + 0.03f * modSize * (0.5f + 0.5f * lfo) + 0.02f * modDiff * (0.5f - 0.5f * lfo);
        const float rough = (1.0f - diffusion) * 0.2f;

        for (int L = layers - 1; L >= 0; --L)
        {
            const float frac = (float) (L + 1) / (float) layers;
            const auto path = membranePath (cx, cy, outer * (0.38f + 0.62f * frac), amp * (0.6f + 0.6f * frac), rough, (float) L * 0.7f, crush);
            g.setColour (accent.withAlpha (0.025f + 0.025f * (1.0f - frac) + 0.03f * wetNorm));
            g.fillPath (path);
            g.setColour (accent.withAlpha (0.1f + 0.3f * (1.0f - frac) + 0.2f * wetNorm));
            g.strokePath (path, juce::PathStrokeType (1.0f));
        }

        // Filaments = the 16 feedback lines, length / brightness = their measured energy
        for (int l = 0; l < SpectralDimensionProcessor::numLines; ++l)
        {
            const float e = lineNorm[(size_t) l], fl = (float) l;
            const float a0 = fl / 16.0f * juce::MathConstants<float>::twoPi + 0.3f * std::sin (time * 0.5f + fl * 1.7f);
            const float len = outer * (0.12f + 0.82f * e);
            juce::Path f;
            f.startNewSubPath (cx, cy);
            juce::Point<float> tip { cx, cy };
            for (int s = 1; s <= 8; ++s)
            {
                const float a = a0 + std::sin (time * 0.6f + fl + (float) s * 0.5f) * 0.22f * (0.3f + modulation);
                const float r = (float) s / 8.0f * len;
                tip = { cx + std::cos (a) * r, cy + std::sin (a) * r };
                f.lineTo (tip);
            }
            const auto c = (l % 4 == 0) ? amber : accent;
            g.setColour (c.withAlpha (0.1f + 0.55f * e));
            g.strokePath (f, juce::PathStrokeType (1.0f));
            if (e > 0.15f)
            {
                const float d = 1.5f + 2.5f * e + 4.0f * shimmer * e;
                if (shimmer > 0.0f)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.25f * shimmer * e));
                    g.fillEllipse (juce::Rectangle<float> (d * 3.0f, d * 3.0f).withCentre (tip));
                }
                g.setColour (c.withAlpha (0.3f + 0.6f * e));
                g.fillEllipse (juce::Rectangle<float> (d, d).withCentre (tip));
            }
        }

        // Ripples = reflections of each new input hit
        for (const auto& r : ripples)
        {
            if (r.alpha <= 0.0f || r.wait > 0.0f)
                continue;
            const float rad = outer * (r.inward ? juce::jmax (0.02f, 1.1f - r.radius) : r.radius);
            g.setColour (accent.withAlpha (0.5f * r.alpha));
            g.drawEllipse (cx - rad, cy - rad, rad * 2.0f, rad * 2.0f, 1.2f);
        }

        // Core glow = input level
        {
            const float rad = outer * 0.24f * (0.55f + 0.9f * inNorm);
            juce::ColourGradient core (juce::Colour (0xffffdcaa).withAlpha (0.2f + 0.75f * inNorm), cx, cy,
                                       amber.withAlpha (0.0f), cx + rad, cy, true);
            g.setGradientFill (core);
            g.fillEllipse (cx - rad, cy - rad, rad * 2.0f, rad * 2.0f);
        }

        // Readouts
        {
            const int mode = juce::roundToInt (param (sd::id::mode));
            const float decay = sd::dsp::ReverbEngine::effectiveDecay (mode, param (sd::id::decay));
            juce::String left = sd::modeNames[mode] + "   " + (decay < 1.0f ? juce::String (juce::roundToInt (decay * 1000.0f)) + " ms"
                                                                             : juce::String (decay, 2) + " s");
            g.setColour (soft.withAlpha (0.45f));
            drawSpaced (g, left, { 16.0f, 10.0f, 260.0f, 14.0f }, juce::Justification::centredLeft, 8.5f, 0.2f, "Semibold");

            juce::String state;
            if (param (sd::id::freeze) > 0.5f) state = "FREEZE";
            else if (param (sd::id::infinity) > 0.5f) state = "INFINITY";
            if (state.isNotEmpty())
            {
                g.setColour (amber.withAlpha (0.85f));
                drawSpaced (g, state, { 16.0f, 26.0f, 200.0f, 14.0f }, juce::Justification::centredLeft, 8.5f, 0.25f, "Semibold");
            }

            const float wetDb = juce::Decibels::gainToDecibels (proc.getWetLevel(), -100.0f);
            g.setColour (soft.withAlpha (0.45f));
            drawSpaced (g, "WET  " + (wetDb <= -99.0f ? juce::String ("-inf") : juce::String (juce::roundToInt (wetDb))) + " dB",
                        { w - 176.0f, 10.0f, 160.0f, 14.0f }, juce::Justification::centredRight, 8.5f, 0.2f, "Semibold");
        }
    }
}
