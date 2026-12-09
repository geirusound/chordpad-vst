#include "PluginEditor.h"
#include "ChordTheory.h"

namespace
{
    const juce::Colour bgColour      { 0xff0b0b0f };
    const juce::Colour panelColour   { 0xff17171d };
    const juce::Colour padFaceColour { 0xff1d1d24 };
    const juce::Colour textColour    { 0xffe9e9ef };
    const juce::Colour dimTextColour { 0xff8a8a96 };
    const juce::Colour inputColour   { 0xff37d5d5 };  // cyan: user's keyboard
    const juce::Colour outputColour  { 0xffff4dd2 };  // magenta: pad output

    // The iOS app's neon pad palette, by pad index within a bank.
    juce::Colour rimColourForIndex(int index)
    {
        static const juce::uint32 palette[8] = {
            0xffff4d4d, 0xffff9430, 0xff9d6bff, 0xff4d8dff,
            0xff37d5d5, 0xffff4dd2, 0xff51e07a, 0xffff7ab0
        };
        return juce::Colour(palette[index % 8]);
    }

    void styleCombo(juce::ComboBox& box)
    {
        box.setColour(juce::ComboBox::backgroundColourId, padFaceColour);
        box.setColour(juce::ComboBox::textColourId, textColour);
        box.setColour(juce::ComboBox::outlineColourId, juce::Colour(0xff33333e));
        box.setColour(juce::ComboBox::arrowColourId, dimTextColour);
    }

    void styleToggle(juce::ToggleButton& button)
    {
        button.setColour(juce::ToggleButton::textColourId, textColour);
        button.setColour(juce::ToggleButton::tickColourId, outputColour);
        button.setColour(juce::ToggleButton::tickDisabledColourId, dimTextColour);
    }

