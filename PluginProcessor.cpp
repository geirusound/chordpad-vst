#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

//==============================================================================
ChordPadVSTAudioProcessor::ChordPadVSTAudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true))
{
    const auto bankA = chordpad::factoryBankA();
    const auto bankB = chordpad::factoryBankB();
    for (int i = 0; i < 8; ++i)
    {
        pads[(size_t) i] = bankA[(size_t) i];
        pads[(size_t) (8 + i)] = bankB[(size_t) i];
    }
    noteRefCount.fill(0);
}

ChordPadVSTAudioProcessor::~ChordPadVSTAudioProcessor() = default;

//==============================================================================
void ChordPadVSTAudioProcessor::prepareToPlay(double sampleRate, int)
{
    if (sampleRate > 0.0)
        currentSampleRate = sampleRate;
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

    const int numSamples = buffer.getNumSamples();
    juce::MidiBuffer out;

    // ---- Transport / tempo -------------------------------------------------
    // While the host transport plays, arpeggiator steps are quantised to
    // the host ppq grid. While it is stopped, a free-running ppq clock
    // (at the host BPM, or the last known / 120) lets auditioning work,
    // with the first step starting at the pad press.
    bool transportPlaying = false;
    double blockStartPpq = freeRunPpq;
    bool hostPpqKnown = false;

    if (auto* playhead = getPlayHead())
    {
        if (const auto position = playhead->getPosition())
        {
            if (const auto bpm = position->getBpm(); bpm.hasValue() && *bpm > 0.0)
                currentBpm = *bpm;
            transportPlaying = position->getIsPlaying();
            if (const auto ppq = position->getPpqPosition(); ppq.hasValue())
            {
                hostPpqKnown = true;
                if (transportPlaying)
                    blockStartPpq = *ppq;
            }
        }
    }

    const double ppqPerSample = currentBpm / (60.0 * currentSampleRate);
    auto ppqAt = [&] (int sampleOffset)
    {
        return blockStartPpq + (double) sampleOffset * ppqPerSample;
    };

    if (allNotesOffRequested.exchange(false))
        flushAllNotesOff(out, 0);

    // Transport start/stop and playhead jumps: never leave an arp note
    // hanging across the discontinuity; re-quantise to the new grid.
    if (transportPlaying != wasPlaying)
    {
        if (transportPlaying)
        {
            if (arpSourcePad >= 0)
            {
                stopArpNote(out, 0);
                scheduleArpFirstStep(blockStartPpq, true);
            }
        }
        else
        {
            // Continue free-running from where the host clock stopped.
            freeRunPpq = lastBlockEndPpq;
            blockStartPpq = freeRunPpq;
        }
        wasPlaying = transportPlaying;
    }
    else if (transportPlaying && hostPpqKnown && havePlayheadPpq
             && std::abs(blockStartPpq - lastBlockEndPpq)
                    > arpStepPpqForRateIndex(appliedArpSettings.rateIndex) * 1.5
             && arpSourcePad >= 0)
    {
        stopArpNote(out, 0);
        scheduleArpFirstStep(blockStartPpq, true);
    }
    if (hostPpqKnown)
        havePlayheadPpq = true;

    // Arp control changes made in the editor since the last block.
    applyArpSettingsIfChanged(out, 0, blockStartPpq, transportPlaying);

    // ---- Collect this block's events --------------------------------------
    struct IncomingEvent { juce::MidiMessage message; int samplePosition; };
    std::vector<IncomingEvent> incoming;
    for (const auto metadata : midiMessages)
        incoming.push_back({ metadata.getMessage(),
                             juce::jlimit(0, juce::jmax(0, numSamples - 1),
                                          metadata.samplePosition) });

    std::vector<GuiEvent> guiEvents;
    {
        const int ready = guiFifo.getNumReady();
        if (ready > 0)
        {
            int start1, size1, start2, size2;
            guiFifo.prepareToRead(ready, start1, size1, start2, size2);
            for (int i = 0; i < size1; ++i) guiEvents.push_back(guiFifoBuffer[(size_t) (start1 + i)]);
            for (int i = 0; i < size2; ++i) guiEvents.push_back(guiFifoBuffer[(size_t) (start2 + i)]);
            guiFifo.finishedRead(size1 + size2);
        }
    }

    const bool thru = thruFlag.load();
    size_t incomingIndex = 0;

    // Sample-by-sample so arp note on/off land on the exact sample the
    // ppq schedule dictates, correctly ordered against pad presses and
    // releases in the same block. Blocks are small; this is cheap.
    for (int sample = 0; sample < juce::jmax(1, numSamples); ++sample)
    {
        const double nowPpq = ppqAt(sample);

        if (sample == 0)
        {
            for (const auto& e : guiEvents)
            {
                if (e.isPad)
                {
                    if (e.isOn) triggerPad(e.index, e.velocity, out, sample,
                                           nowPpq, transportPlaying);
                    else        releasePad(e.index, out, sample,
                                           nowPpq, transportPlaying);
                }
                else
                {
                    if (e.isOn) guiKeyNoteOn(e.index, e.velocity, out, sample);
                    else        guiKeyNoteOff(e.index, out, sample);
                }
            }
        }

        while (incomingIndex < incoming.size()
               && incoming[incomingIndex].samplePosition <= sample)
        {
            const auto msg = incoming[incomingIndex].message;
            const int pos = incoming[incomingIndex].samplePosition;
            ++incomingIndex;

            if (msg.isNoteOn())
            {
                const int note = msg.getNoteNumber();
                if (note >= triggerLowNote && note <= triggerHighNote)
                {
                    triggerPad(note - triggerLowNote, msg.getVelocity(), out, pos,
                               ppqAt(pos), transportPlaying);
                }
                else
                {
                    if (thru)
                        out.addEvent(msg, pos);
                    if (! heldInputNotes.test((size_t) note))
                    {
                        heldInputNotes.set((size_t) note);
                        refreshInputNoteState(note);
                        detectionDirty = true;
                    }
                }
            }
            else if (msg.isNoteOff())
            {
                const int note = msg.getNoteNumber();
                if (note >= triggerLowNote && note <= triggerHighNote)
                {
                    releasePad(note - triggerLowNote, out, pos,
                               ppqAt(pos), transportPlaying);
                }
                else
                {
                    if (thru)
                        out.addEvent(msg, pos);
                    if (heldInputNotes.test((size_t) note))
                    {
                        heldInputNotes.reset((size_t) note);
                        refreshInputNoteState(note);
                        detectionDirty = true;
                    }
                }
            }
        }

        serviceArp(out, sample, nowPpq);
    }

    const double blockEndPpq = ppqAt(numSamples);
    lastBlockEndPpq = blockEndPpq;
    if (! transportPlaying)
        freeRunPpq = blockEndPpq;

    if (detectionDirty)
    {
        updateDetection();
        detectionDirty = false;
    }

    midiMessages.swapWith(out);
}

