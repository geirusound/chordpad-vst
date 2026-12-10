#include "PluginEditor.h"
#include "ChordTheory.h"

#include <cmath>

namespace
{
    // PAD MAN design system: matte, flat, one radius, hairline borders.
    // Colour appears only where it carries information (pad identity,
    // sounding state, played-vs-output keys, active controls).
    const juce::Colour bgColour      { 0xff101012 };
    const juce::Colour panelColour   { 0xff151518 };
    const juce::Colour padFaceColour { 0xff1a1a1e };
    const juce::Colour chipColour    { 0xff17171a };
    const juce::Colour chipHoverColour { 0xff1e1e22 };
    const juce::Colour chipOnColour  { 0xff26262d };
    const juce::Colour borderColour  { 0xff26262b };
    const juce::Colour borderStrongColour { 0xff34343c };
    const juce::Colour textColour    { 0xfff2f2f0 };
    const juce::Colour secondaryTextColour { 0xff9a9aa2 };
    const juce::Colour dimTextColour { 0xff6f6f78 };
    const juce::Colour inputColour   { 0xff35c8c8 };  // cyan: user's keyboard
    const juce::Colour outputColour  { 0xffe34fc2 };  // magenta: pad output

    constexpr float cornerRadius = 8.0f;

    juce::Font uiFont(float size, bool bold = false, float tracking = 0.0f)
    {
        return juce::Font(juce::FontOptions(size, bold ? juce::Font::bold
                                                        : juce::Font::plain)
                              .withKerningFactor(tracking));
    }

    // The iOS app's neon pad palette, by pad index within a bank,
    // muted slightly so it reads as hardware rather than a render.
    juce::Colour rimColourForIndex(int index)
    {
        static const juce::uint32 palette[8] = {
            0xffff4d4d, 0xffff9430, 0xff9d6bff, 0xff4d8dff,
            0xff37d5d5, 0xffff4dd2, 0xff51e07a, 0xffff7ab0
        };
        return juce::Colour(palette[index % 8])
            .withMultipliedSaturation(0.82f)
            .withMultipliedBrightness(0.94f);
    }

    void styleLabel(juce::Label& label, float size, juce::Colour colour,
                    bool bold = false,
                    juce::Justification justification = juce::Justification::centredLeft,
                    float tracking = 0.0f)
    {
        label.setFont(uiFont(size, bold, tracking));
        label.setColour(juce::Label::textColourId, colour);
        label.setJustificationType(justification);
        label.setBorderSize({});
    }

    void drawChip(juce::Graphics& g, juce::Rectangle<float> bounds,
                  bool isOn, bool highlighted, bool down)
    {
        auto fill = isOn ? chipOnColour : chipColour;
        if (highlighted && ! isOn)
            fill = chipHoverColour;
        if (down)
            fill = fill.brighter(0.08f);

        g.setColour(fill);
        g.fillRoundedRectangle(bounds, cornerRadius);
        g.setColour(isOn ? borderStrongColour : borderColour);
        g.drawRoundedRectangle(bounds.reduced(0.5f), cornerRadius, 1.0f);
    }

    /** Flat chip LookAndFeel for every control in the editor. No gloss,
        no gradients: state is shown by fill, a small dot and accent
        text only. */
    class PadManLookAndFeel : public juce::LookAndFeel_V4
    {
    public:
        PadManLookAndFeel()
        {
            setColour(juce::Label::textColourId, textColour);
            setColour(juce::ComboBox::backgroundColourId, chipColour);
            setColour(juce::ComboBox::textColourId, textColour);
            setColour(juce::ComboBox::outlineColourId, borderColour);
            setColour(juce::ComboBox::arrowColourId, secondaryTextColour);
            setColour(juce::PopupMenu::backgroundColourId, panelColour);
            setColour(juce::PopupMenu::textColourId, textColour);
            setColour(juce::PopupMenu::highlightedBackgroundColourId, chipOnColour);
            setColour(juce::PopupMenu::highlightedTextColourId, textColour);
            setColour(juce::TextButton::buttonColourId, chipColour);
            setColour(juce::TextButton::buttonOnColourId, chipOnColour);
            setColour(juce::TextButton::textColourOffId, secondaryTextColour);
            setColour(juce::TextButton::textColourOnId, textColour);
        }

        juce::Font getTextButtonFont(juce::TextButton&, int) override
        {
            return uiFont(12.0f, true, 0.04f);
        }

        juce::Font getComboBoxFont(juce::ComboBox&) override
        {
            return uiFont(12.0f, true);
        }

        juce::Font getPopupMenuFont() override
        {
            return uiFont(12.5f);
        }

        void drawButtonBackground(juce::Graphics& g, juce::Button& button,
                                  const juce::Colour&,
                                  bool highlighted, bool down) override
        {
            drawChip(g, button.getLocalBounds().toFloat(),
                     button.getToggleState(), highlighted, down);
        }

