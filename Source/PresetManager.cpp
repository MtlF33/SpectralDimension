#include "PresetManager.h"

namespace sd
{
    const juce::StringArray& PresetManager::categories()
    {
        static const juce::StringArray c { "Vocals", "Rap", "Hyperpop", "Synthesizers", "Pads", "Drums", "Sound Design", "Ambient" };
        return c;
    }

    // Modes: 0 ROOM, 1 HALL, 2 PLATE, 3 CLOUD, 4 INFINITE, 5 SPECTRAL.
    // Voicing rule (house sound): low cut high enough to keep the low-mids clean, air on top.
    const std::vector<PresetManager::FactoryPreset>& PresetManager::factoryPresets()
    {
        static const std::vector<FactoryPreset> presets {
            { "Vocals", "Glass Plate", {
                { id::mode, 2.0f }, { id::size, 0.45f }, { id::decay, 1.9f }, { id::predelay, 35.0f }, { id::density, 0.8f },
                { id::diffusion, 0.8f }, { id::width, 1.1f }, { id::damping, 0.3f }, { id::modulation, 0.25f }, { id::mix, 0.22f },
                { id::lowCut, 220.0f }, { id::highCut, 15000.0f }, { id::specMid, -2.0f }, { id::specHigh, 2.0f } } },
            { "Vocals", "Air Hall", {
                { id::mode, 1.0f }, { id::size, 0.6f }, { id::decay, 3.2f }, { id::predelay, 60.0f }, { id::diffusion, 0.75f },
                { id::width, 1.2f }, { id::damping, 0.25f }, { id::mix, 0.2f }, { id::lowCut, 250.0f }, { id::highCut, 17000.0f },
                { id::specMid, -3.0f }, { id::specHigh, 3.0f }, { id::dynFilter, 0.4f } } },

            { "Rap", "Tight Booth", {
                { id::mode, 0.0f }, { id::size, 0.3f }, { id::decay, 0.8f }, { id::predelay, 12.0f }, { id::density, 0.9f },
                { id::diffusion, 0.6f }, { id::width, 0.9f }, { id::damping, 0.45f }, { id::mix, 0.15f },
                { id::lowCut, 300.0f }, { id::highCut, 12000.0f } } },
            { "Rap", "Dark Throw", {
                { id::mode, 1.0f }, { id::size, 0.5f }, { id::decay, 2.2f }, { id::predelay, 90.0f }, { id::damping, 0.55f },
                { id::mix, 0.18f }, { id::lowCut, 280.0f }, { id::highCut, 9000.0f }, { id::dynFilter, -0.5f } } },

            { "Hyperpop", "Shimmer Sky", {
                { id::mode, 3.0f }, { id::size, 0.7f }, { id::decay, 5.0f }, { id::predelay, 30.0f }, { id::width, 1.4f },
                { id::modulation, 0.5f }, { id::mix, 0.3f }, { id::lowCut, 300.0f }, { id::specHigh, 4.0f },
                { id::shimmerOn, 1.0f }, { id::shimmer, 0.45f }, { id::shimmerInt, 0.0f } } },
            { "Hyperpop", "Crushed Glitter", {
                { id::mode, 2.0f }, { id::size, 0.4f }, { id::decay, 2.5f }, { id::mix, 0.28f }, { id::lowCut, 250.0f },
                { id::crushOn, 1.0f }, { id::crush, 0.5f }, { id::shimmerOn, 1.0f }, { id::shimmer, 0.3f }, { id::shimmerInt, 2.0f },
                { id::lfoSync, 1.0f }, { id::lfoNote, 9.0f }, { id::modSpec, 0.4f } } },

            { "Synthesizers", "Wide Hall", {
                { id::mode, 1.0f }, { id::size, 0.7f }, { id::decay, 4.0f }, { id::predelay, 25.0f }, { id::width, 1.5f },
                { id::modulation, 0.45f }, { id::mix, 0.3f }, { id::lowCut, 150.0f } } },
            { "Synthesizers", "Spectral Smear", {
                { id::mode, 5.0f }, { id::size, 0.6f }, { id::decay, 4.5f }, { id::specSpread, 0.5f }, { id::modSpec, 0.3f },
                { id::mix, 0.35f }, { id::lowCut, 180.0f } } },

            { "Pads", "Endless Cloud", {
                { id::mode, 3.0f }, { id::size, 0.85f }, { id::decay, 12.0f }, { id::predelay, 40.0f }, { id::density, 0.9f },
                { id::diffusion, 0.9f }, { id::modulation, 0.6f }, { id::width, 1.3f }, { id::mix, 0.45f }, { id::lowCut, 200.0f },
                { id::modSize, 0.2f }, { id::lfoRate, 0.08f } } },
            { "Pads", "Frozen Halo", {
                { id::mode, 4.0f }, { id::size, 0.8f }, { id::decay, 20.0f }, { id::predelay, 20.0f }, { id::modulation, 0.5f },
                { id::mix, 0.4f }, { id::lowCut, 220.0f }, { id::specHigh, 2.0f },
                { id::shimmerOn, 1.0f }, { id::shimmer, 0.25f }, { id::shimmerInt, 0.0f } } },

            { "Drums", "Bright Room", {
                { id::mode, 0.0f }, { id::size, 0.35f }, { id::decay, 1.0f }, { id::predelay, 5.0f }, { id::density, 0.85f },
                { id::diffusion, 0.7f }, { id::mix, 0.18f }, { id::lowCut, 200.0f }, { id::highCut, 14000.0f }, { id::specHigh, 2.0f } } },
            { "Drums", "Reverse Snare", {
                { id::mode, 2.0f }, { id::size, 0.5f }, { id::decay, 2.0f }, { id::mix, 0.3f }, { id::lowCut, 250.0f },
                { id::reverseOn, 1.0f }, { id::reverse, 0.5f } } },

            { "Sound Design", "Reverse Dimension", {
                { id::mode, 5.0f }, { id::size, 0.7f }, { id::decay, 6.0f }, { id::specShift, 7.0f }, { id::mix, 0.5f },
                { id::lowCut, 200.0f }, { id::reverseOn, 1.0f }, { id::reverse, 1.5f } } },
            { "Sound Design", "Pitch Fall", {
                { id::mode, 5.0f }, { id::size, 0.6f }, { id::decay, 5.0f }, { id::specShift, -12.0f }, { id::mix, 0.45f },
                { id::lowCut, 150.0f }, { id::shimmerOn, 1.0f }, { id::shimmer, 0.35f }, { id::shimmerInt, 4.0f },
                { id::crushOn, 1.0f }, { id::crush, 0.3f } } },

            { "Ambient", "Infinite Drift", {
                { id::mode, 4.0f }, { id::size, 0.9f }, { id::decay, 30.0f }, { id::predelay, 50.0f }, { id::modulation, 0.7f },
                { id::mix, 0.5f }, { id::lowCut, 200.0f }, { id::modSize, 0.3f }, { id::modDiff, 0.3f }, { id::lfoRate, 0.05f } } },
            { "Ambient", "Spectral Ocean", {
                { id::mode, 5.0f }, { id::size, 0.9f }, { id::decay, 15.0f }, { id::specSpread, 0.7f }, { id::modSpec, 0.4f },
                { id::lfoShape, 2.0f }, { id::lfoRate, 0.1f }, { id::mix, 0.5f }, { id::lowCut, 180.0f }, { id::specHigh, 3.0f } } },
        };
        return presets;
    }