//==============================================================================
ChordPadVSTAudioProcessor::ArpSettings
ChordPadVSTAudioProcessor::readArpSettings() const
{
    ArpSettings settings;
    settings.enabled = arpEnabledFlag.load();
    settings.pattern = (chordpad::ArpPattern) arpPatternFlag.load();
    settings.rateIndex = arpRateFlag.load();
    settings.gateIndex = arpGateFlag.load();
    settings.octaves = arpOctavesFlag.load();
    return settings;
}

void ChordPadVSTAudioProcessor::applyArpSettingsIfChanged(
    juce::MidiBuffer& out, int samplePos, double nowPpq, bool transportPlaying)
{
    const auto settings = readArpSettings();
    if (settings == appliedArpSettings)
        return;

    const auto previous = appliedArpSettings;
    appliedArpSettings = settings;

    if (settings.enabled != previous.enabled)
    {
        if (settings.enabled)
        {
            // Block chords stop; the most recent held pad takes over
            // as the arpeggiator source.
            for (int i = 0; i < numPads; ++i)
                releaseBlockPad(i, out, samplePos);
            startArpForMostRecentPad(out, samplePos, nowPpq, transportPlaying);
        }
        else
        {
            stopArpNote(out, samplePos);
            arpSourcePad = -1;
            arpStepScheduled = false;
            for (const auto& held : heldPads)
                soundBlockPad(held, out, samplePos);
        }
        return;
    }

    if (! settings.enabled || arpSourcePad < 0)
        return;

    if (settings.pattern != previous.pattern || settings.octaves != previous.octaves)
        rebuildArpOrder();

    if (settings.rateIndex != previous.rateIndex && arpStepScheduled)
    {
        // Keep the current step's phase: the next step moves to
        // last-step + new step length (immediately if already past).
        arpNextStepPpq = arpLastStepPpq + arpStepPpqForRateIndex(settings.rateIndex);
        if (arpCurrentNote >= 0)
            arpNoteOffPpq = arpLastStepPpq
                + arpStepPpqForRateIndex(settings.rateIndex)
                      * arpGateFractionForIndex(settings.gateIndex);
    }
    else if (settings.gateIndex != previous.gateIndex && arpCurrentNote >= 0)
    {
        arpNoteOffPpq = arpLastStepPpq
            + arpStepPpqForRateIndex(settings.rateIndex)
                  * arpGateFractionForIndex(settings.gateIndex);
    }
}