        void drawButtonText(juce::Graphics& g, juce::TextButton& button,
                            bool, bool) override
        {
            const bool isOn = button.getToggleState();
            auto bounds = button.getLocalBounds().toFloat();
            g.setFont(getTextButtonFont(button, button.getHeight()));

            const auto text = button.getButtonText();
            const float textWidth = juce::GlyphArrangement::getStringWidth(
                g.getCurrentFont(), text);
            float x = bounds.getCentreX() - textWidth * 0.5f;

            if (isOn)
            {
                const float dot = 5.0f;
                g.setColour(outputColour);
                g.fillEllipse(x - dot - 6.0f, bounds.getCentreY() - dot * 0.5f,
                              dot, dot);
                x += 2.0f;
            }

            g.setColour(isOn ? textColour : secondaryTextColour);
            g.drawText(text,
                       juce::Rectangle<float>(x, bounds.getY(), textWidth + 4.0f,
                                              bounds.getHeight()),
                       juce::Justification::centredLeft, false);
        }

        void drawToggleButton(juce::Graphics& g, juce::ToggleButton& button,
                              bool highlighted, bool down) override
        {
            const bool isOn = button.getToggleState();
            auto bounds = button.getLocalBounds().toFloat();
            drawChip(g, bounds, isOn, highlighted, down);

            g.setColour(isOn ? textColour : secondaryTextColour);
            g.setFont(uiFont(12.0f, true, 0.04f));
            g.drawText(button.getButtonText(),
                       bounds.reduced(11.0f, 0.0f).withTrimmedRight(14.0f),
                       juce::Justification::centredLeft, false);

            const float dot = 6.0f;
            auto dotBounds = juce::Rectangle<float>(
                bounds.getRight() - 11.0f - dot,
                bounds.getCentreY() - dot * 0.5f, dot, dot);
            if (isOn)
            {
                g.setColour(outputColour);
                g.fillEllipse(dotBounds);
            }
            else
            {
                g.setColour(dimTextColour);
                g.drawEllipse(dotBounds.reduced(0.5f), 1.0f);
            }
        }

        void drawComboBox(juce::Graphics& g, int width, int height, bool isButtonDown,
                          int, int, int, int, juce::ComboBox&) override
        {
            auto bounds = juce::Rectangle<float>(0.0f, 0.0f,
                                                 (float) width, (float) height);
            drawChip(g, bounds, false, false, isButtonDown);

            // Small flat chevron.
            const float cx = bounds.getRight() - 15.0f;
            const float cy = bounds.getCentreY();
            juce::Path chevron;
            chevron.startNewSubPath(cx - 4.0f, cy - 2.0f);
            chevron.lineTo(cx, cy + 2.5f);
            chevron.lineTo(cx + 4.0f, cy - 2.0f);
            g.setColour(secondaryTextColour);
            g.strokePath(chevron, juce::PathStrokeType(1.4f,
                                                       juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));
        }

        void positionComboBoxText(juce::ComboBox& box, juce::Label& label) override
        {
            label.setBounds(11, 0, box.getWidth() - 34, box.getHeight());
            label.setFont(getComboBoxFont(box));
            label.setColour(juce::Label::textColourId, textColour);
            label.setJustificationType(juce::Justification::centredLeft);
        }

        void drawPopupMenuBackground(juce::Graphics& g, int width, int height) override
        {
            auto bounds = juce::Rectangle<float>(0.0f, 0.0f,
                                                 (float) width, (float) height);
            g.setColour(panelColour);
            g.fillRoundedRectangle(bounds, cornerRadius);
            g.setColour(borderColour);
            g.drawRoundedRectangle(bounds.reduced(0.5f), cornerRadius, 1.0f);
        }

        void drawPopupMenuItem(juce::Graphics& g, const juce::Rectangle<int>& area,
                               bool isSeparator, bool isActive, bool isHighlighted,
                               bool isTicked, bool,
                               const juce::String& text,
                               const juce::String&,
                               const juce::Drawable*, const juce::Colour*) override
        {
            if (isSeparator)
            {
                g.setColour(borderColour);
                g.fillRect(area.reduced(8, 0).withHeight(1)
                               .withY(area.getCentreY()));
                return;
            }

            if (isHighlighted && isActive)
            {
                g.setColour(chipOnColour);
                g.fillRoundedRectangle(area.toFloat().reduced(3.0f, 1.0f), 5.0f);
            }

            if (isTicked)
            {
                g.setColour(outputColour);
                g.fillEllipse((float) area.getX() + 9.0f,
                              (float) area.getCentreY() - 2.5f, 5.0f, 5.0f);
            }

            g.setColour(isActive ? textColour : dimTextColour);
            g.setFont(getPopupMenuFont());
            g.drawText(text, area.reduced(22, 0), juce::Justification::centredLeft, false);
        }
    };

    /** Make a chord display name safe for a file name: keep letters,
        digits, '#', '-' and '_'; the flat sign becomes 'b'; everything
        else (notably the '/' of slash chords) becomes '_'. */
    juce::String legalFileStem(const juce::String& name)
    {
        juce::String out;
        for (int i = 0; i < name.length(); ++i)
        {
            const auto c = name[i];
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                || (c >= '0' && c <= '9') || c == '#' || c == '-' || c == '_')
                out += c;
            else if (c == 0x266d) // ♭
                out += 'b';
            else
                out += '_';
        }
        return out.isEmpty() ? juce::String("Chord") : out;
    }
}

