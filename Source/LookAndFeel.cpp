#include "LookAndFeel.h"
#include "Parameters.h"

namespace sd::ui
{
    juce::Font uiFont (float pointSize, const char* style, float kerning)
    {
       #if JUCE_WINDOWS
        const char* family = "Segoe UI";
       #elif JUCE_MAC
        const char* family = "Helvetica Neue";
        if (juce::String (style) == "Semibold")
            style = "Medium";   // Helvetica Neue has no Semibold
       #else
        const char* family = "Sans";
       #endif
        juce::Font f (juce::FontOptions (family, style, 12.0f).withPointHeight (pointSize));
        return kerning != 0.0f ? f.withExtraKerningFactor (kerning) : f;
    }

    void drawSpaced (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area, juce::Justification j,
                     float pointSize, float kerning, const char* style)
    {
        g.setFont (uiFont (pointSize, style, kerning));
        g.drawText (text, area, j, false);
    }

    namespace
    {
        juce::Point<float> onCircle (juce::Point<float> c, float r, float angle)
        {
            return { c.x + r * std::sin (angle), c.y - r * std::cos (angle) };
        }
        constexpr float corner = 6.0f;   // one corner radius for every box, button and field
    }

    //==========================================================================
    OrganismLookAndFeel::OrganismLookAndFeel()
    {
        using namespace colours;
        setColour (juce::PopupMenu::backgroundColourId, panel);
        setColour (juce::PopupMenu::textColourId, text.withAlpha (0.85f));
        setColour (juce::PopupMenu::headerTextColourId, mint.withAlpha (0.7f));
        setColour (juce::PopupMenu::highlightedBackgroundColourId, mint.withAlpha (0.16f));
        setColour (juce::PopupMenu::highlightedTextColourId, mint);
        setColour (juce::ComboBox::textColourId, text.withAlpha (0.85f));
        setColour (juce::ComboBox::backgroundColourId, juce::Colours::transparentBlack);
        setColour (juce::ComboBox::outlineColourId, mint.withAlpha (0.15f));
        setColour (juce::ComboBox::arrowColourId, mint.withAlpha (0.6f));
        setColour (juce::AlertWindow::backgroundColourId, panel);
        setColour (juce::AlertWindow::textColourId, text);
        setColour (juce::AlertWindow::outlineColourId, mint.withAlpha (0.3f));
        setColour (juce::TextEditor::backgroundColourId, background);
        setColour (juce::TextEditor::textColourId, text);
        setColour (juce::TextEditor::outlineColourId, mint.withAlpha (0.25f));
        setColour (juce::TextEditor::focusedOutlineColourId, mint.withAlpha (0.6f));
        setColour (juce::TextEditor::highlightColourId, mint.withAlpha (0.25f));
        setColour (juce::CaretComponent::caretColourId, mint);
        setColour (juce::TextButton::buttonColourId, panelLight);
        setColour (juce::TextButton::textColourOffId, mint);
        setColour (juce::TextButton::textColourOnId, mint);
        setColour (juce::TooltipWindow::backgroundColourId, panel);
        setColour (juce::TooltipWindow::textColourId, text);
        setColour (juce::TooltipWindow::outlineColourId, mint.withAlpha (0.25f));
    }