void ChordPadVSTAudioProcessor::rebuildArpOrder()
{
    arpOrder.clear();
    for (const auto& held : heldPads)
        if (held.index == arpSourcePad)
            arpOrder = chordpad::arpeggioOrder(held.notes,
                                               appliedArpSettings.pattern,
                                               appliedArpSettings.octaves);
}

void ChordPadVSTAudioProcessor::scheduleArpFirstStep(double nowPpq,
                                                     bool transportPlaying)
{
    arpStepCounter = 0;
    arpPreviousRandomNote = -1;
    arpStepScheduled = arpSourcePad >= 0 && ! arpOrder.empty();
    if (! arpStepScheduled)
        return;

    if (transportPlaying)
    {
        // Next grid boundary (immediate when the press lands on one).
        const double step = arpStepPpqForRateIndex(appliedArpSettings.rateIndex);
        arpNextStepPpq = std::ceil((nowPpq - 1.0e-9) / step) * step;
    }
    else
    {
        arpNextStepPpq = nowPpq; // free-run from the press
    }
    arpLastStepPpq = arpNextStepPpq;
}

void ChordPadVSTAudioProcessor::startArpForMostRecentPad(
    juce::MidiBuffer& out, int samplePos, double nowPpq, bool transportPlaying)
{
    stopArpNote(out, samplePos);
    arpSourcePad = heldPads.empty() ? -1 : heldPads.back().index;
    rebuildArpOrder();
    scheduleArpFirstStep(nowPpq, transportPlaying);
}

void ChordPadVSTAudioProcessor::stopArpNote(juce::MidiBuffer& out, int samplePos)
{
    if (arpCurrentNote < 0)
        return;
    const int note = arpCurrentNote;
    arpCurrentNote = -1;
    if (--noteRefCount[(size_t) note] <= 0)
    {
        noteRefCount[(size_t) note] = 0;
        out.addEvent(juce::MidiMessage::noteOff(1, note), samplePos);
        outputNoteState[(size_t) note].store(false);
    }
}

void ChordPadVSTAudioProcessor::serviceArp(juce::MidiBuffer& out,
                                           int samplePos, double nowPpq)
{
    if (! appliedArpSettings.enabled || arpSourcePad < 0 || ! arpStepScheduled)
        return;

    const double stepPpq = arpStepPpqForRateIndex(appliedArpSettings.rateIndex);
    const double gatePpq = stepPpq * arpGateFractionForIndex(appliedArpSettings.gateIndex);
    constexpr double eps = 1.0e-9;

    // Host loop / large jump: skip missed steps instead of bursting.
    if (arpNextStepPpq < nowPpq - stepPpq)
    {
        const auto missed = (long long) std::floor((nowPpq - arpNextStepPpq) / stepPpq);
        arpStepCounter += missed;
        arpNextStepPpq += (double) missed * stepPpq;
        if (arpCurrentNote >= 0 && arpNoteOffPpq <= nowPpq + eps)
            stopArpNote(out, samplePos);
    }

    // Gate note-off (before a same-sample next step, so 100% gate
    // re-articulates cleanly, including repeated pitches).
    if (arpCurrentNote >= 0 && arpNoteOffPpq <= nowPpq + eps
        && arpNoteOffPpq <= arpNextStepPpq + eps)
        stopArpNote(out, samplePos);

    while (arpStepScheduled && arpNextStepPpq <= nowPpq + eps)
    {
        stopArpNote(out, samplePos); // 100% gate / rate-change safety

        int note = -1;
        if (appliedArpSettings.pattern == chordpad::ArpPattern::Random)
        {
            if (arpOrder.size() == 1)
            {
                note = arpOrder[0];
            }
            else if (! arpOrder.empty())
            {
                std::uniform_int_distribution<size_t> pick(0, arpOrder.size() - 1);
                do { note = arpOrder[pick(arpRng)]; }
                while (note == arpPreviousRandomNote);
            }
            arpPreviousRandomNote = note;
        }
        else if (! arpOrder.empty())
        {
            note = arpOrder[(size_t) (arpStepCounter % (long long) arpOrder.size())];
        }

        int velocity = 100;
        for (const auto& held : heldPads)
            if (held.index == arpSourcePad)
                velocity = held.velocity;

        if (note >= 0 && note <= 127)
        {
            if (noteRefCount[(size_t) note]++ == 0)
            {
                out.addEvent(juce::MidiMessage::noteOn(1, note,
                                                       (juce::uint8) velocity),
                             samplePos);
                outputNoteState[(size_t) note].store(true);
            }
            arpCurrentNote = note;
        }

        arpLastStepPpq = arpNextStepPpq;
        arpNoteOffPpq = arpLastStepPpq + gatePpq;
        arpNextStepPpq = arpLastStepPpq + stepPpq;
        ++arpStepCounter;

        // A rate change can make the next step already due; the loop
        // catches up one step per iteration without bursting past now.
        if (arpNextStepPpq < nowPpq - stepPpq)
            break;
    }
}