//==============================================================================
PadComponent::PadComponent()
{
    setRepaintsOnMouseActivity(false);
}

void PadComponent::setChordName(const juce::String& name)
{
    if (chordName != name) { chordName = name; repaint(); }
}

void PadComponent::setTriggerNoteName(const juce::String& name)
{
    if (triggerName != name) { triggerName = name; repaint(); }
}

void PadComponent::setRimColour(juce::Colour colour)
{
    rim = colour;
    repaint();
}

void PadComponent::setActive(bool shouldBeActive)
{
    if (active == shouldBeActive)
        return;

    active = shouldBeActive;
    if (active)
    {
        releaseFade = 0.0f;
        stopTimer();
    }
    else
    {
        // ~120 ms release fade, driven at 60 Hz only while fading.
        releaseFade = 1.0f;
        startTimerHz(60);
    }
    repaint();
}

void PadComponent::timerCallback()
{
    releaseFade -= 1.0f / (0.120f * 60.0f);
    if (releaseFade <= 0.0f)
    {
        releaseFade = 0.0f;
        stopTimer();
    }
    repaint();
}

void PadComponent::setEditMode(bool shouldBeEditMode)
{
    editMode = shouldBeEditMode;
    repaint();
}

void PadComponent::paint(juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();
    const float energy = active ? 1.0f : releaseFade;

    g.setColour(padFaceColour);
    g.fillRoundedRectangle(bounds, cornerRadius);

    if (energy > 0.0f)
    {
        g.setColour(rim.withAlpha(0.30f * energy));
        g.fillRoundedRectangle(bounds, cornerRadius);
    }

    // Subtle 1 px inner top highlight — the only "physical" cue.
    g.setColour(juce::Colours::white.withAlpha(0.045f));
    g.drawLine(bounds.getX() + cornerRadius, bounds.getY() + 1.0f,
               bounds.getRight() - cornerRadius, bounds.getY() + 1.0f, 1.0f);

    const auto rimColour = active ? rim.brighter(0.22f) : rim;
    g.setColour(rimColour.withAlpha(0.78f + 0.22f * energy));
    g.drawRoundedRectangle(bounds.reduced(1.0f), cornerRadius, 2.0f);

    g.setColour(dimTextColour);
    g.setFont(uiFont(9.0f, false, 0.08f));
    g.drawText(triggerName, bounds.reduced(9.0f, 7.0f),
               juce::Justification::topLeft, false);

    g.setColour(textColour);
    g.setFont(uiFont(20.0f, true));
    g.drawText(chordName, bounds, juce::Justification::centred, false);

    if (editMode)
    {
        g.setColour(outputColour);
        g.setFont(uiFont(8.5f, true, 0.14f));
        g.drawText("EDIT", bounds.reduced(9.0f, 7.0f),
                   juce::Justification::topRight, false);
    }
}

void PadComponent::mouseDown(const juce::MouseEvent& e)
{
    // Right-click is the deliberate editor gesture in both modes. It
    // never sends MIDI; if a left-button press is already sounding,
    // release it first so opening the editor cannot leave notes stuck.
    if (e.mods.isRightButtonDown())
    {
        if (mouseHeld)
        {
            mouseHeld = false;
            if (onRelease) onRelease();
        }
        if (onEditRequest) onEditRequest();
        return;
    }

    // Everything else is left-button only. In particular, a left
    // double-click is just another play press: there is deliberately
    // no mouseDoubleClick override to open the editor.
    if (! e.mods.isLeftButtonDown())
        return;

    if (editMode)
    {
        if (onEditRequest) onEditRequest();
        return;
    }
    mouseHeld = true;
    if (onPress) onPress();
}

void PadComponent::mouseDrag(const juce::MouseEvent& e)
{
    // Play mode only, and only while this press is sounding: crossing
    // the threshold turns the press into a .mid file drag. EDIT mode
    // never drags (its click opens the editor instead).
    if (editMode || dragStarted || ! mouseHeld)
        return;

    if (e.getDistanceFromDragStart() > 8)
    {
        dragStarted = true;
        // Release the press before the drag takes over, so nothing
        // this press was sounding is left hanging.
        mouseHeld = false;
        if (onRelease) onRelease();
        if (onDragRequested) onDragRequested();
    }
}

void PadComponent::mouseUp(const juce::MouseEvent&)
{
    dragStarted = false;
    if (mouseHeld)
    {
        mouseHeld = false;
        if (onRelease) onRelease();
    }
}

void PadComponent::mouseExit(const juce::MouseEvent&)
{
    if (mouseHeld)
    {
        mouseHeld = false;
        if (onRelease) onRelease();
    }
}

//==============================================================================
KeyboardComponent::KeyboardComponent() = default;

KeyboardComponent::~KeyboardComponent()
{
    releaseMouseNote();
}

int KeyboardComponent::getNoteAtPosition(float x, float y) const
{
    // Black keys sit on top of the whites, so test them first.
    for (int pass = 0; pass < 2; ++pass)
        for (int n = lowNote; n <= highNote; ++n)
        {
            if (isBlackKey(n) != (pass == 0))
                continue;
            if (getKeyRect(n).contains(x, y))
                return n;
        }
    return -1;
}

