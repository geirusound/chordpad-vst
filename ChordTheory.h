#pragma once

//==============================================================================
// ChordTheory — a 1:1 C++ port of the iOS ChordPad's ChordTheory.swift.
//
// Pure standard-library C++ (no JUCE), so the theory and the chord
// detector can be unit-tested on their own (see tests/ChordTheoryTest.cpp).
//
// Note names are spelled with sharps, exactly like the iOS app.
// The flat sign in suffixes ("m7♭5") is written as explicit UTF-8 byte
// escapes so the source survives any compiler source-charset setting.

#include <array>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace chordpad
{

//==============================================================================
/** Pitch-class note names, sharps only: index 0 = C ... 11 = B. */
const char* noteName(int pitchClass);

/** e.g. MIDI 60 -> "C4" */
std::string noteNameWithOctave(int midiNote);

//==============================================================================
enum class ChordType : int
{
    Major = 0, Minor, Seven, Sus4, Sus2,
    Maj7, Maj9, SixNine, Add9,
    M7, M9, M11, MMaj7,
    Nine, Thirteen, SevenSus4, M7b5, Dim7, Aug,
    NumTypes
};

/** Suffix appended to the root name, e.g. C + "maj7" -> "Cmaj7". */
std::string suffixFor(ChordType type);

/** Label shown in the editor's type picker, e.g. "Dominant 7". */
std::string pickerNameFor(ChordType type);

/** Semitone intervals from the root. Extensions are >= 12 so the
    voicing naturally spreads them an octave above the root. */
const std::vector<int>& intervalsFor(ChordType type);

/** The type's interval set reduced to pitch classes (intervals mod 12). */
std::set<int> pitchClassSetFor(ChordType type);

//==============================================================================
/** One pad's chord. Field-for-field the iOS `Chord` struct.
    onBass is a pitch class 0...11, or -1 for "no on-bass" (Swift's nil). */
struct Chord
{
    int root = 0;                                   // pitch class 0...11 (0 = C)
    ChordType type = ChordType::Major;
    int octave = 0;                                 // per-pad shift, -2...+2
    std::set<int> mutedPitchClasses;                // editor per-note mutes
    bool singleNote = false;                        // root-only switch
    int onBass = -1;                                // pitch class, or -1

    /** Plain name, e.g. "Cmaj7", "C#m7♭5", without slash/mute notes. */
    std::string name() const;

    /** Name reflecting the per-note mutes (see ChordTheory.cpp). */
    std::string nameReflectingMutes() const;

    /** The pad-face name: mute-reflected name plus "/X" when an
        on-bass other than the root is set. Just the root note name
        in single-note mode. */
    std::string displayName() const;

    /** Names of the constituent pitch classes, e.g. {"C","E","G","B"}. */
    std::vector<std::string> constituentNoteNames() const;

    /** MIDI note of the voicing's root: 48+pc, shifted by `octave`. */
    int rootMidi() const { return 48 + root + octave * 12; }

    /** Single low root note used in Bass mode: 36+pc, shifted by `octave`. */
    int bassNote() const { return 36 + root + octave * 12; }

    /** The on-bass as a MIDI note in the bass register (36+pc),
        or -1 when no on-bass is set. */
    int onBassNote() const;

    /** The single note Bass mode sounds: on-note if set, else bassNote. */
    int effectiveBassNote() const;

    /** The voicing's MIDI notes. Root at 48+pc (shifted by `octave`),
        extensions an octave up (their intervals are >= 12). When
        `rootless` is true the lowest root note is dropped. */
    std::vector<int> voicing(bool rootless) const;

    /** THE shared sounding-notes computation (same rules as iOS):
        - Bass mode: just { effectiveBassNote }.
        - Single-note: just { rootMidi }.
        - Otherwise the voicing (Rootless applied) minus muted pitch
          classes; if that empties the voicing, { rootMidi } alone
          (a pad must never go silent from mutes alone). A set on-bass
          (other than the root's pitch class) is prepended as the
          lowest note and is never muted. */
    std::vector<int> soundingNotes(bool rootless, bool bassMode) const;

    bool operator==(const Chord& other) const
    {
        return root == other.root && type == other.type && octave == other.octave
            && mutedPitchClasses == other.mutedPitchClasses
            && singleNote == other.singleNote && onBass == other.onBass;
    }
    bool operator!=(const Chord& other) const { return ! (*this == other); }
};

//==============================================================================
/** Key Assign tables, ported 1:1 from the iOS KeyAssignment enum.
    Both functions return exactly 8 chords, roots wrapped mod 12.
    `chords` is the diatonic set (Bank A), `colourChords` the
    secondary-dominant / borrowed set (Bank B). */
namespace KeyAssignment
{
    std::array<Chord, 8> chords(int root, bool minor, bool jazz);
    std::array<Chord, 8> colourChords(int root, bool minor, bool jazz);
}

/** The iOS app's factory pad state: Bank A is the hand-picked set,
    Bank B is KeyAssignment::colourChords(C, major, plain). */
std::array<Chord, 8> factoryBankA();
std::array<Chord, 8> factoryBankB();

//==============================================================================
/** Result of chord detection. `suffix` already includes any detection-only
    type (e.g. "7(b9)"); name() composes root + suffix + optional "/bass". */
struct DetectionResult
{
    bool valid = false;
    int root = 0;          // pitch class
    std::string suffix;    // e.g. "m9", "7(b9)", "" for major
    int bassPc = 0;        // pitch class of the lowest sounding note

    /** Full display name, e.g. "Am9", "C/E", "E7(b9)". Empty if !valid. */
    std::string name() const;
};

/** Analyse a set of held MIDI notes (any octave, duplicates ignored)
    and name the chord. Detection candidates are the 19 pad types plus
    the detection-only 7(b9). An exact pitch-class set match wins;
    otherwise the best partial score wins so extensions resolve
    sensibly; ties prefer the candidate whose root is the bass note.
    If the lowest note is not the root, the name gets a "/X" slash.
    Returns valid == false when nothing sensible matches. */
DetectionResult detectChord(const std::vector<int>& heldMidiNotes);

//==============================================================================

//==============================================================================
/** Arpeggiator pattern. Random is generated step-by-step by the
    caller (or by arpeggioSequence for a fixed-length drag file). */
enum class ArpPattern : int
{
    Up = 0, Down, UpDown, Random
};

/** The arpeggiator's note pool: the chord's sounding notes sorted
    ascending, de-duplicated, and expanded by whole octaves when
    `octaves` is 2 (notes above MIDI 127 are dropped). */
std::vector<int> arpeggioPool(const std::vector<int>& notes, int octaves);

/** The repeating step order for Up / Down / UpDown. UpDown does not
    repeat either endpoint. For Random this returns the pool itself;
    use arpeggioSequence to generate a concrete run. */
std::vector<int> arpeggioOrder(const std::vector<int>& notes,
                               ArpPattern pattern, int octaves);

/** A concrete run of `steps` arpeggiator notes. Random runs avoid an
    immediate repeat when the pool has more than one note and are
    reproducible for a given seed (the drag file is one instance). */
std::vector<int> arpeggioSequence(const std::vector<int>& notes,
                                  ArpPattern pattern, int octaves,
                                  int steps, std::uint32_t seed = 1);

/** One note in a drag-to-paste MIDI file, in 480-PPQ ticks. */
struct MidiNoteEvent
{
    int note = 60;
    int startTicks = 0;
    int lengthTicks = 480;
    int velocity = 110;
};

/** Build a format-0, 480-PPQ Standard MIDI File from timed notes.
    Note-offs are ordered before note-ons at the same tick, so a
    repeated pitch at 100% gate re-articulates cleanly. */
std::vector<unsigned char> buildMidiFileBytes(
    const std::vector<MidiNoteEvent>& events);

/** Build a Standard MIDI File (format 0, one track, 480 PPQ) holding
    `notes` as a single chord: all note-ons at tick 0 on channel 1 with
    `velocity`, all note-offs `lengthTicks` later, then End-of-Track.
    Used by the editor's pad drag-and-drop, which hands the bytes to a
    temporary .mid file the user can drop into a DAW. Kept JUCE-free
    (here, rather than in the editor) so the exact bytes the plugin
    writes can be generated and parsed in a standalone test. */
std::vector<unsigned char> buildMidiFileBytes(const std::vector<int>& notes,
                                              int lengthTicks,
                                              int velocity = 110);

//==============================================================================
/** Arpeggiator settings for a progression drag file. stepBeats is the
    step length in quarter notes (1/16 = 0.25); gateFraction is the
    sounding fraction of each step. */
struct ProgressionArpSettings
{
    bool enabled = false;
    ArpPattern pattern = ArpPattern::Up;
    double stepBeats = 0.25;
    double gateFraction = 0.5;
    int octaves = 1;
    int velocity = 110;   // note velocity for every written note
    std::uint32_t seed = 1;
};

/** Build a format-0, 480-PPQ Standard MIDI File holding a chord
    progression: each chord occupies exactly one beat (480 ticks), in
    order, using the live Rootless / Bass settings. With ARP enabled,
    each beat instead holds that chord's arpeggio (pattern / rate /
    gate / octaves as given; Random is one generated instance per
    chord). Used by the SEQ mode drag export; kept JUCE-free so the
    exact bytes can be generated and parsed in a standalone test. */
std::vector<unsigned char> buildProgressionMidiBytes(
    const std::vector<Chord>& chords, bool rootless, bool bassMode,
    const ProgressionArpSettings& arp);

/** Build a format-0, 480-PPQ file holding one chord arpeggiated
    across `lengthTicks` (the single-pad drag while ARP is on).
    Steps start every stepBeats (dotted / triplet / FREE rates
    included); only whole steps that fit are written, each note
    lasting gateFraction of a step. */
std::vector<unsigned char> buildArpeggioMidiBytes(
    const std::vector<int>& notes, int lengthTicks,
    const ProgressionArpSettings& arp);

} // namespace chordpad