//==============================================================================
void ChordPadVSTAudioProcessor::soundBlockPad(const HeldPad& held,
                                              juce::MidiBuffer& out, int samplePos)
{
    releaseBlockPad(held.index, out, samplePos);
    for (int note : held.notes)
    {
        if (note < 0 || note > 127)
            continue;
        if (noteRefCount[(size_t) note]++ == 0)
        {
            out.addEvent(juce::MidiMessage::noteOn(1, note,
                                                   (juce::uint8) held.velocity),
                         samplePos);
            outputNoteState[(size_t) note].store(true);
        }
    }
    activePadNotes[(size_t) held.index] = held.notes;
}

void ChordPadVSTAudioProcessor::releaseBlockPad(int index,
                                                juce::MidiBuffer& out, int samplePos)
{
    if (index < 0 || index >= numPads)
        return;
    for (int note : activePadNotes[(size_t) index])
    {
        if (note < 0 || note > 127)
            continue;
        if (--noteRefCount[(size_t) note] <= 0)
        {
            noteRefCount[(size_t) note] = 0;
            out.addEvent(juce::MidiMessage::noteOff(1, note), samplePos);
            outputNoteState[(size_t) note].store(false);
        }
    }
    activePadNotes[(size_t) index].clear();
}

void ChordPadVSTAudioProcessor::triggerPad(int index, int velocity,
                                           juce::MidiBuffer& out, int samplePos,
                                           double pressPpq, bool transportPlaying)
{
    if (index < 0 || index >= numPads)
        return;

    // Re-articulation: a pad triggered while still held releases first
    // and becomes the most recent held pad again.
    const bool wasHeld = std::any_of(heldPads.begin(), heldPads.end(),
                                     [index] (const HeldPad& h) { return h.index == index; });
    if (wasHeld)
    {
        if (appliedArpSettings.enabled && arpSourcePad == index)
            stopArpNote(out, samplePos);
        releaseBlockPad(index, out, samplePos);
        heldPads.erase(std::remove_if(heldPads.begin(), heldPads.end(),
                                      [index] (const HeldPad& h) { return h.index == index; }),
                       heldPads.end());
    }

    HeldPad held;
    held.index = index;
    held.velocity = velocity;
    {
        juce::ScopedLock lock(configLock);
        held.notes = pads[(size_t) index].soundingNotes(rootlessFlag.load(),
                                                         bassModeFlag.load());
    }
    heldPads.push_back(held);
    padActive[(size_t) index].store(true);

    if (appliedArpSettings.enabled)
        startArpForMostRecentPad(out, samplePos, pressPpq, transportPlaying);
    else
        soundBlockPad(held, out, samplePos);
}

void ChordPadVSTAudioProcessor::releasePad(int index, juce::MidiBuffer& out,
                                           int samplePos, double releasePpq,
                                           bool transportPlaying)
{
    if (index < 0 || index >= numPads)
        return;

    const bool wasSource = appliedArpSettings.enabled && arpSourcePad == index;
    if (wasSource)
        stopArpNote(out, samplePos);
    releaseBlockPad(index, out, samplePos);

    heldPads.erase(std::remove_if(heldPads.begin(), heldPads.end(),
                                  [index] (const HeldPad& h) { return h.index == index; }),
                   heldPads.end());
    padActive[(size_t) index].store(false);

    // Fall back to another still-held pad, if there is one.
    if (wasSource)
        startArpForMostRecentPad(out, samplePos, releasePpq, transportPlaying);
}

