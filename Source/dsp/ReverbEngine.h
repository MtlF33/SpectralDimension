#pragma once

// Spectral Dimension — reverb engine.
//
// Wet path:
//   pre-delay -> band-limit (LOW CUT / HIGH CUT) + gentle automatic de-esser   [+ SHIMMER feedback, - FREEZE mute]
//   -> early reflections (12 taps per side, DENSITY = how many, SIZE = how far)
//   -> 4-stage diffuser, 8 channels (gliding delays + Hadamard mix; DIFFUSION = how long it smears)
//   -> 16-line feedback delay network (Hadamard matrix):
//        each line: modulated read (MODULATION) -> all-pass (DENSITY: echo density inside the tail)
//                   -> Jot absorbent filter (DECAY = mid T60, DAMPING = faster highs) + low trim
//        FREEZE: input muted, loop lossless. INFINITY: loop gain ~1 while still listening. A loop level limiter keeps
//        FREEZE / INFINITY / SHIMMER from building up. SHIMMER: pitch-shifted tail fed back into the space.
//   -> wet EQ (low cut, -2.5 dB box cut @ 400 Hz, presence, air, high cut)
//   -> spectral EQ (LOW / MID / HIGH, LFO tilt) -> dynamic filter (follows the input level)
//   -> spectral STFT stage (SPECTRAL mode, SPECTRAL FREEZE / SHIFT / SPREAD) -> CRUSH -> REVERSE -> M/S WIDTH
//
// LFO (free or tempo-synced) moves SIZE, DIFFUSION and the spectral tilt. Every module fades in and out
// (no clicks) and costs nothing when off. Parameters are smoothed at control rate (every 32 samples); delay lengths
// glide per sample. Everything is allocated in prepare(): no allocation, no lock on the audio thread.
#include "DspCore.h"
#include "Creative.h"
#include "ModulationEngine.h"
#include "SpectralProcessor.h"

namespace sd::dsp
{
    // Stored by index in projects (same order as sd::modeNames): append only.
    enum Mode { room, hall, plate, cloud, infinite, spectral, numModes };

    struct ModeVoice
    {
        float lineMinMs, lineMaxMs;   // spread of the 16 lines at SIZE scale 1
        float diffuseMs;              // diffuser length at DIFFUSION scale 1
        float erLevel, erSpreadMs;    // early reflections (walls); 0 = none
        float hfRatio;                // high decay / mid decay at DAMPING 35 %
        float bassRatio;              // low decay / mid decay (< 1 = no mud)
        float modDepthMs, modRate;    // line movement at MODULATION 30 %
        float decayScale;             // INFINITE stretches the DECAY knob
        float presenceDb, airDb;      // wet colour (airy: no low-mid boost anywhere)
        float trimDb;                 // loudness match between modes (measured by the tests)
    };

    inline const ModeVoice& modeVoice (int mode)
    {
        static const ModeVoice voices[numModes] = {
            //  lines ms       diff    ER     ERms    hf     bass   mod ms rate   scale pres  air   trim
            {   5.0f,  23.0f,  12.0f, 0.60f, 28.0f, 0.45f, 0.90f, 0.06f, 1.10f, 1.0f, 0.0f, 1.5f, -4.7f },   // ROOM: strong walls, short
            {  28.0f,  97.0f,  55.0f, 0.30f, 70.0f, 0.45f, 1.00f, 0.25f, 0.45f, 1.0f, 0.0f, 1.5f, 1.5f },   // HALL: slow build, big
            {   7.0f,  31.0f,  22.0f, 0.00f,  0.0f, 0.62f, 0.80f, 0.10f, 0.90f, 1.0f, 1.0f, 2.5f, -3.6f },   // PLATE: dense at once, bright
            {  45.0f, 150.0f, 110.0f, 0.00f,  0.0f, 0.50f, 0.80f, 0.70f, 0.25f, 1.0f, 0.0f, 2.0f, 4.2f },   // CLOUD: huge slow swell, moving
            {  60.0f, 190.0f, 120.0f, 0.00f,  0.0f, 0.72f, 0.70f, 0.90f, 0.15f, 4.0f, 0.0f, 2.0f, 1.6f },   // INFINITE: 4x longer, stays bright
            {  20.0f,  80.0f,  60.0f, 0.15f, 40.0f, 0.65f, 0.85f, 0.35f, 0.35f, 1.0f, 0.5f, 3.0f, 5.5f },   // SPECTRAL: glassy hall + STFT smear
        };
        return voices[std::clamp (mode, 0, numModes - 1)];
    }

    // SPECTRAL mode always runs the STFT stage with this much smear (SPECTRAL SPREAD adds to it).
    inline constexpr float spectralModeSpread = 0.4f;

