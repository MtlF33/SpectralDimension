// Spectral Dimension — interface: anthracite panels, mint + amber accents (from style C "ORGANISME"), clean round
// knobs with a value ring, rounded on/off switches, segmented mode and level selectors.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

namespace sd::ui
{
    namespace colours
    {
        inline const juce::Colour background { 0xff0b0d0b };
        inline const juce::Colour panel      { 0xff171a16 };
        inline const juce::Colour panelLight { 0xff1f241e };
        inline const juce::Colour mint       { 0xff7dffc4 };
        inline const juce::Colour amber      { 0xffffb35c };
        inline const juce::Colour text       { 0xffeafff4 };
        inline const juce::Colour soft       { 0xffc8f0dc };   // labels: used with alpha
    }

    // pointSize = CSS-like em size. style: "Light", "Regular", "Semibold".
    juce::Font uiFont (float pointSize, const char* style = "Regular", float kerning = 0.0f);
    inline float textWidth (const juce::Font& f, const juce::String& t) { return juce::GlyphArrangement::getStringWidth (f, t); }
    void drawSpaced (juce::Graphics&, const juce::String&, juce::Rectangle<float> area, juce::Justification,
                     float pointSize, float kerning = 0.15f, const char* style = "Regular");

    class OrganismLookAndFeel final : public juce::LookAndFeel_V4
    {
    public:
        OrganismLookAndFeel();

        void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float startAngle, float endAngle,
                               juce::Slider&) override;

        void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
        juce::Font getComboBoxFont (juce::ComboBox&) override;
        void positionComboBoxText (juce::ComboBox&, juce::Label&) override;

        void drawPopupMenuBackground (juce::Graphics&, int w, int h) override;
        juce::Font getPopupMenuFont() override;

        void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
        juce::Font getTextButtonFont (juce::TextButton&, int) override;
        juce::Font getAlertWindowMessageFont() override;
        juce::Font getAlertWindowTitleFont() override;
        void drawCornerResizer (juce::Graphics&, int w, int h, bool over, bool dragging) override;
    };

    //==========================================================================
    // Link between a control and a parameter. Real-time safe: the audio thread never calls the interface (no
    // listener, no message posting, no lock); the interface polls the value on its own timer instead.
    class ParamLink
    {
    public:
        explicit ParamLink (juce::RangedAudioParameter& p) : param (p) {}
        float get() const { return param.convertFrom0to1 (param.getValue()); }
        bool changed() { const float v = param.getValue(); if (v == last) return false; last = v; return true; }
        void begin() { if (! inGesture) { param.beginChangeGesture(); inGesture = true; } }
        void set (float value)
        {
            const float n = param.convertTo0to1 (value);
            if (n != param.getValue())
                param.setValueNotifyingHost (n);
        }
        void end() { if (inGesture) { param.endChangeGesture(); inGesture = false; } }
        void setComplete (float value) { begin(); set (value); end(); }
        juce::RangedAudioParameter& param;

    private:
        float last = -1.0f;
        bool inGesture = false;
    };

    // Round knob with its name and value underneath (or, without a name, its value on the right: inline knob).
    class Knob final : public juce::Component
    {
    public:
        Knob (juce::AudioProcessorValueTreeState&, const char* paramId, const juce::String& label, bool warm = false,
              bool showLabel = true);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override { repaint(); }
        void poll();   // interface timer: show the parameter's current value

        static constexpr int textHeight = 30;   // name + value under the knob

        juce::Slider slider;
        const juce::String paramId;

    private:
        ParamLink link;
        juce::String label;
        bool showLabel, updating = false;
    };

    // Capsule on/off switch with a glowing dot (creative modules).
    class Pod final : public juce::Button
    {
    public:
        Pod (juce::AudioProcessorValueTreeState&, const char* paramId, const juce::String& label, bool warm = false);
        void paintButton (juce::Graphics&, bool over, bool down) override;
        void clicked() override;
        void poll();
        const juce::String paramId;

    private:
        ParamLink link;
        bool warm;
    };

    // Small capsule list (LFO note, LFO shape, shimmer interval) with an optional name underneath.
    class ChoiceBox final : public juce::Component
    {
    public:
        ChoiceBox (juce::AudioProcessorValueTreeState&, const char* paramId, const juce::String& label, bool showLabel = true);
        void paint (juce::Graphics&) override;
        void resized() override;
        void poll();
        juce::ComboBox box;
        const juce::String paramId;

    private:
        ParamLink link;
        juce::String label;
        bool showLabel, updating = false;
    };

    // The 6 reverb modes as pills.
    class ModeSelector final : public juce::Component
    {
    public:
        explicit ModeSelector (juce::AudioProcessorValueTreeState&);
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        int getSelected() const { return selected; }
        void poll();

    private:
        int indexAt (juce::Point<float>) const;
        juce::Rectangle<float> pillBounds (int index) const;
        ParamLink link;
        int selected = 0, hover = -1;
    };

    // EASY / ADVANCED / EXPERIMENTAL.
    class LevelTabs final : public juce::Component
    {
    public:
        LevelTabs();
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void setLevel (int);
        int getLevel() const { return level; }
        std::function<void (int)> onChange;

    private:
        juce::Rectangle<float> tabBounds (int index) const;
        int level = 0;
    };

    // Drawn icon buttons: undo, redo, previous, next, save.
    class IconButton final : public juce::Button
    {
    public:
        enum class Icon { undo, redo, previous, next, save };
        IconButton (Icon, const juce::String& tooltip);
        void paintButton (juce::Graphics&, bool over, bool down) override;

    private:
        Icon icon;
    };
}