void KeyboardComponent::releaseMouseNote()
{
    if (mouseNote >= 0)
    {
        const int note = mouseNote;
        mouseNote = -1;
        if (onNoteOff) onNoteOff(note);
    }
}

void KeyboardComponent::mouseDown(const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;

    releaseMouseNote();
    const int note = getNoteAtPosition((float) e.x, (float) e.y);
    if (note >= 0)
    {
        mouseNote = note;
        if (onNoteOn) onNoteOn(note);
    }
}

void KeyboardComponent::mouseDrag(const juce::MouseEvent& e)
{
    if (mouseNote < 0 && ! e.mouseWasDraggedSinceMouseDown())
        return;

    const int note = getNoteAtPosition((float) e.x, (float) e.y);
    if (note != mouseNote)
    {
        // Glissando: stop the old key, start the new one (if any).
        releaseMouseNote();
        if (note >= 0)
        {
            mouseNote = note;
            if (onNoteOn) onNoteOn(note);
        }
    }
}

void KeyboardComponent::mouseUp(const juce::MouseEvent&)
{
    releaseMouseNote();
}

void KeyboardComponent::mouseExit(const juce::MouseEvent&)
{
    releaseMouseNote();
}

bool KeyboardComponent::isBlackKey(int midiNote)
{
    const int pc = midiNote % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

juce::Rectangle<float> KeyboardComponent::getKeyRect(int midiNote) const
{
    // Keys live inside the panel's 1 px border.
    const auto inner = getLocalBounds().toFloat().reduced(1.0f);

    int whitesBelow = 0;
    for (int n = lowNote; n < midiNote; ++n)
        if (! isBlackKey(n))
            ++whitesBelow;

    int totalWhites = 0;
    for (int n = lowNote; n <= highNote; ++n)
        if (! isBlackKey(n))
            ++totalWhites;

    const float whiteW = inner.getWidth() / (float) totalWhites;

    if (! isBlackKey(midiNote))
        return { inner.getX() + whitesBelow * whiteW, inner.getY(),
                 whiteW, inner.getHeight() };

    const float blackW = whiteW * 0.62f;
    return { inner.getX() + (whitesBelow + 1) * whiteW - blackW * 0.5f,
             inner.getY(), blackW, inner.getHeight() * 0.62f };
}

void KeyboardComponent::setNoteStates(const std::bitset<128>& inputNotes,
                                      const std::bitset<128>& outputNotes)
{
    if (inputNotes != inputState || outputNotes != outputState)
    {
        inputState = inputNotes;
        outputState = outputNotes;
        repaint();
    }
}

void KeyboardComponent::paint(juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();

    juce::Path clip;
    clip.addRoundedRectangle(bounds, cornerRadius);
    g.reduceClipRegion(clip);

    g.fillAll(panelColour);

    // White keys first, then black keys on top. Flat fills only;
    // 1 px separators between whites.
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int n = lowNote; n <= highNote; ++n)
        {
            if (isBlackKey(n) != (pass == 1))
                continue;

            auto rect = getKeyRect(n);
            const bool out = outputState.test((size_t) n);
            const bool in  = inputState.test((size_t) n);

            juce::Colour fill;
            if (out)      fill = outputColour;
            else if (in)  fill = inputColour;
            else          fill = isBlackKey(n) ? juce::Colour(0xff17171a)
                                               : juce::Colour(0xffe8e8e6);

            g.setColour(fill);
            g.fillRect(rect);

            if (! isBlackKey(n))
            {
                g.setColour(borderColour);
                g.fillRect(rect.withWidth(1.0f));
            }
            else
            {
                g.setColour(borderColour);
                g.drawRect(rect, 1.0f);
            }
        }
    }

    g.setColour(borderColour);
    g.drawRoundedRectangle(bounds.reduced(0.5f), cornerRadius, 1.0f);
}

//==============================================================================
PadEditorPanel::PadEditorPanel(ChordPadVSTAudioProcessor& processor)
    : audioProcessor(processor)
{
    setVisible(false);

    styleLabel(titleLabel, 12.0f, textColour, true,
               juce::Justification::centredLeft, 0.14f);
    addAndMakeVisible(titleLabel);

    auto setupRow = [this] (juce::Label& label, juce::ComboBox& box,
                            const juce::String& caption)
    {
        styleLabel(label, 10.0f, secondaryTextColour, true,
                   juce::Justification::centredLeft, 0.12f);
        label.setText(caption, juce::dontSendNotification);
        addAndMakeVisible(label);
        addAndMakeVisible(box);
        box.onChange = [this] { applyFromControls(); };
    };
    setupRow(rootLabel, rootBox, "ROOT");
    setupRow(typeLabel, typeBox, "TYPE");
    setupRow(octaveLabel, octaveBox, "OCTAVE");
    setupRow(onBassLabel, onBassBox, "ON-BASS");

    for (int pc = 0; pc < 12; ++pc)
        rootBox.addItem(chordpad::noteName(pc), pc + 1);
    for (int t = 0; t < (int) chordpad::ChordType::NumTypes; ++t)
        typeBox.addItem(chordpad::pickerNameFor((chordpad::ChordType) t), t + 1);
    for (int oct = -2; oct <= 2; ++oct)
        octaveBox.addItem((oct > 0 ? "+" : "") + juce::String(oct), oct + 3);
    onBassBox.addItem("Off", 1);
    for (int pc = 0; pc < 12; ++pc)
        onBassBox.addItem(chordpad::noteName(pc), pc + 2);

    doneButton.onClick = [this] { close(); };
    addAndMakeVisible(doneButton);
}