    struct Settings
    {
        // B. main controls
        float size = 0.55f, decay = 2.8f, preDelayMs = 20.0f, density = 0.7f, diffusion = 0.75f;
        float width = 1.0f, damping = 0.35f, modulation = 0.3f, lowCut = 120.0f, highCut = 16000.0f;
        // C. spectral section
        float specLowDb = 0.0f, specMidDb = 0.0f, specHighDb = 0.0f, specShift = 0.0f, dynFilter = 0.0f, specSpread = 0.0f;
        bool specFreeze = false;
        // D. modulation
        float lfoRateHz = 0.25f, modSize = 0.0f, modDiff = 0.0f, modSpec = 0.0f;
        bool lfoSync = false;
        int lfoNote = 2, lfoShape = 0;
        double bpm = 120.0, ppq = 0.0;
        bool playing = false;
        // E. creative
        bool freeze = false, infinity = false, shimmerOn = false, crushOn = false, reverseOn = false;
        float shimmer = 0.35f, crush = 0.4f, reverseSeconds = 1.0f;
        int shimmerInterval = 0;
    };

    class ReverbEngine
    {
    public:
        static constexpr int numLines = 16, numDiff = 8, numStages = 4, numTaps = 12, controlBlock = 32;
        static constexpr float maxPreDelayMs = 500.0f, minSizeScale = 0.4f, maxSizeScale = 1.6f, maxReverseSeconds = 4.0f;
        static constexpr float infinityT60 = 600.0f;

        static float sizeScale (float size01) { return minSizeScale * std::pow (maxSizeScale / minSizeScale, std::clamp (size01, 0.0f, 1.0f)); }
        static float diffScale (float diffusion01) { return 0.05f + 1.25f * std::pow (std::clamp (diffusion01, 0.0f, 1.0f), 1.5f); }
        // The tail length the engine aims for (seconds), mode stretch included.
        static float effectiveDecay (int mode, float decaySeconds) { return std::clamp (decaySeconds, 0.1f, 30.0f) * modeVoice (mode).decayScale; }

        void prepare (double sampleRate)
        {
            sr = sampleRate;
            const auto samples = [this] (double ms) { return (int) std::ceil (ms * 0.001 * sr) + 8; };
            for (auto& d : preDelay) d.init (samples (maxPreDelayMs + 10.0));
            for (auto& d : erLine) d.init (samples (130.0));
            for (auto& stage : diffuser)
                for (auto& d : stage)
                    d.init (samples (140.0));
            for (auto& l : lines) l.init (samples (330.0));
            for (auto& a : allpass) a.init (samples (6.0));
            shifter.prepare (sr);
            reverser.prepare (sr, maxReverseSeconds + 0.1);
            spectralStage.prepare (sr);
            lfo.prepare (sr);

            Lcg random (4242u);
            for (int l = 0; l < numLines; ++l)
                apDelay[(size_t) l] = std::max (2, (int) ((1.1f + 3.4f * random.next()) * 0.001f * (float) sr));

            const double controlRate = sr / controlBlock;
            ctrlCoef = timeCoef (40.0, controlRate);
            sizeCoef = timeCoef (220.0, controlRate);   // slow: size moves without warble
            switchCoef = timeCoef (60.0, controlRate);  // module on / off fades
            freezeCoef = timeCoef (120.0, controlRate);
            glideCoef = timeCoef (25.0, sr);
            preDelayCoef = timeCoef (60.0, sr);
            essAttack = timeCoef (1.0, sr);
            essRelease = timeCoef (60.0, sr);
            envAttack = timeCoef (10.0, sr);
            envRelease = timeCoef (250.0, sr);
            // Loop limiter: quick releases, otherwise it keeps cutting after a loud passage and the held
            // (FREEZE / INFINITY) tail collapses (found by the Phase 5 stress tests).
            loopAttack = timeCoef (30.0, sr);
            loopRelease = timeCoef (80.0, sr);
            gainAttack = timeCoef (30.0, controlRate);
            gainRelease = timeCoef (80.0, controlRate);
            bassCoef = 1.0f - (float) std::exp (-2.0 * 3.141592653589793 * 220.0 / sr);
            essSplitCoef = 1.0f - (float) std::exp (-2.0 * 3.141592653589793 * 5500.0 / sr);

            prepared = true;
            if (! settingsSeen)
                applyTargets (Settings {});
            targetPreDelay = preDelayMs * 0.001f * (float) sr;
            jumpControls();
            setMode (mode);
            reset();
        }

        void reset()
        {
            for (auto& d : preDelay) d.clear();
            for (auto& d : erLine) d.clear();
            for (auto& stage : diffuser) for (auto& d : stage) d.clear();
            for (auto& l : lines) l.clear();
            for (auto& a : allpass) a.clear();
            for (auto* filters : { &inHp, &inLp, &outHp, &outBox, &outPres, &outAir, &outLp, &specLowF, &specMidF, &specHighF, &dynLp })
                for (auto& f : *filters)
                    f.reset();
            shimHp.reset();
            shimLp.reset();
            shifter.clear();
            crusher.clear();
            reverser.clear();
            spectralStage.clear();
            lfo.reset();
            absorbState.fill (0.0f);
            interpState.fill (0.0f);
            bassState.fill (0.0f);
            essLow = {};
            essEnvHf = essEnvFull = inputEnv = 0.0f;
            loopEnv = outEnv = 0.0f;
            loopGain = 1.0f;
            lineLoopGain.fill (1.0f);
            loopReduction = 0.0f;
            shimmerFeedback = 0.0f;
            counter = 0;
            snapGlides();
        }

