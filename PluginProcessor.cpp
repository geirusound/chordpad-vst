#include "PluginProcessor.h"
#include "PluginEditor.h"

//==============================================================================
ChordPadVSTAudioProcessor::ChordPadVSTAudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true))
{
    const auto bankA = chordpad::factoryBankA();
    const auto bankB = chordpad::factoryBankB();
    for (int i = 0; i < 8; ++i)
    {
        pads[i] = bankA[i];
        pads[8 + i] = bankB[i];
    }
    noteRefCount.fill(0);
}

ChordPadVSTAudioProcessor::~ChordPadVSTAudioProcessor() = default;

//==============================================================================
void ChordPadVSTAudioProcessor::prepareToPlay(double, int)
{
    allNotesOffRequested.store(true);
    detectionDirty = true;
}

void ChordPadVSTAudioProcessor::releaseResources()
{
    // No buffer to send note-offs from here; processBlock flushes them
    // at the start of the next block instead.
    allNotesOffRequested.store(true);
}

bool ChordPadVSTAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo()
        || out == juce::AudioChannelSet::mono()
        || out.isDisabled();
}

//==============================================================================
void ChordPadVSTAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                              juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear(); // MIDI generator: the audio output stays silent.

    juce::MidiBuffer out;

    if (allNotesOffRequested.exchange(false))
        flushAllNotesOff(out, 0);

    // 1. GUI pad events (queued from the message thread).
    {
        const int ready = guiFifo.getNumReady();
        if (ready > 0)
        {
            int start1, size1, start2, size2;
            guiFifo.prepareToRead(ready, start1, size1, start2, size2);
            auto handle = [this, &out] (const GuiEvent& e)
            {
                if (e.isOn) triggerPad(e.pad, e.velocity, out, 0);
                else        releasePad(e.pad, out, 0);
            };
            for (int i = 0; i < size1; ++i) handle(guiFifoBuffer[start1 + i]);
            for (int i = 0; i < size2; ++i) handle(guiFifoBuffer[start2 + i]);
            guiFifo.finishedRead(size1 + size2);
        }
    }

    // 2. Incoming MIDI: trigger range fires pads, everything else is
    //    held for chord detection. Nothing is passed through.
    for (const auto metadata : midiMessages)
    {
        const auto msg = metadata.getMessage();
        const int pos = metadata.samplePosition;

        if (msg.isNoteOn())
        {
            const int note = msg.getNoteNumber();
            if (note >= triggerLowNote && note <= triggerHighNote)
            {
                triggerPad(note - triggerLowNote, msg.getVelocity(), out, pos);
            }
            else if (! heldInputNotes.test(note))
            {
                heldInputNotes.set(note);
                inputNoteState[note].store(true);
                detectionDirty = true;
            }
        }
        else if (msg.isNoteOff())
        {
            const int note = msg.getNoteNumber();
            if (note >= triggerLowNote && note <= triggerHighNote)
            {
                releasePad(note - triggerLowNote, out, pos);
            }
            else if (heldInputNotes.test(note))
            {
                heldInputNotes.reset(note);
                inputNoteState[note].store(false);
                detectionDirty = true;
            }
        }
    }

    if (detectionDirty)
    {
        updateDetection();
        detectionDirty = false;
    }

    midiMessages.swapWith(out);
}

//==============================================================================
void ChordPadVSTAudioProcessor::triggerPad(int index, int velocity,
                                           juce::MidiBuffer& out, int samplePos)
{
    if (index < 0 || index >= numPads)
        return;

    // Re-articulation: a pad triggered while still held releases first.
    if (! activePadNotes[index].empty())
        releasePad(index, out, samplePos);

    std::vector<int> notes;
    {
        juce::ScopedLock lock(configLock);
        notes = pads[index].soundingNotes(rootlessFlag.load(), bassModeFlag.load());
    }

    for (int note : notes)
    {
        if (note < 0 || note > 127)
            continue;
        if (noteRefCount[note]++ == 0)
        {
            out.addEvent(juce::MidiMessage::noteOn(1, note, (juce::uint8) velocity), samplePos);
            outputNoteState[note].store(true);
        }
    }
    activePadNotes[index] = notes;
    padActive[index].store(true);
}