void PadEditorPanel::openForPad(int padIndex)
{
    currentPad = padIndex;
    const juce::String bank = padIndex < 8 ? "A" : "B";
    titleLabel.setText("EDIT PAD " + bank + juce::String(padIndex % 8 + 1),
                       juce::dontSendNotification);
    loadFromPad();
    setVisible(true);
    toFront(true);
}

void PadEditorPanel::close()
{
    setVisible(false);
}

void PadEditorPanel::loadFromPad()
{
    const auto chord = audioProcessor.getPad(currentPad);
    rootBox.setSelectedId(chord.root + 1, juce::dontSendNotification);
    typeBox.setSelectedId((int) chord.type + 1, juce::dontSendNotification);
    octaveBox.setSelectedId(chord.octave + 3, juce::dontSendNotification);
    onBassBox.setSelectedId(chord.onBass < 0 ? 1 : chord.onBass + 2,
                             juce::dontSendNotification);
}

void PadEditorPanel::applyFromControls()
{
    auto chord = audioProcessor.getPad(currentPad);
    chord.root = rootBox.getSelectedId() - 1;
    chord.type = (chordpad::ChordType) (typeBox.getSelectedId() - 1);
    chord.octave = octaveBox.getSelectedId() - 3;
    const int onBassId = onBassBox.getSelectedId();
    chord.onBass = onBassId <= 1 ? -1 : onBassId - 2;
    audioProcessor.setPad(currentPad, chord);
    if (onPadChanged) onPadChanged();
}

void PadEditorPanel::paint(juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();
    g.setColour(panelColour.withAlpha(0.98f));
    g.fillRoundedRectangle(bounds, cornerRadius);
    g.setColour(borderStrongColour);
    g.drawRoundedRectangle(bounds.reduced(0.5f), cornerRadius, 1.0f);
}

void PadEditorPanel::resized()
{
    auto area = getLocalBounds().reduced(18);
    titleLabel.setBounds(area.removeFromTop(20));
    area.removeFromTop(10);

    auto placeRow = [&area] (juce::Label& label, juce::ComboBox& box)
    {
        auto row = area.removeFromTop(32);
        label.setBounds(row.removeFromLeft(72));
        box.setBounds(row);
        area.removeFromTop(8);
    };
    placeRow(rootLabel, rootBox);
    placeRow(typeLabel, typeBox);
    placeRow(octaveLabel, octaveBox);
    placeRow(onBassLabel, onBassBox);

    area.removeFromTop(4);
    doneButton.setBounds(area.removeFromTop(32).removeFromRight(92));
}

