#pragma once

// Creative modules: pitch shifter (SHIMMER, in the feedback loop), bit / rate reduction (CRUSH),
// reverse playback of the tail (REVERSE). Each one is independent; the engine cross-fades it in and out.
#include "DspCore.h"

namespace sd::dsp
{
    // Shimmer interval choices (same order as sd::intervalNames: append only) -> pitch ratio.
    inline float intervalRatio (int index)
    {
        static const float semis[] = { 12.0f, 7.0f, 19.0f, 24.0f, -12.0f, 5.0f };
        return std::pow (2.0f, semis[std::clamp (index, 0, 5)] / 12.0f);
    }

    // Two crossfaded read heads sweeping a delay line: any pitch ratio, no latency beyond the window.
    struct PitchShifter
    {
        DelayLine line;
        float window = 2400.0f, phase = 0.0f;

        void prepare (double sr) { window = (float) (0.05 * sr); line.init ((int) (window * 1.1f) + 16); phase = 0.0f; }
        void clear() { line.clear(); phase = 0.0f; }
        float process (float x, float ratio)
        {
            line.push (x);
            const float p2 = phase + 0.5f >= 1.0f ? phase - 0.5f : phase + 0.5f;
            const float d1 = (1.0f - phase) * window + 2.0f, d2 = (1.0f - p2) * window + 2.0f;
            const float g1 = std::sin (pi * phase), g2 = std::sin (pi * p2);
            const float y = line.linear (d1) * g1 * g1 + line.linear (d2) * g2 * g2;
            phase += (ratio - 1.0f) / window;   // read heads move (ratio - 1) samples faster than the writer
            if (phase >= 1.0f) phase -= 1.0f;
            if (phase < 0.0f) phase += 1.0f;
            return y;
        }
    };

    // Lo-fi: sample-and-hold rate reduction + bit-depth reduction.
    struct Crusher
    {
        float held[2] {}, holdPhase = 1.0f;

        void clear() { held[0] = held[1] = 0.0f; holdPhase = 1.0f; }
        // amount 0..1: 16 -> 4 bits, rate 1 -> 1/32 of the sample rate.
        static float rateFor (float amount) { return std::pow (2.0f, -5.0f * amount); }
        static float stepFor (float amount) { return std::pow (2.0f, 1.0f - (16.0f - 12.0f * amount)); }
        void process (float& l, float& r, float rate, float step)
        {
            holdPhase += rate;
            if (holdPhase >= 1.0f)
            {
                holdPhase -= std::floor (holdPhase);
                held[0] = std::round (l / step) * step;
                held[1] = std::round (r / step) * step;
            }
            l = held[0];
            r = held[1];
        }
    };

    // Plays the tail backwards in overlapping chunks of `length` (sin² windows, 50 % overlap = constant level).
    // A real-time reverse cannot see the future: the sound comes out up to 2 x length late, swelling into each chunk.
    struct Reverser
    {
        std::array<std::vector<float>, 2> buffer;
        int mask = 0, write = 0, sinceStart = 0, next = 0;
        struct Reader { int start = 0, length = 1, pos = 0; bool active = false; };
        std::array<Reader, 2> readers;

        void prepare (double sr, double maxSeconds)
        {
            int size = 16;
            while (size < (int) (2.0 * maxSeconds * sr) + 64)
                size <<= 1;
            for (auto& b : buffer)
                b.assign ((size_t) size, 0.0f);
            mask = size - 1;
            clear();
        }
        void clear()
        {
            for (auto& b : buffer)
                std::fill (b.begin(), b.end(), 0.0f);
            write = sinceStart = next = 0;
            for (auto& r : readers)
                r = {};
        }
        void process (float& l, float& r, int length)
        {
            length = std::clamp (length, 64, (mask - 32) / 2);
            buffer[0][(size_t) write] = l;
            buffer[1][(size_t) write] = r;
            if (sinceStart >= length / 2 || ! (readers[0].active || readers[1].active))
            {
                sinceStart = 0;
                readers[(size_t) next] = { write, length, 0, true };
                next ^= 1;
            }
            float outL = 0.0f, outR = 0.0f;
            for (auto& rd : readers)
            {
                if (! rd.active)
                    continue;
                const float s = std::sin (pi * (float) rd.pos / (float) rd.length);
                const int idx = (rd.start - rd.pos) & mask;
                outL += s * s * buffer[0][(size_t) idx];
                outR += s * s * buffer[1][(size_t) idx];
                if (++rd.pos >= rd.length)
                    rd.active = false;
            }
            ++sinceStart;
            write = (write + 1) & mask;
            l = outL;
            r = outR;
        }
    };
}
