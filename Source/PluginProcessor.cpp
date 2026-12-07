#include "PluginProcessor.h"
#include "PluginEditor.h"

SpectralDimensionProcessor::SpectralDimensionProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, &undoManager, "SpectralDimension", sd::createLayout())
{
    raw.mode = apvts.getRawParameterValue (sd::id::mode);
    raw.size = apvts.getRawParameterValue (sd::id::size);
    raw.decay = apvts.getRawParameterValue (sd::id::decay);
    raw.predelay = apvts.getRawParameterValue (sd::id::predelay);
    raw.density = apvts.getRawParameterValue (sd::id::density);
    raw.diffusion = apvts.getRawParameterValue (sd::id::diffusion);
    raw.width = apvts.getRawParameterValue (sd::id::width);
    raw.damping = apvts.getRawParameterValue (sd::id::damping);
    raw.modulation = apvts.getRawParameterValue (sd::id::modulation);
    raw.mix = apvts.getRawParameterValue (sd::id::mix);
    raw.lowCut = apvts.getRawParameterValue (sd::id::lowCut);
    raw.highCut = apvts.getRawParameterValue (sd::id::highCut);
    raw.output = apvts.getRawParameterValue (sd::id::output);
    raw.specLow = apvts.getRawParameterValue (sd::id::specLow);
    raw.specMid = apvts.getRawParameterValue (sd::id::specMid);
    raw.specHigh = apvts.getRawParameterValue (sd::id::specHigh);
    raw.specFreeze = apvts.getRawParameterValue (sd::id::specFreeze);
    raw.specShift = apvts.getRawParameterValue (sd::id::specShift);
    raw.dynFilter = apvts.getRawParameterValue (sd::id::dynFilter);
    raw.specSpread = apvts.getRawParameterValue (sd::id::specSpread);
    raw.lfoRate = apvts.getRawParameterValue (sd::id::lfoRate);
    raw.lfoSync = apvts.getRawParameterValue (sd::id::lfoSync);
    raw.lfoNote = apvts.getRawParameterValue (sd::id::lfoNote);
    raw.lfoShape = apvts.getRawParameterValue (sd::id::lfoShape);
    raw.modSize = apvts.getRawParameterValue (sd::id::modSize);
    raw.modDiff = apvts.getRawParameterValue (sd::id::modDiff);
    raw.modSpec = apvts.getRawParameterValue (sd::id::modSpec);
    raw.freeze = apvts.getRawParameterValue (sd::id::freeze);
    raw.shimmerOn = apvts.getRawParameterValue (sd::id::shimmerOn);
    raw.shimmer = apvts.getRawParameterValue (sd::id::shimmer);
    raw.shimmerInt = apvts.getRawParameterValue (sd::id::shimmerInt);
    raw.crushOn = apvts.getRawParameterValue (sd::id::crushOn);
    raw.crush = apvts.getRawParameterValue (sd::id::crush);
    raw.reverseOn = apvts.getRawParameterValue (sd::id::reverseOn);
    raw.reverse = apvts.getRawParameterValue (sd::id::reverse);
    raw.infinity = apvts.getRawParameterValue (sd::id::infinity);
    raw.bypass = apvts.getRawParameterValue (sd::id::bypass);
    bypassParam = apvts.getParameter (sd::id::bypass);
    modeParam = apvts.getRawParameterValue (sd::id::mode);
    apvts.state.setProperty ("stateVersion", sd::kStateVersion, nullptr);
    apvts.state.setProperty ("uiLevel", 0, nullptr);
}

bool SpectralDimensionProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in  = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    // mono -> mono, mono -> stereo, stereo -> stereo
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    if (in != juce::AudioChannelSet::mono() && in != juce::AudioChannelSet::stereo())
        return false;
    return in.size() <= out.size();
}

double SpectralDimensionProcessor::getTailLengthSeconds() const
{
    if (param (sd::id::freeze) > 0.5f || param (sd::id::infinity) > 0.5f || param (sd::id::specFreeze) > 0.5f)
        return std::numeric_limits<double>::infinity();
    const int mode = juce::roundToInt (modeParam->load());
    double tail = sd::dsp::ReverbEngine::effectiveDecay (mode, param (sd::id::decay)) + param (sd::id::predelay) * 0.001 + 0.5;
    if (param (sd::id::reverseOn) > 0.5f)
        tail += 2.0 * param (sd::id::reverse);
    return tail;
}

void SpectralDimensionProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    // Every buffer is allocated here: nothing is allocated on the audio thread.
    maxChunk = juce::jmax (32, samplesPerBlock);
    wetL.assign ((size_t) maxChunk, 0.0f);
    wetR.assign ((size_t) maxChunk, 0.0f);
    monoR.assign ((size_t) maxChunk, 0.0f);

    engine.prepare (sampleRate);
    engine.setMode (juce::roundToInt (modeParam->load()));
    fadingOut = fadingIn = false;
    pendingMode = -1;
    fadeSamples = juce::jmax (1, (int) (0.03 * sampleRate));
    fadePos = 0;

    const float mix = param (sd::id::mix);
    outputGain.reset (sampleRate, 0.03);
    outputGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (param (sd::id::output)));
    dryGain.reset (sampleRate, 0.03);
    dryGain.setCurrentAndTargetValue (dryGainFor (mix));
    wetGain.reset (sampleRate, 0.03);
    wetGain.setCurrentAndTargetValue (wetGainFor (mix));
    bypassAmount.reset (sampleRate, 0.02);
    bypassAmount.setCurrentAndTargetValue (param (sd::id::bypass) > 0.5f ? 1.0f : 0.0f);

    inSum = wetSum = 0.0;
    meterCount = 0;
}