//==============================================================================
ChordPadVSTAudioProcessorEditor::ChordPadVSTAudioProcessorEditor(
    ChordPadVSTAudioProcessor& processorToUse)
    : AudioProcessorEditor(&processorToUse), audioProcessor(processorToUse),
      padEditor(processorToUse)
{
    lookAndFeel = std::make_unique<PadManLookAndFeel>();
    setLookAndFeel(lookAndFeel.get());

    // Brand block.
    styleLabel(titleLabel, 30.0f, textColour, true,
               juce::Justification::centredLeft, 0.08f);
    titleLabel.setText("PAD MAN", juce::dontSendNotification);
    addAndMakeVisible(titleLabel);

    styleLabel(subTitleLabel, 11.0f, secondaryTextColour, true,
               juce::Justification::centredLeft, 0.42f);
    subTitleLabel.setText("CHORD", juce::dontSendNotification);
    addAndMakeVisible(subTitleLabel);

    // Detected-chord panel.
    styleLabel(detectedCaption, 10.0f, secondaryTextColour, true,
               juce::Justification::centredLeft, 0.18f);
    detectedCaption.setText("DETECTED CHORD", juce::dontSendNotification);
    addAndMakeVisible(detectedCaption);

    styleLabel(detectedLabel, 48.0f, dimTextColour, true);
    detectedLabel.setText(juce::String::fromUTF8("\xe2\x80\x94"),
                          juce::dontSendNotification); // —
    addAndMakeVisible(detectedLabel);

    // Key Assign + drag length panel.
    styleLabel(keyCaption, 10.0f, secondaryTextColour, true,
               juce::Justification::centredLeft, 0.18f);
    keyCaption.setText("KEY ASSIGN", juce::dontSendNotification);
    addAndMakeVisible(keyCaption);

    for (int pc = 0; pc < 12; ++pc)
        keyRootBox.addItem(chordpad::noteName(pc), pc + 1);
    keyRootBox.setSelectedId(1, juce::dontSendNotification);
    keyRootBox.onChange = [this] { applyKeyAssignFromControls(); };
    addAndMakeVisible(keyRootBox);

    auto setupSegmented = [] (juce::TextButton& button,
                              const juce::String& text, int groupId)
    {
        button.setButtonText(text);
        button.setClickingTogglesState(true);
        button.setRadioGroupId(groupId);
    };

    setupSegmented(keyModeButtons[0], "Major", 1001);
    setupSegmented(keyModeButtons[1], "Minor", 1001);
    for (int i = 0; i < 2; ++i)
    {
        keyModeButtons[(size_t) i].onClick = [this, i]
        {
            keyModeIndex = i;
            refreshSegmentedControls();
            applyKeyAssignFromControls();
        };
        addAndMakeVisible(keyModeButtons[(size_t) i]);
    }

    jazzToggle.setToggleState(false, juce::dontSendNotification);
    jazzToggle.onClick = [this] { applyKeyAssignFromControls(); };
    addAndMakeVisible(jazzToggle);

    styleLabel(dragLengthLabel, 10.0f, secondaryTextColour, true,
               juce::Justification::centredLeft, 0.18f);
    dragLengthLabel.setText("DRAG", juce::dontSendNotification);
    addAndMakeVisible(dragLengthLabel);

    const char* dragNames[3] = { "1 beat", "2 beats", "1 bar" };
    for (int i = 0; i < 3; ++i)
    {
        setupSegmented(dragLengthButtons[(size_t) i], dragNames[i], 1002);
        dragLengthButtons[(size_t) i].onClick = [this, i]
        {
            dragLengthIndex = i;
            refreshSegmentedControls();
        };
        addAndMakeVisible(dragLengthButtons[(size_t) i]);
    }

    // Performance toggles.
    rootlessToggle.setToggleState(audioProcessor.getRootless(),
                                  juce::dontSendNotification);
    rootlessToggle.onClick = [this]
    {
        audioProcessor.setRootless(rootlessToggle.getToggleState());
    };
    addAndMakeVisible(rootlessToggle);

    bassToggle.setToggleState(audioProcessor.getBassMode(),
                              juce::dontSendNotification);
    bassToggle.onClick = [this]
    {
        audioProcessor.setBassMode(bassToggle.getToggleState());
    };
    addAndMakeVisible(bassToggle);

    thruToggle.setToggleState(audioProcessor.getThru(),
                              juce::dontSendNotification);
    thruToggle.onClick = [this]
    {
        audioProcessor.setThru(thruToggle.getToggleState());
    };
    addAndMakeVisible(thruToggle);

    editButton.setClickingTogglesState(true);
    editButton.onClick = [this]
    {
        editMode = editButton.getToggleState();
        for (auto& pad : pads)
            pad.setEditMode(editMode);
    };
    addAndMakeVisible(editButton);

    // Arpeggiator section.
    arpToggle.setToggleState(audioProcessor.getArpEnabled(),
                             juce::dontSendNotification);
    arpToggle.onClick = [this]
    {
        audioProcessor.setArpEnabled(arpToggle.getToggleState());
    };
    addAndMakeVisible(arpToggle);

    const char* patternNames[4] = { "Up", "Down", "Up-Down", "Random" };
    for (int i = 0; i < 4; ++i)
        arpPatternBox.addItem(patternNames[i], i + 1);
    arpPatternBox.setSelectedId((int) audioProcessor.getArpPattern() + 1,
                                juce::dontSendNotification);
    arpPatternBox.onChange = [this]
    {
        audioProcessor.setArpPattern(
            (chordpad::ArpPattern) (arpPatternBox.getSelectedId() - 1));
    };
    addAndMakeVisible(arpPatternBox);

    const char* rateNames[5] = { "1/4", "1/8", "1/8T", "1/16", "1/16T" };
    for (int i = 0; i < 5; ++i)
        arpRateBox.addItem(rateNames[i], i + 1);
    arpRateBox.setSelectedId(audioProcessor.getArpRateIndex() + 1,
                             juce::dontSendNotification);
    arpRateBox.onChange = [this]
    {
        audioProcessor.setArpRateIndex(arpRateBox.getSelectedId() - 1);
    };
    addAndMakeVisible(arpRateBox);

    const char* gateNames[4] = { "25%", "50%", "75%", "100%" };
    for (int i = 0; i < 4; ++i)
        arpGateBox.addItem(gateNames[i], i + 1);
    arpGateBox.setSelectedId(audioProcessor.getArpGateIndex() + 1,
                             juce::dontSendNotification);
    arpGateBox.onChange = [this]
    {
        audioProcessor.setArpGateIndex(arpGateBox.getSelectedId() - 1);
    };
    addAndMakeVisible(arpGateBox);

    setupSegmented(arpOctaveButtons[0], "OCT 1", 1003);
    setupSegmented(arpOctaveButtons[1], "OCT 2", 1003);
    for (int i = 0; i < 2; ++i)
    {
        arpOctaveButtons[(size_t) i].onClick = [this, i]
        {
            audioProcessor.setArpOctaves(i + 1);
            refreshSegmentedControls();
        };
        addAndMakeVisible(arpOctaveButtons[(size_t) i]);
    }

    styleLabel(bankALabel, 10.0f, secondaryTextColour, true,
               juce::Justification::centredLeft, 0.18f);
    bankALabel.setText("BANK A", juce::dontSendNotification);
    addAndMakeVisible(bankALabel);

    styleLabel(bankBLabel, 10.0f, secondaryTextColour, true,
               juce::Justification::centredLeft, 0.18f);
    bankBLabel.setText("BANK B", juce::dontSendNotification);
    addAndMakeVisible(bankBLabel);

    for (int i = 0; i < ChordPadVSTAudioProcessor::numPads; ++i)
    {
        auto& pad = pads[(size_t) i];
        pad.setRimColour(rimColourForIndex(i));
        pad.onPress         = [this, i] { audioProcessor.guiPadOn(i); };
        pad.onRelease       = [this, i] { audioProcessor.guiPadOff(i); };
        pad.onEditRequest   = [this, i] { padEditor.openForPad(i); };
        pad.onDragRequested = [this, i] { startPadDrag(i); };
        addAndMakeVisible(pad);
    }

    keyboard.onNoteOn  = [this] (int note) { audioProcessor.guiKeyOn(note); };
    keyboard.onNoteOff = [this] (int note) { audioProcessor.guiKeyOff(note); };
    addAndMakeVisible(keyboard);

    styleLabel(footerLabel, 11.0f, dimTextColour);
    footerLabel.setText(
        juce::String::fromUTF8(
            "Click: play  \xc2\xb7  Right-click: edit  \xc2\xb7  "
            "Drag pad: paste chord / arp MIDI  \xc2\xb7  "
            "Trigger notes C1\xe2\x80\x93" "D#2  \xc2\xb7  "
            "Keyboard: magenta = output, cyan = played"),
        juce::dontSendNotification);
    addAndMakeVisible(footerLabel);

    padEditor.onPadChanged = [this] { refreshPadLabels(); };
    addChildComponent(padEditor);

    refreshPadLabels();
    refreshSegmentedControls();
    setSize(900, 580);
    startTimerHz(30);
}

