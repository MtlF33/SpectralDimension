#include "PluginEditor.h"

using namespace sd::ui;

namespace
{
    // Every parameter shown somewhere in the interface (bypass is left to the host).
    struct KnobDef { const char* id; const char* label; bool warm; bool showLabel; };
    const KnobDef knobDefs[] = {
        { sd::id::size, "SIZE", false, true },        { sd::id::decay, "DECAY", true, true },
        { sd::id::predelay, "PRE-DELAY", true, true }, { sd::id::density, "DENSITY", false, true },
        { sd::id::diffusion, "DIFFUSION", false, true }, { sd::id::damping, "DAMPING", false, true },
        { sd::id::modulation, "MODULATION", false, true }, { sd::id::width, "WIDTH", false, true },
        { sd::id::mix, "MIX", false, true },          { sd::id::lowCut, "LOW CUT", false, true },
        { sd::id::highCut, "HIGH CUT", false, true },  { sd::id::output, "OUTPUT", false, true },
        { sd::id::specLow, "LOW", false, true },       { sd::id::specMid, "MID", false, true },
        { sd::id::specHigh, "HIGH", false, true },     { sd::id::specShift, "SHIFT", false, true },
        { sd::id::specSpread, "SPREAD", false, true }, { sd::id::dynFilter, "DYN FILTER", false, true },
        { sd::id::lfoRate, "RATE", true, true },       { sd::id::modSize, "MOD SIZE", false, true },
        { sd::id::modDiff, "MOD DIFF", false, true },  { sd::id::modSpec, "MOD SPEC", false, true },
        { sd::id::shimmer, "SHIMMER", false, false },  { sd::id::crush, "CRUSH", false, false },
        { sd::id::reverse, "REVERSE", true, false },
    };
    struct PodDef { const char* id; const char* label; bool warm; };
    const PodDef podDefs[] = {
        { sd::id::freeze, "FREEZE", true },   { sd::id::infinity, "INFINITY", true },
        { sd::id::shimmerOn, "SHIMMER", false }, { sd::id::crushOn, "CRUSH", false },
        { sd::id::reverseOn, "REVERSE", true }, { sd::id::specFreeze, "S. FREEZE", false },
        { sd::id::lfoSync, "SYNC", true },
    };
    struct ChoiceDef { const char* id; const char* label; bool showLabel; };
    const ChoiceDef choiceDefs[] = {
        { sd::id::lfoNote, "NOTE", true }, { sd::id::lfoShape, "SHAPE", true }, { sd::id::shimmerInt, "INTERVAL", false },
    };
}

