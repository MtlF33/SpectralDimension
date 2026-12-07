#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Parameters.h"
#include "PresetManager.h"
#include "dsp/ReverbEngine.h"

// AudioProcessor: buses, parameters -> engine, dry/wet mix, mode cross-fades, bypass, state + versioning, undo.
// Phase 2: reverb engine with the 6 modes and the main controls. Spectral / modulation / creative = phase 3.
class SpectralDimensionProcessor final : public juce::AudioProcessor
{
public:
    SpectralDimensionProcessor();
    ~SpectralDimensionProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override;

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return presets.getCurrentName(); }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParam; }

    juce::UndoManager undoManager;
    juce::AudioProcessorValueTreeState apvts;
    sd::PresetManager presets { apvts, undoManager };

    // Interface level (EASY / ADVANCED / EXPERIMENTAL): saved with the session, not automatable.
    int getUiLevel() const;
    void setUiLevel (int level);

    // Mix law: the dry signal stays full up to 50 %, the wet comes in progressively (no level hole in the middle).
    static float dryGainFor (float mix01) { return juce::jmin (1.0f, 2.0f * (1.0f - mix01)); }
    static float wetGainFor (float mix01) { return std::pow (juce::jmin (1.0f, 2.0f * mix01), 1.5f); }

    // ---- Audio -> interface bridge (lock-free: atomics + single-producer / single-consumer FIFO) ----
    static constexpr int numLines = sd::dsp::ReverbEngine::numLines;
    float getInputLevel() const noexcept { return meterIn.load (std::memory_order_relaxed); }    // block RMS, linear
    float getWetLevel() const noexcept   { return meterWet.load (std::memory_order_relaxed); }   // block RMS, linear
    float getLfoValue() const noexcept   { return meterLfo.load (std::memory_order_relaxed); }   // -1..1
    float getLineEnergy (int line) const noexcept { return meterLines[(size_t) line].load (std::memory_order_relaxed); }
    // Interface thread: copy up to maxSamples of the latest wet signal (mono) for the spectrum. Returns the count.
    int pullWetSamples (float* dest, int maxSamples);

private:
    void processChunk (float* left, float* right, int n, bool monoOut);
    float param (const char* id) const { return apvts.getRawParameterValue (id)->load(); }

    // Raw parameter values, looked up once (the audio thread reads them without any string lookup).
    struct RawParams { std::atomic<float> *mode = nullptr, *size = nullptr, *decay = nullptr, *predelay = nullptr, *density = nullptr, *diffusion = nullptr, *width = nullptr, *damping = nullptr, *modulation = nullptr, *mix = nullptr, *lowCut = nullptr, *highCut = nullptr, *output = nullptr, *specLow = nullptr, *specMid = nullptr, *specHigh = nullptr, *specFreeze = nullptr, *specShift = nullptr, *dynFilter = nullptr, *specSpread = nullptr, *lfoRate = nullptr, *lfoSync = nullptr, *lfoNote = nullptr, *lfoShape = nullptr, *modSize = nullptr, *modDiff = nullptr, *modSpec = nullptr, *freeze = nullptr, *shimmerOn = nullptr, *shimmer = nullptr, *shimmerInt = nullptr, *crushOn = nullptr, *crush = nullptr, *reverseOn = nullptr, *reverse = nullptr, *infinity = nullptr, *bypass = nullptr; } raw;

    juce::AudioProcessorParameter* bypassParam = nullptr;
    std::atomic<float>* modeParam = nullptr;

    sd::dsp::ReverbEngine engine;
    std::vector<float> wetL, wetR, monoR;
    int maxChunk = 512;

    juce::LinearSmoothedValue<float> outputGain, dryGain, wetGain, bypassAmount;

    std::atomic<float> meterIn { 0.0f }, meterWet { 0.0f }, meterLfo { 0.0f };
    std::array<std::atomic<float>, (size_t) numLines> meterLines {};
    std::array<float, (size_t) numLines> lineScratch {};
    static constexpr int scopeSize = 16384;
    juce::AbstractFifo scopeFifo { scopeSize };
    std::vector<float> scopeBuffer = std::vector<float> ((size_t) scopeSize, 0.0f);
    double inSum = 0.0, wetSum = 0.0;
    int meterCount = 0;

    // Mode change: fade the wet sound out, switch the space, fade it back in.
    bool fadingOut = false, fadingIn = false;
    int pendingMode = -1, fadeSamples = 1, fadePos = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectralDimensionProcessor)
};
