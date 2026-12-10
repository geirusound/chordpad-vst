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
            if (seqPreviewActive)
            {
                // Restart the progression from slot 1 on the next
                // host beat boundary.
                stopSeqNotes(out, 0);
                seqCurrentSlot.store(-1);
                seqCurrentFilledIndex = -1;
                seqNextSlotToPlay = 0;
                seqNextBeatPpq = std::ceil(blockStartPpq - 1.0e-9);
                seqBeatScheduled = true;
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
                    > appliedArpSettings.stepBeats * 1.5
             && (arpSourcePad >= 0 || seqPreviewActive))
    {
        if (arpSourcePad >= 0)
        {
            stopArpNote(out, 0);
            scheduleArpFirstStep(blockStartPpq, true);
        }
        if (seqPreviewActive)
        {
            stopSeqNotes(out, 0);
            seqCurrentSlot.store(-1);
            seqCurrentFilledIndex = -1;
            seqNextSlotToPlay = 0;
            seqNextBeatPpq = std::ceil(blockStartPpq - 1.0e-9);
            seqBeatScheduled = true;
        }
    }
    if (hostPpqKnown)
        havePlayheadPpq = true;

    // Arp control changes made in the editor since the last block.
    applyArpSettingsIfChanged(out, 0, blockStartPpq, transportPlaying);

    // SEQ toggle / slot edits / preview play-stop from the editor.
    applySeqControlChanges(out, 0, blockStartPpq, transportPlaying);

    // TRIG toggle (trigger notes on/off) from the editor.
    applyTrigChange(out, 0, blockStartPpq, transportPlaying);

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
                if (appliedTrig
                    && note >= triggerLowNote && note <= triggerHighNote)
                {
                    triggerPad(note - triggerLowNote, msg.getVelocity(), out, pos,
                               ppqAt(pos), transportPlaying, true);
                }
                else
                {
                    // TRIG off: trigger-range notes are ordinary
                    // notes — forwarded and detected, never firing
                    // pads (piano-roll notes stay notes).
                    if (thru)
                        out.addEvent(msg, pos);
                    if (! heldInputNotes.test((size_t) note))
                    {
                        heldInputNotes.set((size_t) note);
                        inputNoteChannel[(size_t) note] = msg.getChannel();
                        refreshInputNoteState(note);
                        detectionDirty = true;
                    }
                }
            }
            else if (msg.isNoteOff())
            {
                const int note = msg.getNoteNumber();
                if (appliedTrig
                    && note >= triggerLowNote && note <= triggerHighNote)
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
        serviceSeq(out, sample, nowPpq);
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
    settings.stepBeats = getArpStepBeats();
    settings.gateFraction = getArpGateFraction();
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

    // The SEQ preview applies ARP settings within each beat. Rate /
    // gate knob tweaks apply from the next step; structural changes
    // (enable / pattern / octaves) restart the current slot cleanly
    // rather than leaving notes from the old pattern hanging.
    if (seqPreviewActive
        && (settings.enabled != previous.enabled
            || settings.pattern != previous.pattern
            || settings.octaves != previous.octaves))
    {
        stopSeqNotes(out, samplePos);
        if (seqCurrentFilledIndex >= 0)
            seqNextSlotToPlay = seqCurrentFilledIndex;
        seqCurrentSlot.store(-1);
        seqCurrentFilledIndex = -1;
        seqNextBeatPpq = transportPlaying ? std::ceil(nowPpq - 1.0e-9) : nowPpq;
        seqBeatScheduled = true;
    }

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

    if (settings.stepBeats != previous.stepBeats && arpStepScheduled)
    {
        // Keep the current step's phase: the next step moves to
        // last-step + new step length (immediately if already past).
        arpNextStepPpq = arpLastStepPpq + settings.stepBeats;
        if (arpCurrentNote >= 0)
            arpNoteOffPpq = arpLastStepPpq
                + settings.stepBeats * settings.gateFraction;
    }
    else if (settings.gateFraction != previous.gateFraction && arpCurrentNote >= 0)
    {
        arpNoteOffPpq = arpLastStepPpq
            + settings.stepBeats * settings.gateFraction;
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
        const double step = appliedArpSettings.stepBeats;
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

    const double stepPpq = appliedArpSettings.stepBeats;
    const double gatePpq = stepPpq * appliedArpSettings.gateFraction;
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

        // Live VEL knob value, so turning it mid-hold takes effect
        // from the next step.
        const int velocity = velocityFlag.load();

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

void ChordPadVSTAudioProcessor::triggerPad(int index, int /*velocity*/,
                                           juce::MidiBuffer& out, int samplePos,
                                           double pressPpq, bool transportPlaying,
                                           bool fromMidi)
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
    // Pad velocity comes from the VEL knob, whether the pad was
    // clicked or fired by a trigger note.
    held.velocity = velocityFlag.load();
    held.fromMidi = fromMidi;
    chordpad::Chord chord;
    {
        juce::ScopedLock lock(configLock);
        chord = pads[(size_t) index];
        held.notes = chord.soundingNotes(rootlessFlag.load(),
                                         bassModeFlag.load());
    }
    heldPads.push_back(held);
    padActive[(size_t) index].store(true);

    // The big readout shows the pressed pad's chord, and in SEQ mode
    // the press also appends a snapshot of the chord definition
    // (Rootless/Bass stay live settings, applied at preview/export).
    setDisplayChord(juce::String::fromUTF8(chord.displayName().c_str()),
                    DisplaySource::Pad, index);
    if (seqEnabledFlag.load())
        appendSeqSlot(index, chord);

    if (appliedArpSettings.enabled)
        startArpForMostRecentPad(out, samplePos, pressPpq, transportPlaying);
    else
        soundBlockPad(held, out, samplePos);
}

void ChordPadVSTAudioProcessor::applyTrigChange(
    juce::MidiBuffer& out, int samplePos, double nowPpq,
    bool transportPlaying)
{
    const bool trig = trigFlag.load();
    if (trig == appliedTrig)
        return;
    appliedTrig = trig;

    if (! trig)
    {
        // Turning TRIG off mid-hold: pads fired by trigger notes are
        // released now, since their note-offs will henceforth be
        // treated as ordinary notes. Mouse-held pads keep sounding.
        std::vector<int> toRelease;
        for (const auto& held : heldPads)
            if (held.fromMidi)
                toRelease.push_back(held.index);
        for (int index : toRelease)
            releasePad(index, out, samplePos, nowPpq, transportPlaying);
    }
    else
    {
        // Turning TRIG on while trigger-range notes are held as
        // ordinary notes: close them out (forwarded note-off +
        // detection release) so nothing sticks when the keys lift.
        for (int note = triggerLowNote; note <= triggerHighNote; ++note)
        {
            if (! heldInputNotes.test((size_t) note))
                continue;
            heldInputNotes.reset((size_t) note);
            refreshInputNoteState(note);
            detectionDirty = true;
            if (thruFlag.load())
                out.addEvent(juce::MidiMessage::noteOff(
                                 inputNoteChannel[(size_t) note], note),
                             samplePos);
        }
    }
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

    // Readout: fall back to another still-held pad, else keep the
    // released pad's chord shown dimmed.
    {
        juce::ScopedLock lock(displayNameLock);
        if (displaySource == DisplaySource::Pad && displaySourcePad == index)
        {
            if (! heldPads.empty())
            {
                const int fallback = heldPads.back().index;
                juce::ScopedLock configScopedLock(configLock);
                displayChordName = juce::String::fromUTF8(
                    pads[(size_t) fallback].displayName().c_str());
                displaySourcePad = fallback;
                displayChordActive.store(true);
            }
            else if (! restoreSeqDisplayLocked())
            {
                displayChordActive.store(false);
            }
        }
    }

    // Fall back to another still-held pad, if there is one.
    if (wasSource)
        startArpForMostRecentPad(out, samplePos, releasePpq, transportPlaying);
}

void ChordPadVSTAudioProcessor::guiKeyNoteOn(int midiNote, int /*velocity*/,
                                             juce::MidiBuffer& out, int samplePos)
{
    if (midiNote < 0 || midiNote > 127 || heldGuiNotes.test((size_t) midiNote))
        return;

    heldGuiNotes.set((size_t) midiNote);
    refreshInputNoteState(midiNote);
    detectionDirty = true;
    // On-screen keyboard velocity comes from the VEL knob (hardware
    // keyboard notes forwarded by THRU keep their own velocity).
    out.addEvent(juce::MidiMessage::noteOn(
                     1, midiNote, (juce::uint8) velocityFlag.load()),
                 samplePos);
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
    stopSeqNotes(out, samplePos);
    seqPreviewActive = false;
    seqBeatScheduled = false;
    seqCurrentSlot.store(-1);
    seqCurrentFilledIndex = -1;
    seqPlayingFlag.store(false);
    displayChordActive.store(false); // last chord stays, dimmed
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
    if (result.valid)
    {
        // Most recent event wins: a detected keyboard chord takes
        // over the readout from pads / SEQ preview.
        setDisplayChord(juce::String::fromUTF8(result.name().c_str()),
                        DisplaySource::Input);
    }
    else
    {
        // Keys released (or no sensible chord): keep the last chord
        // shown, dimmed, instead of snapping back to "—".
        dimDisplayChord(DisplaySource::Input);
    }
}

void ChordPadVSTAudioProcessor::setDisplayChord(const juce::String& name,
                                                DisplaySource source,
                                                int sourcePad)
{
    juce::ScopedLock lock(displayNameLock);
    displayChordName = name;
    displaySource = source;
    displaySourcePad = sourcePad;
    displayChordActive.store(true);
}

bool ChordPadVSTAudioProcessor::restoreSeqDisplayLocked()
{
    if (! seqPreviewActive || seqCurrentSlot.load() < 0)
        return false;
    const auto slots = getSeqSlots();
    const auto& slot = slots[(size_t) seqCurrentSlot.load()];
    if (! slot.filled)
        return false;
    displayChordName = juce::String::fromUTF8(
        slot.chord.displayName().c_str());
    displaySource = DisplaySource::Seq;
    displaySourcePad = -1;
    displayChordActive.store(true);
    return true;
}

void ChordPadVSTAudioProcessor::dimDisplayChord(DisplaySource source,
                                                int sourcePad)
{
    juce::ScopedLock lock(displayNameLock);
    if (displaySource == source
        && (source != DisplaySource::Pad || displaySourcePad == sourcePad)
        && ! (source != DisplaySource::Seq && restoreSeqDisplayLocked()))
        displayChordActive.store(false);
}

//==============================================================================
// SEQ mode
//==============================================================================
void ChordPadVSTAudioProcessor::appendSeqSlot(int padIndex,
                                              const chordpad::Chord& chord)
{
    const int count = juce::jlimit(1, maxSeqSlots, seqSlotCountFlag.load());
    juce::ScopedLock lock(configLock);
    const int cursor = juce::jlimit(0, count - 1, seqCursor.load());
    seqSlots[(size_t) cursor] = { true, chord, padIndex };
    seqCursor.store((cursor + 1) % count); // wraps, overwriting in order
    seqVersion.fetch_add(1);
}

std::vector<std::pair<int, ChordPadVSTAudioProcessor::SeqSlot>>
ChordPadVSTAudioProcessor::filledSeqSlots() const
{
    const int count = juce::jlimit(1, maxSeqSlots, seqSlotCountFlag.load());
    std::vector<std::pair<int, SeqSlot>> filled;
    juce::ScopedLock lock(const_cast<juce::CriticalSection&>(configLock));
    for (int i = 0; i < count; ++i)
        if (seqSlots[(size_t) i].filled)
            filled.push_back({ i, seqSlots[(size_t) i] });
    return filled;
}

std::array<ChordPadVSTAudioProcessor::SeqSlot,
           ChordPadVSTAudioProcessor::maxSeqSlots>
ChordPadVSTAudioProcessor::getSeqSlots() const
{
    juce::ScopedLock lock(const_cast<juce::CriticalSection&>(configLock));
    return seqSlots;
}

void ChordPadVSTAudioProcessor::setSeqSlotCount(int count)
{
    count = count >= 8 ? 8 : 4;
    if (seqSlotCountFlag.exchange(count) == count)
        return;
    {
        juce::ScopedLock lock(configLock);
        for (int i = count; i < maxSeqSlots; ++i)
            seqSlots[(size_t) i] = SeqSlot {};
        seqCursor.store(seqCursor.load() % count);
    }
    seqVersion.fetch_add(1);
    seqEditVersion.fetch_add(1);
}

void ChordPadVSTAudioProcessor::clearSeq()
{
    {
        juce::ScopedLock lock(configLock);
        seqSlots.fill(SeqSlot {});
        seqCursor.store(0);
    }
    seqVersion.fetch_add(1);
    seqEditVersion.fetch_add(1);
}

void ChordPadVSTAudioProcessor::removeSeqSlot(int index)
{
    const int count = juce::jlimit(1, maxSeqSlots, seqSlotCountFlag.load());
    if (index < 0 || index >= count)
        return;
    {
        juce::ScopedLock lock(configLock);
        if (! seqSlots[(size_t) index].filled)
            return;
        int filledBefore = 0;
        for (int i = 0; i < count; ++i)
            if (seqSlots[(size_t) i].filled)
                ++filledBefore;
        for (int i = index; i + 1 < count; ++i)
            seqSlots[(size_t) i] = seqSlots[(size_t) (i + 1)];
        seqSlots[(size_t) (count - 1)] = SeqSlot {};
        // Cursor: while filling, it tracks the end; after a removal
        // from a full sequence, the next press fills the freed end
        // slot before wrapping back into overwrite order.
        if (filledBefore >= count)
            seqCursor.store(count - 1);
        else if (seqCursor.load() > index)
            seqCursor.store(seqCursor.load() - 1);
    }
    seqVersion.fetch_add(1);
    seqEditVersion.fetch_add(1);
}

void ChordPadVSTAudioProcessor::moveSeqSlot(int fromIndex, int toIndex)
{
    const int count = juce::jlimit(1, maxSeqSlots, seqSlotCountFlag.load());
    if (fromIndex < 0 || fromIndex >= count
        || toIndex < 0 || toIndex >= count || fromIndex == toIndex)
        return;
    {
        juce::ScopedLock lock(configLock);
        if (! seqSlots[(size_t) fromIndex].filled
            || ! seqSlots[(size_t) toIndex].filled)
            return;
        const auto moved = seqSlots[(size_t) fromIndex];
        if (fromIndex < toIndex)
            for (int i = fromIndex; i < toIndex; ++i)
                seqSlots[(size_t) i] = seqSlots[(size_t) (i + 1)];
        else
            for (int i = fromIndex; i > toIndex; --i)
                seqSlots[(size_t) i] = seqSlots[(size_t) (i - 1)];
        seqSlots[(size_t) toIndex] = moved;

        // Keep the preview highlight and the fill cursor pointing at
        // the same chords after the permutation.
        auto remap = [fromIndex, toIndex] (int index)
        {
            if (index == fromIndex)
                return toIndex;
            if (fromIndex < index && index <= toIndex)
                return index - 1;
            if (toIndex <= index && index < fromIndex)
                return index + 1;
            return index;
        };
        if (seqCurrentSlot.load() >= 0)
            seqCurrentSlot.store(remap(seqCurrentSlot.load()));
        seqCursor.store(remap(seqCursor.load()));
    }
    // Deliberately no seqEditVersion bump: a running preview keeps
    // sounding the current beat (no stuck notes) and picks up the
    // new order from the next beat, since it re-reads the filled
    // slots every beat.
    seqVersion.fetch_add(1);
}

void ChordPadVSTAudioProcessor::seqNoteOn(int note, juce::MidiBuffer& out,
                                          int samplePos)
{
    if (note < 0 || note > 127)
        return;
    if (noteRefCount[(size_t) note]++ == 0)
    {
        out.addEvent(juce::MidiMessage::noteOn(
                         1, note, (juce::uint8) velocityFlag.load()),
                     samplePos);
        outputNoteState[(size_t) note].store(true);
    }
}

void ChordPadVSTAudioProcessor::seqNoteOff(int note, juce::MidiBuffer& out,
                                           int samplePos)
{
    if (note < 0 || note > 127)
        return;
    if (--noteRefCount[(size_t) note] <= 0)
    {
        noteRefCount[(size_t) note] = 0;
        out.addEvent(juce::MidiMessage::noteOff(1, note), samplePos);
        outputNoteState[(size_t) note].store(false);
    }
}

void ChordPadVSTAudioProcessor::stopSeqNotes(juce::MidiBuffer& out,
                                             int samplePos)
{
    for (int note : seqBlockNotes)
        seqNoteOff(note, out, samplePos);
    seqBlockNotes.clear();
    if (seqArpCurrentNote >= 0)
    {
        seqNoteOff(seqArpCurrentNote, out, samplePos);
        seqArpCurrentNote = -1;
    }
    seqArpOrder.clear();
}

void ChordPadVSTAudioProcessor::startSeqPreview(double nowPpq,
                                                bool transportPlaying)
{
    seqPreviewActive = true;
    seqNextSlotToPlay = 0;
    seqCurrentFilledIndex = -1;
    seqCurrentSlot.store(-1);
    seqNextBeatPpq = transportPlaying ? std::ceil(nowPpq - 1.0e-9) : nowPpq;
    seqBeatScheduled = true;
}

void ChordPadVSTAudioProcessor::stopSeqPreview(juce::MidiBuffer& out,
                                               int samplePos)
{
    stopSeqNotes(out, samplePos);
    seqPreviewActive = false;
    seqBeatScheduled = false;
    seqCurrentSlot.store(-1);
    seqCurrentFilledIndex = -1;
    dimDisplayChord(DisplaySource::Seq);
}

void ChordPadVSTAudioProcessor::applySeqControlChanges(
    juce::MidiBuffer& out, int samplePos, double nowPpq,
    bool transportPlaying)
{
    const bool enabled = seqEnabledFlag.load();
    if (enabled != appliedSeqEnabled)
    {
        appliedSeqEnabled = enabled;
        if (! enabled)
        {
            // Sequence is retained for when SEQ comes back on.
            stopSeqPreview(out, samplePos);
            seqPlayingFlag.store(false);
        }
    }
    if (! enabled)
        return;

    const int editVersion = seqEditVersion.load();
    if (editVersion != appliedSeqEditVersion)
    {
        appliedSeqEditVersion = editVersion;
        if (seqPreviewActive)
        {
            // Structural edit mid-preview: silence the current beat
            // and restart the (new) sequence cleanly.
            stopSeqNotes(out, samplePos);
            seqCurrentSlot.store(-1);
            seqCurrentFilledIndex = -1;
            seqNextSlotToPlay = 0;
            if (filledSeqSlots().empty())
            {
                stopSeqPreview(out, samplePos);
                seqPlayingFlag.store(false);
            }
            else
            {
                seqNextBeatPpq = transportPlaying
                                     ? std::ceil(nowPpq - 1.0e-9)
                                     : nowPpq;
                seqBeatScheduled = true;
            }
        }
    }

    const bool wantPlay = seqPlayingFlag.load();
    if (wantPlay && ! seqPreviewActive)
    {
        if (filledSeqSlots().empty())
            seqPlayingFlag.store(false);
        else
            startSeqPreview(nowPpq, transportPlaying);
    }
    else if (! wantPlay && seqPreviewActive)
    {
        stopSeqPreview(out, samplePos);
    }
}

void ChordPadVSTAudioProcessor::serviceSeq(juce::MidiBuffer& out,
                                           int samplePos, double nowPpq)
{
    if (! seqPreviewActive || ! seqBeatScheduled)
        return;

    constexpr double eps = 1.0e-9;
    const double stepPpq = appliedArpSettings.stepBeats;

    // Host loop / long gap: skip whole missed beats instead of
    // bursting through them in one sample.
    if (seqNextBeatPpq < nowPpq - 1.0)
    {
        const auto missed = (long long) std::floor(nowPpq - seqNextBeatPpq);
        seqNextSlotToPlay += (int) missed;
        seqNextBeatPpq += (double) missed;
        stopSeqNotes(out, samplePos);
    }
    // Likewise skip missed arp steps inside the current beat.
    if (! seqArpOrder.empty() && seqArpNextStepPpq < seqBeatEndPpq - eps
        && seqArpNextStepPpq < nowPpq - stepPpq)
    {
        const auto missed = (long long) std::floor(
            (nowPpq - seqArpNextStepPpq) / stepPpq);
        seqArpStepCounter += missed;
        seqArpNextStepPpq += (double) missed * stepPpq;
        if (seqArpCurrentNote >= 0 && seqArpNoteOffPpq <= nowPpq + eps)
        {
            seqNoteOff(seqArpCurrentNote, out, samplePos);
            seqArpCurrentNote = -1;
        }
    }

    // Arp gate note-off inside the beat.
    if (seqArpCurrentNote >= 0 && seqArpNoteOffPpq <= nowPpq + eps
        && seqArpNoteOffPpq <= seqNextBeatPpq + eps)
    {
        seqNoteOff(seqArpCurrentNote, out, samplePos);
        seqArpCurrentNote = -1;
    }

    while (seqPreviewActive && seqBeatScheduled)
    {
        if (seqNextBeatPpq <= nowPpq + eps)
        {
            // ---- Start the next beat ----------------------------------
            stopSeqNotes(out, samplePos);
            const auto filled = filledSeqSlots();
            if (filled.empty())
            {
                stopSeqPreview(out, samplePos);
                seqPlayingFlag.store(false);
                return;
            }

            const int filledIndex = ((seqNextSlotToPlay % (int) filled.size())
                                     + (int) filled.size())
                                    % (int) filled.size();
            const auto& slot = filled[(size_t) filledIndex].second;
            seqCurrentFilledIndex = filledIndex;
            seqCurrentSlot.store(filled[(size_t) filledIndex].first);
            seqNextSlotToPlay = filledIndex + 1;

            const double beatStart = seqNextBeatPpq;
            seqBeatEndPpq = beatStart + 1.0;
            seqNextBeatPpq = seqBeatEndPpq;

            // The readout follows the sounding slot.
            setDisplayChord(
                juce::String::fromUTF8(slot.chord.displayName().c_str()),
                DisplaySource::Seq);

            const auto notes = slot.chord.soundingNotes(rootlessFlag.load(),
                                                        bassModeFlag.load());
            if (appliedArpSettings.enabled)
            {
                seqArpOrder = chordpad::arpeggioOrder(
                    notes, appliedArpSettings.pattern,
                    appliedArpSettings.octaves);
                seqArpStepCounter = 0;
                seqArpPreviousRandomNote = -1;
                seqArpNextStepPpq = beatStart;
            }
            else
            {
                seqBlockNotes = notes;
                for (int note : seqBlockNotes)
                    seqNoteOn(note, out, samplePos);
            }
            continue;
        }

        if (! seqArpOrder.empty() && seqArpNextStepPpq <= nowPpq + eps
            && seqArpNextStepPpq < seqBeatEndPpq - eps)
        {
            // ---- One arp step inside the beat -------------------------
            if (seqArpCurrentNote >= 0)
            {
                seqNoteOff(seqArpCurrentNote, out, samplePos);
                seqArpCurrentNote = -1;
            }

            int note = -1;
            if (appliedArpSettings.pattern == chordpad::ArpPattern::Random)
            {
                if (seqArpOrder.size() == 1)
                {
                    note = seqArpOrder[0];
                }
                else
                {
                    std::uniform_int_distribution<size_t> pick(
                        0, seqArpOrder.size() - 1);
                    do { note = seqArpOrder[pick(arpRng)]; }
                    while (note == seqArpPreviousRandomNote);
                }
                seqArpPreviousRandomNote = note;
            }
            else
            {
                note = seqArpOrder[(size_t) (seqArpStepCounter
                                             % (long long) seqArpOrder.size())];
            }

            if (note >= 0 && note <= 127)
            {
                seqNoteOn(note, out, samplePos);
                seqArpCurrentNote = note;
            }

            const double gatePpq = stepPpq
                * appliedArpSettings.gateFraction;
            seqArpNoteOffPpq = std::min(seqArpNextStepPpq + gatePpq,
                                        seqBeatEndPpq);
            seqArpNextStepPpq += stepPpq;
            ++seqArpStepCounter;
            continue;
        }

        break;
    }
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

juce::String ChordPadVSTAudioProcessor::getDisplayChordName() const
{
    juce::ScopedLock lock(const_cast<juce::CriticalSection&>(displayNameLock));
    return displayChordName;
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