//==============================================================================
SpectralDimensionEditor::SpectralDimensionEditor (SpectralDimensionProcessor& p)
    : AudioProcessorEditor (p), proc (p), modes (p.apvts), membrane (p)
{
    setLookAndFeel (&lnf);
    content.painter = [this] (juce::Graphics& g) { paintContent (g); };
    content.setSize (baseWidth, baseHeight);
    addAndMakeVisible (content);

    for (const auto& d : knobDefs)
        content.addChildComponent (*knobs.emplace_back (std::make_unique<Knob> (p.apvts, d.id, d.label, d.warm, d.showLabel)));
    for (const auto& d : podDefs)
        content.addChildComponent (*pods.emplace_back (std::make_unique<Pod> (p.apvts, d.id, d.label, d.warm)));
    for (const auto& d : choiceDefs)
        content.addChildComponent (*choices.emplace_back (std::make_unique<ChoiceBox> (p.apvts, d.id, d.label, d.showLabel)));

    for (auto* c : std::initializer_list<juce::Component*> { &membrane, &modes, &levels, &undoButton, &redoButton,
                                                             &prevButton, &nextButton, &saveButton, &presetName })
        content.addAndMakeVisible (c);

    levels.setLevel (p.getUiLevel());
    levels.onChange = [this] (int l) { setLevel (l); };
    undoButton.onClick = [this] { proc.undoManager.undo(); };
    redoButton.onClick = [this] { proc.undoManager.redo(); };
    prevButton.onClick = [this] { proc.presets.step (-1); };
    nextButton.onClick = [this] { proc.presets.step (1); };
    saveButton.onClick = [this]
    {
        saveOverlay.folder = proc.presets.getFolder().getFullPathName();
        saveOverlay.show (proc.presets.getCurrentName() == "Init" ? juce::String() : proc.presets.getCurrentName());
    };
    presetName.onClick = [this] { showPresetMenu(); };
    saveOverlay.onSave = [this] (const juce::String& name) { return proc.presets.saveUser (name); };
    content.addChildComponent (saveOverlay);

    // One click / drag = one undo step.
    content.addMouseListener (this, true);

    tooltips = std::make_unique<juce::TooltipWindow> (this, 700);

    setResizable (true, true);
    setResizeLimits (720, 480, 1440, 960);
    getConstrainer()->setFixedAspectRatio ((double) baseWidth / baseHeight);
    const int width = juce::jlimit (720, 1440, (int) p.apvts.state.getProperty ("uiWidth", baseWidth));
    setSize (width, width * baseHeight / baseWidth);

    layoutLevel();
    timerCallback();
    startTimerHz (30);    constructed = true;   // from now on, a resize is the user's choice
}

SpectralDimensionEditor::~SpectralDimensionEditor()
{
    stopTimer();
    content.removeMouseListener (this);
    setLookAndFeel (nullptr);
}

Knob& SpectralDimensionEditor::knob (const char* id)
{
    for (auto& k : knobs) if (k->paramId == id) return *k;
    jassertfalse;
    return *knobs.front();
}

Pod& SpectralDimensionEditor::pod (const char* id)
{
    for (auto& b : pods) if (b->paramId == id) return *b;
    jassertfalse;
    return *pods.front();
}

ChoiceBox& SpectralDimensionEditor::choice (const char* id)
{
    for (auto& c : choices) if (c->paramId == id) return *c;
    jassertfalse;
    return *choices.front();
}

//==============================================================================
void SpectralDimensionEditor::resized()
{
    const float scale = (float) getWidth() / (float) baseWidth;
    content.setTransform (juce::AffineTransform::scale (scale));
    if (constructed && (int) proc.apvts.state.getProperty ("uiWidth", baseWidth) != getWidth())
        proc.apvts.state.setProperty ("uiWidth", getWidth(), nullptr);
}

void SpectralDimensionEditor::setLevel (int level)
{
    levels.setLevel (level);
    proc.setUiLevel (level);
    layoutLevel();
}

