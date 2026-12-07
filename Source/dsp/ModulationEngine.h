#pragma once

// LFO of the modulation section: free (Hz) or locked to the host tempo, three shapes.
// Ticked at control rate by the reverb engine; its value (-1..1) moves SIZE, DIFFUSION and the spectral tilt.
#include "DspCore.h"

namespace sd::dsp
{
    // Length of each LFO_NOTE choice in quarter notes (same order as sd::lfoNoteNames: append only).
    inline float lfoNoteBeats (int index)
    {
        static const float beats[] = { 16.0f, 8.0f, 4.0f, 2.0f, 4.0f / 3.0f, 1.5f, 1.0f, 2.0f / 3.0f, 0.75f, 0.5f, 1.0f / 3.0f, 0.25f };
        return beats[std::clamp (index, 0, (int) (sizeof (beats) / sizeof (beats[0])) - 1)];
    }

    class Lfo
    {
    public:
        enum Shape { sine, triangle, random };

        void prepare (double rate) { tickRate = rate; reset(); }
        void reset() { phase = 0.0; from = 0.0f; to = rng.next() * 2.0f - 1.0f; value = 0.0f; }

        // Called once per audio block. When synced and the host is playing, the phase follows the song position.
        void setup (float rateHz, bool sync, int noteIndex, int newShape, double bpm, double ppq, bool playing)
        {
            shape = std::clamp (newShape, 0, 2);
            const float beats = lfoNoteBeats (noteIndex);
            const double safeBpm = bpm > 1.0 ? bpm : 120.0;
            frequency = sync ? safeBpm / 60.0 / beats : (double) std::clamp (rateHz, 0.001f, 40.0f);
            if (sync && playing)
            {
                const double target = ppq / beats - std::floor (ppq / beats);
                if (std::abs (target - phase) > 0.02 && std::abs (target - phase) < 0.98)
                    newCycle();   // jump (loop / seek): pick a new random step too
                phase = target;
            }
        }

        // Advances by `samples` and returns the value (-1..1).
        float tick (int samples)
        {
            phase += frequency * samples / tickRate;
            if (phase >= 1.0)
            {
                phase -= std::floor (phase);
                newCycle();
            }
            switch (shape)
            {
                case sine:     value = std::sin (2.0f * pi * (float) phase); break;
                case triangle: value = 1.0f - 4.0f * std::abs ((float) phase - 0.5f); break;
                default:
                {
                    const float t = 0.5f - 0.5f * std::cos (pi * (float) phase);   // smooth glide between random steps
                    value = from + (to - from) * t;
                    break;
                }
            }
            return value;
        }

        float getValue() const { return value; }
        double getFrequency() const { return frequency; }

    private:
        void newCycle() { from = to; to = rng.next() * 2.0f - 1.0f; }

        double tickRate = 48000.0, phase = 0.0, frequency = 0.25;
        int shape = sine;
        float from = 0.0f, to = 0.0f, value = 0.0f;
        Lcg rng { 1234u };
    };
}