        // New space. The caller fades the wet sound out before calling this (the tail is kept, not cleared).
        void setMode (int newMode)
        {
            mode = std::clamp (newMode, 0, numModes - 1);
            voice = modeVoice (mode);
            if (! prepared)
                return;

            Lcg random (77u + (uint32_t) mode * 31u);

            float total = 0.0f;
            for (int s = 0; s < numStages; ++s)
                total += (float) (1 << s);
            for (int s = 0; s < numStages; ++s)
            {
                const float rangeMs = voice.diffuseMs * (float) (1 << s) / total;
                for (int c = 0; c < numDiff; ++c)
                {
                    diffBaseMs[(size_t) s][(size_t) c] = rangeMs * ((float) c + 0.2f + 0.6f * random.next()) / (float) numDiff;
                    diffFlip[(size_t) s][(size_t) c] = random.next() < 0.5f ? -1.0f : 1.0f;
                }
            }

            for (int side = 0; side < 2; ++side)
                for (int k = 0; k < numTaps; ++k)
                {
                    const float pos = std::pow (((float) k + 0.3f + 0.5f * random.next()) / (float) numTaps, 1.4f);
                    erTapMs[(size_t) side][(size_t) k] = 1.0f + voice.erSpreadMs * pos;
                    erShape[(size_t) side][(size_t) k] = std::pow (1.0f - (float) k / (float) (numTaps + 1), 1.3f) * (random.next() < 0.35f ? -1.0f : 1.0f);
                    erCross[(size_t) side][(size_t) k] = (k % 3 == 1);
                }

            for (int l = 0; l < numLines; ++l)
            {
                lfoPhase[(size_t) l] = random.next();
                lfoRateJitter[(size_t) l] = 0.65f + 0.7f * random.next();
                lfoDepthJitter[(size_t) l] = 0.5f + 0.5f * random.next();
                const float t = (float) l / (float) (numLines - 1);
                lineBaseMs[(size_t) l] = voice.lineMinMs * std::pow (voice.lineMaxMs / voice.lineMinMs, t) * (0.85f + 0.3f * random.next());
            }

            updateControls (true);
            snapGlides();
        }

        // Called once per audio block with the latest parameter values (they are smoothed inside).
        void setSettings (const Settings& s)
        {
            applyTargets (s);
            lfo.setup (s.lfoRateHz, s.lfoSync, s.lfoNote, s.lfoShape, s.bpm, s.ppq, s.playing);
            if (! settingsSeen && prepared)
            {
                settingsSeen = true;
                jumpControls();
                updateControls (true);
                snapGlides();
            }
        }

        // Stereo in, stereo wet out (any n). In-place is allowed (wet may alias in).
        void process (const float* inL, const float* inR, float* wetL, float* wetR, int n)
        {
            for (int i = 0; i < n; ++i)
            {
                if (counter == 0)
                    updateControls (false);
                counter = (counter + 1) % controlBlock;

                float wl, wr;
                processSample (inL[i], inR[i], wl, wr);
                ++energyCount;
                wetL[i] = wl;
                wetR[i] = wr;
            }
        }

        int getMode() const { return mode; }
        float getLfoValue() const { return lfo.getValue(); }
        double getLfoFrequency() const { return lfo.getFrequency(); }
        int getSpectralLatency() const { return spectralStage.latency(); }
        // Visualisation: mean energy of each feedback line since the last call (then reset). Audio thread only.
        void takeLineEnergy (float* out)
        {
            const float scale = energyCount > 0 ? 1.0f / (float) energyCount : 0.0f;
            for (int l = 0; l < numLines; ++l)
            {
                out[l] = lineEnergy[(size_t) l] * scale;
                lineEnergy[(size_t) l] = 0.0f;
            }
            energyCount = 0;
        }

        // Inspection (tests / visualisation): loop limiter gain, per-line loop gain at DC.
        float getLoopGain() const { return loopGain; }
        float getLineGain (int l) const { return absorbB[(size_t) l] / (1.0f - absorbA[(size_t) l]) * (1.0f + bassTrim[(size_t) l]); }