void SpectralDimensionEditor::layoutLevel()
{
    for (auto& k : knobs) k->setVisible (false);
    for (auto& b : pods) b->setVisible (false);
    for (auto& c : choices) c->setVisible (false);
    auto place = [] (juce::Component& c, int x, int y, int w, int h) { c.setBounds (x, y, w, h); c.setVisible (true); };
    panels.clear();
    auto card = [this] (int x, int y, int w, int h, const char* title, bool titleOnLeft = false)
    {
        panels.push_back ({ juce::Rectangle<int> (x, y, w, h).toFloat(), title, titleOnLeft });
    };

    // Header bar (0..60): logo | preset browser | undo redo | level
    prevButton.setBounds (252, 17, 26, 26);
    presetName.setBounds (284, 17, 264, 26);
    nextButton.setBounds (554, 17, 26, 26);
    saveButton.setBounds (586, 17, 26, 26);
    undoButton.setBounds (632, 17, 26, 26);
    redoButton.setBounds (664, 17, 26, 26);
    levels.setBounds (708, 17, 232, 26);
    saveOverlay.setBounds (0, 0, baseWidth, baseHeight);

    // Left: mode selector above the visualiser. Right: a 300-wide card. All margins 20, gaps 20 / 16.
    modes.setBounds (20, 76, 600, 30);

    const int level = levels.getLevel();
    if (level == 0)
    {
        membrane.setBounds (20, 116, 600, 284);

        card (640, 76, 300, 324, "OUTPUT");
        place (knob (sd::id::mix), 700, 100, 180, 164);
        place (pod (sd::id::freeze), 660, 282, 260, 30);
        place (pod (sd::id::shimmerOn), 660, 320, 260, 30);
        place (pod (sd::id::infinity), 660, 358, 260, 30);

        card (20, 416, 920, 204, "SPACE");
        const char* ids[] = { sd::id::size, sd::id::decay, sd::id::predelay, sd::id::width };
        for (int i = 0; i < 4; ++i)
            place (knob (ids[i]), 55 + i * 230, 443, 160, 150);
    }
    else if (level == 1)
    {
        membrane.setBounds (20, 116, 600, 284);

        card (640, 76, 300, 324, "OUTPUT");
        place (knob (sd::id::mix), 715, 94, 150, 130);
        const char* right[] = { sd::id::lowCut, sd::id::highCut, sd::id::output };
        for (int i = 0; i < 3; ++i)
            place (knob (right[i]), 655 + i * 92, 230, 90, 84);
        place (pod (sd::id::freeze), 660, 324, 126, 30);
        place (pod (sd::id::infinity), 794, 324, 126, 30);
        place (pod (sd::id::shimmerOn), 660, 360, 126, 30);
        place (pod (sd::id::reverseOn), 794, 360, 126, 30);

        card (20, 416, 920, 204, "SPACE");
        const char* ids[] = { sd::id::size, sd::id::decay, sd::id::predelay, sd::id::density,
                              sd::id::diffusion, sd::id::damping, sd::id::modulation, sd::id::width };
        for (int i = 0; i < 8; ++i)
            place (knob (ids[i]), 21 + i * 115, 451, 112, 134);
    }
    else
    {
        membrane.setBounds (20, 116, 600, 184);

        // Creative modules: switch | amount | option, one per row
        card (640, 76, 300, 224, "CREATIVE");
        const char* podIds[] = { sd::id::freeze, sd::id::infinity, sd::id::shimmerOn, sd::id::crushOn, sd::id::reverseOn };
        const char* amountIds[] = { nullptr, nullptr, sd::id::shimmer, sd::id::crush, sd::id::reverse };
        for (int r = 0; r < 5; ++r)
        {
            const int y = 102 + r * 39;
            place (pod (podIds[r]), 656, y, 112, 30);
            if (amountIds[r] != nullptr)
                place (knob (amountIds[r]), 778, y - 1, 82, 32);
        }
        place (choice (sd::id::shimmerInt), 868, 102 + 2 * 39 + 3, 60, 24);

        // Three rows, title on the left, knobs on a 70 px grid
        card (20, 312, 920, 100, "SPACE", true);
        const char* space[] = { sd::id::size, sd::id::decay, sd::id::predelay, sd::id::density, sd::id::diffusion, sd::id::damping,
                                sd::id::modulation, sd::id::width, sd::id::lowCut, sd::id::highCut, sd::id::output, sd::id::mix };
        for (int i = 0; i < 12; ++i)
            place (knob (space[i]), 96 + i * 70, 319, 68, 86);

        card (20, 420, 920, 100, "SPECTRAL", true);
        const char* spectral[] = { sd::id::specLow, sd::id::specMid, sd::id::specHigh, sd::id::specShift, sd::id::specSpread, sd::id::dynFilter };
        for (int i = 0; i < 6; ++i)
            place (knob (spectral[i]), 96 + i * 70, 427, 68, 86);
        place (pod (sd::id::specFreeze), 530, 440, 110, 30);

        card (20, 528, 920, 100, "MOVEMENT", true);
        place (knob (sd::id::lfoRate), 96, 535, 68, 86);
        place (pod (sd::id::lfoSync), 176, 548, 80, 30);
        place (choice (sd::id::lfoNote), 268, 535, 84, 72);
        place (choice (sd::id::lfoShape), 364, 535, 92, 72);
        place (knob (sd::id::modSize), 476, 535, 68, 86);
        place (knob (sd::id::modDiff), 546, 535, 68, 86);
        place (knob (sd::id::modSpec), 616, 535, 68, 86);
    }
    content.repaint();
}