void ChordPadVSTAudioProcessor::releasePad(int index, juce::MidiBuffer& out, int samplePos)
{
    if (index < 0 || index >= numPads)
        return;

    for (int note : activePadNotes[index])
    {
        if (note < 0 || note > 127)
            continue;
        if (--noteRefCount[note] <= 0)
        {
            noteRefCount[note] = 0;
            out.addEvent(juce::MidiMessage::noteOff(1, note), samplePos);
            outputNoteState[note].store(false);
        }
    }
    activePadNotes[index].clear();
    padActive[index].store(false);
}

void ChordPadVSTAudioProcessor::flushAllNotesOff(juce::MidiBuffer& out, int samplePos)
{
    for (int note = 0; note < 128; ++note)
    {
        if (noteRefCount[note] > 0)
        {
            out.addEvent(juce::MidiMessage::noteOff(1, note), samplePos);
            outputNoteState[note].store(false);
        }
        noteRefCount[note] = 0;
    }
    for (int i = 0; i < numPads; ++i)
    {
        activePadNotes[i].clear();
        padActive[i].store(false);
    }
}

void ChordPadVSTAudioProcessor::updateDetection()
{
    std::vector<int> held;
    for (int note = 0; note < 128; ++note)
        if (heldInputNotes.test(note))
            held.push_back(note);

    const auto result = chordpad::detectChord(held);
    const juce::String newName = result.valid ? juce::String(result.name()) : juce::String();

    juce::ScopedLock lock(detectedNameLock);
    detectedName = newName;
}

//==============================================================================
chordpad::Chord ChordPadVSTAudioProcessor::getPad(int index) const
{
    juce::ScopedLock lock(const_cast<juce::CriticalSection&>(configLock));
    return pads[(size_t) juce::jlimit(0, numPads - 1, index)];
}

void ChordPadVSTAudioProcessor::setPad(int index, const chordpad::Chord& chord)
{
    if (index < 0 || index >= numPads)
        return;
    juce::ScopedLock lock(configLock);
    pads[(size_t) index] = chord;
}

void ChordPadVSTAudioProcessor::applyKeyAssign(int keyRoot, bool minor, bool jazz)
{
    const auto bankA = chordpad::KeyAssignment::chords(keyRoot, minor, jazz);
    const auto bankB = chordpad::KeyAssignment::colourChords(keyRoot, minor, jazz);
    juce::ScopedLock lock(configLock);
    for (int i = 0; i < 8; ++i)
    {
        pads[i] = bankA[i];
        pads[8 + i] = bankB[i];
    }
}

juce::String ChordPadVSTAudioProcessor::getDetectedChordName() const
{
    juce::ScopedLock lock(const_cast<juce::CriticalSection&>(detectedNameLock));
    return detectedName;
}

//==============================================================================
void ChordPadVSTAudioProcessor::pushGuiEvent(bool isOn, int pad, int velocity)
{
    if (pad < 0 || pad >= numPads)
        return;

    int start1, size1, start2, size2;
    guiFifo.prepareToWrite(1, start1, size1, start2, size2);
    if (size1 > 0)
    {
        guiFifoBuffer[start1] = { isOn, pad, velocity };
        guiFifo.finishedWrite(1);
    }
    else if (size2 > 0)
    {
        guiFifoBuffer[start2] = { isOn, pad, velocity };
        guiFifo.finishedWrite(1);
    }
    // FIFO full: drop the event (a human cannot queue 1024 pad events
    // faster than the audio thread drains them).
}

void ChordPadVSTAudioProcessor::guiPadOn(int index, int velocity)
{
    pushGuiEvent(true, index, velocity);
}

void ChordPadVSTAudioProcessor::guiPadOff(int index)
{
    pushGuiEvent(false, index, 0);
}

//==============================================================================
juce::AudioProcessorEditor* ChordPadVSTAudioProcessor::createEditor()
{
    return new ChordPadVSTAudioProcessorEditor(*this);
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ChordPadVSTAudioProcessor();
}