    private:
        void applyTargets (const Settings& s)
        {
            size.target = std::clamp (s.size, 0.0f, 1.0f);
            decay.target = std::clamp (s.decay, 0.1f, 30.0f);
            density.target = std::clamp (s.density, 0.0f, 1.0f);
            diffusion.target = std::clamp (s.diffusion, 0.0f, 1.0f);
            width.target = std::clamp (s.width, 0.0f, 1.5f);
            damping.target = std::clamp (s.damping, 0.0f, 1.0f);
            modulation.target = std::clamp (s.modulation, 0.0f, 1.0f);
            lowCut.target = std::log (std::clamp (s.lowCut, 20.0f, 1000.0f));
            highCut.target = std::log (std::clamp (s.highCut, 1000.0f, 20000.0f));
            preDelayMs = std::clamp (s.preDelayMs, 0.0f, maxPreDelayMs);
            targetPreDelay = preDelayMs * 0.001f * (float) sr;

            specLow.target = std::clamp (s.specLowDb, -12.0f, 12.0f);
            specMid.target = std::clamp (s.specMidDb, -12.0f, 12.0f);
            specHigh.target = std::clamp (s.specHighDb, -12.0f, 12.0f);
            dyn.target = std::clamp (s.dynFilter, -1.0f, 1.0f);
            const float spread = std::clamp (s.specSpread, 0.0f, 1.0f);
            const float shift = std::clamp (s.specShift, -12.0f, 12.0f);
            const bool spectralNeeded = mode == spectral || s.specFreeze || std::abs (shift) > 0.01f || spread > 0.001f;
            spectralOn.target = spectralNeeded ? 1.0f : 0.0f;
            spectralStage.setParameters (s.specFreeze, shift, mode == spectral ? spectralModeSpread + (1.0f - spectralModeSpread) * spread : spread);

            modSize.target = std::clamp (s.modSize, 0.0f, 1.0f);
            modDiff.target = std::clamp (s.modDiff, 0.0f, 1.0f);
            modSpec.target = std::clamp (s.modSpec, 0.0f, 1.0f);

            freezeAmt.target = s.freeze ? 1.0f : 0.0f;
            infinityAmt.target = s.infinity ? 1.0f : 0.0f;
            shimAmt.target = s.shimmerOn ? std::clamp (s.shimmer, 0.0f, 1.0f) : 0.0f;
            shimRatio = intervalRatio (s.shimmerInterval);
            crushOn.target = s.crushOn ? 1.0f : 0.0f;
            crushAmount.target = std::clamp (s.crush, 0.0f, 1.0f);
            reverseOn.target = s.reverseOn ? 1.0f : 0.0f;
            reverseLength = (int) (std::clamp (s.reverseSeconds, 0.1f, maxReverseSeconds) * (float) sr);
        }

        void jumpControls()
        {
            for (auto* s : { &size, &decay, &density, &diffusion, &width, &damping, &modulation, &lowCut, &highCut,
                             &specLow, &specMid, &specHigh, &dyn, &spectralOn, &modSize, &modDiff, &modSpec,
                             &freezeAmt, &infinityAmt, &shimAmt, &crushOn, &crushAmount, &reverseOn })
                s->jump (s->target);
        }

        void snapGlides()
        {
            currentDelay = targetDelay;
            currentDiff = targetDiff;
            erScale = targetErScale;
            currentPreDelay = targetPreDelay;
        }

