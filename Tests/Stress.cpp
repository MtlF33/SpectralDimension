// Phase 5 — stress tests for Spectral Dimension (separate program: it replaces the global operator new to count
// memory allocations made on the audio thread).
//   1. Real-time safety: no allocation / free inside processBlock, whatever the settings, layout or block size.
//   2. Concurrency: an audio thread plays + automates while the interface thread redraws, loads presets, restores
//      sessions, undoes / redoes, saves user presets.
//   3. Host edge cases: no prepare, 0-sample blocks, blocks bigger than announced, odd block sizes, re-prepare at
//      another rate, extreme rates, NaN / Inf input, very loud input, DC, silence.
//   3b. The held (INFINITY + SHIMMER) tail after a very loud passage: no collapse, sane level, every mode.
//   4. Automation of all 37 parameters, preset switching while playing (clicks), rapid mode switching.
//   5. CPU: every mode at 44.1 / 96 / 192 kHz and small blocks, denormals in long silent tails.
// Run: build\Release\SpectralDimensionStress.exe   -> PASS / FAIL
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <new>
#include <random>
#include <thread>

//==============================================================================
// Allocation counter (only counts on threads that switched `tracking` on).
namespace
{
    thread_local bool tracking = false;
    std::atomic<long long> trackedAllocs { 0 }, trackedFrees { 0 };
}

void* operator new (std::size_t n)
{
    if (tracking) trackedAllocs.fetch_add (1, std::memory_order_relaxed);
    if (void* p = std::malloc (n != 0 ? n : 1)) return p;
    throw std::bad_alloc();
}
void* operator new[] (std::size_t n) { return operator new (n); }
void operator delete (void* p) noexcept { if (p != nullptr && tracking) trackedFrees.fetch_add (1, std::memory_order_relaxed); std::free (p); }
void operator delete[] (void* p) noexcept { operator delete (p); }
void operator delete (void* p, std::size_t) noexcept { operator delete (p); }
void operator delete[] (void* p, std::size_t) noexcept { operator delete (p); }

namespace
{
    int failures = 0;
    void check (bool ok, const char* what)
    {
        std::printf ("  [%s] %s\n", ok ? " ok " : "FAIL", what);
        if (! ok) ++failures;
    }

    using Proc = SpectralDimensionProcessor;
    const char* modeName (int m) { static const char* n[] = { "ROOM", "HALL", "PLATE", "CLOUD", "INFINITE", "SPECTRAL" }; return n[m]; }

    void set (Proc& p, const char* id, float value)
    {
        auto* param = p.apvts.getParameter (id);
        param->setValueNotifyingHost (param->convertTo0to1 (value));
    }
    float get (Proc& p, const char* id) { return p.apvts.getRawParameterValue (id)->load(); }

    // Vocal-like test signal (band-limited noise in syllables), deterministic.
    float vocalSample (int i)
    {
        static const std::vector<float> v = [] {
            std::vector<float> x (48000 * 4);
            std::mt19937 rng (7u);
            std::uniform_real_distribution<float> u (-1.0f, 1.0f);
            float s0 = 0, s1 = 0, s2 = 0;
            for (size_t k = 0; k < x.size(); ++k)
            {
                s0 += 0.25f * (u (rng) - s0);
                s1 += 0.25f * (s0 - s1);
                const float hp = s1 - s2;
                s2 += 0.02f * (s1 - s2);
                x[k] = (k % 16800) < 9600 ? 1.2f * hp : 0.0f;
            }
            return x;
        }();
        return v[(size_t) i % v.size()];
    }

    void prepare (Proc& p, int ins, int outs, double sr, int block)
    {
        p.setPlayConfigDetails (ins, outs, sr, block);
        p.prepareToPlay (sr, block);
    }