ChordPadVSTAudioProcessorEditor::~ChordPadVSTAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel(nullptr);
}

void ChordPadVSTAudioProcessorEditor::refreshPadLabels()
{
    for (int i = 0; i < ChordPadVSTAudioProcessor::numPads; ++i)
    {
        const auto chord = audioProcessor.getPad(i);
        pads[(size_t) i].setChordName(
            juce::String::fromUTF8(chord.displayName().c_str()));
        pads[(size_t) i].setTriggerNoteName(
            chordpad::noteNameWithOctave(
                ChordPadVSTAudioProcessor::triggerLowNote + i));
    }
}

void ChordPadVSTAudioProcessorEditor::refreshSegmentedControls()
{
    for (int i = 0; i < 2; ++i)
        keyModeButtons[(size_t) i].setToggleState(i == keyModeIndex,
                                                  juce::dontSendNotification);
    for (int i = 0; i < 3; ++i)
        dragLengthButtons[(size_t) i].setToggleState(i == dragLengthIndex,
                                                     juce::dontSendNotification);
    const int octaves = audioProcessor.getArpOctaves();
    for (int i = 0; i < 2; ++i)
        arpOctaveButtons[(size_t) i].setToggleState(i + 1 == octaves,
                                                    juce::dontSendNotification);
}

int ChordPadVSTAudioProcessorEditor::dragLengthTicks() const
{
    // 480 PPQ: 1 beat = 480, 2 beats = 960, 1 bar (4/4) = 1920.
    switch (dragLengthIndex)
    {
        case 0:  return 480;
        case 1:  return 960;
        default: return 1920;
    }
}

void ChordPadVSTAudioProcessorEditor::startPadDrag(int index)
{
    const auto chord = audioProcessor.getPad(index);
    const auto notes = chord.soundingNotes(audioProcessor.getRootless(),
                                           audioProcessor.getBassMode());
    if (notes.empty())
        return;

    const int lengthTicks = dragLengthTicks();
    const bool arpOn = audioProcessor.getArpEnabled();
    std::vector<unsigned char> bytes;

    if (arpOn)
    {
        // Paste the arpeggio itself: individual notes in rhythm,
        // generated across the selected drag length at 480 PPQ.
        const int stepTicks = juce::jmax(
            1, (int) std::lround(480.0 * ChordPadVSTAudioProcessor::
                                     arpStepPpqForRateIndex(
                                         audioProcessor.getArpRateIndex())));
        const int steps = juce::jmax(1, lengthTicks / stepTicks);
        const int gateTicks = juce::jmax(
            1, (int) std::lround(stepTicks * ChordPadVSTAudioProcessor::
                                     arpGateFractionForIndex(
                                         audioProcessor.getArpGateIndex())));
        const auto sequence = chordpad::arpeggioSequence(
            notes, audioProcessor.getArpPattern(),
            audioProcessor.getArpOctaves(), steps,
            (std::uint32_t) juce::Time::currentTimeMillis());

        std::vector<chordpad::MidiNoteEvent> events;
        for (int i = 0; i < (int) sequence.size(); ++i)
            events.push_back({ sequence[(size_t) i], i * stepTicks,
                               gateTicks, 100 });
        bytes = chordpad::buildMidiFileBytes(events);
    }
    else
    {
        bytes = chordpad::buildMidiFileBytes(notes, lengthTicks, 100);
    }

    // Unique temp file: PADMAN_Am9_….mid / PADMAN_Am9_arp_….mid
    const auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("PADMAN_"
                      + legalFileStem(juce::String::fromUTF8(
                            chord.displayName().c_str()))
                      + (arpOn ? "_arp_" : "_")
                      + juce::String(juce::Time::currentTimeMillis()) + ".mid");
    if (! file.replaceWithData(bytes.data(), bytes.size()))
        return;

    juce::DragAndDropContainer::performExternalDragDropOfFiles(
        { file.getFullPathName() }, false, &pads[(size_t) index]);
}