        void updateControls (bool force)
        {
            lfoValue = lfo.tick (controlBlock);

            bool geometry = force, decayMoved = force, filters = force;
            geometry |= size.step (sizeCoef);
            for (auto* s : { &density, &diffusion, &modulation, &modSize, &modDiff })
                geometry |= s->step (ctrlCoef);
            geometry |= modSize.current > 0.0f || modDiff.current > 0.0f;   // the LFO moves them every block
            for (auto* s : { &decay, &damping })
                decayMoved |= s->step (ctrlCoef);
            decayMoved |= freezeAmt.step (freezeCoef);
            decayMoved |= infinityAmt.step (freezeCoef);
            for (auto* s : { &lowCut, &highCut, &specLow, &specMid, &specHigh, &modSpec })
                filters |= s->step (ctrlCoef);
            filters |= modSpec.current > 0.0f;
            filters |= shimRatio != shimRatioUsed;
            shimRatioUsed = shimRatio;
            for (auto* s : { &width, &dyn, &crushAmount })
                s->step (ctrlCoef);
            for (auto* s : { &spectralOn, &shimAmt, &crushOn, &reverseOn })
                s->step (switchCoef);

            crushRate = Crusher::rateFor (crushAmount.current);
            crushStep = Crusher::stepFor (crushAmount.current);

            // Dynamic filter: low-pass that follows the input level (+ opens when loud, - darkens when loud).
            if (dyn.current != 0.0f || force)
            {
                const float level = std::clamp ((gainToDb (inputEnv) + 50.0f) / 40.0f, 0.0f, 1.0f);
                const float d = dyn.current;
                const float octaves = d > 0.0f ? -6.0f * d * (1.0f - level) : 5.0f * d * level;
                const double cutoff = std::clamp (18000.0 * std::pow (2.0, (double) octaves), 150.0, 18000.0);
                for (auto& f : dynLp)
                    f.set (Biquad::Type::lowPass, cutoff, 0.707, 0.0, sr);
                dynMix = std::min (1.0f, std::abs (d) * 8.0f);
            }

            if (! prepared)
                return;

            if (geometry)
            {
                const float sizeNow = std::clamp (size.current + 0.35f * modSize.current * lfoValue, 0.0f, 1.0f);
                const float diffNow = std::clamp (diffusion.current + 0.4f * modDiff.current * lfoValue, 0.0f, 1.0f);
                const float sizeS = sizeScale (sizeNow);
                const float diffS = diffScale (diffNow) * sizeS;
                const float maxLine = (float) lines[0].capacity() - 16.0f;
                const float maxDiff = (float) diffuser[0][0].capacity() - 4.0f;

                // Modulation: depth and speed scale around the mode's own movement (30 % = the mode as voiced).
                const float modAmount = modulation.current / 0.3f;
                const float rateScale = 0.5f + 1.6667f * modulation.current;
                for (int l = 0; l < numLines; ++l)
                {
                    lfoDepth[(size_t) l] = voice.modDepthMs * modAmount * lfoDepthJitter[(size_t) l] * 0.001f * (float) sr;
                    lfoInc[(size_t) l] = voice.modRate * rateScale * lfoRateJitter[(size_t) l] / (float) sr;
                    targetDelay[(size_t) l] = std::clamp (lineBaseMs[(size_t) l] * sizeS * 0.001f * (float) sr, 8.0f, maxLine - 2.0f * lfoDepth[(size_t) l]);
                }
                for (int s = 0; s < numStages; ++s)
                    for (int c = 0; c < numDiff; ++c)
                        targetDiff[(size_t) s][(size_t) c] = std::clamp (diffBaseMs[(size_t) s][(size_t) c] * diffS * 0.001f * (float) sr, 1.0f, maxDiff);
                targetErScale = sizeS;

                // Density: in-loop all-pass amount + how many early reflections.
                apGain = 0.62f * density.current;
                const float active = 3.0f + density.current * (float) (numTaps - 3);
                for (int side = 0; side < 2; ++side)
                {
                    float energy = 0.0f;
                    for (int k = 0; k < numTaps; ++k)
                    {
                        const float w = std::clamp (active - (float) k, 0.0f, 1.0f);
                        erGain[(size_t) side][(size_t) k] = erShape[(size_t) side][(size_t) k] * w;
                        energy += erGain[(size_t) side][(size_t) k] * erGain[(size_t) side][(size_t) k];
                    }
                    const float norm = 1.0f / std::sqrt (std::max (energy, 1.0e-6f));
                    for (auto& g : erGain[(size_t) side])
                        g *= norm;
                }
                decayMoved = true;
            }

            if (decayMoved)
            {
                // Jot decay: per-line loop gain from the loop length, absorbent filter for faster highs, low trim.
                float t60 = effectiveDecay (mode, decay.current) * t60Correction;
                trim = dbToGain (voice.trimDb - 4.0f) * std::pow (std::max (0.2f, t60) / 2.0f, -0.25f);
                if (infinityAmt.current > 0.0f)   // INFINITY: stretch towards 10 minutes (log scale = smooth)
                    t60 = std::exp (std::log (t60) + infinityAmt.current * (std::log (infinityT60) - std::log (t60)));
                const float hfRatio = std::clamp (voice.hfRatio * std::pow (2.0f, (0.35f - damping.current) * 3.5f), 0.05f, 0.98f);
                const float f = freezeAmt.current;
                for (int l = 0; l < numLines; ++l)
                {
                    const float seconds = (targetDelay[(size_t) l] + (float) apDelay[(size_t) l]) / (float) sr;
                    float g = std::pow (10.0f, -3.0f * seconds / t60);
                    const float gHigh = std::pow (10.0f, -3.0f * seconds / (t60 * hfRatio));
                    const float gLow = std::pow (10.0f, -3.0f * seconds / (t60 * voice.bassRatio));
                    const float r = gHigh / g;
                    float a = (1.0f - r) / (1.0f + r);
                    float bass = gLow / g - 1.0f;
                    // FREEZE: lossless loop (flat, gain just under 1).
                    g += f * (0.99998f - g);
                    a *= 1.0f - f;
                    bass *= 1.0f - f;
                    absorbA[(size_t) l] = a;
                    absorbB[(size_t) l] = g * (1.0f - a);
                    bassTrim[(size_t) l] = bass;
                }
            }

            // Loop limiter threshold (power): relaxed normally (pure safety), engaged for FREEZE / INFINITY / SHIMMER.
            const float hold = std::max ({ infinityAmt.current, freezeAmt.current, std::min (1.0f, shimAmt.current * 4.0f) });
            loopThreshold = 9.0f + hold * (0.5f - 9.0f);
            // Smoothed as a reduction (1 - gain): small numbers keep full float precision, so it really returns to 0.
            float wantReduction = loopEnv > loopThreshold ? 1.0f - std::sqrt (loopThreshold / loopEnv) : 0.0f;
            // Same idea on the level that actually comes out: low, coherent material (a DC step, sub content fed
            // back by SHIMMER) can add up in phase across the 16 lines. Held tails stay under about -10 dBFS RMS.
            const float outThreshold = 9.0f + hold * (0.1f - 9.0f);
            if (outEnv > outThreshold)
                wantReduction = std::max (wantReduction, 1.0f - std::sqrt (outThreshold / outEnv));
            wantReduction = std::min (wantReduction, 0.5f);   // gentle steps (it acts on every pass through the loop)
            loopReduction = wantReduction + (wantReduction > loopReduction ? gainAttack : gainRelease) * (loopReduction - wantReduction);
            if (loopReduction < 1.0e-9f)
                loopReduction = 0.0f;
            loopGain = 1.0f - loopReduction;
            // The reduction is a rate (per 50 ms), spread on each line by its length: short lines (ROOM) are cut
            // as much per second as long ones (CLOUD), instead of much more because they loop more often.
            {
                const float refSamples = 0.05f * (float) sr;
                for (int l = 0; l < numLines; ++l)
                    lineLoopGain[(size_t) l] = loopReduction > 0.0f ? std::pow (loopGain, currentDelay[(size_t) l] / refSamples) : 1.0f;
            }

            if (filters)
            {
                const double lc = std::exp ((double) lowCut.current), hc = std::exp ((double) highCut.current);
                const float tilt = 9.0f * modSpec.current * lfoValue;
                for (int ch = 0; ch < 2; ++ch)
                {
                    inHp[(size_t) ch].set (Biquad::Type::highPass, lc * 0.75, 0.707, 0.0, sr);
                    inLp[(size_t) ch].set (Biquad::Type::lowPass, std::min (20000.0, hc * 1.25), 0.6, 0.0, sr);
                    outHp[(size_t) ch].set (Biquad::Type::highPass, lc, 0.707, 0.0, sr);
                    outBox[(size_t) ch].set (Biquad::Type::peak, 400.0, 0.9, -2.5, sr);
                    outPres[(size_t) ch].set (Biquad::Type::peak, 3000.0, 0.8, voice.presenceDb, sr);
                    outAir[(size_t) ch].set (Biquad::Type::highShelf, 9000.0, 0.7, voice.airDb, sr);
                    outLp[(size_t) ch].set (Biquad::Type::lowPass, hc, 0.707, 0.0, sr);
                    specLowF[(size_t) ch].set (Biquad::Type::lowShelf, 250.0, 0.7, specLow.current - tilt, sr);
                    specMidF[(size_t) ch].set (Biquad::Type::peak, 1200.0, 0.6, specMid.current, sr);
                    specHighF[(size_t) ch].set (Biquad::Type::highShelf, 4500.0, 0.7, specHigh.current + tilt, sr);
                }
                // Upward intervals: keep the feedback out of the low-mids (airy). Downward: let the octave below through.
                shimHp.set (Biquad::Type::highPass, shimRatio < 1.0f ? 160.0 : 400.0, 0.707, 0.0, sr);
                shimLp.set (Biquad::Type::lowPass, 9000.0, 0.707, 0.0, sr);
            }
        }