int SpectralDimensionProcessor::pullWetSamples (float* dest, int maxSamples)
{
    int start1, size1, start2, size2;
    const int ready = juce::jmin (maxSamples, scopeFifo.getNumReady());
    scopeFifo.prepareToRead (ready, start1, size1, start2, size2);
    std::copy_n (scopeBuffer.data() + start1, size1, dest);
    std::copy_n (scopeBuffer.data() + start2, size2, dest + size1);
    scopeFifo.finishedRead (size1 + size2);
    return size1 + size2;
}

void SpectralDimensionProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int numIn  = getTotalNumInputChannels();
    const int numOut = getTotalNumOutputChannels();
    const int n = buffer.getNumSamples();
    if (n == 0 || numOut == 0 || wetL.empty())
        return;

    // A NaN / Inf sent by the host (or another plugin) would poison the space for ever: replace it with silence.
    for (int ch = 0; ch < juce::jmin (numIn, buffer.getNumChannels()); ++ch)
    {
        auto* d = buffer.getWritePointer (ch);
        for (int i = 0; i < n; ++i)
            if (! std::isfinite (d[i]))
                d[i] = 0.0f;
    }

    // Mono input on a stereo output: the mono signal feeds both sides of the space.
    if (numIn == 1 && numOut == 2)
        buffer.copyFrom (1, 0, buffer, 0, 0, n);

    sd::dsp::Settings s;
    s.size       = raw.size->load();
    s.decay      = raw.decay->load();
    s.preDelayMs = raw.predelay->load();
    s.density    = raw.density->load();
    s.diffusion  = raw.diffusion->load();
    s.width      = raw.width->load();
    s.damping    = raw.damping->load();
    s.modulation = raw.modulation->load();
    s.lowCut     = raw.lowCut->load();
    s.highCut    = raw.highCut->load();

    s.specLowDb  = raw.specLow->load();
    s.specMidDb  = raw.specMid->load();
    s.specHighDb = raw.specHigh->load();
    s.specFreeze = raw.specFreeze->load() > 0.5f;
    s.specShift  = raw.specShift->load();
    s.dynFilter  = raw.dynFilter->load();
    s.specSpread = raw.specSpread->load();

    s.lfoRateHz  = raw.lfoRate->load();
    s.lfoSync    = raw.lfoSync->load() > 0.5f;
    s.lfoNote    = juce::roundToInt (raw.lfoNote->load());
    s.lfoShape   = juce::roundToInt (raw.lfoShape->load());
    s.modSize    = raw.modSize->load();
    s.modDiff    = raw.modDiff->load();
    s.modSpec    = raw.modSpec->load();
    if (auto* head = getPlayHead())
        if (auto pos = head->getPosition())
        {
            if (auto bpm = pos->getBpm()) s.bpm = *bpm;
            if (auto ppq = pos->getPpqPosition()) s.ppq = *ppq;
            s.playing = pos->getIsPlaying();
        }

    s.freeze          = raw.freeze->load() > 0.5f;
    s.infinity        = raw.infinity->load() > 0.5f;
    s.shimmerOn       = raw.shimmerOn->load() > 0.5f;
    s.shimmer         = raw.shimmer->load();
    s.shimmerInterval = juce::roundToInt (raw.shimmerInt->load());
    s.crushOn         = raw.crushOn->load() > 0.5f;
    s.crush           = raw.crush->load();
    s.reverseOn       = raw.reverseOn->load() > 0.5f;
    s.reverseSeconds  = raw.reverse->load();
    engine.setSettings (s);

    const float mix = raw.mix->load();
    dryGain.setTargetValue (dryGainFor (mix));
    wetGain.setTargetValue (wetGainFor (mix));
    outputGain.setTargetValue (juce::Decibels::decibelsToGain (raw.output->load()));
    bypassAmount.setTargetValue (raw.bypass->load() > 0.5f ? 1.0f : 0.0f);

    const int mode = juce::roundToInt (raw.mode->load());
    if (mode != engine.getMode() && ! fadingOut)
    {
        pendingMode = mode;
        fadingOut = true;
        fadingIn = false;
        fadePos = 0;
    }
    else if (fadingOut)
    {
        pendingMode = mode;   // changed again during the fade: go straight to the latest one
    }

    const bool monoOut = numOut == 1;
    auto* left = buffer.getWritePointer (0);
    auto* right = monoOut ? nullptr : buffer.getWritePointer (1);
    for (int start = 0; start < n; start += maxChunk)
    {
        const int len = juce::jmin (maxChunk, n - start);
        if (monoOut)
        {
            std::copy (left + start, left + start + len, monoR.begin());
            processChunk (left + start, monoR.data(), len, true);
        }
        else
        {
            processChunk (left + start, right + start, len, false);
        }
    }

    // Interface data (never blocks: if the interface is not reading, the FIFO is simply full and samples are dropped).
    meterLfo.store (engine.getLfoValue(), std::memory_order_relaxed);
    engine.takeLineEnergy (lineScratch.data());
    for (size_t l = 0; l < lineScratch.size(); ++l)
        meterLines[l].store (lineScratch[l], std::memory_order_relaxed);
    if (meterCount > 0)
    {
        meterIn.store ((float) std::sqrt (inSum / meterCount), std::memory_order_relaxed);
        meterWet.store ((float) std::sqrt (wetSum / meterCount), std::memory_order_relaxed);
    }
    inSum = wetSum = 0.0;
    meterCount = 0;
}

