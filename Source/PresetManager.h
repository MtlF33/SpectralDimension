// Spectral Dimension — presets: 16 factory presets (2 per category) + user presets saved as files.
// Every call happens on the message thread. Loading goes through the parameters (undo + host automation stay in sync).
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Parameters.h"

namespace sd
{
    class PresetManager
    {
    public:
        struct FactoryPreset
        {
            const char* category;
            const char* name;
            std::vector<std::pair<juce::String, float>> values;   // anything not listed stays at its default
        };
        static const std::vector<FactoryPreset>& factoryPresets();
        static const juce::StringArray& categories();

        static constexpr const char* extension = ".sdpreset";

        PresetManager (juce::AudioProcessorValueTreeState& state, juce::UndoManager& undo);

        void loadInit();
        void loadFactory (int index);
        bool saveUser (const juce::String& name);       // creates or replaces "<name>.sdpreset"
        bool loadUser (const juce::File& file);
        bool deleteUser (const juce::File& file);
        juce::Array<juce::File> getUserPresets() const; // sorted by name
        juce::File fileFor (const juce::String& name) const;
        juce::File getFolder() const { return folder; }
        void setFolder (const juce::File& f) { folder = f; }   // tests
        bool openFolder() const;

        // Previous / next through Init + factory + user presets.
        void step (int delta);

        juce::String getCurrentName() const { return currentName; }
        juce::File getCurrentFile() const { return currentFile; }
        int getCurrentFactory() const { return currentFactory; }
        std::atomic<int> loads { 0 };   // goes up on every load (the interface uses it to clear the "modified" mark)

        // Session save / restore of the preset name.
        void writeTo (juce::ValueTree& state) const;
        void readFrom (juce::ValueTree& state);   // also removes the properties from the tree

    private:
        void resetToDefaults();
        void setValue (const juce::String& id, float value);
        void loaded (const juce::String& name, const juce::File& file, int factory);

        juce::AudioProcessorValueTreeState& apvts;
        juce::UndoManager& undoManager;
        juce::File folder, currentFile;
        juce::String currentName { "Init" };
        int currentFactory = -1;
    };
}