        void processSample (float inL, float inR, float& outL, float& outR)
        {
            // Input level (drives the dynamic filter).
            const float level = std::max (std::abs (inL), std::abs (inR));
            inputEnv = level > inputEnv ? level + envAttack * (inputEnv - level) : level + envRelease * (inputEnv - level);

            // Pre-delay (glides when turned).
            currentPreDelay = targetPreDelay + preDelayCoef * (currentPreDelay - targetPreDelay);
            preDelay[0].push (inL);
            preDelay[1].push (inR);
            const float pd = std::max (2.0f, currentPreDelay);
            float x[2] = { preDelay[0].hermite (pd) + shimmerFeedback, preDelay[1].hermite (pd) + shimmerFeedback };

            // Band-limit + gentle de-ess of what enters the space.
            for (int ch = 0; ch < 2; ++ch)
            {
                x[ch] = inLp[(size_t) ch].process (inHp[(size_t) ch].process (x[ch]));
                essLow[(size_t) ch] += essSplitCoef * (x[ch] - essLow[(size_t) ch]);
            }
            const float hfL = x[0] - essLow[0], hfR = x[1] - essLow[1];
            const float hfLevel = std::max (std::abs (hfL), std::abs (hfR));
            const float fullLevel = std::max (std::abs (x[0]), std::abs (x[1]));
            essEnvHf = hfLevel > essEnvHf ? hfLevel + essAttack * (essEnvHf - hfLevel) : hfLevel + essRelease * (essEnvHf - hfLevel);
            essEnvFull = fullLevel > essEnvFull ? fullLevel + essAttack * (essEnvFull - fullLevel) : fullLevel + essRelease * (essEnvFull - fullLevel);
            float essGain = 1.0f;
            if (essEnvHf > 0.003f)
            {
                const float ratio = essEnvHf / (essEnvFull + 1.0e-6f);
                if (ratio > 0.35f)
                    essGain = std::max (0.4f, std::pow (0.35f / ratio, 1.3f));
            }
            // FREEZE: nothing new enters the space.
            const float open = 1.0f - freezeAmt.current;
            x[0] = (essLow[0] + hfL * essGain) * open;
            x[1] = (essLow[1] + hfR * essGain) * open;

            // Early reflections.
            erScale = targetErScale + glideCoef * (erScale - targetErScale);
            erLine[0].push (x[0]);
            erLine[1].push (x[1]);
            float er[2] = { 0.0f, 0.0f };
            if (voice.erLevel > 0.0f)
            {
                const float msToSamples = 0.001f * (float) sr * erScale;
                for (int side = 0; side < 2; ++side)
                    for (int k = 0; k < numTaps; ++k)
                    {
                        const float g = erGain[(size_t) side][(size_t) k];
                        if (g == 0.0f)
                            continue;
                        const int src = erCross[(size_t) side][(size_t) k] ? 1 - side : side;
                        er[side] += g * erLine[(size_t) src].linear (std::max (1.0f, erTapMs[(size_t) side][(size_t) k] * msToSamples));
                    }
            }

            // Diffuser.
            std::array<float, numDiff> d;
            for (int c = 0; c < numDiff; ++c)
                d[(size_t) c] = (c < numDiff / 2 ? x[0] : x[1]) + 0.3f * voice.erLevel * er[c & 1];
            for (int s = 0; s < numStages; ++s)
            {
                for (int c = 0; c < numDiff; ++c)
                {
                    auto& cur = currentDiff[(size_t) s][(size_t) c];
                    cur = targetDiff[(size_t) s][(size_t) c] + glideCoef * (cur - targetDiff[(size_t) s][(size_t) c]);
                    auto& line = diffuser[(size_t) s][(size_t) c];
                    line.push (d[(size_t) c]);
                    d[(size_t) c] = line.linear (cur) * diffFlip[(size_t) s][(size_t) c];
                }
                std::rotate (d.begin(), d.begin() + 3, d.end());
                hadamard<numDiff> (d.data());
            }

            // Feedback delay network.
            std::array<float, numLines> y;
            float power = 0.0f;
            for (int l = 0; l < numLines; ++l)
            {
                auto& cur = currentDelay[(size_t) l];
                cur = targetDelay[(size_t) l] + glideCoef * (cur - targetDelay[(size_t) l]);
                auto& ph = lfoPhase[(size_t) l];
                ph += lfoInc[(size_t) l];
                if (ph >= 1.0f)
                    ph -= 1.0f;
                const float mod = lfoDepth[(size_t) l] * (1.0f + std::sin (2.0f * pi * ph));
                // First-order all-pass interpolation: lossless at every frequency (a long or frozen tail keeps
                // its highs), fraction kept in [0.1, 1.1) so the interpolator stays well-conditioned.
                const float delay = std::max (3.0f, cur + mod);
                const int whole = (int) (delay - 0.1f);
                const float frac = delay - (float) whole;
                const float eta = (1.0f - frac) / (1.0f + frac);
                auto& apPrev = interpState[(size_t) l];
                const auto& line = lines[(size_t) l];
                float v = eta * line.at (whole) + line.at (whole + 1) - eta * apPrev;
                apPrev = v;

                // All-pass inside the loop: more echoes per second in the tail (DENSITY), lossless.
                auto& ap = allpass[(size_t) l];
                const float z = ap.at (apDelay[(size_t) l]);
                const float w = v - apGain * z;
                ap.push (w);
                v = apGain * w + z;

                auto& a = absorbState[(size_t) l];
                a = absorbB[(size_t) l] * v + absorbA[(size_t) l] * a;
                auto& lo = bassState[(size_t) l];
                lo += bassCoef * (a - lo);
                y[(size_t) l] = a + bassTrim[(size_t) l] * lo;
                const float e = y[(size_t) l] * y[(size_t) l];
                power += e;
                lineEnergy[(size_t) l] += e;
            }

            // Loop level limiter (smooth gain on the feedback): FREEZE / INFINITY / SHIMMER never build up.
            power *= 1.0f / (float) numLines;
            // (The gain itself is smoothed at control rate: per-sample steps near 1.0 fall below float precision and
            // the gain would get stuck just under 1 — a slow leak that would kill INFINITY.)
            loopEnv = power > loopEnv ? power + loopAttack * (loopEnv - power) : power + loopRelease * (loopEnv - power);

            float lateL = 0.0f, lateR = 0.0f;
            for (int l = 0; l < numLines; ++l)
            {
                lateL += y[(size_t) l] * ((l & 1) ? -1.0f : 1.0f);
                lateR += y[(size_t) l] * ((l & 2) ? -1.0f : 1.0f);
            }
            lateL *= 0.25f;
            lateR *= 0.25f;
            const float outPower = 0.5f * (lateL * lateL + lateR * lateR) * trim * trim;
            outEnv = outPower > outEnv ? outPower + loopAttack * (outEnv - outPower) : outPower + loopRelease * (outEnv - outPower);

            hadamard<numLines> (y.data());
            for (int l = 0; l < numLines; ++l)
            {
                const float inject = d[(size_t) (l & (numDiff - 1))] * (l >= numDiff ? -0.7071f : 0.7071f);
                lines[(size_t) l].push (y[(size_t) l] * lineLoopGain[(size_t) l] + inject);
            }

            // SHIMMER: the tail, pitch-shifted, goes back into the space (fed on the next sample).
            if (shimAmt.current > 0.0f || shimAmt.target > 0.0f)
            {
                const float s = shifter.process (0.5f * (lateL + lateR), shimRatio);
                const float shaped = shimLp.process (shimHp.process (s));
                shimmerFeedback = std::tanh (shaped * shimAmt.current * 1.6f) * 0.65f;
                shimmerActive = true;
            }
            else if (shimmerActive)
            {
                shifter.clear();
                shimHp.reset();
                shimLp.reset();
                shimmerFeedback = 0.0f;
                shimmerActive = false;
            }

            // Wet EQ + spectral EQ + dynamic filter.
            float w[2] = { lateL + voice.erLevel * er[0], lateR + voice.erLevel * er[1] };
            for (int ch = 0; ch < 2; ++ch)
            {
                float v = w[ch] * trim;
                v = outHp[(size_t) ch].process (v);
                v = outBox[(size_t) ch].process (v);
                v = outPres[(size_t) ch].process (v);
                v = outAir[(size_t) ch].process (v);
                v = outLp[(size_t) ch].process (v);
                v = specHighF[(size_t) ch].process (specMidF[(size_t) ch].process (specLowF[(size_t) ch].process (v)));
                if (dynMix > 0.0f)
                    v += dynMix * (dynLp[(size_t) ch].process (v) - v);
                w[ch] = v;
            }

            // Spectral STFT stage (cross-faded in / out; costs nothing when off).
            if (spectralOn.current > 0.0f || spectralOn.target > 0.0f)
            {
                float l = w[0], r = w[1];
                spectralStage.process (l, r);
                w[0] += spectralOn.current * (l - w[0]);
                w[1] += spectralOn.current * (r - w[1]);
                spectralActive = true;
            }
            else if (spectralActive)
            {
                spectralStage.clear();
                spectralActive = false;
            }

            // CRUSH.
            if (crushOn.current > 0.0f)
            {
                float l = w[0], r = w[1];
                crusher.process (l, r, crushRate, crushStep);
                w[0] += crushOn.current * (l - w[0]);
                w[1] += crushOn.current * (r - w[1]);
            }

            // REVERSE.
            if (reverseOn.current > 0.0f || reverseOn.target > 0.0f)
            {
                float l = w[0], r = w[1];
                reverser.process (l, r, reverseLength);
                w[0] += reverseOn.current * (l - w[0]);
                w[1] += reverseOn.current * (r - w[1]);
                reverseActive = true;
            }
            else if (reverseActive)
            {
                reverser.clear();
                reverseActive = false;
            }

            const float mid = 0.5f * (w[0] + w[1]), side = 0.5f * (w[0] - w[1]) * width.current;
            outL = mid + side;
            outR = mid - side;
        }

