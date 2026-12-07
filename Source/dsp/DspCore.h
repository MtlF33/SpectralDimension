#pragma once

// Small real-time building blocks (no JUCE, no allocation after init, no locks).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sd::dsp
{
    constexpr float pi = 3.14159265358979f;

    inline float dbToGain (float db) { return std::pow (10.0f, db * 0.05f); }
    inline float gainToDb (float g) { return 20.0f * std::log10 (std::max (g, 1.0e-6f)); }
    // One-pole coefficient reaching ~63 % of a step after `ms` milliseconds at `rate` updates per second.
    inline float timeCoef (double ms, double rate) { return (float) std::exp (-1.0 / (ms * 0.001 * rate)); }

    // Circular delay line. at (d) = the sample written d samples ago (d >= 1). Read before pushing.
    struct DelayLine
    {
        std::vector<float> buffer;
        int mask = 0, write = 0;

        void init (int maxSamples)   // allocates: call from prepare only
        {
            int size = 16;
            while (size < maxSamples + 8)
                size <<= 1;
            buffer.assign ((size_t) size, 0.0f);
            mask = size - 1;
            write = 0;
        }
        int capacity() const { return mask - 4; }
        void clear() { std::fill (buffer.begin(), buffer.end(), 0.0f); }
        void push (float x) { buffer[(size_t) write] = x; write = (write + 1) & mask; }
        float at (int d) const { return buffer[(size_t) ((write - d) & mask)]; }
        float linear (float d) const   // d >= 1
        {
            const int i = (int) d;
            const float f = d - (float) i;
            const float a = at (i);
            return a + f * (at (i + 1) - a);
        }
        float hermite (float d) const   // smooth fractional read for modulated lines, d >= 2
        {
            const int i = (int) d;
            const float f = d - (float) i;
            const float xm1 = at (i - 1), x0 = at (i), x1 = at (i + 1), x2 = at (i + 2);
            const float c1 = 0.5f * (x1 - xm1);
            const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
            const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
            return ((c3 * f + c2) * f + c1) * f + x0;
        }
    };

    // RBJ biquad, transposed direct form II.
    struct Biquad
    {
        enum class Type { lowPass, highPass, peak, highShelf, lowShelf };
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f, z1 = 0.0f, z2 = 0.0f;

        void reset() { z1 = z2 = 0.0f; }
        float process (float x)
        {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
        void set (Type type, double freq, double q, double gainDb, double sr)
        {
            freq = std::clamp (freq, 10.0, sr * 0.45);
            const double w = 2.0 * 3.141592653589793 * freq / sr, c = std::cos (w), s = std::sin (w);
            const double alpha = s / (2.0 * q), A = std::pow (10.0, gainDb / 40.0);
            double nb0 = 1, nb1 = 0, nb2 = 0, na0 = 1, na1 = 0, na2 = 0;
            switch (type)
            {
                case Type::lowPass:  nb0 = (1 - c) / 2; nb1 = 1 - c; nb2 = (1 - c) / 2; na0 = 1 + alpha; na1 = -2 * c; na2 = 1 - alpha; break;
                case Type::highPass: nb0 = (1 + c) / 2; nb1 = -(1 + c); nb2 = (1 + c) / 2; na0 = 1 + alpha; na1 = -2 * c; na2 = 1 - alpha; break;
                case Type::peak:     nb0 = 1 + alpha * A; nb1 = -2 * c; nb2 = 1 - alpha * A; na0 = 1 + alpha / A; na1 = -2 * c; na2 = 1 - alpha / A; break;
                case Type::highShelf:
                {
                    const double sq = 2.0 * std::sqrt (A) * alpha;
                    nb0 = A * ((A + 1) + (A - 1) * c + sq);
                    nb1 = -2 * A * ((A - 1) + (A + 1) * c);
                    nb2 = A * ((A + 1) + (A - 1) * c - sq);
                    na0 = (A + 1) - (A - 1) * c + sq;
                    na1 = 2 * ((A - 1) - (A + 1) * c);
                    na2 = (A + 1) - (A - 1) * c - sq;
                    break;
                }
                case Type::lowShelf:
                {
                    const double sq = 2.0 * std::sqrt (A) * alpha;
                    nb0 = A * ((A + 1) - (A - 1) * c + sq);
                    nb1 = 2 * A * ((A - 1) - (A + 1) * c);
                    nb2 = A * ((A + 1) - (A - 1) * c - sq);
                    na0 = (A + 1) + (A - 1) * c + sq;
                    na1 = -2 * ((A - 1) + (A + 1) * c);
                    na2 = (A + 1) + (A - 1) * c - sq;
                    break;
                }
            }
            b0 = (float) (nb0 / na0); b1 = (float) (nb1 / na0); b2 = (float) (nb2 / na0);
            a1 = (float) (na1 / na0); a2 = (float) (na2 / na0);
        }
    };

    // In-place Hadamard mix (N = power of two), energy preserving.
    template <int N>
    inline void hadamard (float* x)
    {
        for (int h = 1; h < N; h <<= 1)
            for (int i = 0; i < N; i += h << 1)
                for (int j = i; j < i + h; ++j)
                {
                    const float a = x[j], b = x[j + h];
                    x[j] = a + b;
                    x[j + h] = a - b;
                }
        const float scale = 1.0f / std::sqrt ((float) N);
        for (int i = 0; i < N; ++i)
            x[i] *= scale;
    }

    // Deterministic random numbers: the same space every time the plugin loads.
    struct Lcg
    {
        uint32_t state;
        explicit Lcg (uint32_t seed) : state (seed * 2654435761u + 12345u) {}
        float next() { state = state * 1664525u + 1013904223u; return (float) (state >> 8) / 16777216.0f; }   // 0..1
    };

    // Value smoothed at control rate (one-pole).
    struct Smoothed
    {
        float current = 0.0f, target = 0.0f;
        void jump (float v) { current = target = v; }
        bool step (float coef)   // returns true while still moving
        {
            if (current == target)
                return false;
            current = target + coef * (current - target);
            if (std::abs (current - target) <= 1.0e-5f * (1.0f + std::abs (target)))
                current = target;
            return true;
        }
    };
}
