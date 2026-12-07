// Loads a .vst3 bundle the way a host (FL Studio) does: scan, instantiate, process, open the editor.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>

#include <cstdio>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;

    if (argc < 2)
    {
        std::printf ("usage: SpectralDimensionScan <path to .vst3>\n");
        return 2;
    }

    const juce::String path (argv[1]);
    juce::VST3PluginFormat format;

    std::printf ("file: %s\n", path.toRawUTF8());
    std::printf ("looks like a VST3: %s\n", format.fileMightContainThisPluginType (path) ? "yes" : "no");

    juce::OwnedArray<juce::PluginDescription> found;
    format.findAllTypesForFile (found, path);
    std::printf ("plugins found in it: %d\n", found.size());
    if (found.isEmpty())
        return 1;

    for (auto* d : found)
    {
        std::printf ("  - %s by %s, category \"%s\", %s, ins %d / outs %d\n", d->name.toRawUTF8(), d->manufacturerName.toRawUTF8(),
                     d->category.toRawUTF8(), d->isInstrument ? "instrument" : "effect", d->numInputChannels, d->numOutputChannels);
        std::printf ("    identity: uid %08x, legacy uid %08x (what hosts use to recognise the plugin)\n",
                     (unsigned) d->uniqueId, (unsigned) d->deprecatedUid);
    }

    juce::String error;
    auto instance = format.createInstanceFromDescription (*found[0], 48000.0, 512, error);
    if (instance == nullptr)
    {
        std::printf ("could not create it: %s\n", error.toRawUTF8());
        return 1;
    }
    std::printf ("created: %s, %d parameters\n", instance->getName().toRawUTF8(), instance->getParameters().size());

    instance->setPlayConfigDetails (2, 2, 48000.0, 512);
    instance->prepareToPlay (48000.0, 512);
    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;
    for (int block = 0; block < 100; ++block)
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 512; ++i)
                buffer.setSample (ch, i, 0.3f * std::sin (0.05f * (float) (block * 512 + i)));
        instance->processBlock (buffer, midi);
    }
    std::printf ("processed 100 blocks, last output peak %.3f\n", buffer.getMagnitude (0, 0, 512));

    std::unique_ptr<juce::AudioProcessorEditor> editor (instance->createEditorIfNeeded());
    std::printf ("editor: %s", editor != nullptr ? "opened" : "none");
    if (editor != nullptr)
        std::printf (" (%d x %d)", editor->getWidth(), editor->getHeight());
    std::printf ("\n");

    editor.reset();
    instance->releaseResources();
    std::printf ("OK\n");
    return 0;
}
