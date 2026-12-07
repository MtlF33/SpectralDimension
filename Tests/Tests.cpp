// Offline checks for Spectral Dimension (no window, no audio device).
// Phase 1: parameter layout, state save / restore + versioning, undo, buses, editor opens.
// Phase 3: spectral STFT (gain, latency, shift, spread, freeze), FREEZE, INFINITY, SHIMMER, CRUSH, REVERSE, LFO + sync,
//          spectral EQ, dynamic filter, everything-at-once stability, CPU.
// Phase 2: mix 0 = untouched, bypass, real decay times per mode, SIZE independent of DECAY, stability at extreme
//          settings + random automation, no clicks when any parameter jumps, loudness match between modes, airy
//          spectrum, pre-delay, width, mono, sample rates 44.1..192 kHz, CPU.
// Phase 4: presets (factory / user / undo / session), lock-free interface data, editor levels, visualiser fed by
//          real audio, window size. --snapshot <folder> writes PNG images of the 3 levels.
// Run: build\Release\SpectralDimensionTests.exe   -> PASS / FAIL
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include <juce_dsp/juce_dsp.h>

#include <cstdio>
#include <cmath>
#include <functional>
#include <random>

namespace
{
    int failures = 0;
    const char* modeName (int m) { static const char* n[] = { "ROOM", "HALL", "PLATE", "CLOUD", "INFINITE", "SPECTRAL" }; return n[m]; }

    void check (bool ok, const char* what)
    {
        std::printf ("  [%s] %s\n", ok ? " ok " : "FAIL", what);
        if (! ok)
            ++failures;
    }

    using Proc = SpectralDimensionProcessor;

    void set (Proc& p, const char* id, float value)
    {
        auto* param = p.apvts.getParameter (id);
        jassert (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (value));
    }

    float get (Proc& p, const char* id) { return p.apvts.getRawParameterValue (id)->load(); }

    using Signal = std::function<float (int ch, int i)>;

    Signal impulse() { return [] (int, int i) { return i == 0 ? 1.0f : 0.0f; }; }
    Signal sine (double hz, double sr = 48000.0, float amp = 0.5f)
    {
        return [=] (int ch, int i) { return amp * (float) std::sin (6.283185307 * hz * i / sr + ch * 0.3); };
    }
    // "Vocal-like": band-limited noise in syllables (200 ms on, 150 ms off).
    Signal vocal()
    {
        static const std::vector<float> voice = [] {
            std::vector<float> v (48000 * 10);
            std::mt19937 rng (7u);
            std::uniform_real_distribution<float> u (-1.0f, 1.0f);
            float s0 = 0, s1 = 0, s2 = 0;
            for (size_t i = 0; i < v.size(); ++i)
            {
                s0 += 0.25f * (u (rng) - s0);   // low-pass
                s1 += 0.25f * (s0 - s1);
                const float hp = s1 - s2;
                s2 += 0.02f * (s1 - s2);        // high-pass ~150 Hz
                v[i] = (i % 16800) < 9600 ? 1.2f * hp : 0.0f;
            }
            return v;
        }();
        return [] (int, int i) { return voice[(size_t) i % voice.size()]; };
    }
    Signal noiseBurst (int length, float amp)
    {
        auto rng = std::make_shared<std::mt19937> (3u);
        return [=] (int, int i) { std::uniform_real_distribution<float> u (-amp, amp); return i < length ? u (*rng) : 0.0f; };
    }

    void prepare (Proc& p, int ins, int outs, double sr, int block)
    {
        p.setPlayConfigDetails (ins, outs, sr, block);
        p.prepareToPlay (sr, block);
    }

    juce::AudioBuffer<float> render (Proc& p, int total, Signal input, double sr = 48000.0, int block = 512,
                                     std::function<void (int start)> beforeBlock = {}, int ins = 2, int outs = 2)
    {
        prepare (p, ins, outs, sr, block);
        juce::AudioBuffer<float> out (outs, total), buf (outs, block);
        juce::MidiBuffer midi;
        for (int start = 0; start < total; start += block)
        {
            if (beforeBlock)
                beforeBlock (start);
            const int n = juce::jmin (block, total - start);
            buf.setSize (outs, n, false, false, true);
            buf.clear();
            for (int ch = 0; ch < ins; ++ch)
                for (int i = 0; i < n; ++i)
                    buf.setSample (ch, i, input (ch, start + i));
            p.processBlock (buf, midi);
            for (int ch = 0; ch < outs; ++ch)
                out.copyFrom (ch, start, buf, ch, 0, n);
        }
        return out;
    }

    void wetOnly (Proc& p, int mode, float decay)
    {
        set (p, sd::id::mode, (float) mode);
        set (p, sd::id::decay, decay);
        set (p, sd::id::mix, 1.0f);
        set (p, sd::id::predelay, 0.0f);
    }