void SpectralDimensionProcessor::processChunk (float* left, float* right, int n, bool monoOut)
{
    int done = 0;
    while (done < n)
    {
        int segment = n - done;
        if (fadingOut)
            segment = juce::jmin (segment, fadeSamples - fadePos);

        engine.process (left + done, right + done, wetL.data(), wetR.data(), segment);

        // Safety net: if the space ever became invalid (it should not), clear it instead of going silent for ever.
        {
            float check = 0.0f;
            for (int i = 0; i < segment; ++i)
                check += wetL[(size_t) i] + wetR[(size_t) i];
            if (! std::isfinite (check))
            {
                engine.reset();
                std::fill_n (wetL.data(), segment, 0.0f);
                std::fill_n (wetR.data(), segment, 0.0f);
            }
        }

        // Meters + spectrum feed: input and wet signal (before the mix), mono sum.
        {
            int start1, size1, start2, size2;
            scopeFifo.prepareToWrite (segment, start1, size1, start2, size2);
            for (int i = 0; i < segment; ++i)
            {
                const float in = 0.5f * (left[done + i] + right[done + i]);
                const float wet = 0.5f * (wetL[(size_t) i] + wetR[(size_t) i]);
                inSum += (double) in * in;
                wetSum += (double) wet * wet;
                if (i < size1)               scopeBuffer[(size_t) (start1 + i)] = wet;
                else if (i < size1 + size2)  scopeBuffer[(size_t) (start2 + i - size1)] = wet;
            }
            scopeFifo.finishedWrite (size1 + size2);
            meterCount += segment;
        }

        for (int i = 0; i < segment; ++i)
        {
            const float dl = left[done + i], dr = right[done + i];

            float fade = 1.0f;
            if (fadingOut || fadingIn)
            {
                const float t = (float) fadePos / (float) fadeSamples;
                fade = fadingOut ? 1.0f - t : t;
                fade *= fade;
                if (fadingIn && ++fadePos >= fadeSamples)
                    fadingIn = false;
                else if (fadingOut)
                    ++fadePos;
            }

            const float dg = dryGain.getNextValue(), wg = wetGain.getNextValue() * fade, og = outputGain.getNextValue();
            float l = (dl * dg + wetL[(size_t) i] * wg) * og;
            float r = (dr * dg + wetR[(size_t) i] * wg) * og;

            const float byp = bypassAmount.getNextValue();
            if (byp > 0.0f)
            {
                l += byp * (dl - l);
                r += byp * (dr - r);
            }

            if (monoOut)
                left[done + i] = 0.5f * (l + r);
            else
            {
                left[done + i] = l;
                right[done + i] = r;
            }
        }
        done += segment;

        // Wet fully faded out: switch the space, then fade back in.
        if (fadingOut && fadePos >= fadeSamples)
        {
            engine.setMode (pendingMode);
            fadingOut = false;
            fadingIn = true;
            fadePos = 0;
        }
    }
}

int SpectralDimensionProcessor::getUiLevel() const
{
    return juce::jlimit (0, 2, (int) apvts.state.getProperty ("uiLevel", 0));
}

void SpectralDimensionProcessor::setUiLevel (int level)
{
    apvts.state.setProperty ("uiLevel", juce::jlimit (0, 2, level), nullptr);
}

void SpectralDimensionProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("stateVersion", sd::kStateVersion, nullptr);
    presets.writeTo (state);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void SpectralDimensionProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    auto state = juce::ValueTree::fromXml (*xml);
    const int savedVersion = (int) state.getProperty ("stateVersion", 1);
    // Future migrations go here: if (savedVersion < 2) { ... convert old values ... }
    juce::ignoreUnused (savedVersion);
    presets.readFrom (state);

    apvts.replaceState (state);
    apvts.state.setProperty ("stateVersion", sd::kStateVersion, nullptr);
    undoManager.clearUndoHistory();
}

juce::AudioProcessorEditor* SpectralDimensionProcessor::createEditor()
{
    return new SpectralDimensionEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SpectralDimensionProcessor();
}
