#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "LookAndFeel.h"
#include "Visualiser.h"

// Interface: header bar + cards, round knobs. Fixed 960 x 640 layout, scaled as a whole when the window is resized.
// Three levels: EASY (4 knobs + mix), ADVANCED (8 knobs + filters / output), EXPERIMENTAL (everything:
// space, spectral, movement, creative modules).
class SpectralDimensionEditor final : public juce::AudioProcessorEditor,
                                      private juce::Timer
{
public:
    explicit SpectralDimensionEditor (SpectralDimensionProcessor&);
    ~SpectralDimensionEditor() override;

    void paint (juce::Graphics&) override {}
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

    static constexpr int baseWidth = 960, baseHeight = 640;

    // Tests: change the level as a click would, refresh the labels, reach the visualiser.
    void setLevel (int level);
    void refresh() { timerCallback(); }
    sd::ui::Membrane& getMembrane() { return membrane; }
    juce::Component& getContent() { return content; }
    bool isPresetModified() const { return dirty; }

private:
    struct Content final : public juce::Component
    {
        std::function<void (juce::Graphics&)> painter;
        void paint (juce::Graphics& g) override { if (painter) painter (g); }
    };

    struct PresetName final : public juce::Component
    {
        juce::String category, name;
        bool modified = false;
        std::function<void()> onClick;
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override { if (onClick) onClick(); }
        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override { repaint(); }
    };

    // In-window "save preset" panel (no floating window: safer inside hosts).
    struct SaveOverlay final : public juce::Component
    {
        SaveOverlay();
        void paint (juce::Graphics&) override;
        void resized() override;
        void show (const juce::String& suggestedName);
        juce::TextEditor nameEditor;
        juce::TextButton saveButton { "SAVE" }, cancelButton { "CANCEL" };
        std::function<bool (const juce::String&)> onSave;   // false = could not save
        juce::String error, folder;
        void attemptSave();
    };

    void timerCallback() override;
    void paintContent (juce::Graphics&);
    void layoutLevel();
    void showPresetMenu();

    sd::ui::Knob& knob (const char* id);
    sd::ui::Pod& pod (const char* id);
    sd::ui::ChoiceBox& choice (const char* id);

    SpectralDimensionProcessor& proc;
    sd::ui::OrganismLookAndFeel lnf;
    Content content;

    sd::ui::ModeSelector modes;
    sd::ui::LevelTabs levels;
    sd::ui::IconButton undoButton { sd::ui::IconButton::Icon::undo, "Undo" },
                       redoButton { sd::ui::IconButton::Icon::redo, "Redo" },
                       prevButton { sd::ui::IconButton::Icon::previous, "Previous preset" },
                       nextButton { sd::ui::IconButton::Icon::next, "Next preset" },
                       saveButton { sd::ui::IconButton::Icon::save, "Save preset" };
    PresetName presetName;
    sd::ui::Membrane membrane;

    std::vector<std::unique_ptr<sd::ui::Knob>> knobs;
    std::vector<std::unique_ptr<sd::ui::Pod>> pods;
    std::vector<std::unique_ptr<sd::ui::ChoiceBox>> choices;

    SaveOverlay saveOverlay;
    std::unique_ptr<juce::TooltipWindow> tooltips;

    struct Panel { juce::Rectangle<float> area; juce::String title; bool titleOnLeft; };
    std::vector<Panel> panels;   // background cards of the current level, painted behind the controls

    bool dirty = false;
    int seenLoads = -1;
    std::vector<float> lastValues;   // parameter snapshot, to spot changes after a preset was loaded
    bool constructed = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectralDimensionEditor)
};