    PresetManager::PresetManager (juce::AudioProcessorValueTreeState& state, juce::UndoManager& undo)
        : apvts (state), undoManager (undo)
    {
        folder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                     .getChildFile ("Spectral Dimension").getChildFile ("Presets");
    }

    void PresetManager::resetToDefaults()
    {
        for (auto* p : apvts.processor.getParameters())
        {
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p); r != nullptr && r->getParameterID() == id::bypass)
                continue;   // a preset never switches the plugin on or off
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->getDefaultValue());
            p->endChangeGesture();
        }
    }

    void PresetManager::setValue (const juce::String& paramId, float value)
    {
        if (paramId == id::bypass)
            return;
        if (auto* p = apvts.getParameter (paramId))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 (value));
            p->endChangeGesture();
        }
        else
        {
            jassertfalse;   // typo in a factory preset
        }
    }

    void PresetManager::loaded (const juce::String& name, const juce::File& file, int factory)
    {
        currentName = name;
        currentFile = file;
        currentFactory = factory;
        ++loads;
    }

    void PresetManager::loadInit()
    {
        undoManager.beginNewTransaction ("Init");
        resetToDefaults();
        loaded ("Init", {}, -1);
    }

    void PresetManager::loadFactory (int index)
    {
        const auto& presets = factoryPresets();
        if (! juce::isPositiveAndBelow (index, (int) presets.size()))
            return;
        const auto& f = presets[(size_t) index];
        undoManager.beginNewTransaction (f.name);
        resetToDefaults();
        for (const auto& [paramId, value] : f.values)
            setValue (paramId, value);
        loaded (f.name, {}, index);
    }

    juce::File PresetManager::fileFor (const juce::String& name) const
    {
        return folder.getChildFile (juce::File::createLegalFileName (name.trim()) + extension);
    }

    juce::Array<juce::File> PresetManager::getUserPresets() const
    {
        auto files = folder.findChildFiles (juce::File::findFiles, false, juce::String ("*") + extension);
        std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
        {
            return a.getFileNameWithoutExtension().compareIgnoreCase (b.getFileNameWithoutExtension()) < 0;
        });
        return files;
    }

    bool PresetManager::saveUser (const juce::String& name)
    {
        const auto trimmed = name.trim();
        if (juce::File::createLegalFileName (trimmed).isEmpty())
            return false;
        if (! folder.isDirectory() && ! folder.createDirectory().wasOk())
            return false;

        auto state = apvts.copyState();
        state.setProperty ("presetName", trimmed, nullptr);
        state.setProperty ("stateVersion", kStateVersion, nullptr);
        state.removeProperty ("presetFile", nullptr);
        state.removeProperty ("uiLevel", nullptr);
        state.removeProperty ("uiWidth", nullptr);
        auto xml = state.createXml();
        const auto file = fileFor (trimmed);
        if (xml == nullptr || ! xml->writeTo (file))
            return false;

        loaded (trimmed, file, -1);
        return true;
    }

    bool PresetManager::loadUser (const juce::File& file)
    {
        auto xml = juce::XmlDocument::parse (file);
        if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
            return false;

        undoManager.beginNewTransaction (file.getFileNameWithoutExtension());
        resetToDefaults();   // settings missing from an older preset come back to their defaults
        const auto saved = juce::ValueTree::fromXml (*xml);
        // Future migrations: read saved.getProperty ("stateVersion") here.
        for (const auto& child : saved)
        {
            const auto paramId = child.getProperty ("id").toString();
            if (paramId.isNotEmpty() && paramId != id::bypass && apvts.getParameter (paramId) != nullptr)
                setValue (paramId, (float) child.getProperty ("value"));
        }
        loaded (xml->getStringAttribute ("presetName", file.getFileNameWithoutExtension()), file, -1);
        return true;
    }

    bool PresetManager::deleteUser (const juce::File& file)
    {
        if (! file.existsAsFile() || ! file.deleteFile())
            return false;
        if (file == currentFile)
            loaded ("Untitled", {}, -1);
        return true;
    }

    bool PresetManager::openFolder() const
    {
        if (! folder.isDirectory())
            folder.createDirectory();
        return folder.startAsProcess();
    }

    void PresetManager::step (int delta)
    {
        // Order: Init, factory 0..15, user presets.
        const auto users = getUserPresets();
        const int numFactory = (int) factoryPresets().size();
        const int total = 1 + numFactory + users.size();

        int position = 0;
        if (currentFactory >= 0)
            position = 1 + currentFactory;
        else if (currentFile != juce::File())
            if (const int u = users.indexOf (currentFile); u >= 0)
                position = 1 + numFactory + u;

        position = ((position + delta) % total + total) % total;
        if (position == 0)
            loadInit();
        else if (position <= numFactory)
            loadFactory (position - 1);
        else
            loadUser (users[position - 1 - numFactory]);
    }

    void PresetManager::writeTo (juce::ValueTree& state) const
    {
        state.setProperty ("presetName", currentName, nullptr);
        state.setProperty ("presetFile", currentFile.getFullPathName(), nullptr);
        state.setProperty ("presetFactory", currentFactory, nullptr);
    }

    void PresetManager::readFrom (juce::ValueTree& state)
    {
        currentName = state.getProperty ("presetName", "Init").toString();
        const auto path = state.getProperty ("presetFile", "").toString();
        currentFile = juce::File::isAbsolutePath (path) ? juce::File (path) : juce::File();
        currentFactory = (int) state.getProperty ("presetFactory", -1);
        state.removeProperty ("presetName", nullptr);
        state.removeProperty ("presetFile", nullptr);
        state.removeProperty ("presetFactory", nullptr);
        ++loads;
    }
}