    void styleLabel(juce::Label& label, float size, juce::Colour colour,
                    bool bold = false, juce::Justification justification = juce::Justification::centredLeft)
    {
        label.setFont(juce::FontOptions(size, bold ? juce::Font::bold : juce::Font::plain));
        label.setColour(juce::Label::textColourId, colour);
        label.setJustificationType(justification);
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
    if (active != shouldBeActive) { active = shouldBeActive; repaint(); }
}

void PadComponent::paint(juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat().reduced(2.0f);

    if (active)
    {
        // Soft glow behind the pad while it sounds.
        g.setColour(rim.withAlpha(0.28f));
        g.fillRoundedRectangle(bounds.expanded(2.0f), 10.0f);
    }

    g.setColour(active ? rim.withAlpha(0.30f) : padFaceColour);
    g.fillRoundedRectangle(bounds, 9.0f);

    g.setColour(active ? rim : rim.withAlpha(0.55f));
    g.drawRoundedRectangle(bounds, 9.0f, active ? 2.4f : 1.6f);

    g.setColour(dimTextColour);
    g.setFont(juce::FontOptions(10.0f));
    g.drawText(triggerName, bounds.reduced(7.0f, 4.0f), juce::Justification::topLeft, false);

    g.setColour(active ? juce::Colours::white : textColour);
    g.setFont(juce::FontOptions(19.0f, juce::Font::bold));
    g.drawText(chordName, bounds, juce::Justification::centred, false);
}

void PadComponent::mouseDown(const juce::MouseEvent& e)
{
    if (e.mods.isRightButtonDown())
    {
        if (onEditRequest) onEditRequest();
        return;
    }
    mouseHeld = true;
    if (onPress) onPress();
}

void PadComponent::mouseUp(const juce::MouseEvent&)
{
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

void PadComponent::mouseDoubleClick(const juce::MouseEvent&)
{
    if (onEditRequest) onEditRequest();
}

//==============================================================================
KeyboardComponent::KeyboardComponent() = default;

bool KeyboardComponent::isBlackKey(int midiNote)
{
    const int pc = midiNote % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

juce::Rectangle<float> KeyboardComponent::getKeyRect(int midiNote) const
{
    // Count white keys below this note to find its x position.
    int whitesBelow = 0;
    for (int n = lowNote; n < midiNote; ++n)
        if (! isBlackKey(n))
            ++whitesBelow;

    int totalWhites = 0;
    for (int n = lowNote; n <= highNote; ++n)
        if (! isBlackKey(n))
            ++totalWhites;

    const float whiteW = (float) getWidth() / (float) totalWhites;
    const float h = (float) getHeight();

    if (! isBlackKey(midiNote))
        return { whitesBelow * whiteW, 0.0f, whiteW, h };

    const float blackW = whiteW * 0.62f;
    return { (whitesBelow + 1) * whiteW - blackW * 0.5f, 0.0f, blackW, h * 0.62f };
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
    g.fillAll(juce::Colour(0xff101014));

    // White keys first, then black keys on top.
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int n = lowNote; n <= highNote; ++n)
        {
            if (isBlackKey(n) != (pass == 1))
                continue;

            auto rect = getKeyRect(n).reduced(0.75f);
            const bool out = outputState.test((size_t) n);
            const bool in  = inputState.test((size_t) n);

            juce::Colour fill;
            if (out)      fill = outputColour;
            else if (in)  fill = inputColour;
            else          fill = isBlackKey(n) ? juce::Colour(0xff17171c)
                                               : juce::Colour(0xffc9ccd4);

            g.setColour(fill);
            g.fillRoundedRectangle(rect, 2.0f);
        }
    }
}

//==============================================================================
PadEditorPanel::PadEditorPanel(ChordPadVSTAudioProcessor& processor)
    : audioProcessor(processor)
{
    setVisible(false);

    styleLabel(titleLabel, 15.0f, textColour, true);
    addAndMakeVisible(titleLabel);

    auto setupRow = [this] (juce::Label& label, juce::ComboBox& box, const juce::String& caption)
    {
        styleLabel(label, 12.0f, dimTextColour);
        label.setText(caption, juce::dontSendNotification);
        addAndMakeVisible(label);
        styleCombo(box);
        addAndMakeVisible(box);
        box.onChange = [this] { applyFromControls(); };
    };
    setupRow(rootLabel, rootBox, "Root");
    setupRow(typeLabel, typeBox, "Type");
    setupRow(octaveLabel, octaveBox, "Octave");
    setupRow(onBassLabel, onBassBox, "On-bass");

    for (int pc = 0; pc < 12; ++pc)
        rootBox.addItem(chordpad::noteName(pc), pc + 1);
    for (int t = 0; t < (int) chordpad::ChordType::NumTypes; ++t)
        typeBox.addItem(chordpad::pickerNameFor((chordpad::ChordType) t), t + 1);
    for (int oct = -2; oct <= 2; ++oct)
        octaveBox.addItem((oct > 0 ? "+" : "") + juce::String(oct), oct + 3);
    onBassBox.addItem("Off", 1);
    for (int pc = 0; pc < 12; ++pc)
        onBassBox.addItem(chordpad::noteName(pc), pc + 2);

    doneButton.setColour(juce::TextButton::buttonColourId, padFaceColour);
    doneButton.setColour(juce::TextButton::textColourOffId, textColour);
    doneButton.onClick = [this] { close(); };
    addAndMakeVisible(doneButton);
}

void PadEditorPanel::openForPad(int padIndex)
{
    currentPad = padIndex;
    const juce::String bank = padIndex < 8 ? "A" : "B";
    titleLabel.setText("Edit Pad " + bank + juce::String(padIndex % 8 + 1),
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
    g.setColour(juce::Colour(0xf517171d));
    g.fillRoundedRectangle(bounds, 12.0f);
    g.setColour(juce::Colour(0xff3a3a46));
    g.drawRoundedRectangle(bounds.reduced(0.5f), 12.0f, 1.0f);
}

void PadEditorPanel::resized()
{
    auto area = getLocalBounds().reduced(16);
    titleLabel.setBounds(area.removeFromTop(24));
    area.removeFromTop(8);

    auto placeRow = [&area] (juce::Label& label, juce::ComboBox& box)
    {
        auto row = area.removeFromTop(30);
        label.setBounds(row.removeFromLeft(64));
        box.setBounds(row);
        area.removeFromTop(8);
    };
    placeRow(rootLabel, rootBox);
    placeRow(typeLabel, typeBox);
    placeRow(octaveLabel, octaveBox);
    placeRow(onBassLabel, onBassBox);

    area.removeFromTop(4);
    doneButton.setBounds(area.removeFromTop(30).removeFromRight(90));
}

//==============================================================================
ChordPadVSTAudioProcessorEditor::ChordPadVSTAudioProcessorEditor(
    ChordPadVSTAudioProcessor& processor)
    : AudioProcessorEditor(&processor), audioProcessor(processor), padEditor(processor)
{
    styleLabel(titleLabel, 26.0f, textColour, true);
    titleLabel.setText("ChordPad", juce::dontSendNotification);
    addAndMakeVisible(titleLabel);

    styleLabel(subTitleLabel, 11.0f, dimTextColour);
    subTitleLabel.setText("VST  \xc2\xb7  MIDI CHORD GENERATOR", juce::dontSendNotification);
    addAndMakeVisible(subTitleLabel);

    styleLabel(detectedCaption, 11.0f, dimTextColour);
    detectedCaption.setText("DETECTED CHORD", juce::dontSendNotification);
    addAndMakeVisible(detectedCaption);

    styleLabel(detectedLabel, 42.0f, textColour, true);
    detectedLabel.setText(juce::String::fromUTF8("\xe2\x80\x94"), juce::dontSendNotification); // —
    addAndMakeVisible(detectedLabel);

    styleLabel(keyCaption, 11.0f, dimTextColour);
    keyCaption.setText("KEY ASSIGN", juce::dontSendNotification);
    addAndMakeVisible(keyCaption);

    styleCombo(keyRootBox);
    for (int pc = 0; pc < 12; ++pc)
        keyRootBox.addItem(chordpad::noteName(pc), pc + 1);
    keyRootBox.setSelectedId(1, juce::dontSendNotification);
    keyRootBox.onChange = [this] { applyKeyAssignFromControls(); };
    addAndMakeVisible(keyRootBox);

    styleCombo(keyModeBox);
    keyModeBox.addItem("Major", 1);
    keyModeBox.addItem("Minor", 2);
    keyModeBox.setSelectedId(1, juce::dontSendNotification);
    keyModeBox.onChange = [this] { applyKeyAssignFromControls(); };
    addAndMakeVisible(keyModeBox);

    styleToggle(jazzToggle);
    jazzToggle.onClick = [this] { applyKeyAssignFromControls(); };
    addAndMakeVisible(jazzToggle);

    styleToggle(rootlessToggle);
    rootlessToggle.setToggleState(audioProcessor.getRootless(), juce::dontSendNotification);
    rootlessToggle.onClick = [this] { audioProcessor.setRootless(rootlessToggle.getToggleState()); };
    addAndMakeVisible(rootlessToggle);

    styleToggle(bassToggle);
    bassToggle.setToggleState(audioProcessor.getBassMode(), juce::dontSendNotification);
    bassToggle.onClick = [this] { audioProcessor.setBassMode(bassToggle.getToggleState()); };
    addAndMakeVisible(bassToggle);

    styleLabel(triggerHintLabel, 11.0f, dimTextColour, false, juce::Justification::centredRight);
    triggerHintLabel.setText("Pad trigger notes: C1\xe2\x80\x93" "D#2", juce::dontSendNotification);
    addAndMakeVisible(triggerHintLabel);

    styleLabel(bankALabel, 12.0f, dimTextColour, true);
    bankALabel.setText("BANK A", juce::dontSendNotification);
    addAndMakeVisible(bankALabel);

    styleLabel(bankBLabel, 12.0f, dimTextColour, true);
    bankBLabel.setText("BANK B", juce::dontSendNotification);
    addAndMakeVisible(bankBLabel);

    for (int i = 0; i < ChordPadVSTAudioProcessor::numPads; ++i)
    {
        auto& pad = pads[(size_t) i];
        pad.setRimColour(rimColourForIndex(i));
        pad.onPress       = [this, i] { audioProcessor.guiPadOn(i); };
        pad.onRelease     = [this, i] { audioProcessor.guiPadOff(i); };
        pad.onEditRequest = [this, i] { padEditor.openForPad(i); };
        addAndMakeVisible(pad);
    }

    addAndMakeVisible(keyboard);

    styleLabel(footerLabel, 11.0f, dimTextColour);
    footerLabel.setText("Right-click (or double-click) a pad to edit it \xc2\xb7 "
                        "Keyboard: magenta = pad output, cyan = your playing",
                        juce::dontSendNotification);
    addAndMakeVisible(footerLabel);

    padEditor.onPadChanged = [this] { refreshPadLabels(); };
    addChildComponent(padEditor);

    refreshPadLabels();
    setSize(900, 580);
    startTimerHz(30);
}

ChordPadVSTAudioProcessorEditor::~ChordPadVSTAudioProcessorEditor()
{
    stopTimer();
}

void ChordPadVSTAudioProcessorEditor::refreshPadLabels()
{
    for (int i = 0; i < ChordPadVSTAudioProcessor::numPads; ++i)
    {
        const auto chord = audioProcessor.getPad(i);
        pads[(size_t) i].setChordName(chord.displayName());
        pads[(size_t) i].setTriggerNoteName(
            chordpad::noteNameWithOctave(ChordPadVSTAudioProcessor::triggerLowNote + i));
    }
}

void ChordPadVSTAudioProcessorEditor::applyKeyAssignFromControls()
{
    audioProcessor.applyKeyAssign(keyRootBox.getSelectedId() - 1,
                                  keyModeBox.getSelectedId() == 2,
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
        detectedLabel.setText(name.isEmpty() ? juce::String::fromUTF8("\xe2\x80\x94") : name,
                              juce::dontSendNotification);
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

    // Detected-chord panel backdrop.
    g.setColour(panelColour);
    g.fillRoundedRectangle(250.0f, 10.0f, 380.0f, 96.0f, 10.0f);
    g.fillRoundedRectangle(642.0f, 10.0f, 246.0f, 96.0f, 10.0f);
}

void ChordPadVSTAudioProcessorEditor::resized()
{
    titleLabel.setBounds(14, 14, 226, 34);
    subTitleLabel.setBounds(14, 50, 226, 18);

    detectedCaption.setBounds(266, 18, 348, 16);
    detectedLabel.setBounds(266, 36, 348, 56);

    keyCaption.setBounds(656, 16, 218, 16);
    keyRootBox.setBounds(656, 36, 108, 26);
    keyModeBox.setBounds(770, 36, 104, 26);
    jazzToggle.setBounds(656, 70, 90, 24);

    rootlessToggle.setBounds(14, 116, 110, 26);
    bassToggle.setBounds(128, 116, 90, 26);
    triggerHintLabel.setBounds(560, 116, 328, 26);

    bankALabel.setBounds(12, 150, 200, 18);
    bankBLabel.setBounds(12, 282, 200, 18);

    const int padY[2] = { 172, 304 };
    const int padW = 102, padH = 96, gap = 8, left = 12;
    for (int bank = 0; bank < 2; ++bank)
        for (int i = 0; i < 8; ++i)
            pads[(size_t) (bank * 8 + i)].setBounds(left + i * (padW + gap), padY[bank], padW, padH);

    keyboard.setBounds(12, 416, 876, 118);
    footerLabel.setBounds(12, 544, 876, 20);

    padEditor.setBounds(300, 150, 300, 268);
}