//==============================================================================
void SpectralDimensionEditor::paintContent (juce::Graphics& g)
{
    using namespace colours;
    g.fillAll (background);

    // Header bar
    g.setColour (juce::Colour (0xff111411));
    g.fillRect (0, 0, baseWidth, 60);
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.drawHorizontalLine (60, 0.0f, (float) baseWidth);

    // Logo
    const auto light = uiFont (18.0f, "Light", 0.1f);
    g.setFont (light);
    g.setColour (juce::Colour (0xffdfffef));
    g.drawText ("spectral", 24, 15, 200, 30, juce::Justification::centredLeft, false);
    const float w = textWidth (light, "spectral");
    g.setFont (uiFont (18.0f, "Semibold", 0.1f));
    g.setColour (mint);
    g.drawText ("dimension", 24 + (int) w + 6, 15, 200, 30, juce::Justification::centredLeft, false);

    // Cards
    for (const auto& p : panels)
    {
        g.setColour (juce::Colour (0xff131613));
        g.fillRoundedRectangle (p.area, 10.0f);
        g.setColour (juce::Colours::white.withAlpha (0.055f));
        g.drawRoundedRectangle (p.area.reduced (0.5f), 10.0f, 1.0f);
        g.setColour (soft.withAlpha (0.42f));
        if (p.titleOnLeft)
            drawSpaced (g, p.title, { p.area.getX() + 16.0f, p.area.getY(), 70.0f, p.area.getHeight() - 30.0f },
                        juce::Justification::centredLeft, 8.0f, 0.22f, "Semibold");
        else
            drawSpaced (g, p.title, { p.area.getX() + 16.0f, p.area.getY() + 10.0f, 200.0f, 14.0f },
                        juce::Justification::centredLeft, 8.0f, 0.22f, "Semibold");
    }
}

void SpectralDimensionEditor::PresetName::paint (juce::Graphics& g)
{
    using namespace colours;
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool over = isMouseOver();
    g.setColour (juce::Colours::white.withAlpha (over ? 0.06f : 0.035f));
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (juce::Colours::white.withAlpha (over ? 0.16f : 0.08f));
    g.drawRoundedRectangle (r, 6.0f, 1.0f);

    auto area = r.reduced (14.0f, 0.0f);
    if (category.isNotEmpty())
    {
        const auto f = uiFont (8.0f, "Semibold", 0.2f);
        const auto cw = textWidth (f, category.toUpperCase()) + 10.0f;
        g.setColour (soft.withAlpha (0.4f));
        g.setFont (f);
        g.drawText (category.toUpperCase(), area.removeFromLeft (cw), juce::Justification::centredLeft, false);
    }
    g.setColour (juce::Colour (0xffdfffef));
    g.setFont (uiFont (11.0f, "Regular", 0.04f));
    g.drawText (name + (modified ? "  *" : ""), area, juce::Justification::centredLeft, true);
}

//==============================================================================
SpectralDimensionEditor::SaveOverlay::SaveOverlay()
{
    nameEditor.setFont (uiFont (13.0f));
    nameEditor.setJustification (juce::Justification::centredLeft);
    nameEditor.setIndents (10, 0);
    nameEditor.onReturnKey = [this] { attemptSave(); };
    nameEditor.onEscapeKey = [this] { setVisible (false); };
    saveButton.onClick = [this] { attemptSave(); };
    cancelButton.onClick = [this] { setVisible (false); };
    addAndMakeVisible (nameEditor);
    addAndMakeVisible (saveButton);
    addAndMakeVisible (cancelButton);
}