        static constexpr float t60Correction = 1.08f;   // tuned from the measured decay times

        double sr = 48000.0;
        bool prepared = false, settingsSeen = false;
        int mode = hall, counter = 0;
        ModeVoice voice = modeVoice (hall);

        Smoothed size, decay, density, diffusion, width, damping, modulation, lowCut, highCut;
        Smoothed specLow, specMid, specHigh, dyn, spectralOn, modSize, modDiff, modSpec;
        Smoothed freezeAmt, infinityAmt, shimAmt, crushOn, crushAmount, reverseOn;
        float ctrlCoef = 0.0f, sizeCoef = 0.0f, switchCoef = 0.0f, freezeCoef = 0.0f, glideCoef = 0.0f, preDelayCoef = 0.0f;
        float trim = 1.0f, apGain = 0.0f;

        std::array<DelayLine, 2> preDelay, erLine;
        float preDelayMs = 20.0f, targetPreDelay = 0.0f, currentPreDelay = 0.0f;
        std::array<Biquad, 2> inHp, inLp, outHp, outBox, outPres, outAir, outLp, specLowF, specMidF, specHighF, dynLp;

        std::array<float, 2> essLow {};
        float essEnvHf = 0.0f, essEnvFull = 0.0f, essAttack = 0.0f, essRelease = 0.0f, essSplitCoef = 0.0f;
        float inputEnv = 0.0f, envAttack = 0.0f, envRelease = 0.0f, dynMix = 0.0f;