    struct Stats { float peak = 0.0f; bool finite = true; double sumSq = 0.0; long long n = 0; };
    void scan (const juce::AudioBuffer<float>& b, int len, Stats& s)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < len; ++i)
            {
                const float x = b.getSample (ch, i);
                if (! std::isfinite (x)) s.finite = false;
                else { s.peak = juce::jmax (s.peak, std::abs (x)); s.sumSq += (double) x * x; ++s.n; }
            }
    }

    // Plays `seconds` of the vocal signal through p with blocks from blockFn, calling before() at each block.
    // Allocation tracking is on only around processBlock.
    Stats play (Proc& p, double sr, double seconds, std::function<int()> blockFn, std::function<void (long long pos)> before = {},
                int ins = 2, int outs = 2, std::function<float (long long)> source = {})
    {
        Stats s;
        juce::AudioBuffer<float> buf (outs, 8192);
        juce::MidiBuffer midi;
        const long long total = (long long) (sr * seconds);
        for (long long pos = 0; pos < total;)
        {
            const int n = (int) juce::jmin ((long long) blockFn(), total - pos);
            if (before) before (pos);
            buf.setSize (outs, n, false, false, true);
            buf.clear();
            for (int ch = 0; ch < ins; ++ch)
                for (int i = 0; i < n; ++i)
                    buf.setSample (ch, i, source ? source (pos + i) : vocalSample ((int) ((pos + i) % 192000)) * (ch == 0 ? 1.0f : 0.9f));
            tracking = true;
            p.processBlock (buf, midi);
            tracking = false;
            scan (buf, n, s);
            pos += n;
        }
        return s;
    }

    void allModulesOn (Proc& p)
    {
        for (auto* id : { sd::id::shimmerOn, sd::id::crushOn, sd::id::reverseOn, sd::id::specFreeze, sd::id::lfoSync })
            set (p, id, 1.0f);
        set (p, sd::id::specShift, 7.0f);
        set (p, sd::id::specSpread, 0.6f);
        set (p, sd::id::modSize, 0.5f);
        set (p, sd::id::modDiff, 0.5f);
        set (p, sd::id::modSpec, 0.5f);
        set (p, sd::id::dynFilter, 0.5f);
    }

    void randomAutomation (Proc& p, std::mt19937& rng, float probability, bool includeBypass, bool includeOutput = true)
    {
        std::uniform_real_distribution<float> u (0.0f, 1.0f);
        auto* output = p.apvts.getParameter (sd::id::output);
        for (auto* param : p.getParameters())
        {
            if (u (rng) >= probability) continue;
            if (! includeBypass && param == p.getBypassParameter()) continue;
            if (! includeOutput && param == output) continue;
            param->setValueNotifyingHost (u (rng));
        }
    }

    //==========================================================================
    void testRealTimeSafety()
    {
        std::printf ("1. Real-time safety (allocations / frees counted inside processBlock):\n");
        struct Case { const char* name; int ins, outs, block; bool modules; bool automate; };
        const Case cases[] = {
            { "stereo, block 512, plain", 2, 2, 512, false, false },
            { "stereo, block 512, every module on", 2, 2, 512, true, false },
            { "stereo, block 64, random automation of all", 2, 2, 64, true, true },
            { "mono -> stereo, block 256, automation", 1, 2, 256, true, true },
            { "mono -> mono, block 128, automation", 1, 1, 128, true, true },
            { "stereo, block 1 (!)", 2, 2, 1, true, false },
            { "stereo, announced 256 but 4096 sent", 2, 2, 4096, true, true },
        };
        long long worst = 0;
        for (const auto& c : cases)
            for (int m = 0; m < sd::dsp::numModes; ++m)
            {
                Proc p;
                set (p, sd::id::mode, (float) m);
                set (p, sd::id::mix, 0.6f);
                if (c.modules) allModulesOn (p);
                prepare (p, c.ins, c.outs, 48000.0, c.block == 4096 ? 256 : c.block);
                std::mt19937 rng (5u + (unsigned) m);
                trackedAllocs = 0;
                trackedFrees = 0;
                const double secs = c.block == 1 ? 0.25 : 2.0;
                play (p, 48000.0, secs, [&] { return c.block; },
                      [&] (long long) { if (c.automate) randomAutomation (p, rng, 0.2f, true); }, c.ins, c.outs);
                const long long count = trackedAllocs + trackedFrees;
                worst = juce::jmax (worst, count);
                if (m == 0 || count > 0)
                    std::printf ("    %-42s %-8s : %lld allocations, %lld frees\n", c.name, modeName (m), (long long) trackedAllocs, (long long) trackedFrees);
            }
        check (worst == 0, "no memory allocated or freed on the audio thread, in any mode / layout / block size");

        // The host automation path (parameter set from the audio thread, editor open and listening) must not allocate either.
        Proc p;
        std::unique_ptr<juce::AudioProcessorEditor> e (p.createEditor());
        prepare (p, 2, 2, 48000.0, 256);
        std::mt19937 rng (3u);
        trackedAllocs = 0;
        trackedFrees = 0;
        tracking = true;
        for (int i = 0; i < 2000; ++i) randomAutomation (p, rng, 0.5f, false);
        tracking = false;
        std::printf ("    host automation with the editor open: %lld allocations\n", (long long) trackedAllocs);
        check (trackedAllocs == 0 && trackedFrees == 0, "automation from the audio thread allocates nothing (editor open)");
    }

    //==========================================================================
    void testConcurrency()
    {
        std::printf ("2. Audio thread + interface thread at the same time (8 s):\n");
        Proc p;
        auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sd_stress_presets");
        folder.deleteRecursively();
        p.presets.setFolder (folder);
        prepare (p, 2, 2, 48000.0, 256);
        std::unique_ptr<juce::AudioProcessorEditor> e (p.createEditor());
        auto* ed = dynamic_cast<SpectralDimensionEditor*> (e.get());

        std::atomic<bool> stop { false };
        std::atomic<long long> blocks { 0 }, audioAllocs { 0 };
        Stats audioStats;
        std::thread audio ([&]
        {
            std::mt19937 rng (11u);
            juce::AudioBuffer<float> buf (2, 256);
            juce::MidiBuffer midi;
            long long pos = 0;
            const auto before = trackedAllocs.load();
            while (! stop.load())
            {
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 256; ++i)
                        buf.setSample (ch, i, vocalSample ((int) ((pos + i) % 192000)));
                if (blocks % 4 == 0)
                    randomAutomation (p, rng, 0.05f, false, false);   // host automation on the audio thread (OUTPUT can add x4: left out)
                tracking = true;
                p.processBlock (buf, midi);
                tracking = false;
                scan (buf, 256, audioStats);
                pos += 256;
                ++blocks;
            }
            audioAllocs = trackedAllocs.load() - before;
        });

        std::mt19937 rng (21u);
        std::uniform_int_distribution<int> action (0, 9);
        juce::Image frame (juce::Image::ARGB, 960, 640, true, juce::SoftwareImageType());
        int actions = 0, saves = 0;
        const auto start = juce::Time::getMillisecondCounterHiRes();
        while (juce::Time::getMillisecondCounterHiRes() - start < 8000.0)
        {
            switch (action (rng))
            {
                case 0: ed->setLevel (actions % 3); break;
                case 1: p.presets.loadFactory (actions % 16); break;
                case 2: p.presets.step (actions % 2 == 0 ? 1 : -1); break;
                case 3: { juce::MemoryBlock b; p.getStateInformation (b); p.setStateInformation (b.getData(), (int) b.getSize()); break; }
                case 4: p.apvts.copyState(); p.undoManager.undo(); break;
                case 5: p.apvts.copyState(); p.undoManager.redo(); break;
                case 6: saves += p.presets.saveUser ("Stress " + juce::String (actions % 3)) ? 1 : 0; break;
                case 7: { auto users = p.presets.getUserPresets(); if (! users.isEmpty()) p.presets.loadUser (users[actions % users.size()]); break; }
                default: break;
            }
            ed->refresh();
            ed->getMembrane().update (0.033f);
            { juce::Graphics g (frame); e->paintEntireComponent (g, true); }
            ++actions;
        }
        stop = true;
        audio.join();
        folder.deleteRecursively();

        std::printf ("    %lld audio blocks, %d interface actions (%d preset saves), audio peak %.2f\n",
                     (long long) blocks, actions, saves, audioStats.peak);
        check (audioStats.finite && audioStats.peak < 6.0f, "audio stays finite and bounded throughout");
        check (blocks > 1000 && actions > 50, "both threads kept running (no deadlock)");
        check (audioAllocs == 0, "audio thread allocated nothing while the interface was busy");
    }

    //==========================================================================
    void testHostEdgeCases()
    {
        std::printf ("3. Host edge cases:\n");
        juce::MidiBuffer midi;
        {
            Proc p;
            juce::AudioBuffer<float> buf (2, 512);
            for (int i = 0; i < 512; ++i) { buf.setSample (0, i, 0.3f); buf.setSample (1, i, -0.3f); }
            p.processBlock (buf, midi);
            check (buf.getSample (0, 100) == 0.3f && buf.getSample (1, 100) == -0.3f, "processBlock before prepareToPlay: passes audio through, no crash");
            prepare (p, 2, 2, 48000.0, 512);
            juce::AudioBuffer<float> empty (2, 0);
            p.processBlock (empty, midi);
            p.releaseResources();
            p.processBlock (buf, midi);
            check (true, "0-sample block and process after releaseResources: no crash");
        }
        {
            // Same settings, different block sizes -> same sound (controls must not depend on the host's blocks).
            auto renderWith = [] (std::function<int()> blockFn, int announced)
            {
                Proc p;
                set (p, sd::id::mode, 3.0f);
                set (p, sd::id::mix, 1.0f);
                set (p, sd::id::modulation, 0.6f);
                prepare (p, 2, 2, 48000.0, announced);
                juce::AudioBuffer<float> out (2, 48000 * 2), buf (2, 8192);
                juce::MidiBuffer m;
                for (int pos = 0; pos < out.getNumSamples();)
                {
                    const int n = juce::jmin (blockFn(), out.getNumSamples() - pos);
                    buf.setSize (2, n, false, false, true);
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < n; ++i)
                            buf.setSample (ch, i, vocalSample (pos + i));
                    p.processBlock (buf, m);
                    for (int ch = 0; ch < 2; ++ch) out.copyFrom (ch, pos, buf, ch, 0, n);
                    pos += n;
                }
                return out;
            };
            std::mt19937 rng (4u);
            std::uniform_int_distribution<int> odd (1, 1500);
            const auto ref = renderWith ([] { return 512; }, 512);
            const auto var = renderWith ([&] { return odd (rng); }, 1500);
            const auto big = renderWith ([] { return 4096; }, 256);
            double err = 0.0, errBig = 0.0, energy = 0.0;
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < ref.getNumSamples(); ++i)
                {
                    const double r = ref.getSample (ch, i);
                    err += std::pow (var.getSample (ch, i) - r, 2.0);
                    errBig += std::pow (big.getSample (ch, i) - r, 2.0);
                    energy += r * r;
                }
            const double dbVar = 10.0 * std::log10 (err / energy + 1e-30), dbBig = 10.0 * std::log10 (errBig / energy + 1e-30);
            std::printf ("    random blocks 1..1500 vs 512: difference %.0f dB; 4096 sent / 256 announced: %.0f dB\n", dbVar, dbBig);
            check (dbVar < -60.0 && dbBig < -60.0, "the sound does not depend on the host's block size");
        }
        {
            Proc p;
            set (p, sd::id::freeze, 0.0f);
            set (p, sd::id::mix, 0.5f);
            allModulesOn (p);
            bool ok = true;
            for (double sr : { 44100.0, 96000.0, 22050.0, 192000.0, 384000.0, 48000.0 })
            {
                prepare (p, 2, 2, sr, 480);
                const auto s = play (p, sr, 1.0, [] { return 480; });
                ok = ok && s.finite && s.peak < 6.0f;
                std::printf ("    re-prepared at %6.0f Hz: peak %.2f\n", sr, s.peak);
            }
            check (ok, "re-prepare at 22.05 .. 384 kHz in a row (every module on): finite, bounded");
        }
        {
            Proc p;
            set (p, sd::id::mix, 0.5f);
            prepare (p, 2, 2, 48000.0, 256);
            const auto silent = play (p, 48000.0, 3.0, [] { return 256; }, {}, 2, 2, [] (long long) { return 0.0f; });
            check (silent.finite && silent.peak < 1.0e-6f, "silence in = silence out");
        }
        {
            Proc p;
            set (p, sd::id::mix, 0.5f);
            set (p, sd::id::infinity, 1.0f);
            prepare (p, 2, 2, 48000.0, 256);
            const auto poisoned = play (p, 48000.0, 1.0, [] { return 256; }, {}, 2, 2, [] (long long i) {
                if (i == 20000) return std::numeric_limits<float>::quiet_NaN();
                if (i == 20001) return std::numeric_limits<float>::infinity();
                return vocalSample ((int) i);
            });
            juce::ignoreUnused (poisoned);
            const auto after = play (p, 48000.0, 2.0, [] { return 256; });
            std::printf ("    after a NaN + Inf in the input: next 2 s finite = %s, peak %.2f\n", after.finite ? "yes" : "no", after.peak);
            check (after.finite && after.peak > 0.01f, "a NaN / Inf from the host does not kill the reverb (recovers at once)");
        }
        {
            bool ok = true;
            float worst = 0.0f;
            for (int m = 0; m < sd::dsp::numModes; ++m)
            {
                Proc p;
                set (p, sd::id::mode, (float) m);
                set (p, sd::id::mix, 1.0f);
                set (p, sd::id::infinity, 1.0f);
                set (p, sd::id::shimmerOn, 1.0f);
                set (p, sd::id::shimmer, 1.0f);
                prepare (p, 2, 2, 48000.0, 256);
                const auto loud = play (p, 48000.0, 6.0, [] { return 256; }, {}, 2, 2, [] (long long i) { return 16.0f * vocalSample ((int) i); });
                p.prepareToPlay (48000.0, 256);   // DC on its own (fresh space)
                const auto dc = play (p, 48000.0, 6.0, [] { return 256; }, {}, 2, 2, [] (long long) { return 0.5f; });
                worst = juce::jmax (worst, juce::jmax (loud.peak / 16.0f, dc.peak));
                std::printf ("    %-8s loud x16 -> peak %.2f (relative %.2f), DC 0.5 -> peak %.2f\n", modeName (m), loud.peak, loud.peak / 16.0f, dc.peak);
                ok = ok && loud.finite && dc.finite && loud.peak < 16.0f * 6.0f && dc.peak < 6.0f;
            }
            std::printf ("    +24 dB input / constant DC with INFINITY + SHIMMER 100 %%: worst peak (relative) %.2f\n", worst);
            check (ok, "very loud input and DC: bounded, no NaN");
        }
    }

    //==========================================================================
    // Click measure (same idea as the main tests): sharpest corner / RMS around a moment.
    float sharpness (const juce::AudioBuffer<float>& b, int from, int to)
    {
        float corner = 0.0f;
        double sum = 0.0;
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = juce::jmax (2, from); i < to; ++i)
            {
                corner = juce::jmax (corner, std::abs (b.getSample (ch, i) - 2.0f * b.getSample (ch, i - 1) + b.getSample (ch, i - 2)));
                sum += (double) b.getSample (ch, i) * b.getSample (ch, i);
            }
        const float rms = (float) std::sqrt (sum / juce::jmax (1, (to - from) * b.getNumChannels()));
        return corner / juce::jmax (rms, 1.0e-6f);
    }

    juce::AudioBuffer<float> renderPreset (int from, int to, bool doSwitch, int switchAt, int total)
    {
        Proc p;
        p.presets.loadFactory (from);
        prepare (p, 2, 2, 48000.0, 512);
        juce::AudioBuffer<float> out (2, total), buf (2, 512);
        juce::MidiBuffer midi;
        for (int pos = 0; pos < total; pos += 512)
        {
            if (doSwitch && pos == switchAt) p.presets.loadFactory (to);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 512; ++i)
                    buf.setSample (ch, i, 0.4f * (float) std::sin (6.283185307 * 220.0 * (pos + i) / 48000.0 + ch * 0.3));
            p.processBlock (buf, midi);
            for (int ch = 0; ch < 2; ++ch) out.copyFrom (ch, pos, buf, ch, 0, juce::jmin (512, total - pos));
        }
        return out;
    }

    void testAutomationAndSwitching()
    {
        std::printf ("4. Automation and switching:\n");
        {
            Stats worst;
            for (int block : { 32, 256, 1024 })
            {
                Proc p;
                prepare (p, 2, 2, 48000.0, block);
                std::mt19937 rng (17u + (unsigned) block);
                const auto s = play (p, 48000.0, 20.0, [=] { return block; }, [&] (long long) { randomAutomation (p, rng, 0.25f, true, false); });
                worst.finite = worst.finite && s.finite;
                worst.peak = juce::jmax (worst.peak, s.peak);
            }
            std::printf ("    36 parameters jumping at random (all but OUTPUT, which is up to x4 by design; blocks 32 / 256 / 1024, 60 s): peak %.2f\n", worst.peak);
            check (worst.finite && worst.peak < 6.0f, "random automation of every parameter: no NaN, bounded");
        }
        {
            Proc p;
            set (p, sd::id::mix, 1.0f);
            prepare (p, 2, 2, 48000.0, 64);
            int block = 0;
            const auto s = play (p, 48000.0, 10.0, [] { return 64; }, [&] (long long) { set (p, sd::id::mode, (float) (block++ % 6)); });
            std::printf ("    mode changed every 64 samples for 10 s: peak %.2f\n", s.peak);
            check (s.finite && s.peak < 4.0f, "frantic mode switching stays clean and bounded");
        }
        {
            const int sr = 48000, switchAt = sr * 2, total = sr * 3;
            const int n = (int) sd::PresetManager::factoryPresets().size();
            float worst = 0.0f;
            int worstFrom = 0;
            for (int i = 0; i < n; ++i)
            {
                const int to = (i + 1) % n;
                const float ref = juce::jmax (sharpness (renderPreset (i, i, false, 0, total), switchAt, switchAt + sr / 4),
                                              sharpness (renderPreset (to, to, false, 0, total), switchAt, switchAt + sr / 4));
                const float r = sharpness (renderPreset (i, to, true, switchAt, total), switchAt, switchAt + sr / 4) / juce::jmax (ref, 1.0e-6f);
                if (r > worst) { worst = r; worstFrom = i; }
            }
            const auto& f = sd::PresetManager::factoryPresets();
            std::printf ("    switching presets while a tone plays: worst corner ratio x%.2f (%s -> %s)\n", worst,
                         f[(size_t) worstFrom].name, f[(size_t) ((worstFrom + 1) % n)].name);
            check (worst < 2.5f, "changing preset while playing makes no click");
        }
    }

    //==========================================================================
    void testCpu()
    {
        std::printf ("5. CPU (%% of one core; vocal input, mix 50 %%):\n");
        auto cpu = [] (int mode, double sr, int block, bool everything, double seconds = 5.0)
        {
            Proc p;
            set (p, sd::id::mode, (float) mode);
            set (p, sd::id::mix, 0.5f);
            if (everything) allModulesOn (p);
            prepare (p, 2, 2, sr, block);
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            play (p, sr, seconds, [=] { return block; });
            return (juce::Time::getMillisecondCounterHiRes() - t0) / (seconds * 10.0);
        };
        double worst = 0.0;
        std::printf ("    %-9s %9s %9s %9s %12s %14s\n", "", "44.1k/512", "96k/512", "192k/512", "48k/32", "48k/512 all on");
        for (int m = 0; m < sd::dsp::numModes; ++m)
        {
            const double a = cpu (m, 44100.0, 512, false), b = cpu (m, 96000.0, 512, false), c = cpu (m, 192000.0, 512, false, 2.0);
            const double d = cpu (m, 48000.0, 32, false), e = cpu (m, 48000.0, 512, true);
            std::printf ("    %-9s %8.1f%% %8.1f%% %8.1f%% %11.1f%% %13.1f%%\n", modeName (m), a, b, c, d, e);
            worst = juce::jmax (worst, juce::jmax (a, e, d));
        }
        check (worst < 12.0, "at 44.1 / 48 kHz: under 12 % of one core in every mode, even with every module on");

        // Denormals: a tail that dies away into silence must not get slower (FTZ + flush-to-zero in the code).
        Proc p;
        set (p, sd::id::mode, 1.0f);
        set (p, sd::id::decay, 4.0f);
        set (p, sd::id::mix, 1.0f);
        prepare (p, 2, 2, 48000.0, 256);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        play (p, 48000.0, 10.0, [] { return 256; });
        const auto t1 = juce::Time::getMillisecondCounterHiRes();
        play (p, 48000.0, 60.0, [] { return 256; }, {}, 2, 2, [] (long long) { return 0.0f; });   // tail dies into silence
        const auto t2 = juce::Time::getMillisecondCounterHiRes();
        const double playing = (t1 - t0) / 10.0, silent = (t2 - t1) / 60.0;
        std::printf ("    per second of audio: playing %.1f ms, 60 s of dying tail / silence %.1f ms\n", playing, silent);
        check (silent < playing * 1.5, "no denormal slowdown in long silent tails");
    }
}