void ChordPadVSTAudioProcessor::guiKeyNoteOn(int midiNote, int velocity,
                                             juce::MidiBuffer& out, int samplePos)
{
    if (midiNote < 0 || midiNote > 127 || heldGuiNotes.test((size_t) midiNote))
        return;

    heldGuiNotes.set((size_t) midiNote);
    refreshInputNoteState(midiNote);
    detectionDirty = true;
    out.addEvent(juce::MidiMessage::noteOn(1, midiNote, (juce::uint8) velocity), samplePos);
}

void ChordPadVSTAudioProcessor::guiKeyNoteOff(int midiNote,
                                              juce::MidiBuffer& out, int samplePos)
{
    if (midiNote < 0 || midiNote > 127 || ! heldGuiNotes.test((size_t) midiNote))
        return;

    heldGuiNotes.reset((size_t) midiNote);
    refreshInputNoteState(midiNote);
    detectionDirty = true;
    out.addEvent(juce::MidiMessage::noteOff(1, midiNote), samplePos);
}

void ChordPadVSTAudioProcessor::refreshInputNoteState(int midiNote)
{
    // A note counts as "played" while either the hardware keyboard or
    // the on-screen keyboard holds it.
    inputNoteState[(size_t) midiNote].store(heldInputNotes.test((size_t) midiNote)
                                            || heldGuiNotes.test((size_t) midiNote));
}

void ChordPadVSTAudioProcessor::flushAllNotesOff(juce::MidiBuffer& out, int samplePos)
{
    stopArpNote(out, samplePos);
    arpSourcePad = -1;
    arpStepScheduled = false;
    arpOrder.clear();
    heldPads.clear();

    for (int note = 0; note < 128; ++note)
    {
        if (noteRefCount[(size_t) note] > 0)
        {
            out.addEvent(juce::MidiMessage::noteOff(1, note), samplePos);
            outputNoteState[(size_t) note].store(false);
        }
        noteRefCount[(size_t) note] = 0;
    }
    for (int i = 0; i < numPads; ++i)
    {
        activePadNotes[(size_t) i].clear();
        padActive[(size_t) i].store(false);
    }
    // On-screen keyboard notes are output notes too; silence any that
    // are still held so a prepare/suspend cannot leave one hanging.
    for (int note = 0; note < 128; ++note)
    {
        if (heldGuiNotes.test((size_t) note))
        {
            out.addEvent(juce::MidiMessage::noteOff(1, note), samplePos);
            heldGuiNotes.reset((size_t) note);
            refreshInputNoteState(note);
        }
    }
    detectionDirty = true;
}

void ChordPadVSTAudioProcessor::updateDetection()
{
    std::vector<int> held;
    for (int note = 0; note < 128; ++note)
        if (heldInputNotes.test((size_t) note) || heldGuiNotes.test((size_t) note))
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
        pads[(size_t) i] = bankA[(size_t) i];
        pads[(size_t) (8 + i)] = bankB[(size_t) i];
    }
}

juce::String ChordPadVSTAudioProcessor::getDetectedChordName() const
{
    juce::ScopedLock lock(const_cast<juce::CriticalSection&>(detectedNameLock));
    return detectedName;
}

//==============================================================================
void ChordPadVSTAudioProcessor::pushGuiEvent(bool isPad, bool isOn, int index, int velocity)
{
    int start1, size1, start2, size2;
    guiFifo.prepareToWrite(1, start1, size1, start2, size2);
    if (size1 > 0)
    {
        guiFifoBuffer[(size_t) start1] = { isPad, isOn, index, velocity };
        guiFifo.finishedWrite(1);
    }
    else if (size2 > 0)
    {
        guiFifoBuffer[(size_t) start2] = { isPad, isOn, index, velocity };
        guiFifo.finishedWrite(1);
    }
    // FIFO full: drop the event (a human cannot queue 1024 GUI events
    // faster than the audio thread drains them).
}

void ChordPadVSTAudioProcessor::guiPadOn(int index, int velocity)
{
    if (index < 0 || index >= numPads)
        return;
    pushGuiEvent(true, true, index, velocity);
}

void ChordPadVSTAudioProcessor::guiPadOff(int index)
{
    if (index < 0 || index >= numPads)
        return;
    pushGuiEvent(true, false, index, 0);
}

void ChordPadVSTAudioProcessor::guiKeyOn(int midiNote, int velocity)
{
    if (midiNote < 0 || midiNote > 127)
        return;
    pushGuiEvent(false, true, midiNote, velocity);
}

void ChordPadVSTAudioProcessor::guiKeyOff(int midiNote)
{
    if (midiNote < 0 || midiNote > 127)
        return;
    pushGuiEvent(false, false, midiNote, 0);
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