void SpectralDimensionEditor::SaveOverlay::show (const juce::String& suggestedName)
{
    error.clear();
    nameEditor.setText (suggestedName, false);
    setVisible (true);
    toFront (true);
    nameEditor.grabKeyboardFocus();
    nameEditor.selectAll();
}

void SpectralDimensionEditor::SaveOverlay::attemptSave()
{
    if (onSave && onSave (nameEditor.getText()))
        setVisible (false);
    else
    {
        error = "Could not save: check the name";
        repaint();
    }
}

void SpectralDimensionEditor::SaveOverlay::resized()
{
    const auto panel = getLocalBounds().withSizeKeepingCentre (380, 180);
    nameEditor.setBounds (panel.getX() + 24, panel.getY() + 52, panel.getWidth() - 48, 30);
    saveButton.setBounds (panel.getRight() - 24 - 100, panel.getBottom() - 46, 100, 28);
    cancelButton.setBounds (panel.getRight() - 24 - 210, panel.getBottom() - 46, 100, 28);
}

void SpectralDimensionEditor::SaveOverlay::paint (juce::Graphics& g)
{
    using namespace colours;
    g.fillAll (juce::Colours::black.withAlpha (0.6f));
    const auto box = getLocalBounds().withSizeKeepingCentre (380, 180).toFloat();
    g.setColour (sd::ui::colours::panel);
    g.fillRoundedRectangle (box, 14.0f);
    g.setColour (mint.withAlpha (0.3f));
    g.drawRoundedRectangle (box, 14.0f, 1.0f);
    g.setColour (mint);
    drawSpaced (g, "SAVE PRESET", { box.getX() + 24.0f, box.getY() + 18.0f, 300.0f, 20.0f }, juce::Justification::centredLeft, 10.0f, 0.25f, "Semibold");
    g.setColour (error.isNotEmpty() ? amber : soft.withAlpha (0.4f));
    g.setFont (uiFont (8.5f));
    g.drawText (error.isNotEmpty() ? error : folder, juce::Rectangle<float> (box.getX() + 24.0f, box.getY() + 88.0f, box.getWidth() - 48.0f, 16.0f),
                juce::Justification::centredLeft, true);
}

//==============================================================================
void SpectralDimensionEditor::showPresetMenu()
{
    auto& pm = proc.presets;
    const auto& factory = sd::PresetManager::factoryPresets();
    const auto users = pm.getUserPresets();

    juce::PopupMenu menu;
    menu.addItem (1, "Init", true, pm.getCurrentName() == "Init" && pm.getCurrentFactory() < 0 && pm.getCurrentFile() == juce::File());
    menu.addSectionHeader ("FACTORY");
    for (const auto& category : sd::PresetManager::categories())
    {
        juce::PopupMenu sub;
        bool any = false;
        for (size_t i = 0; i < factory.size(); ++i)
            if (category == factory[i].category)
            {
                const bool ticked = pm.getCurrentFactory() == (int) i;
                any = any || ticked;
                sub.addItem (100 + (int) i, factory[i].name, true, ticked);
            }
        menu.addSubMenu (category, sub, true, nullptr, any);
    }
    if (! users.isEmpty())
    {
        menu.addSectionHeader ("USER");
        for (int j = 0; j < users.size(); ++j)
            menu.addItem (1000 + j, users[j].getFileNameWithoutExtension(), true, users[j] == pm.getCurrentFile());
    }
    menu.addSeparator();
    menu.addItem (2, "Save preset...");
    menu.addItem (3, "Delete this preset", pm.getCurrentFile().existsAsFile());
    menu.addItem (4, "Open preset folder");

    juce::Component::SafePointer<SpectralDimensionEditor> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetName), [safe, users] (int result)
    {
        if (safe == nullptr || result == 0)
            return;
        auto& pm2 = safe->proc.presets;
        if (result == 1)                           pm2.loadInit();
        else if (result == 2)                      safe->saveButton.onClick();
        else if (result == 3)                      pm2.deleteUser (pm2.getCurrentFile());
        else if (result == 4)                      pm2.openFolder();
        else if (result >= 1000)                   pm2.loadUser (users[result - 1000]);
        else if (result >= 100)                    pm2.loadFactory (result - 100);
    });
}