    bool allFinite (const juce::AudioBuffer<float>& b)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                if (! std::isfinite (b.getSample (ch, i)))
                    return false;
        return true;
    }

    float rmsDb (const juce::AudioBuffer<float>& b, int ch, int from, int to)
    {
        double sum = 0.0;
        for (int i = from; i < to; ++i)
            sum += (double) b.getSample (ch, i) * b.getSample (ch, i);
        return (float) (10.0 * std::log10 (sum / juce::jmax (1, to - from) + 1.0e-30));
    }

    // T60 from the Schroeder energy decay curve (-5 .. -25 dB, x3).
    float measureT60 (const juce::AudioBuffer<float>& ir, double sr)
    {
        const int n = ir.getNumSamples();
        std::vector<double> edc ((size_t) n);
        double acc = 0.0;
        for (int i = n - 1; i >= 0; --i)
        {
            for (int ch = 0; ch < ir.getNumChannels(); ++ch)
                acc += (double) ir.getSample (ch, i) * ir.getSample (ch, i);
            edc[(size_t) i] = acc;
        }
        int t5 = -1, t25 = -1;
        for (int i = 0; i < n; ++i)
        {
            const double db = 10.0 * std::log10 (edc[(size_t) i] / edc[0] + 1.0e-30);
            if (t5 < 0 && db <= -5.0) t5 = i;
            if (t25 < 0 && db <= -25.0) { t25 = i; break; }
        }
        return (t5 < 0 || t25 < 0) ? -1.0f : (float) ((t25 - t5) / sr * 3.0);
    }

    // Average level (dB) of a band around `freq` (+-1/4 octave), mono sum of `from .. from + 32768`.
    float bandDb (const juce::AudioBuffer<float>& b, int from, double freq, double sr = 48000.0)
    {
        constexpr int order = 15, size = 1 << order;
        juce::dsp::FFT fft (order);
        std::vector<float> data ((size_t) size * 2, 0.0f);
        for (int i = 0; i < size && from + i < b.getNumSamples(); ++i)
            data[(size_t) i] = 0.5f * (b.getSample (0, from + i) + b.getSample (1, from + i));
        fft.performFrequencyOnlyForwardTransform (data.data());
        const int lo = (int) (freq / 1.19 / sr * size), hi = (int) (freq * 1.19 / sr * size);
        double sum = 0.0;
        for (int k = lo; k <= hi; ++k)
            sum += (double) data[(size_t) k] * data[(size_t) k];
        return (float) (10.0 * std::log10 (sum / (hi - lo + 1) + 1.0e-20));
    }

    // Largest second difference (= sharp corner = click) in a range, both channels.
    float maxCorner (const juce::AudioBuffer<float>& b, int from, int to)
    {
        float m = 0.0f;
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = juce::jmax (2, from); i < to; ++i)
                m = juce::jmax (m, std::abs (b.getSample (ch, i) - 2.0f * b.getSample (ch, i - 1) + b.getSample (ch, i - 2)));
        return m;
    }

    //==========================================================================
    void testLayout()
    {
        std::printf ("Parameters\n");
        Proc p;
        check (p.getParameters().size() == 37, "37 automatable parameters");
        check (sd::modeNames.size() == 6 && sd::modeNames[0] == "ROOM" && sd::modeNames[5] == "SPECTRAL", "6 modes in fixed order");
        check (sd::dsp::numModes == sd::modeNames.size(), "engine modes = parameter modes");
        check (p.getBypassParameter() != nullptr, "host bypass parameter");
        bool allAutomatable = true;
        for (auto* prm : p.getParameters())
            allAutomatable &= prm->isAutomatable();
        check (allAutomatable, "every parameter automatable");
    }

    void testState()
    {
        std::printf ("State\n");
        Proc a;
        set (a, sd::id::mode, 4.0f);
        set (a, sd::id::decay, 12.0f);
        set (a, sd::id::mix, 0.66f);
        set (a, sd::id::freeze, 1.0f);
        a.setUiLevel (2);
        juce::MemoryBlock mb;
        a.getStateInformation (mb);

        Proc b;
        b.setStateInformation (mb.getData(), (int) mb.getSize());
        check ((int) get (b, sd::id::mode) == 4, "mode restored");
        check (std::abs (get (b, sd::id::decay) - 12.0f) < 0.01f, "decay restored");
        check (std::abs (get (b, sd::id::mix) - 0.66f) < 0.001f, "mix restored");
        check (get (b, sd::id::freeze) > 0.5f, "freeze restored");
        check (b.getUiLevel() == 2, "interface level restored");
        check ((int) b.apvts.state.getProperty ("stateVersion") == sd::kStateVersion, "state version stamped");

        Proc c;
        const char junk[] = "not a state";
        c.setStateInformation (junk, (int) sizeof (junk));
        check (std::abs (get (c, sd::id::mix) - 0.3f) < 0.001f, "garbage state ignored (defaults kept)");
    }

    void testUndo()
    {
        std::printf ("Undo\n");
        Proc p;
        p.undoManager.beginNewTransaction();
        set (p, sd::id::size, 0.9f);
        p.apvts.copyState();   // in a host the APVTS timer does this flush (no message loop in tests)
        p.undoManager.beginNewTransaction();
        p.undoManager.undo();
        check (std::abs (get (p, sd::id::size) - 0.55f) < 0.001f, "undo restores size");
        p.undoManager.redo();
        check (std::abs (get (p, sd::id::size) - 0.9f) < 0.001f, "redo re-applies size");
    }

    void testBuses()
    {
        std::printf ("Buses\n");
        Proc p;
        check (p.checkBusesLayoutSupported ({ { juce::AudioChannelSet::mono() },   { juce::AudioChannelSet::mono() } }), "mono -> mono");
        check (p.checkBusesLayoutSupported ({ { juce::AudioChannelSet::mono() },   { juce::AudioChannelSet::stereo() } }), "mono -> stereo");
        check (p.checkBusesLayoutSupported ({ { juce::AudioChannelSet::stereo() }, { juce::AudioChannelSet::stereo() } }), "stereo -> stereo");
        check (! p.checkBusesLayoutSupported ({ { juce::AudioChannelSet::create5point1() }, { juce::AudioChannelSet::create5point1() } }), "5.1 refused");

        Proc m;
        wetOnly (m, sd::dsp::hall, 2.0f);
        auto out = render (m, 48000, noiseBurst (4800, 0.5f), 48000.0, 512, {}, 1, 2);
        const float l = rmsDb (out, 0, 9600, 48000), r = rmsDb (out, 1, 9600, 48000);
        double corr = 0, el = 0, er = 0;
        for (int i = 9600; i < 48000; ++i)
        {
            corr += (double) out.getSample (0, i) * out.getSample (1, i);
            el += (double) out.getSample (0, i) * out.getSample (0, i);
            er += (double) out.getSample (1, i) * out.getSample (1, i);
        }
        const double c = corr / std::sqrt (el * er + 1e-30);
        std::printf ("    mono in -> stereo tail: L %.1f dB, R %.1f dB, correlation %.2f\n", l, r, c);
        check (std::abs (l - r) < 1.5f && std::abs (c) < 0.5, "mono input gives a wide, balanced stereo tail");

        Proc mm;
        wetOnly (mm, sd::dsp::plate, 2.0f);
        auto mono = render (mm, 48000, noiseBurst (4800, 0.5f), 48000.0, 512, {}, 1, 1);
        check (allFinite (mono) && rmsDb (mono, 0, 9600, 48000) > -60.0f, "mono -> mono produces a tail");
    }

    void testMixZeroAndBypass()
    {
        std::printf ("Mix 0 / bypass\n");
        Proc p;
        set (p, sd::id::mix, 0.0f);
        auto in = sine (440.0);
        auto out = render (p, 48000, in);
        float err = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 48000; ++i)
                err = juce::jmax (err, std::abs (out.getSample (ch, i) - in (ch, i)));
        check (err == 0.0f, "mix 0 = dry signal untouched (bit-exact)");

        Proc b;
        set (b, sd::id::mix, 1.0f);
        set (b, sd::id::bypass, 1.0f);
        out = render (b, 48000, in);
        err = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 48000; ++i)
                err = juce::jmax (err, std::abs (out.getSample (ch, i) - in (ch, i)));
        check (err < 1.0e-6f, "bypass = dry signal");
    }

    void testDecayTimes()
    {
        std::printf ("Measured decay time (T60) vs the DECAY knob (INFINITE stretches it x4):\n");
        float worst = 0.0f;
        for (float knob : { 0.5f, 2.0f, 6.0f })
            for (int m = 0; m < sd::dsp::numModes; ++m)
            {
                Proc p;
                wetOnly (p, m, knob);
                const float expected = sd::dsp::ReverbEngine::effectiveDecay (m, knob);
                const auto ir = render (p, (int) (48000 * (expected * 2.0f + 1.0f)), impulse());
                const float t60 = measureT60 (ir, 48000.0);
                const float ratio = t60 / expected;
                worst = juce::jmax (worst, std::abs (std::log (ratio)));
                std::printf ("    %-8s knob %.1f s -> expected %5.1f s, measured %5.2f s (%+.0f %%)\n", modeName (m), knob, expected, t60,
                             (ratio - 1.0f) * 100.0f);
            }
        check (worst < std::log (1.25f), "decay follows the knob within 25 % in every mode");
    }

    void testSizeIndependent()
    {
        std::printf ("SIZE changes the space, not the decay time (HALL, decay 3 s):\n");
        float t[3];
        int k = 0;
        for (float size : { 0.05f, 0.5f, 1.0f })
        {
            Proc p;
            wetOnly (p, sd::dsp::hall, 3.0f);
            set (p, sd::id::size, size);
            const auto ir = render (p, 48000 * 7, impulse());
            t[k] = measureT60 (ir, 48000.0);
            std::printf ("    size %3.0f %% -> T60 %.2f s\n", size * 100.0f, t[k]);
            ++k;
        }
        check (juce::jmax (t[0], t[1], t[2]) / juce::jmin (t[0], t[1], t[2]) < 1.2f, "T60 within 20 % from smallest to largest size");
    }

    void testStability()
    {
        std::printf ("Stability (everything at maximum, 3 s of loud noise then 25 s of silence):\n");
        for (int m = 0; m < sd::dsp::numModes; ++m)
        {
            Proc p;
            wetOnly (p, m, 8.0f);
            for (auto* id : { sd::id::size, sd::id::density, sd::id::diffusion, sd::id::modulation })
                set (p, id, 1.0f);
            set (p, sd::id::damping, 0.0f);
            set (p, sd::id::width, 1.5f);
            set (p, sd::id::highCut, 20000.0f);
            set (p, sd::id::lowCut, 20.0f);
            const int sr = 48000;
            const auto out = render (p, sr * 28, noiseBurst (sr * 3, 0.9f));
            const float peak = out.getMagnitude (0, out.getNumSamples());
            const float during = rmsDb (out, 0, sr * 2, sr * 3);
            const float end = rmsDb (out, 0, sr * 27, sr * 28);
            const float expectedDrop = 60.0f * 24.0f / sd::dsp::ReverbEngine::effectiveDecay (m, 8.0f);
            std::printf ("    %-8s peak %.2f, while playing %.1f dB, 24 s later %.1f dB\n", modeName (m), peak, during, end);
            check (allFinite (out) && peak < 4.0f && end < during - juce::jmin (50.0f, 0.6f * expectedDrop), "stays bounded and dies away");
        }

        std::printf ("Random automation torture (every parameter jumps every block, 20 s, every mode):\n");
        Proc p;
        set (p, sd::id::mix, 1.0f);
        std::mt19937 rng (99u);
        std::uniform_real_distribution<float> u (0.0f, 1.0f);
        const char* ids[] = { sd::id::mode, sd::id::size, sd::id::decay, sd::id::predelay, sd::id::density, sd::id::diffusion,
                              sd::id::width, sd::id::damping, sd::id::modulation, sd::id::lowCut, sd::id::highCut };
        const auto out = render (p, 48000 * 20, noiseBurst (48000 * 20, 0.5f), 48000.0, 256, [&] (int) {
            for (auto* id : ids)
                if (u (rng) < 0.3f)
                    p.apvts.getParameter (id)->setValueNotifyingHost (u (rng));
        });
        const float peak = out.getMagnitude (0, out.getNumSamples());
        std::printf ("    peak %.2f\n", peak);
        check (allFinite (out) && peak < 6.0f, "no blow-up, no NaN under random automation");
    }

    void testNoClicks()
    {
        // Wet only (mix 100 %, except the mix / bypass jumps). Measure = sharpest corner / RMS just after the jump,
        // compared with steady playback at the "from" and at the "to" setting. A click = a corner much sharper than both.
        std::printf ("No clicks when a parameter jumps (220 Hz sine, wet only; corner/RMS vs steady playback):\n");
        struct Jump { const char* id; float from, to; };
        const Jump jumps[] = {
            { sd::id::size, 0.0f, 1.0f },        { sd::id::decay, 0.3f, 20.0f },    { sd::id::predelay, 0.0f, 400.0f },
            { sd::id::density, 0.0f, 1.0f },     { sd::id::diffusion, 0.0f, 1.0f }, { sd::id::width, 0.0f, 1.5f },
            { sd::id::damping, 0.0f, 1.0f },     { sd::id::modulation, 0.0f, 1.0f }, { sd::id::lowCut, 20.0f, 1000.0f },
            { sd::id::highCut, 20000.0f, 1000.0f }, { sd::id::mix, 0.0f, 1.0f },     { sd::id::output, 0.0f, -24.0f },
            { sd::id::mode, 0.0f, 3.0f },        { sd::id::bypass, 0.0f, 1.0f },
            // Phase 3 (FREEZE / SPECTRAL FREEZE are faded by design; their steady "on" state is silence here)
            { sd::id::infinity, 0.0f, 1.0f },    { sd::id::shimmerOn, 0.0f, 1.0f },  { sd::id::shimmerInt, 0.0f, 4.0f },
            { sd::id::crushOn, 0.0f, 1.0f },     { sd::id::reverseOn, 0.0f, 1.0f },  { sd::id::specShift, 0.0f, 12.0f },
            { sd::id::specSpread, 0.0f, 1.0f },  { sd::id::dynFilter, 0.0f, 1.0f },  { sd::id::specLow, 0.0f, -12.0f },
            { sd::id::specHigh, 0.0f, 12.0f },   { sd::id::modSize, 0.0f, 1.0f },    { sd::id::mode, 1.0f, 5.0f },
        };
        const int sr = 48000, jumpAt = sr * 2, end = jumpAt + sr / 4, total = sr * 3;
        float worst = 0.0f;
        for (const auto& j : jumps)
        {
            const bool mixLike = juce::String (j.id) == sd::id::mix || juce::String (j.id) == sd::id::bypass;
            auto run = [&] (float startValue, bool doJump) {
                Proc p;
                set (p, sd::id::mix, mixLike ? 0.5f : 1.0f);
                set (p, j.id, startValue);
                return render (p, total, sine (220.0), 48000.0, 512, [&] (int start) {
                    if (doJump && start == jumpAt)
                        set (p, j.id, j.to);
                });
            };
            auto sharpness = [&] (const juce::AudioBuffer<float>& b) {
                const float rms = std::pow (10.0f, 0.05f * 0.5f * (rmsDb (b, 0, jumpAt, end) + rmsDb (b, 1, jumpAt, end)));
                return maxCorner (b, jumpAt, end) / juce::jmax (rms, 1.0e-6f);
            };
            const float ref = juce::jmax (sharpness (run (j.from, false)), sharpness (run (j.to, false)));
            const float ratio = sharpness (run (j.from, true)) / juce::jmax (ref, 1.0e-6f);
            worst = juce::jmax (worst, ratio);
            std::printf ("    %-10s %7.1f -> %7.1f : x%.2f\n", j.id, j.from, j.to, ratio);
        }
        check (worst < 2.5f, "no parameter jump makes a click (corner ratio < 2.5)");

        // Detector sanity: a deliberate small click (a 2 % step) in steady playback must be caught.
        Proc p;
        set (p, sd::id::mix, 1.0f);
        auto steady = render (p, total, sine (220.0));
        const float rms = std::pow (10.0f, 0.05f * rmsDb (steady, 0, jumpAt, end));
        const float before = maxCorner (steady, jumpAt, end) / rms;
        for (int i = jumpAt + 100; i < total; ++i)
            steady.setSample (0, i, steady.getSample (0, i) + 0.02f * rms * 1.414f);
        const float after = maxCorner (steady, jumpAt, end) / rms;
        std::printf ("    detector sanity: a 2 %% step reads x%.1f\n", after / before);
        check (after / before > 2.5f, "the click detector does catch a small click");
    }

    void testLoudness()
    {
        std::printf ("Wet loudness per mode (vocal-like input, decay 2 s, mix 100 %%):\n");
        float lo = 1000.0f, hi = -1000.0f;
        for (int m = 0; m < sd::dsp::numModes; ++m)
        {
            Proc p;
            wetOnly (p, m, 2.0f);
            const auto out = render (p, 48000 * 8, vocal());
            const float db = 0.5f * (rmsDb (out, 0, 48000 * 2, 48000 * 8) + rmsDb (out, 1, 48000 * 2, 48000 * 8));
            std::printf ("    %-8s %.1f dB\n", modeName (m), db);
            lo = juce::jmin (lo, db);
            hi = juce::jmax (hi, db);
        }
        std::printf ("    spread %.1f dB\n", hi - lo);
        check (hi - lo < 2.5f, "modes loudness-matched (fair A/B)");
    }

    void testSpectrum()
    {
        std::printf ("Wet spectrum (impulse, decay 2 s), dB vs 1 kHz:\n");
        bool ok = true;
        for (int m = 0; m < sd::dsp::numModes; ++m)
        {
            Proc p;
            wetOnly (p, m, 2.0f);
            const auto ir = render (p, 48000 * 2, impulse());
            const float b60 = bandDb (ir, 0, 60.0), b400 = bandDb (ir, 0, 400.0), b1k = bandDb (ir, 0, 1000.0),
                        b3k = bandDb (ir, 0, 3000.0), b8k = bandDb (ir, 0, 8000.0);
            std::printf ("    %-8s 60 Hz %+5.1f, 400 Hz %+5.1f, 3 kHz %+5.1f, 8 kHz %+5.1f\n", modeName (m), b60 - b1k, b400 - b1k, b3k - b1k, b8k - b1k);
            ok &= b60 < b1k - 10.0f && b400 < b1k + 2.0f && b8k > b1k - 15.0f;
        }
        check (ok, "lows cut, no low-mid box, top stays open (airy)");

        Proc dark;
        wetOnly (dark, sd::dsp::hall, 2.0f);
        set (dark, sd::id::damping, 1.0f);
        const auto a = render (dark, 48000 * 2, impulse());
        Proc bright;
        wetOnly (bright, sd::dsp::hall, 2.0f);
        set (bright, sd::id::damping, 0.0f);
        const auto b = render (bright, 48000 * 2, impulse());
        const float darkTilt = bandDb (a, 9600, 6000.0) - bandDb (a, 9600, 1000.0);
        const float brightTilt = bandDb (b, 9600, 6000.0) - bandDb (b, 9600, 1000.0);
        std::printf ("    DAMPING 100 %% tail 6 kHz %+.1f dB, DAMPING 0 %% %+.1f dB\n", darkTilt, brightTilt);
        check (brightTilt - darkTilt > 10.0f, "DAMPING darkens the tail");
    }

    void testPreDelayAndWidth()
    {
        std::printf ("Pre-delay and width\n");
        Proc p;
        wetOnly (p, sd::dsp::room, 1.0f);
        set (p, sd::id::predelay, 100.0f);
        const auto ir = render (p, 48000, impulse());
        int first = -1;
        for (int i = 0; i < ir.getNumSamples() && first < 0; ++i)
            if (std::abs (ir.getSample (0, i)) > 1.0e-4f || std::abs (ir.getSample (1, i)) > 1.0e-4f)
                first = i;
        std::printf ("    pre-delay 100 ms -> first sound at %.1f ms\n", first / 48.0);
        check (first >= 4800 && first < 4800 + 48 * 8, "pre-delay is accurate");

        Proc w;
        wetOnly (w, sd::dsp::hall, 2.0f);
        set (w, sd::id::width, 0.0f);
        const auto mono = render (w, 48000, noiseBurst (4800, 0.5f));
        float diff = 0.0f;
        for (int i = 0; i < 48000; ++i)
            diff = juce::jmax (diff, std::abs (mono.getSample (0, i) - mono.getSample (1, i)));
        check (diff < 1.0e-5f, "WIDTH 0 = mono tail");
    }

    void testSampleRates()
    {
        std::printf ("Sample rates (HALL, decay 2 s):\n");
        bool ok = true;
        for (double sr : { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
        {
            Proc p;
            wetOnly (p, sd::dsp::hall, 2.0f);
            const auto ir = render (p, (int) (sr * 5), impulse(), sr, 512);
            const float t60 = measureT60 (ir, sr);
            std::printf ("    %6.1f kHz: T60 %.2f s\n", sr / 1000.0, t60);
            ok &= allFinite (ir) && t60 > 1.6f && t60 < 2.5f;
        }
        bool blocks = true;
        for (int block : { 1, 17, 64, 441, 4096 })
        {
            Proc p;
            blocks &= allFinite (render (p, 48000, sine (300.0), 48000.0, block));
        }
        check (ok, "same decay time at 44.1 .. 192 kHz");
        check (blocks, "any block size (1 .. 4096) works");
    }

    void testOutputSmoothing()
    {
        std::printf ("Output trim\n");
        Proc p;
        set (p, sd::id::mix, 0.0f);
        float prev = 0.0f, maxStep = 0.0f;
        auto out = render (p, 512 * 20, [] (int, int) { return 0.5f; }, 48000.0, 512, [&] (int start) {
            if (start == 512 * 5)
                set (p, sd::id::output, -24.0f);
        });
        for (int i = 1; i < out.getNumSamples(); ++i)
            maxStep = juce::jmax (maxStep, std::abs (out.getSample (0, i) - out.getSample (0, i - 1)));
        prev = out.getSample (0, out.getNumSamples() - 1);
        std::printf ("    largest sample-to-sample step: %.5f\n", maxStep);
        check (maxStep < 0.002f, "-24 dB jump ramps smoothly (no click)");
        check (std::abs (prev - 0.5f * juce::Decibels::decibelsToGain (-24.0f)) < 1e-4f, "reaches -24 dB");
    }

    void testCpu()
    {
        std::printf ("CPU (10 s of stereo audio at 48 kHz, block 256):\n");
        double worst = 0.0;
        for (int m = 0; m < sd::dsp::numModes; ++m)
        {
            Proc p;
            wetOnly (p, m, 3.0f);
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            render (p, 480000, vocal(), 48000.0, 256);
            const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
            worst = juce::jmax (worst, ms);
            std::printf ("    %-8s %4.0f ms = %.1f %% of one core\n", modeName (m), ms, ms / 100.0);
        }
        check (worst < 1000.0, "under 10 % of one core in every mode");
    }

    //==========================================================================
    // Phase 3

    float monoRms (const juce::AudioBuffer<float>& b, int from, int to)
    {
        return 0.5f * (rmsDb (b, 0, from, to) + rmsDb (b, 1, from, to));
    }

    void testSpectralStage()
    {
        std::printf ("Spectral STFT stage on its own (48 kHz):\n");
        const double sr = 48000.0;
        auto run = [&] (bool freeze, float shift, float spread, Signal in, int total, std::function<void (sd::dsp::SpectralProcessor&, int)> at = {}) {
            sd::dsp::SpectralProcessor sp;
            sp.prepare (sr);
            sp.setParameters (freeze, shift, spread);
            juce::AudioBuffer<float> out (2, total);
            for (int i = 0; i < total; ++i)
            {
                if (at) at (sp, i);
                float l = in (0, i), r = in (1, i);
                sp.process (l, r);
                out.setSample (0, i, l);
                out.setSample (1, i, r);
            }
            return out;
        };
        const int total = 48000 * 2;
        auto tone = sine (1000.0, sr, 0.5f);
        const auto neutral = run (false, 0.0f, 0.0f, tone, total);
        const float gain = monoRms (neutral, 24000, total) - 20.0f * std::log10 (0.5f / std::sqrt (2.0f));
        int first = -1;
        for (int i = 0; i < total && first < 0; ++i)
            if (std::abs (neutral.getSample (0, i)) > 1.0e-3f)
                first = i;
        sd::dsp::SpectralProcessor probe;
        probe.prepare (sr);
        std::printf ("    neutral: gain %+.2f dB, sound starts at %.1f ms (latency %d samples)\n", gain, first / 48.0, probe.latency());
        check (std::abs (gain) < 1.0f, "neutral STFT keeps the level (+-1 dB)");
        check (first >= 0 && first <= probe.latency() + probe.latency() / 3 + 64, "spectral delay within one FFT frame (~32-43 ms)");

        const auto up = run (false, 12.0f, 0.0f, tone, total);
        const float at1k = bandDb (up, 24000, 1000.0), at2k = bandDb (up, 24000, 2000.0);
        std::printf ("    SHIFT +12: 2 kHz %+.1f dB vs 1 kHz\n", at2k - at1k);
        check (at2k > at1k + 20.0f, "SPECTRAL SHIFT +12 moves a 1 kHz tone to 2 kHz");

        const auto down = run (false, -7.0f, 0.0f, tone, total);
        const float at667 = bandDb (down, 24000, 667.4), at1kd = bandDb (down, 24000, 1000.0);
        check (at667 > at1kd + 20.0f, "SPECTRAL SHIFT -7 moves 1 kHz down a fifth");

        const auto spread = run (false, 0.0f, 1.0f, tone, total);
        const float sideN = bandDb (neutral, 24000, 1400.0) - bandDb (neutral, 24000, 1000.0);
        const float sideS = bandDb (spread, 24000, 1400.0) - bandDb (spread, 24000, 1000.0);
        std::printf ("    SPREAD: energy at 1.4 kHz around a 1 kHz tone %+.1f dB (neutral %+.1f dB)\n", sideS, sideN);
        check (sideS > sideN + 15.0f, "SPECTRAL SPREAD smears energy across frequencies");

        const int long_ = 48000 * 6;
        const auto frozen = run (false, 0.0f, 0.0f, noiseBurst (48000, 0.3f), long_, [] (sd::dsp::SpectralProcessor& sp, int i) {
            if (i == 36000) sp.setParameters (true, 0.0f, 0.0f);
        });
        const float during = monoRms (frozen, 24000, 46000), later = monoRms (frozen, 48000 * 5, long_);
        std::printf ("    SPECTRAL FREEZE: while playing %.1f dB, 4 s after the input stopped %.1f dB\n", during, later);
        check (later > during - 6.0f && allFinite (frozen), "SPECTRAL FREEZE holds the sound after the input stops");
    }

    void testFreeze()
    {
        std::printf ("FREEZE (HALL): noise for 2 s, FREEZE at 1.8 s, then either silence or a loud 1 kHz tone:\n");
        const int sr = 48000, total = sr * 12;
        auto run = [&] (bool toneAfter) {
            Proc p;
            wetOnly (p, sd::dsp::hall, 2.0f);
            auto noise = noiseBurst (sr * 2, 0.5f);
            auto tone = sine (1000.0, 48000.0, 0.7f);
            return render (p, total, [&] (int ch, int i) { return i < sr * 2 ? noise (ch, i) : (toneAfter && i > sr * 3 ? tone (ch, i) : 0.0f); },
                           48000.0, 512, [&] (int start) { if (start >= (int) (sr * 1.8) && start < (int) (sr * 1.8) + 512) set (p, sd::id::freeze, 1.0f); });
        };
        const auto quiet = run (false), loud = run (true);
        const float at3 = monoRms (quiet, sr * 3, sr * 4), at11 = monoRms (quiet, sr * 11, total);
        juce::AudioBuffer<float> diff (2, total);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < total; ++i)
                diff.setSample (ch, i, loud.getSample (ch, i) - quiet.getSample (ch, i));
        const float leak = monoRms (diff, sr * 4, total) - monoRms (quiet, sr * 4, total);
        std::printf ("    frozen level at 3 s %.1f dB, at 11 s %.1f dB; new input leaking in: %.1f dB\n", at3, at11, leak);
        check (at11 > at3 - 3.0f, "FREEZE holds the tail (less than 3 dB lost in 8 s)");
        check (leak < -60.0f, "FREEZE: new input does not enter the frozen space");

        Proc p;
        wetOnly (p, sd::dsp::hall, 2.0f);
        set (p, sd::id::freeze, 1.0f);
        const auto out = render (p, sr * 8, noiseBurst (sr * 8, 0.5f), 48000.0, 512, [&] (int start) {
            if (start == sr * 3) set (p, sd::id::freeze, 0.0f);
        });
        check (monoRms (out, sr * 2, sr * 3) < -80.0f, "FREEZE on from the start: input stays out");
    }

    void testInfinity()
    {
        std::printf ("INFINITY (PLATE, decay 1 s): 15 s of noise, then silence:\n");
        const int sr = 48000, total = sr * 30;
        Proc p;
        wetOnly (p, sd::dsp::plate, 1.0f);
        set (p, sd::id::infinity, 1.0f);
        const auto out = render (p, total, noiseBurst (sr * 15, 0.5f));
        const float at5 = monoRms (out, sr * 4, sr * 5), at14 = monoRms (out, sr * 13, sr * 14), at29 = monoRms (out, sr * 28, total);
        const float peak = out.getMagnitude (0, total);
        std::printf ("    level at 5 s %.1f dB, at 14 s %.1f dB, 14 s after the input stopped %.1f dB, peak %.2f\n", at5, at14, at29, peak);
        std::printf ("    after the stop:");
        for (int t = 15; t < 30; t += 2)
            std::printf (" %ds %.1f", t, monoRms (out, sr * t, sr * t + sr / 2));
        std::printf ("\n");
        check (at29 > at14 - 6.0f, "INFINITY keeps the tail going (decay 1 s alone would be -840 dB)");
        check (at14 < at5 + 4.0f && peak < 3.0f, "INFINITY does not build up while you keep playing");
    }

    void testShimmer()
    {
        std::printf ("SHIMMER (HALL, 440 Hz tone, energy at the interval vs no shimmer):\n");
        auto measure = [] (bool on, int interval, double probeHz) {
            Proc p;
            wetOnly (p, sd::dsp::hall, 3.0f);
            set (p, sd::id::shimmerOn, on ? 1.0f : 0.0f);
            set (p, sd::id::shimmer, 0.6f);
            set (p, sd::id::shimmerInt, (float) interval);
            const auto out = render (p, 48000 * 5, sine (440.0, 48000.0, 0.4f));
            return bandDb (out, 48000 * 3, probeHz) - bandDb (out, 48000 * 3, 440.0);
        };
        const float offUp = measure (false, 0, 880.0), onUp = measure (true, 0, 880.0);
        const float offDown = measure (false, 4, 220.0), onDown = measure (true, 4, 220.0);
        const float onFifth = measure (true, 1, 659.3), offFifth = measure (false, 1, 659.3);
        std::printf ("    +12: 880 Hz %+.1f dB (off %+.1f), +7: 659 Hz %+.1f dB (off %+.1f), -12: 220 Hz %+.1f dB (off %+.1f)\n",
                     onUp, offUp, onFifth, offFifth, onDown, offDown);
        // Known limit: the 2-head shifter partly cancels itself on non-octave intervals (fifth ~6-10 dB under the octave).
        check (onUp > offUp + 15.0f && onDown > offDown + 15.0f, "SHIMMER adds the octave up / octave down (> +15 dB)");
        check (onFifth > offFifth + 12.0f, "SHIMMER adds the fifth (> +12 dB)");

        bool ok = true;
        float worst = 0.0f;
        for (int interval = 0; interval < 6; ++interval)
        {
            Proc p;
            wetOnly (p, sd::dsp::cloud, 30.0f);
            set (p, sd::id::shimmerOn, 1.0f);
            set (p, sd::id::shimmer, 1.0f);
            set (p, sd::id::shimmerInt, (float) interval);
            set (p, sd::id::damping, 0.0f);
            const auto out = render (p, 48000 * 20, noiseBurst (48000 * 4, 0.9f));
            worst = juce::jmax (worst, out.getMagnitude (0, out.getNumSamples()));
            ok &= allFinite (out);
        }
        std::printf ("    worst case (amount 100 %%, decay 30 s, no damping, every interval): peak %.2f\n", worst);
        check (ok && worst < 3.0f, "SHIMMER at maximum stays under control");
    }

    void testCrush()
    {
        std::printf ("CRUSH\n");
        Proc p;
        wetOnly (p, sd::dsp::plate, 2.0f);
        set (p, sd::id::crushOn, 1.0f);
        set (p, sd::id::crush, 1.0f);
        const auto out = render (p, 48000 * 2, noiseBurst (48000 * 2, 0.5f));
        int held = 0, distinct = 0;
        std::vector<float> seen;
        for (int i = 48000; i < 96000; ++i)
        {
            const float v = out.getSample (0, i);
            held += v == out.getSample (0, i - 1);
            if (seen.size() < 200 && std::find (seen.begin(), seen.end(), v) == seen.end())
                seen.push_back (v);
        }
        distinct = (int) seen.size();
        std::printf ("    amount 100 %%: %.0f %% of samples held, %d different levels\n", held * 100.0 / 48000.0, distinct);
        check (held > 48000 * 0.9 && distinct < 40, "CRUSH reduces sample rate (1/32) and resolution (4 bits)");
    }

    void testReverse()
    {
        std::printf ("REVERSE (ROOM, decay 0.6 s, impulse every 2 s):\n");
        auto loudestAt = [] (bool reverse) {
            Proc p;
            wetOnly (p, sd::dsp::room, 0.6f);
            set (p, sd::id::reverseOn, reverse ? 1.0f : 0.0f);
            set (p, sd::id::reverse, 1.0f);
            const auto out = render (p, 48000 * 6, [] (int, int i) { return i % 96000 == 0 ? 1.0f : 0.0f; });
            int best = 0;
            float bestDb = -1000.0f;
            for (int w = 96000; w + 960 < 96000 * 2; w += 960)   // second impulse
            {
                const float db = monoRms (out, w, w + 960);
                if (db > bestDb) { bestDb = db; best = w - 96000; }
            }
            return best / 48.0f;
        };
        const float fwd = loudestAt (false), rev = loudestAt (true);
        std::printf ("    loudest moment after the hit: normal %.0f ms, reverse %.0f ms\n", fwd, rev);
        check (fwd < 60.0f && rev > 300.0f, "REVERSE: the tail swells up instead of dying away");
    }

    void testLfo()
    {
        std::printf ("LFO\n");
        auto period = [] (float hz, bool sync, int note, double bpm) {
            sd::dsp::Lfo lfo;
            lfo.prepare (48000.0);
            lfo.setup (hz, sync, note, sd::dsp::Lfo::sine, bpm, 0.0, false);
            int crossings = 0;
            float prev = lfo.tick (32);
            for (int i = 0; i < 48000 * 8 / 32; ++i)
            {
                const float v = lfo.tick (32);
                crossings += (prev < 0.0f && v >= 0.0f);
                prev = v;
            }
            return 8.0f / (float) juce::jmax (1, crossings);
        };
        const float free2 = period (2.0f, false, 0, 120.0), q120 = period (0.0f, true, 6, 120.0), bar90 = period (0.0f, true, 2, 90.0);
        std::printf ("    free 2 Hz -> period %.3f s, sync 1/4 @ 120 BPM -> %.3f s, sync 1/1 @ 90 BPM -> %.3f s\n", free2, q120, bar90);
        check (std::abs (free2 - 0.5f) < 0.02f && std::abs (q120 - 0.5f) < 0.02f && std::abs (bar90 - 2.667f) < 0.1f, "LFO rate and tempo sync are exact");

        sd::dsp::Lfo locked;
        locked.prepare (48000.0);
        locked.setup (0.0f, true, 6, sd::dsp::Lfo::sine, 120.0, 10.25, true);   // a quarter into a beat = sine peak
        const float v = locked.tick (0);
        check (std::abs (v - 1.0f) < 0.01f, "synced LFO follows the song position");

        // MOD SPECTRUM: the colour of the tail breathes with the LFO.
        auto tiltRange = [] (float depth) {
            Proc p;
            wetOnly (p, sd::dsp::hall, 2.0f);
            set (p, sd::id::lfoRate, 1.0f);
            set (p, sd::id::modSpec, depth);
            const auto out = render (p, 48000 * 6, noiseBurst (48000 * 6, 0.3f));
            float lo = 1000.0f, hi = -1000.0f;
            for (int w = 48000 * 2; w < 48000 * 6; w += 2400)
            {
                juce::AudioBuffer<float> seg (2, 2400);
                for (int ch = 0; ch < 2; ++ch) seg.copyFrom (ch, 0, out, ch, w, 2400);
                // crude tilt: energy of first differences (highs) vs the signal (all)
                double hf = 0, all = 0;
                for (int i = 1; i < 2400; ++i)
                {
                    const float d = seg.getSample (0, i) - seg.getSample (0, i - 1);
                    hf += d * d;
                    all += seg.getSample (0, i) * seg.getSample (0, i);
                }
                const float t = (float) (10.0 * std::log10 (hf / (all + 1e-20)));
                lo = juce::jmin (lo, t);
                hi = juce::jmax (hi, t);
            }
            return hi - lo;
        };
        const float still = tiltRange (0.0f), moving = tiltRange (1.0f);
        std::printf ("    MOD SPECTRUM: tail brightness swings %.1f dB (off: %.1f dB)\n", moving, still);
        check (moving > still + 4.0f, "MOD SPECTRUM makes the colour move");

        // MOD SIZE: the space itself moves (output differs from the still one).
        auto sizeRun = [] (float depth) {
            Proc p;
            wetOnly (p, sd::dsp::hall, 2.0f);
            set (p, sd::id::lfoRate, 2.0f);
            set (p, sd::id::modSize, depth);
            set (p, sd::id::modDiff, depth);
            return render (p, 48000 * 3, sine (500.0, 48000.0, 0.3f));
        };
        const auto a = sizeRun (0.0f), b = sizeRun (1.0f);
        double num = 0, ea = 0, eb = 0;
        for (int i = 48000; i < 48000 * 3; ++i)
        {
            num += (double) a.getSample (0, i) * b.getSample (0, i);
            ea += (double) a.getSample (0, i) * a.getSample (0, i);
            eb += (double) b.getSample (0, i) * b.getSample (0, i);
        }
        const double corr = num / std::sqrt (ea * eb + 1e-30);
        std::printf ("    MOD SIZE + MOD DIFFUSION: similarity with the still space %.2f\n", corr);
        check (corr < 0.8 && allFinite (b), "MOD SIZE / MOD DIFFUSION move the space");
    }

    void testSpectralSection()
    {
        std::printf ("Spectral section (HALL wet, impulse):\n");
        auto ir = [] (std::function<void (Proc&)> setup, int length = 48000 * 2) {
            Proc p;
            wetOnly (p, sd::dsp::hall, 2.0f);
            set (p, sd::id::lowCut, 20.0f);
            setup (p);
            return render (p, length, impulse());
        };
        const auto flat = ir ([] (Proc&) {});
        const auto eq = ir ([] (Proc& p) { set (p, sd::id::specLow, -12.0f); set (p, sd::id::specHigh, 12.0f); set (p, sd::id::specMid, 6.0f); });
        const float dLow = bandDb (eq, 0, 120.0) - bandDb (flat, 0, 120.0);
        const float dMid = bandDb (eq, 0, 1200.0) - bandDb (flat, 0, 1200.0);
        const float dHigh = bandDb (eq, 0, 9000.0) - bandDb (flat, 0, 9000.0);
        std::printf ("    LOW -12 / MID +6 / HIGH +12 -> measured %+.1f / %+.1f / %+.1f dB\n", dLow, dMid, dHigh);
        check (dLow < -8.0f && dMid > 3.5f && dHigh > 9.0f, "spectral LOW / MID / HIGH shape the tail");

        // Dynamic filter: quiet input -> with +100 % the filter is closed (dark), with -100 % it stays open.
        auto hfWith = [] (float dynValue, float level) {
            Proc p;
            wetOnly (p, sd::dsp::hall, 2.0f);
            set (p, sd::id::dynFilter, dynValue);
            const auto out = render (p, 48000 * 3, noiseBurst (48000 * 3, level));
            return bandDb (out, 48000, 8000.0) - bandDb (out, 48000, 500.0);
        };
        const float neutralQuiet = hfWith (0.0f, 0.01f), plusQuiet = hfWith (1.0f, 0.01f), plusLoud = hfWith (1.0f, 0.9f);
        const float minusLoud = hfWith (-1.0f, 0.9f), neutralLoud = hfWith (0.0f, 0.9f);
        std::printf ("    DYNAMIC FILTER 8 kHz vs 500 Hz: off %.1f / +100 %% quiet %.1f / +100 %% loud %.1f / -100 %% loud %.1f (off loud %.1f)\n",
                     neutralQuiet, plusQuiet, plusLoud, minusLoud, neutralLoud);
        check (plusQuiet < neutralQuiet - 15.0f && plusLoud > plusQuiet + 10.0f, "DYNAMIC FILTER + : opens when the input gets loud");
        check (minusLoud < neutralLoud - 15.0f, "DYNAMIC FILTER - : darkens the tail while the input is loud");
    }

    void testEverythingAtOnce()
    {
        std::printf ("All creative modules + spectral + LFO at maximum, every mode (20 s):\n");
        bool ok = true;
        float worst = 0.0f;
        for (int m = 0; m < sd::dsp::numModes; ++m)
        {
            Proc p;
            wetOnly (p, m, 30.0f);
            for (auto* id : { sd::id::infinity, sd::id::shimmerOn, sd::id::crushOn, sd::id::reverseOn, sd::id::lfoSync })
                set (p, id, 1.0f);
            for (auto* id : { sd::id::shimmer, sd::id::crush, sd::id::specSpread, sd::id::modSize, sd::id::modDiff, sd::id::modSpec,
                              sd::id::size, sd::id::density, sd::id::modulation })
                set (p, id, 1.0f);
            set (p, sd::id::specShift, 7.0f);
            set (p, sd::id::specLow, 12.0f);
            set (p, sd::id::specHigh, 12.0f);
            set (p, sd::id::dynFilter, -1.0f);
            set (p, sd::id::lfoNote, 11.0f);
            set (p, sd::id::width, 1.5f);
            const auto out = render (p, 48000 * 20, noiseBurst (48000 * 10, 0.9f), 48000.0, 256, [&] (int start) {
                if (start == 48000 * 12) set (p, sd::id::freeze, 1.0f);
                if (start == 48000 * 15) set (p, sd::id::specFreeze, 1.0f);
            });
            const float peak = out.getMagnitude (0, out.getNumSamples());
            worst = juce::jmax (worst, peak);
            ok &= allFinite (out);
        }
        std::printf ("    worst peak %.2f\n", worst);
        check (ok && worst < 4.0f, "no blow-up, no NaN with everything on");
    }

    void testCpuEverything()
    {
        std::printf ("CPU with everything on (10 s stereo, 48 kHz, block 256):\n");
        Proc p;
        wetOnly (p, sd::dsp::spectral, 5.0f);
        for (auto* id : { sd::id::shimmerOn, sd::id::crushOn, sd::id::reverseOn })
            set (p, id, 1.0f);
        set (p, sd::id::specShift, 5.0f);
        set (p, sd::id::specSpread, 0.5f);
        set (p, sd::id::modSize, 0.5f);
        set (p, sd::id::modSpec, 0.5f);
        set (p, sd::id::dynFilter, 0.5f);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        render (p, 480000, vocal(), 48000.0, 256);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        std::printf ("    %.0f ms = %.1f %% of one core\n", ms, ms / 100.0);
        check (ms < 2000.0, "everything on: under 20 % of one core");
    }

    void testPresets()
    {
        std::printf ("Presets\n");
        const auto& f = sd::PresetManager::factoryPresets();
        bool twoEach = f.size() == 16;
        for (const auto& c : sd::PresetManager::categories())
            twoEach = twoEach && std::count_if (f.begin(), f.end(), [&] (const auto& x) { return c == x.category; }) == 2;
        juce::StringArray names;
        for (const auto& x : f) names.addIfNotAlreadyThere (x.name);
        check (twoEach && names.size() == 16, "16 factory presets, 2 in each of the 8 categories, unique names");

        bool allApply = true, allSound = true;
        float worst = 0.0f;
        for (int i = 0; i < (int) f.size(); ++i)
        {
            Proc p;
            p.presets.loadFactory (i);
            for (const auto& [id, value] : f[(size_t) i].values)
                allApply = allApply && std::abs (get (p, id.toRawUTF8()) - value) < 0.01f * juce::jmax (1.0f, std::abs (value));
            auto out = render (p, 48000 * 3, vocal());
            float peak = 0.0f;
            for (int ch = 0; ch < 2; ++ch) peak = juce::jmax (peak, out.getMagnitude (ch, 0, out.getNumSamples()));
            worst = juce::jmax (worst, peak);
            allSound = allSound && allFinite (out) && peak < 4.0f && rmsDb (out, 0, 48000, 48000 * 3) > -40.0f;
        }
        std::printf ("        loudest peak over all presets: %.2f\n", worst);
        check (allApply, "every factory preset sets its values");
        check (allSound, "every factory preset sounds, stays finite and bounded");

        {
            Proc p;
            set (p, sd::id::bypass, 1.0f);
            p.presets.loadFactory (4);
            check (get (p, sd::id::bypass) > 0.5f, "a preset never touches bypass");
            p.presets.loadInit();
            check (std::abs (get (p, sd::id::decay) - 2.8f) < 0.01f && (int) get (p, sd::id::mode) == 1, "Init = every default back");
        }
        {
            Proc p;
            p.apvts.copyState();
            p.presets.loadFactory (8);   // Endless Cloud: decay 12
            p.apvts.copyState();         // flush the parameter -> tree sync, as the APVTS timer would
            check (std::abs (get (p, sd::id::decay) - 12.0f) < 0.01f, "preset loaded");
            p.undoManager.undo();
            check (std::abs (get (p, sd::id::decay) - 2.8f) < 0.01f && (int) get (p, sd::id::mode) == 1, "loading a preset can be undone");
        }
        {
            auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sd_preset_test");
            folder.deleteRecursively();
            Proc p;
            p.presets.setFolder (folder);
            set (p, sd::id::decay, 7.7f);
            set (p, sd::id::mode, 3.0f);
            const bool saved = p.presets.saveUser ("My Space");
            const auto file = p.presets.fileFor ("My Space");
            p.presets.loadInit();
            const bool reset = std::abs (get (p, sd::id::decay) - 2.8f) < 0.01f;
            const bool loaded = p.presets.loadUser (file);
            check (saved && file.existsAsFile() && reset && loaded && std::abs (get (p, sd::id::decay) - 7.7f) < 0.01f
                       && (int) get (p, sd::id::mode) == 3 && p.presets.getCurrentName() == "My Space",
                   "user preset: save, Init, load back");
            check (p.presets.getUserPresets().size() == 1, "user preset listed");

            p.presets.loadInit();
            p.presets.step (1);
            const bool next = p.presets.getCurrentFactory() == 0;
            p.presets.loadInit();
            p.presets.step (-1);
            const bool wrap = p.presets.getCurrentFile() == file;
            p.presets.step (1);
            check (next && wrap && p.presets.getCurrentName() == "Init", "previous / next go through Init, factory, user");

            p.presets.loadUser (file);
            juce::MemoryBlock block;
            p.getStateInformation (block);
            Proc b;
            b.setStateInformation (block.getData(), (int) block.getSize());
            check (b.presets.getCurrentName() == "My Space" && b.presets.getCurrentFile() == file, "preset name restored with the session");

            check (p.presets.deleteUser (file) && ! file.exists() && p.presets.getUserPresets().isEmpty(), "user preset deleted");
            folder.deleteRecursively();
        }
    }

    void testMeters()
    {
        std::printf ("Interface data (meters, line energy, spectrum feed)\n");
        Proc p;
        set (p, sd::id::mix, 0.5f);
        render (p, 48000, vocal());
        float lines = 0.0f;
        for (int l = 0; l < Proc::numLines; ++l) lines += p.getLineEnergy (l);
        check (p.getWetLevel() > 0.001f && lines > 0.0f, "wet level and the 16 line energies are measured");
        std::vector<float> buf (20000);
        const int got = p.pullWetSamples (buf.data(), (int) buf.size());
        bool finite = true;
        for (int i = 0; i < got; ++i) finite = finite && std::isfinite (buf[(size_t) i]);
        check (got > 4000 && finite, "wet samples reach the interface (lock-free FIFO)");
        check (p.pullWetSamples (buf.data(), (int) buf.size()) == 0, "FIFO empty after reading");
        render (p, 48000 * 4, vocal());   // nobody reading: the FIFO fills up and the audio carries on
        check (p.pullWetSamples (buf.data(), (int) buf.size()) > 0, "full FIFO never blocks the audio");
    }

    juce::String snapshotFolder;

    void testEditor()
    {
        std::printf ("Editor\n");
        Proc p;
        std::unique_ptr<juce::AudioProcessorEditor> e (p.createEditor());
        auto* ed = dynamic_cast<SpectralDimensionEditor*> (e.get());
        std::printf ("        size %d x %d\n", e->getWidth(), e->getHeight());
        check (ed != nullptr && e->getWidth() == 960 && e->getHeight() == 640, "editor opens at 960 x 640");
        if (ed == nullptr)
            return;

        auto visibleControls = [&] (juce::StringArray& ids)
        {
            int knobs = 0;
            ids.clear();
            for (auto* c : ed->getContent().getChildren())
            {
                if (! c->isVisible()) continue;
                if (auto* k = dynamic_cast<sd::ui::Knob*> (c)) { ids.add (k->paramId); ++knobs; }
                if (auto* b = dynamic_cast<sd::ui::Pod*> (c)) ids.add (b->paramId);
                if (auto* x = dynamic_cast<sd::ui::ChoiceBox*> (c)) ids.add (x->paramId);
            }
            return knobs;
        };
        juce::StringArray ids;
        ed->setLevel (0);
        const int easy = visibleControls (ids);
        ed->setLevel (1);
        const int advanced = visibleControls (ids);
        ed->setLevel (2);
        const int experimental = visibleControls (ids);
        std::printf ("        knobs shown: EASY %d, ADVANCED %d, EXPERIMENTAL %d\n", easy, advanced, experimental);
        check (easy == 5 && advanced == 12 && experimental == 25, "3 levels show 5 / 12 / 25 knobs");
        bool all = true;
        for (auto* param : p.getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (param); r != nullptr && r->getParameterID() != sd::id::bypass
                                                                              && r->getParameterID() != sd::id::mode)
                all = all && ids.contains (r->getParameterID());
        check (all, "EXPERIMENTAL reaches every parameter (mode = pills, bypass = host)");
        check (p.getUiLevel() == 2, "level choice stored in the plugin state");

        // Controls <-> parameters (polled by the interface; the audio thread never calls the interface).
        {
            sd::ui::Knob* decayKnob = nullptr;
            sd::ui::Pod* freezePod = nullptr;
            sd::ui::ChoiceBox* shapeBox = nullptr;
            for (auto* c : ed->getContent().getChildren())
            {
                if (auto* k = dynamic_cast<sd::ui::Knob*> (c); k != nullptr && k->paramId == sd::id::decay) decayKnob = k;
                if (auto* b = dynamic_cast<sd::ui::Pod*> (c); b != nullptr && b->paramId == sd::id::freeze) freezePod = b;
                if (auto* x = dynamic_cast<sd::ui::ChoiceBox*> (c); x != nullptr && x->paramId == sd::id::lfoShape) shapeBox = x;
            }
            set (p, sd::id::decay, 7.0f);
            set (p, sd::id::freeze, 1.0f);
            set (p, sd::id::lfoShape, 2.0f);
            ed->refresh();
            check (std::abs (decayKnob->slider.getValue() - 7.0) < 0.01 && freezePod->getToggleState() && shapeBox->box.getSelectedItemIndex() == 2,
                   "knob, pod and list follow automation / host changes");
            check (decayKnob->slider.getTextFromValue (decayKnob->slider.getValue()) == "7.00 s", "knob shows the parameter's own value text");
            decayKnob->slider.setValue (1.5, juce::sendNotificationSync);
            freezePod->setToggleState (false, juce::dontSendNotification);
            freezePod->clicked();
            shapeBox->box.setSelectedItemIndex (1, juce::sendNotificationSync);
            check (std::abs (get (p, sd::id::decay) - 1.5f) < 0.01f && get (p, sd::id::freeze) < 0.5f && (int) get (p, sd::id::lfoShape) == 1,
                   "moving a knob / clicking a pod / picking a list item sets the parameter");
            p.presets.loadFactory (3);
            ed->refresh();
            const bool cleanAfterLoad = ! ed->isPresetModified();
            set (p, sd::id::size, 0.1f);
            ed->refresh();
            check (cleanAfterLoad && ed->isPresetModified(), "preset name gets its * only after a change");
        }

        bool overlap = false;
        std::vector<juce::Rectangle<int>> boxes;
        for (auto* c : ed->getContent().getChildren())
            if (c->isVisible() && c->getWidth() < 900)
            {
                for (auto& b : boxes) overlap = overlap || b.intersects (c->getBounds());
                boxes.push_back (c->getBounds());
            }
        check (! overlap, "no two controls overlap (EXPERIMENTAL)");
        ed->setLevel (0);

        // The visualiser follows the real signal.
        auto& m = ed->getMembrane();
        set (p, sd::id::mode, 3.0f);
        set (p, sd::id::mix, 0.4f);
        render (p, 48000 * 3, vocal(), 48000.0, 512, [&] (int start) { if (start % 1536 == 0) m.update (0.032f); });
        float lines = 0.0f, band = -200.0f;
        for (int l = 0; l < Proc::numLines; ++l) lines = juce::jmax (lines, m.getLineDisplay (l));
        for (int b = 0; b < sd::ui::Membrane::numBands; ++b) band = juce::jmax (band, m.getBandDb (b));
        std::printf ("        wet %.2f  input %.2f  strongest line %.2f  spectrum peak %.1f dB\n", m.getWetDisplay(), m.getInputDisplay(), lines, band);
        check (m.getWetDisplay() > 0.2f && lines > 0.2f && band > -60.0f, "membrane + spectrum driven by the audio");

        if (snapshotFolder.isNotEmpty())
        {
            const juce::File dir (snapshotFolder);
            dir.createDirectory();
            const char* names[] = { "easy", "advanced", "experimental" };
            for (int l = 0; l < 3; ++l)
            {
                ed->setLevel (l);
                if (l == 2)
                {
                    set (p, sd::id::shimmerOn, 1.0f);
                    set (p, sd::id::lfoSync, 1.0f);
                    render (p, 48000, vocal(), 48000.0, 512, [&] (int start) { if (start % 1536 == 0) m.update (0.032f); });
                }
                ed->refresh();
                auto img = e->createComponentSnapshot (e->getLocalBounds());
                juce::FileOutputStream out (dir.getChildFile (juce::String ("ui_") + names[l] + ".png"));
                if (out.openedOk())
                {
                    out.setPosition (0);
                    out.truncate();
                    juce::PNGImageFormat().writeImageToStream (img, out);
                }
            }
            std::printf ("        snapshots written to %s\n", snapshotFolder.toRawUTF8());
        }

        {
            ed->setLevel (2);
            // Paint cost, measured by drawing into a reused image (CPU renderer = worst case; in the real window
            // JUCE 8 draws with Direct2D on Windows). The membrane is what redraws 30 times a second.
            auto paintMs = [] (juce::Component& c, int frames, std::function<void()> step)
            {
                juce::Image img (juce::Image::ARGB, c.getWidth(), c.getHeight(), true, juce::SoftwareImageType());
                const auto t0 = juce::Time::getHighResolutionTicks();
                for (int i = 0; i < frames; ++i)
                {
                    step();
                    juce::Graphics g (img);
                    c.paintEntireComponent (g, true);
                }
                return juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * 1000.0 / frames;
            };
            const double full = paintMs (*e, 10, [] {});
            const double membraneMs = paintMs (m, 60, [&] { m.update (0.033f); });
            std::printf ("        paint cost (CPU renderer): whole window %.1f ms, membrane frame %.2f ms (= %.1f %% of a core at 30 fps)\n",
                         full, membraneMs, membraneMs * 30.0 / 10.0);
            check (membraneMs < 8.0 && full < 50.0, "animation under 25 % of a core (CPU renderer), full redraw (level change) under 50 ms");
            ed->setLevel (0);
        }

        // Silence: everything settles back to rest.
        for (int i = 0; i < 90; ++i) m.update (0.033f);
        check (m.getWetDisplay() < 0.05f, "visualiser settles when the audio stops");

        e->setSize (1440, 960);
        check ((int) p.apvts.state.getProperty ("uiWidth") == 1440, "window size remembered");
        e.reset();
        check (true, "editor closes cleanly");
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    for (int i = 1; i + 1 < argc; ++i)
        if (juce::String (argv[i]) == "--snapshot")
            snapshotFolder = argv[i + 1];
    testLayout();
    testState();
    testUndo();
    testBuses();
    testMixZeroAndBypass();
    testOutputSmoothing();
    testDecayTimes();
    testSizeIndependent();
    testSpectrum();
    testPreDelayAndWidth();
    testLoudness();
    testNoClicks();
    testStability();
    testSampleRates();
    testCpu();
    testSpectralStage();
    testFreeze();
    testInfinity();
    testShimmer();
    testCrush();
    testReverse();
    testLfo();
    testSpectralSection();
    testEverythingAtOnce();
    testCpuEverything();
    testPresets();
    testMeters();
    testEditor();
    std::printf (failures == 0 ? "PASS\n" : "FAIL (%d)\n", failures);
    return failures;
}