        std::array<std::array<float, numTaps>, 2> erTapMs {}, erShape {}, erGain {};
        std::array<std::array<bool, numTaps>, 2> erCross {};
        float erScale = 1.0f, targetErScale = 1.0f;

        std::array<std::array<DelayLine, numDiff>, numStages> diffuser;
        std::array<std::array<float, numDiff>, numStages> diffBaseMs {}, diffFlip {}, targetDiff {}, currentDiff {};

        std::array<DelayLine, numLines> lines, allpass;
        std::array<int, numLines> apDelay {};
        std::array<float, numLines> targetDelay {}, currentDelay {}, lineBaseMs {};
        std::array<float, numLines> lfoPhase {}, lfoInc {}, lfoDepth {}, lfoRateJitter {}, lfoDepthJitter {};
        std::array<float, numLines> absorbA {}, absorbB {}, absorbState {}, bassTrim {}, bassState {}, interpState {};
        float bassCoef = 0.0f;
        std::array<float, numLines> lineLoopGain { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
        float loopEnv = 0.0f, outEnv = 0.0f, loopGain = 1.0f, loopThreshold = 9.0f, loopAttack = 0.0f, loopRelease = 0.0f;
        float gainAttack = 0.0f, gainRelease = 0.0f, loopReduction = 0.0f;
        std::array<float, numLines> lineEnergy {};
        int energyCount = 0;

        // Phase 3 modules
        Lfo lfo;
        float lfoValue = 0.0f;
        PitchShifter shifter;
        Biquad shimHp, shimLp;
        float shimRatio = 2.0f, shimRatioUsed = 2.0f, shimmerFeedback = 0.0f;
        bool shimmerActive = false;
        Crusher crusher;
        float crushRate = 1.0f, crushStep = 1.0f / 32768.0f;
        Reverser reverser;
        int reverseLength = 48000;
        bool reverseActive = false;
        SpectralProcessor spectralStage;
        bool spectralActive = false;
    };
}
