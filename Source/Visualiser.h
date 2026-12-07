// Spectral Dimension — central visualisation ("membrane"), driven only by real data:
//   * size of the membrane = SIZE, number of layers = DENSITY, edge roughness = DIFFUSION,
//     deformation = MODULATION + the real LFO value x MOD SIZE, breathing = measured wet level,
//   * 16 filaments = measured energy of the 16 feedback lines of the FDN,
//   * core glow = measured input level, ripples = input onsets (delayed by PRE-DELAY, fading with DECAY),
//   * amber colour + frozen motion with FREEZE / INFINITY, stepped edge with CRUSH, inward ripples with REVERSE,
//   * bottom curve = FFT of the real wet signal, with the LOW CUT / HIGH CUT shown.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_dsp/juce_dsp.h>
#include "PluginProcessor.h"

namespace sd::ui
{
    class Membrane final : public juce::Component, private juce::Timer
    {
    public:
        explicit Membrane (SpectralDimensionProcessor&);
        ~Membrane() override;

        // Pull the latest audio data and move the animation forward (the timer calls it; tests call it directly).
        void update (float dtSeconds);
        void paint (juce::Graphics&) override;

        // Inspection for tests.
        float getWetDisplay() const { return wetNorm; }
        float getInputDisplay() const { return inNorm; }
        float getLineDisplay (int l) const { return lineNorm[(size_t) l]; }
        float getBandDb (int b) const { return bandDb[(size_t) b]; }
        static constexpr int numBands = 120;

    private:
        void timerCallback() override;
        void computeSpectrum (float dt);
        float param (const char* id) const;
        juce::Path membranePath (float cx, float cy, float rx, float amp, float rough, float seed, float crush) const;

        SpectralDimensionProcessor& proc;

        static constexpr int fftOrder = 11, fftSize = 1 << fftOrder;
        juce::dsp::FFT fft { fftOrder };
        juce::dsp::WindowingFunction<float> window { (size_t) fftSize, juce::dsp::WindowingFunction<float>::hann, false };
        std::vector<float> ring = std::vector<float> ((size_t) fftSize, 0.0f);
        std::vector<float> fftData = std::vector<float> ((size_t) fftSize * 2, 0.0f);
        std::vector<float> pullBuffer = std::vector<float> (16384, 0.0f);
        int ringPos = 0, freshSamples = 0;
        std::array<float, numBands> bandDb {};

        float inNorm = 0.0f, wetNorm = 0.0f, lfo = 0.0f, inFollower = -100.0f, sinceOnset = 1.0f;
        std::array<float, SpectralDimensionProcessor::numLines> lineNorm {};
        float time = 0.0f, warm = 0.0f, frozen = 0.0f;

        struct Ripple { float radius = 0.0f, alpha = 0.0f, wait = 0.0f; bool inward = false; };
        std::array<Ripple, 10> ripples {};
        int nextRipple = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Membrane)
    };
}