// Found in Phase 5: after very loud playing, the loop limiter kept cutting and the INFINITY tail collapsed.
static void testHeldTailAfterLoudPlaying()
{
    std::printf ("3b. Held tail after very loud playing (+24 dB voice for 5 s, then silence; INFINITY + SHIMMER 100 %%):\n");
    bool ok = true;
    for (int mode = 0; mode < sd::dsp::numModes; ++mode)
    {
        Proc p;
        set (p, sd::id::mode, (float) mode);
        set (p, sd::id::mix, 1.0f);
        set (p, sd::id::infinity, 1.0f);
        set (p, sd::id::shimmerOn, 1.0f);
        set (p, sd::id::shimmer, 1.0f);
        prepare (p, 2, 2, 48000.0, 256);
        play (p, 48000.0, 5.0, [] { return 256; }, {}, 2, 2, [] (long long i) { return 16.0f * vocalSample ((int) i); });
        play (p, 48000.0, 2.0, [] { return 256; }, {}, 2, 2, [] (long long) { return 0.0f; });
        const auto held = play (p, 48000.0, 6.0, [] { return 256; }, {}, 2, 2, [] (long long) { return 0.0f; });
        const float rmsDb = 10.0f * std::log10 ((float) (held.sumSq / juce::jmax (1LL, held.n)) + 1.0e-20f);
        std::printf ("    %-8s held tail 2..8 s after the stop: %.1f dB RMS, peak %.2f\n", modeName (mode), rmsDb, held.peak);
        ok = ok && held.finite && rmsDb > -24.0f && rmsDb < -6.0f && held.peak < 2.0f;
    }
    check (ok, "the held tail survives a loud passage (-24 .. -6 dB RMS in every mode, peak < 2)");
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    testRealTimeSafety();
    testConcurrency();
    testHostEdgeCases();
    testHeldTailAfterLoudPlaying();
    testAutomationAndSwitching();
    testCpu();
    std::printf (failures == 0 ? "PASS\n" : "FAIL (%d)\n", failures);
    return failures;
}