void ChordPadVSTAudioProcessorEditor::applyKeyAssignFromControls()
{
    audioProcessor.applyKeyAssign(keyRootBox.getSelectedId() - 1,
                                  keyModeIndex == 1,
                                  jazzToggle.getToggleState());
    refreshPadLabels();
}

void ChordPadVSTAudioProcessorEditor::timerCallback()
{
    // Detected chord readout.
    const auto name = audioProcessor.getDetectedChordName();
    if (name != lastDetectedName)
    {
        lastDetectedName = name;
        detectedLabel.setText(name.isEmpty()
                                  ? juce::String::fromUTF8("\xe2\x80\x94")
                                  : name,
                              juce::dontSendNotification);
        detectedLabel.setColour(juce::Label::textColourId,
                                name.isEmpty() ? dimTextColour : textColour);
    }

    // Pad lit states (covers MIDI-triggered presses too).
    for (int i = 0; i < ChordPadVSTAudioProcessor::numPads; ++i)
        pads[(size_t) i].setActive(audioProcessor.isPadActive(i));

    // Keyboard highlights.
    std::bitset<128> inState, outState;
    for (int n = 0; n < 128; ++n)
    {
        if (audioProcessor.isInputNoteOn(n))  inState.set((size_t) n);
        if (audioProcessor.isOutputNoteOn(n)) outState.set((size_t) n);
    }
    keyboard.setNoteStates(inState, outState);
}

void ChordPadVSTAudioProcessorEditor::paint(juce::Graphics& g)
{
    g.fillAll(bgColour);

    auto panel = [&g] (juce::Rectangle<float> bounds)
    {
        g.setColour(panelColour);
        g.fillRoundedRectangle(bounds, cornerRadius);
        g.setColour(borderColour);
        g.drawRoundedRectangle(bounds.reduced(0.5f), cornerRadius, 1.0f);
    };

    panel({ 224.0f, 20.0f, 348.0f, 104.0f });  // detected chord
    panel({ 588.0f, 20.0f, 290.0f, 104.0f });  // key assign / drag

    // Hairline under the header controls.
    g.setColour(borderColour);
    g.fillRect(22.0f, 178.0f, 856.0f, 1.0f);
}

void ChordPadVSTAudioProcessorEditor::resized()
{
    // Header: brand / detected / key assign.
    titleLabel.setBounds(22, 34, 190, 38);
    subTitleLabel.setBounds(24, 76, 170, 18);

    detectedCaption.setBounds(242, 34, 312, 16);
    detectedLabel.setBounds(240, 52, 316, 60);

    keyCaption.setBounds(604, 32, 258, 16);
    keyRootBox.setBounds(604, 52, 52, 30);
    keyModeButtons[0].setBounds(662, 52, 60, 30);
    keyModeButtons[1].setBounds(728, 52, 60, 30);
    jazzToggle.setBounds(794, 52, 68, 30);
    dragLengthLabel.setBounds(604, 94, 40, 16);
    dragLengthButtons[0].setBounds(650, 88, 68, 28);
    dragLengthButtons[1].setBounds(724, 88, 68, 28);
    dragLengthButtons[2].setBounds(798, 88, 64, 28);

    // Control row: performance toggles, then the ARP section.
    rootlessToggle.setBounds(22, 138, 92, 32);
    bassToggle.setBounds(122, 138, 68, 32);
    thruToggle.setBounds(198, 138, 72, 32);
    editButton.setBounds(278, 138, 68, 32);

    arpToggle.setBounds(366, 138, 72, 32);
    arpPatternBox.setBounds(446, 138, 104, 32);
    arpRateBox.setBounds(558, 138, 72, 32);
    arpGateBox.setBounds(638, 138, 72, 32);
    arpOctaveButtons[0].setBounds(718, 138, 76, 32);
    arpOctaveButtons[1].setBounds(802, 138, 76, 32);

    // Pads on a strict grid.
    bankALabel.setBounds(22, 190, 200, 16);
    bankBLabel.setBounds(22, 310, 200, 16);

    const int padY[2] = { 210, 330 };
    const int padW = 100, padH = 88, gap = 8, left = 22;
    for (int bank = 0; bank < 2; ++bank)
        for (int i = 0; i < 8; ++i)
            pads[(size_t) (bank * 8 + i)].setBounds(
                left + i * (padW + gap), padY[bank], padW, padH);

    keyboard.setBounds(22, 434, 856, 104);
    footerLabel.setBounds(22, 548, 856, 18);

    padEditor.setBounds(300, 150, 300, 268);
}