//==============================================================================
void SpectralDimensionEditor::mouseDown (const juce::MouseEvent& e)
{
    if (e.originalComponent != &undoButton && e.originalComponent != &redoButton)
        proc.undoManager.beginNewTransaction();
}

bool SpectralDimensionEditor::keyPressed (const juce::KeyPress& key)
{
    const auto mods = key.getModifiers();
    const auto code = juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) key.getKeyCode());
    if (mods.isCommandDown() && code == 'Z')
    {
        if (mods.isShiftDown()) proc.undoManager.redo(); else proc.undoManager.undo();
        return true;
    }
    if (mods.isCommandDown() && code == 'Y')
    {
        proc.undoManager.redo();
        return true;
    }
    return false;
}

void SpectralDimensionEditor::timerCallback()
{
    // Show the current parameter values (automation, undo, presets, host changes): polled, never pushed.
    modes.poll();
    for (auto& k : knobs) k->poll();
    for (auto& b : pods) b->poll();
    for (auto& c : choices) c->poll();

    undoButton.setEnabled (proc.undoManager.canUndo());
    redoButton.setEnabled (proc.undoManager.canRedo());

    if (proc.getUiLevel() != levels.getLevel())
    {
        levels.setLevel (proc.getUiLevel());
        layoutLevel();
    }

    auto& pm = proc.presets;
    bool valuesMoved = false;
    {
        const auto& params = proc.getParameters();
        lastValues.resize ((size_t) params.size(), -1.0f);
        for (int i = 0; i < params.size(); ++i)
            if (params[i] != proc.getBypassParameter() && params[i]->getValue() != lastValues[(size_t) i])
            {
                valuesMoved = valuesMoved || lastValues[(size_t) i] >= 0.0f;
                lastValues[(size_t) i] = params[i]->getValue();
            }
    }
    if (pm.loads.load() != seenLoads)
    {
        seenLoads = pm.loads.load();
        dirty = false;
    }
    else if (valuesMoved)
    {
        dirty = true;
    }
    juce::String category;
    if (pm.getCurrentFactory() >= 0)
        category = sd::PresetManager::factoryPresets()[(size_t) pm.getCurrentFactory()].category;
    else if (pm.getCurrentFile() != juce::File())
        category = "User";
    if (presetName.name != pm.getCurrentName() || presetName.category != category || presetName.modified != dirty)
    {
        presetName.name = pm.getCurrentName();
        presetName.category = category;
        presetName.modified = dirty;
        presetName.repaint();
    }

    // Controls that do nothing in the current state are dimmed.
    auto on = [this] (const char* id) { return proc.apvts.getRawParameterValue (id)->load() > 0.5f; };
    const bool sync = on (sd::id::lfoSync);
    knob (sd::id::lfoRate).setAlpha (sync ? 0.35f : 1.0f);
    choice (sd::id::lfoNote).setAlpha (sync ? 1.0f : 0.35f);
    knob (sd::id::shimmer).setAlpha (on (sd::id::shimmerOn) ? 1.0f : 0.4f);
    choice (sd::id::shimmerInt).setAlpha (on (sd::id::shimmerOn) ? 1.0f : 0.4f);
    knob (sd::id::crush).setAlpha (on (sd::id::crushOn) ? 1.0f : 0.4f);
    knob (sd::id::reverse).setAlpha (on (sd::id::reverseOn) ? 1.0f : 0.4f);
}