    void OrganismLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                                float startAngle, float endAngle, juce::Slider& slider)
    {
        using namespace colours;
        const bool warm = (bool) slider.getProperties().getWithDefault ("warm", false);
        const auto accent = warm ? amber : mint;
        const bool hot = slider.isMouseOverOrDragging();

        // Always a true circle, whatever the shape of the area.
        const float size = (float) juce::jmin (w, h);
        const juce::Point<float> c ((float) x + (float) w * 0.5f, (float) y + (float) h * 0.5f);
        const float stroke = juce::jlimit (2.0f, 4.0f, size * 0.045f);
        const float ring = size * 0.5f - stroke;               // value ring radius
        const float cap = ring - stroke * 2.4f;                // knob body radius
        const auto rounded = juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

        // Track
        juce::Path track;
        track.addCentredArc (c.x, c.y, ring, ring, 0.0f, startAngle, endAngle, true);
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.strokePath (track, rounded);

        // Value arc. Bipolar controls (EQ gains, shift, dynamic filter, output) light up from their neutral point.
        const float angle = startAngle + pos * (endAngle - startAngle);
        const float origin = (float) slider.getProperties().getWithDefault ("origin", 0.0);
        const float fromAngle = startAngle + origin * (endAngle - startAngle);
        if (std::abs (pos - origin) > 0.002f)
        {
            juce::Path arc;
            arc.addCentredArc (c.x, c.y, ring, ring, 0.0f, juce::jmin (fromAngle, angle), juce::jmax (fromAngle, angle), true);
            g.setColour (accent.withAlpha (0.16f));
            g.strokePath (arc, juce::PathStrokeType (stroke * 2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (accent);
            g.strokePath (arc, rounded);
        }
        if (origin > 0.0f)
        {
            g.setColour (soft.withAlpha (0.4f));
            g.fillEllipse (juce::Rectangle<float> (2.5f, 2.5f).withCentre (onCircle (c, ring + stroke * 1.8f, fromAngle)));
        }

        // Body: flat disc, light from above, thin rim
        const auto body = juce::Rectangle<float> (cap * 2.0f, cap * 2.0f).withCentre (c);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff252b24), c.x, c.y - cap, juce::Colour (0xff161a15), c.x, c.y + cap, false));
        g.fillEllipse (body);
        g.setColour (juce::Colours::white.withAlpha (hot ? 0.14f : 0.08f));
        g.drawEllipse (body.reduced (0.5f), 1.0f);

        // Pointer
        juce::Path pointer;
        pointer.startNewSubPath (onCircle (c, cap * 0.38f, angle));
        pointer.lineTo (onCircle (c, cap * 0.8f, angle));
        g.setColour (text.withAlpha (hot ? 1.0f : 0.85f));
        g.strokePath (pointer, juce::PathStrokeType (juce::jlimit (1.5f, 2.5f, size * 0.025f), juce::PathStrokeType::curved,
                                                     juce::PathStrokeType::rounded));
    }

    void OrganismLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
    {
        using namespace colours;
        const auto r = juce::Rectangle<float> ((float) w, (float) h).reduced (0.5f);
        const bool hot = box.isMouseOver (true);
        g.setColour (juce::Colours::white.withAlpha (hot ? 0.06f : 0.035f));
        g.fillRoundedRectangle (r, corner);
        g.setColour (juce::Colours::white.withAlpha (hot ? 0.16f : 0.08f));
        g.drawRoundedRectangle (r, corner, 1.0f);

        juce::Path arrow;
        const float ax = r.getRight() - r.getHeight() * 0.55f, ay = r.getCentreY();
        arrow.startNewSubPath (ax - 3.0f, ay - 1.5f);
        arrow.lineTo (ax, ay + 1.5f);
        arrow.lineTo (ax + 3.0f, ay - 1.5f);
        g.setColour (mint.withAlpha (0.6f));
        g.strokePath (arrow, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    juce::Font OrganismLookAndFeel::getComboBoxFont (juce::ComboBox& box)
    {
        return uiFont (juce::jlimit (9.0f, 11.0f, (float) box.getHeight() * 0.42f), "Regular", 0.05f);
    }

    void OrganismLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
    {
        label.setBounds (box.getLocalBounds().withTrimmedRight (box.getHeight() / 2).withTrimmedLeft (box.getHeight() / 4));
        label.setFont (getComboBoxFont (box));
        label.setJustificationType (juce::Justification::centred);
    }

    void OrganismLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int w, int h)
    {
        g.fillAll (colours::panel);
        g.setColour (colours::mint.withAlpha (0.2f));
        g.drawRect (0, 0, w, h, 1);
    }

    juce::Font OrganismLookAndFeel::getPopupMenuFont() { return uiFont (11.0f); }

    void OrganismLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
    {
        const auto r = b.getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (colours::mint.withAlpha (down ? 0.25f : over ? 0.16f : 0.08f));
        g.fillRoundedRectangle (r, corner);
        g.setColour (colours::mint.withAlpha (0.35f));
        g.drawRoundedRectangle (r, corner, 1.0f);
    }

    juce::Font OrganismLookAndFeel::getTextButtonFont (juce::TextButton&, int) { return uiFont (11.0f, "Semibold", 0.1f); }
    juce::Font OrganismLookAndFeel::getAlertWindowMessageFont() { return uiFont (11.0f); }
    juce::Font OrganismLookAndFeel::getAlertWindowTitleFont() { return uiFont (13.0f, "Semibold", 0.1f); }

    void OrganismLookAndFeel::drawCornerResizer (juce::Graphics& g, int w, int h, bool over, bool dragging)
    {
        g.setColour (colours::mint.withAlpha (over || dragging ? 0.5f : 0.18f));
        for (float i = 0.3f; i < 1.0f; i += 0.3f)
            g.drawLine ((float) w * i, (float) h, (float) w, (float) h * i, 1.0f);
    }

    //==========================================================================
    Knob::Knob (juce::AudioProcessorValueTreeState& apvts, const char* id, const juce::String& name, bool warm, bool withLabel)
        : paramId (id), link (*apvts.getParameter (id)), label (name), showLabel (withLabel)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
        slider.setMouseDragSensitivity (220);
        slider.getProperties().set ("warm", warm);
        slider.setTitle (name);
        addAndMakeVisible (slider);

        // Same value mapping as the parameter (skew, snapping), value text from the parameter.
        auto& param = link.param;
        auto range = param.getNormalisableRange();
        auto from01 = [range] (double s, double e, double v) mutable { range.start = (float) s; range.end = (float) e; return (double) range.convertFrom0to1 ((float) v); };
        auto to01   = [range] (double s, double e, double v) mutable { range.start = (float) s; range.end = (float) e; return (double) range.convertTo0to1 ((float) v); };
        auto snap   = [range] (double s, double e, double v) mutable { range.start = (float) s; range.end = (float) e; return (double) range.snapToLegalValue ((float) v); };
        juce::NormalisableRange<double> sliderRange ((double) range.start, (double) range.end, from01, to01, snap);
        sliderRange.interval = range.interval;
        sliderRange.skew = range.skew;
        sliderRange.symmetricSkew = range.symmetricSkew;
        slider.setNormalisableRange (sliderRange);
        slider.textFromValueFunction = [&param] (double v) { return param.getText (param.convertTo0to1 ((float) v), 0); };
        slider.valueFromTextFunction = [&param] (const juce::String& t) { return (double) param.convertFrom0to1 (param.getValueForText (t)); };
        slider.onDragStart = [this] { link.begin(); };
        slider.onDragEnd = [this] { link.end(); };
        slider.onValueChange = [this] { if (! updating) link.set ((float) slider.getValue()); repaint(); };
        slider.addMouseListener (this, false);   // light the name up while the knob is touched
        poll();

        if (auto* p = apvts.getParameter (id))
        {
            slider.setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
            const juce::String pid (id);
            if (pid == sd::id::specLow || pid == sd::id::specMid || pid == sd::id::specHigh || pid == sd::id::specShift
                || pid == sd::id::dynFilter || pid == sd::id::output)
                slider.getProperties().set ("origin", p->getDefaultValue());
        }
    }

    void Knob::poll()
    {
        if (! link.changed())
            return;
        const juce::ScopedValueSetter<bool> svs (updating, true);
        slider.setValue (link.get(), juce::dontSendNotification);
        repaint();
    }

    void Knob::resized()
    {
        auto r = getLocalBounds();
        if (showLabel)
        {
            // Square knob area sitting right on top of its name and value
            r.removeFromBottom (textHeight);
            const int d = juce::jmin (r.getWidth(), r.getHeight());
            slider.setBounds (r.getCentreX() - d / 2, r.getBottom() - d, d, d);
        }
        else
        {
            // Inline: small knob on the left, value on its right
            slider.setBounds (r.removeFromLeft (r.getHeight()));
        }
    }

    void Knob::paint (juce::Graphics& g)
    {
        using namespace colours;
        const bool hot = slider.isMouseOverOrDragging();
        const auto value = slider.getTextFromValue (slider.getValue());
        if (showLabel)
        {
            auto t = getLocalBounds().removeFromBottom (textHeight);
            g.setColour (soft.withAlpha (hot ? 0.9f : 0.55f));
            g.setFont (uiFont (8.0f, "Semibold", 0.18f));
            g.drawFittedText (label, t.removeFromTop (textHeight / 2).withTrimmedTop (3), juce::Justification::centred, 1, 0.7f);
            g.setColour (text.withAlpha (hot ? 1.0f : 0.8f));
            g.setFont (uiFont (9.0f));
            g.drawFittedText (value, t, juce::Justification::centredTop, 1, 0.7f);
        }
        else
        {
            g.setColour (text.withAlpha (hot ? 1.0f : 0.8f));
            g.setFont (uiFont (9.0f));
            g.drawFittedText (value, getLocalBounds().withTrimmedLeft (slider.getRight() + 6), juce::Justification::centredLeft, 1, 0.7f);
        }
    }

    //==========================================================================
    Pod::Pod (juce::AudioProcessorValueTreeState& apvts, const char* id, const juce::String& name, bool isWarm)
        : juce::Button (name), paramId (id), link (*apvts.getParameter (id)), warm (isWarm)
    {
        setClickingTogglesState (true);
        poll();
    }

    void Pod::clicked() { link.setComplete (getToggleState() ? 1.0f : 0.0f); }

    void Pod::poll()
    {
        if (link.changed())
            setToggleState (link.get() > 0.5f, juce::dontSendNotification);
    }

    void Pod::paintButton (juce::Graphics& g, bool over, bool)
    {
        using namespace colours;
        const bool on = getToggleState();
        const auto accent = warm ? amber : mint;
        const auto r = getLocalBounds().toFloat().reduced (0.5f);

        g.setColour (on ? accent.withAlpha (0.13f) : juce::Colours::white.withAlpha (over ? 0.06f : 0.035f));
        g.fillRoundedRectangle (r, corner);
        g.setColour (on ? accent.withAlpha (0.5f) : juce::Colours::white.withAlpha (over ? 0.16f : 0.08f));
        g.drawRoundedRectangle (r, corner, 1.0f);

        // Round status light
        const juce::Point<float> dot (r.getX() + 15.0f, r.getCentreY());
        if (on)
        {
            g.setColour (accent.withAlpha (0.22f));
            g.fillEllipse (juce::Rectangle<float> (13.0f, 13.0f).withCentre (dot));
        }
        g.setColour (on ? accent : juce::Colours::white.withAlpha (0.18f));
        g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (dot));

        g.setColour (on ? accent : soft.withAlpha (over ? 0.8f : 0.55f));
        drawSpaced (g, getButtonText(), r.withTrimmedLeft (28.0f).withTrimmedRight (6.0f), juce::Justification::centredLeft,
                    8.5f, 0.16f, "Semibold");
    }

    //==========================================================================
    ChoiceBox::ChoiceBox (juce::AudioProcessorValueTreeState& apvts, const char* id, const juce::String& name, bool withLabel)
        : paramId (id), link (*apvts.getParameter (id)), label (name), showLabel (withLabel)
    {
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (apvts.getParameter (id)))
            box.addItemList (choice->choices, 1);
        box.setTitle (name);
        addAndMakeVisible (box);
        box.onChange = [this] { if (! updating && box.getSelectedItemIndex() >= 0) link.setComplete ((float) box.getSelectedItemIndex()); };
        poll();
    }

    void ChoiceBox::poll()
    {
        if (! link.changed())
            return;
        const juce::ScopedValueSetter<bool> svs (updating, true);
        box.setSelectedItemIndex (juce::roundToInt (link.get()), juce::dontSendNotification);
    }

    void ChoiceBox::resized()
    {
        auto r = getLocalBounds();
        if (showLabel)
            r.removeFromBottom (16);
        box.setBounds (r.withSizeKeepingCentre (r.getWidth(), juce::jmin (r.getHeight(), 24)));
    }

    void ChoiceBox::paint (juce::Graphics& g)
    {
        if (! showLabel)
            return;
        g.setColour (colours::soft.withAlpha (0.55f));
        g.setFont (uiFont (8.0f, "Semibold", 0.18f));
        g.drawFittedText (label, getLocalBounds().removeFromBottom (16).withTrimmedTop (3), juce::Justification::centred, 1, 0.7f);
    }

    //==========================================================================
    ModeSelector::ModeSelector (juce::AudioProcessorValueTreeState& apvts)
        : link (*apvts.getParameter (sd::id::mode))
    {
        poll();
        setTitle ("Reverb mode");
    }

    void ModeSelector::poll()
    {
        if (! link.changed())
            return;
        selected = juce::roundToInt (link.get());
        repaint();
    }

    juce::Rectangle<float> ModeSelector::pillBounds (int index) const
    {
        const float w = (float) getWidth() / (float) sd::modeNames.size();
        return { (float) index * w, 0.0f, w, (float) getHeight() };
    }

    namespace
    {
        // One rounded strip split into equal or proportional segments; the chosen one is lit.
        void drawSegments (juce::Graphics& g, juce::Rectangle<float> all, const std::function<juce::Rectangle<float> (int)>& seg,
                           int count, int selected, int hover, const std::function<juce::String (int)>& name, float pointSize)
        {
            using namespace colours;
            const auto outer = all.reduced (0.5f);
            g.setColour (juce::Colours::white.withAlpha (0.035f));
            g.fillRoundedRectangle (outer, corner);
            g.setColour (juce::Colours::white.withAlpha (0.08f));
            g.drawRoundedRectangle (outer, corner, 1.0f);

            for (int i = 0; i < count; ++i)
            {
                const auto r = seg (i);
                const bool on = i == selected, over = i == hover;
                if (i > 0 && i != selected && i - 1 != selected)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.07f));
                    g.drawVerticalLine ((int) std::round (r.getX()), r.getY() + 7.0f, r.getBottom() - 7.0f);
                }
                if (on)
                {
                    const auto lit = r.reduced (2.5f);
                    g.setColour (mint.withAlpha (0.15f));
                    g.fillRoundedRectangle (lit, corner - 2.0f);
                    g.setColour (mint.withAlpha (0.5f));
                    g.drawRoundedRectangle (lit, corner - 2.0f, 1.0f);
                }
                else if (over)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.04f));
                    g.fillRoundedRectangle (r.reduced (2.5f), corner - 2.0f);
                }
                g.setColour (on ? mint : soft.withAlpha (over ? 0.8f : 0.5f));
                drawSpaced (g, name (i), r, juce::Justification::centred, pointSize, 0.15f, "Semibold");
            }
        }
    }

    int ModeSelector::indexAt (juce::Point<float> p) const
    {
        for (int i = 0; i < sd::modeNames.size(); ++i)
            if (pillBounds (i).contains (p))
                return i;
        return -1;
    }

    void ModeSelector::paint (juce::Graphics& g)
    {
        drawSegments (g, getLocalBounds().toFloat(), [this] (int i) { return pillBounds (i); }, sd::modeNames.size(), selected, hover,
                      [] (int i) { return sd::modeNames[i]; }, 9.0f);
    }

    void ModeSelector::mouseDown (const juce::MouseEvent& e)
    {
        if (const int i = indexAt (e.position); i >= 0 && i != selected)
        {
            link.setComplete ((float) i);
            poll();
        }
    }

    void ModeSelector::mouseMove (const juce::MouseEvent& e)
    {
        if (const int i = indexAt (e.position); i != hover)
        {
            hover = i;
            repaint();
        }
    }

    void ModeSelector::mouseExit (const juce::MouseEvent&)
    {
        hover = -1;
        repaint();
    }

    //==========================================================================
    namespace { const char* levelNames[] = { "EASY", "ADVANCED", "EXPERIMENTAL" }; }

    LevelTabs::LevelTabs() { setTitle ("Interface level"); }

    juce::Rectangle<float> LevelTabs::tabBounds (int index) const
    {
        // Segment width follows the length of its name.
        float w[3], total = 0.0f;
        for (int i = 0; i < 3; ++i)
            total += (w[i] = textWidth (uiFont (8.0f, "Semibold", 0.15f), levelNames[i]) + 22.0f);
        float x = 0.0f;
        for (int i = 0; i < index; ++i)
            x += w[i] / total * (float) getWidth();
        return { x, 0.0f, w[index] / total * (float) getWidth(), (float) getHeight() };
    }

    void LevelTabs::paint (juce::Graphics& g)
    {
        drawSegments (g, getLocalBounds().toFloat(), [this] (int i) { return tabBounds (i); }, 3, level, -1,
                      [] (int i) { return juce::String (levelNames[i]); }, 8.0f);
    }

    void LevelTabs::mouseDown (const juce::MouseEvent& e)
    {
        for (int i = 0; i < 3; ++i)
            if (tabBounds (i).contains (e.position) && i != level)
            {
                setLevel (i);
                if (onChange)
                    onChange (i);
            }
    }

    void LevelTabs::setLevel (int newLevel)
    {
        level = juce::jlimit (0, 2, newLevel);
        repaint();
    }

    //==========================================================================
    IconButton::IconButton (Icon i, const juce::String& tip) : juce::Button (tip), icon (i)
    {
        setTooltip (tip);
    }

    void IconButton::paintButton (juce::Graphics& g, bool over, bool down)
    {
        using namespace colours;
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        const bool enabled = isEnabled();
        g.setColour (juce::Colours::white.withAlpha (enabled && over ? (down ? 0.09f : 0.06f) : 0.035f));
        g.fillRoundedRectangle (r, corner);
        g.setColour (juce::Colours::white.withAlpha (enabled && over ? 0.18f : 0.08f));
        g.drawRoundedRectangle (r, corner, 1.0f);

        const auto c = r.getCentre();
        const float s = r.getHeight() * 0.22f;
        juce::Path p;
        switch (icon)
        {
            case Icon::undo:
            case Icon::redo:
            {
                const float dir = icon == Icon::undo ? 1.0f : -1.0f;
                p.addCentredArc (c.x, c.y + s * 0.2f, s, s, 0.0f, -dir * 2.3f, dir * 0.9f, true);
                const auto end = juce::Point<float> (c.x + s * std::sin (-dir * 2.3f), c.y + s * 0.2f - s * std::cos (-dir * 2.3f));
                p.startNewSubPath (end.translated (dir * s * 0.75f, -s * 0.05f));
                p.lineTo (end);
                p.lineTo (end.translated (dir * s * 0.15f, -s * 0.75f));
                break;
            }
            case Icon::previous:
            case Icon::next:
            {
                const float dir = icon == Icon::previous ? -1.0f : 1.0f;
                p.startNewSubPath (c.x - dir * s * 0.4f, c.y - s * 0.8f);
                p.lineTo (c.x + dir * s * 0.4f, c.y);
                p.lineTo (c.x - dir * s * 0.4f, c.y + s * 0.8f);
                break;
            }
            case Icon::save:
                p.startNewSubPath (c.x, c.y - s * 0.9f);
                p.lineTo (c.x, c.y + s * 0.5f);
                p.startNewSubPath (c.x - s * 0.6f, c.y - 0.05f * s);
                p.lineTo (c.x, c.y + s * 0.55f);
                p.lineTo (c.x + s * 0.6f, c.y - 0.05f * s);
                p.startNewSubPath (c.x - s * 0.9f, c.y + s * 0.95f);
                p.lineTo (c.x + s * 0.9f, c.y + s * 0.95f);
                break;
        }
        g.setColour (enabled ? mint.withAlpha (over ? 1.0f : 0.75f) : soft.withAlpha (0.2f));
        g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}
