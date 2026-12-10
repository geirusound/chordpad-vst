#include "ChordTheory.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <random>

namespace chordpad
{

namespace
{
    // U+266D MUSIC FLAT SIGN as raw UTF-8 bytes, kept out of string
    // literals' hex-escape reach by concatenation where a hex digit
    // could follow (e.g. "m7" + FLAT + "5").
    const std::string flatSign = "\xE2\x99\xAD";

    int wrapPc(int pc) { return ((pc % 12) + 12) % 12; }
}

//==============================================================================
const char* noteName(int pitchClass)
{
    static const char* const names[12] =
        { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return names[wrapPc(pitchClass)];
}

std::string noteNameWithOctave(int midiNote)
{
    return std::string(noteName(midiNote)) + std::to_string(midiNote / 12 - 1);
}

//==============================================================================
std::string suffixFor(ChordType type)
{
    switch (type)
    {
        case ChordType::Major:     return "";
        case ChordType::Minor:     return "m";
        case ChordType::Seven:     return "7";
        case ChordType::Sus4:      return "sus4";
        case ChordType::Sus2:      return "sus2";
        case ChordType::Maj7:      return "maj7";
        case ChordType::Maj9:      return "maj9";
        case ChordType::SixNine:   return "6/9";
        case ChordType::Add9:      return "add9";
        case ChordType::M7:        return "m7";
        case ChordType::M9:        return "m9";
        case ChordType::M11:       return "m11";
        case ChordType::MMaj7:     return "m(maj7)";
        case ChordType::Nine:      return "9";
        case ChordType::Thirteen:  return "13";
        case ChordType::SevenSus4: return "7sus4";
        case ChordType::M7b5:      return "m7" + flatSign + "5";
        case ChordType::Dim7:      return "dim7";
        case ChordType::Aug:       return "aug";
        case ChordType::NumTypes:  break;
    }
    return "";
}

std::string pickerNameFor(ChordType type)
{
    switch (type)
    {
        case ChordType::Major:     return "Major";
        case ChordType::Minor:     return "Minor";
        case ChordType::Seven:     return "Dominant 7";
        case ChordType::Sus4:      return "sus4";
        case ChordType::Sus2:      return "sus2";
        case ChordType::Maj7:      return "maj7";
        case ChordType::Maj9:      return "maj9";
        case ChordType::SixNine:   return "6/9";
        case ChordType::Add9:      return "add9";
        case ChordType::M7:        return "m7";
        case ChordType::M9:        return "m9";
        case ChordType::M11:       return "m11";
        case ChordType::MMaj7:     return "m(maj7)";
        case ChordType::Nine:      return "9";
        case ChordType::Thirteen:  return "13";
        case ChordType::SevenSus4: return "7sus4";
        case ChordType::M7b5:      return "m7" + flatSign + "5";
        case ChordType::Dim7:      return "dim7";
        case ChordType::Aug:       return "aug";
        case ChordType::NumTypes:  break;
    }
    return "";
}

const std::vector<int>& intervalsFor(ChordType type)
{
    static const std::map<ChordType, std::vector<int>> table = {
        { ChordType::Major,     { 0, 4, 7 } },
        { ChordType::Minor,     { 0, 3, 7 } },
        { ChordType::Seven,     { 0, 4, 7, 10 } },
        { ChordType::Sus4,      { 0, 5, 7 } },
        { ChordType::Sus2,      { 0, 2, 7 } },
        { ChordType::Maj7,      { 0, 4, 7, 11 } },
        { ChordType::Maj9,      { 0, 4, 7, 11, 14 } },
        { ChordType::SixNine,   { 0, 4, 7, 9, 14 } },
        { ChordType::Add9,      { 0, 4, 7, 14 } },
        { ChordType::M7,        { 0, 3, 7, 10 } },
        { ChordType::M9,        { 0, 3, 7, 10, 14 } },
        { ChordType::M11,       { 0, 3, 7, 10, 14, 17 } },
        { ChordType::MMaj7,     { 0, 3, 7, 11 } },
        { ChordType::Nine,      { 0, 4, 7, 10, 14 } },
        { ChordType::Thirteen,  { 0, 4, 7, 10, 21 } },
        { ChordType::SevenSus4, { 0, 5, 7, 10 } },
        { ChordType::M7b5,      { 0, 3, 6, 10 } },
        { ChordType::Dim7,      { 0, 3, 6, 9 } },
        { ChordType::Aug,       { 0, 4, 8 } },
    };
    return table.at(type);
}

std::set<int> pitchClassSetFor(ChordType type)
{
    std::set<int> result;
    for (int interval : intervalsFor(type))
        result.insert(wrapPc(interval));
    return result;
}

//==============================================================================
std::string Chord::name() const
{
    return std::string(noteName(root)) + suffixFor(type);
}

std::vector<std::string> Chord::constituentNoteNames() const
{
    std::vector<std::string> result;
    for (int interval : intervalsFor(type))
        result.emplace_back(noteName(root + interval));
    return result;
}

int Chord::onBassNote() const
{
    if (onBass < 0)
        return -1;
    return 36 + wrapPc(onBass) + octave * 12;
}

int Chord::effectiveBassNote() const
{
    const int on = onBassNote();
    return on >= 0 ? on : bassNote();
}

std::vector<int> Chord::voicing(bool rootless) const
{
    std::vector<int> notes;
    for (int interval : intervalsFor(type))
        notes.push_back(rootMidi() + interval);

    if (rootless)
    {
        const int rm = rootMidi();
        notes.erase(std::remove(notes.begin(), notes.end(), rm), notes.end());
    }
    return notes;
}

std::vector<int> Chord::soundingNotes(bool rootless, bool bassMode) const
{
    if (bassMode)
        return { effectiveBassNote() };

    if (singleNote)
        return { rootMidi() };

    std::vector<int> notes;
    for (int n : voicing(rootless))
        if (mutedPitchClasses.count(wrapPc(n)) == 0)
            notes.push_back(n);

    std::vector<int> base = notes.empty() ? std::vector<int> { rootMidi() } : notes;

    if (onBass >= 0 && wrapPc(onBass) != root)
    {
        std::vector<int> result { onBassNote() };
        result.insert(result.end(), base.begin(), base.end());
        return result;
    }
    return base;
}

std::string Chord::nameReflectingMutes() const
{
    if (mutedPitchClasses.empty())
        return name();

    const std::string rootName = noteName(root);

    std::set<int> voicingPCs;
    for (int interval : intervalsFor(type))
        voicingPCs.insert(wrapPc(interval));

    std::set<int> mutedPCs;
    for (int pc : mutedPitchClasses)
        mutedPCs.insert(wrapPc(pc - root));

    std::set<int> remaining;
    for (int pc : voicingPCs)
        if (mutedPCs.count(pc) == 0)
            remaining.insert(pc);

    // Mutes that touch no note of this voicing change nothing.
    if (remaining == voicingPCs)
        return name();

    if (remaining.empty())
        return rootName;

    if (remaining == std::set<int> { 0, 7 })
        return rootName + "5";

    if (remaining == std::set<int> { 0 })
        return rootName;

    for (int t = 0; t < (int) ChordType::NumTypes; ++t)
    {
        const auto other = (ChordType) t;
        if (other == type)
            continue;
        if (pitchClassSetFor(other) == remaining)
            return rootName + suffixFor(other);
    }

    // "(no...)" annotations, slots in root/3/5/7 order.
    std::set<std::string> slotSet;
    for (int pc : mutedPCs)
    {
        if (voicingPCs.count(pc) == 0)
            continue;
        std::string slot;
        if (pc == 0)                        slot = "root";
        else if (pc == 2 || pc == 3 || pc == 4 || pc == 5) slot = "3";
        else if (pc == 6 || pc == 7 || pc == 8)            slot = "5";
        else                                               slot = "7";
        slotSet.insert(slot);
    }
    if (slotSet.empty())
        return name();

    static const char* const order[4] = { "root", "3", "5", "7" };
    std::string joined;
    for (const char* slotName : order)
    {
        if (slotSet.count(slotName) == 0)
            continue;
        if (! joined.empty())
            joined += ",";
        joined += (std::string(slotName) == "root") ? " root" : slotName;
    }
    return name() + "(no" + joined + ")";
}

std::string Chord::displayName() const
{
    if (singleNote)
        return noteName(root);

    std::string result = nameReflectingMutes();
    if (onBass >= 0 && wrapPc(onBass) != root)
        result += "/" + std::string(noteName(onBass));
    return result;
}

//==============================================================================
namespace KeyAssignment
{

namespace
{
    struct Entry { int offset; ChordType type; };

    std::array<Chord, 8> build(int root, const Entry (&table)[8])
    {
        std::array<Chord, 8> result;
        for (int i = 0; i < 8; ++i)
        {
            result[i].root = wrapPc(root + table[i].offset);
            result[i].type = table[i].type;
        }
        return result;
    }
}

std::array<Chord, 8> chords(int root, bool minor, bool jazz)
{
    // Natural minor, jazzy: i m9, iiø m7♭5, III maj9, iv m11,
    // V 9 (dominant, harmonic-minor practice), VI maj9, VII 13,
    // i m(maj7) as the tonic variation.
    static const Entry minorJazz[8] = {
        { 0, ChordType::M9 }, { 2, ChordType::M7b5 }, { 3, ChordType::Maj9 },
        { 5, ChordType::M11 }, { 7, ChordType::Nine }, { 8, ChordType::Maj9 },
        { 10, ChordType::Thirteen }, { 0, ChordType::MMaj7 }
    };
    // Major, jazzy: I maj9, ii m9, iii m7, IV maj9, V 13, vi m9,
    // viiø m7♭5, I 6/9 as the tonic variation.
    static const Entry majorJazz[8] = {
        { 0, ChordType::Maj9 }, { 2, ChordType::M9 }, { 4, ChordType::M7 },
        { 5, ChordType::Maj9 }, { 7, ChordType::Thirteen }, { 9, ChordType::M9 },
        { 11, ChordType::M7b5 }, { 0, ChordType::SixNine }
    };
    // Natural minor, plain: i, iiø m7♭5, III, iv, V 7 (dominant,
    // harmonic-minor practice), VI, VII, i.
    static const Entry minorPlain[8] = {
        { 0, ChordType::Minor }, { 2, ChordType::M7b5 }, { 3, ChordType::Major },
        { 5, ChordType::Minor }, { 7, ChordType::Seven }, { 8, ChordType::Major },
        { 10, ChordType::Major }, { 0, ChordType::Minor }
    };
    // Major, plain: I, ii, iii, IV, V 7, vi, viiø m7♭5, I.
    static const Entry majorPlain[8] = {
        { 0, ChordType::Major }, { 2, ChordType::Minor }, { 4, ChordType::Minor },
        { 5, ChordType::Major }, { 7, ChordType::Seven }, { 9, ChordType::Minor },
        { 11, ChordType::M7b5 }, { 0, ChordType::Major }
    };

    if (minor) return build(root, jazz ? minorJazz : minorPlain);
    return build(root, jazz ? majorJazz : majorPlain);
}

std::array<Chord, 8> colourChords(int root, bool minor, bool jazz)
{
    // Natural minor, jazzy: V/V 9, V/iv 9 (iv sits at +5, so its
    // dominant a fifth above lands back on the tonic, offset 0),
    // V/VI 13, V/VII 9, IV 6/9 (Dorian colour), ♭II maj9
    // (Neapolitan), ii m9 (Dorian ii), I maj9 (parallel-major tonic).
    static const Entry minorJazz[8] = {
        { 2, ChordType::Nine }, { 0, ChordType::Nine }, { 3, ChordType::Thirteen },
        { 5, ChordType::Nine }, { 5, ChordType::SixNine }, { 1, ChordType::Maj9 },
        { 2, ChordType::M9 }, { 0, ChordType::Maj9 }
    };
    // Major, jazzy: II 9, III 9, VI 13, VII 9 (secondary dominants in
    // 9/13 dress), ♭VII maj9, iv 9 (m9), ♭VI maj9 and i 9 (m9)
    // borrowed from the parallel minor.
    static const Entry majorJazz[8] = {
        { 2, ChordType::Nine }, { 4, ChordType::Nine }, { 9, ChordType::Thirteen },
        { 11, ChordType::Nine }, { 10, ChordType::Maj9 }, { 5, ChordType::M9 },
        { 8, ChordType::Maj9 }, { 0, ChordType::M9 }
    };
    // Natural minor, plain: V/V, V/iv (root = the tonic itself),
    // V/VI, V/VII, IV (Dorian colour), ♭II (Neapolitan), ii (Dorian —
    // a full minor triad, unlike Bank A's ii°), I (parallel major).
    static const Entry minorPlain[8] = {
        { 2, ChordType::Seven }, { 0, ChordType::Seven }, { 3, ChordType::Seven },
        { 5, ChordType::Seven }, { 5, ChordType::Major }, { 1, ChordType::Major },
        { 2, ChordType::Minor }, { 0, ChordType::Major }
    };
    // Major, plain: II 7 (V/V), III 7 (V/vi), VI 7 (V/ii), VII 7
    // (V/iii), then ♭VII, iv and ♭VI borrowed from the parallel
    // minor, and i, the parallel-minor tonic.
    static const Entry majorPlain[8] = {
        { 2, ChordType::Seven }, { 4, ChordType::Seven }, { 9, ChordType::Seven },
        { 11, ChordType::Seven }, { 10, ChordType::Major }, { 5, ChordType::Minor },
        { 8, ChordType::Major }, { 0, ChordType::Minor }
    };

    if (minor) return build(root, jazz ? minorJazz : minorPlain);
    return build(root, jazz ? majorJazz : majorPlain);
}

} // namespace KeyAssignment

//==============================================================================
std::array<Chord, 8> factoryBankA()
{
    std::array<Chord, 8> bank;
    auto make = [] (int root, ChordType type)
    {
        Chord c;
        c.root = root;
        c.type = type;
        return c;
    };
    bank[0] = make(0, ChordType::Major);   // C
    bank[1] = make(7, ChordType::Major);   // G
    bank[2] = make(9, ChordType::Minor);   // Am
    bank[3] = make(4, ChordType::Minor);   // Em
    bank[4] = make(5, ChordType::Major);   // F
    bank[5] = make(2, ChordType::Minor);   // Dm
    bank[6] = make(10, ChordType::Major);  // Bb (spelled A#)
    bank[7] = make(9, ChordType::Minor);   // Am
    return bank;
}

std::array<Chord, 8> factoryBankB()
{
    return KeyAssignment::colourChords(0, false, false);
}

//==============================================================================
std::string DetectionResult::name() const
{
    if (! valid)
        return {};
    std::string result = std::string(noteName(root)) + suffix;
    if (bassPc != root)
        result += "/" + std::string(noteName(bassPc));
    return result;
}

DetectionResult detectChord(const std::vector<int>& heldMidiNotes)
{
    DetectionResult result;

    if (heldMidiNotes.empty())
        return result;

    std::set<int> heldPcs;
    int lowest = heldMidiNotes.front();
    for (int n : heldMidiNotes)
    {
        heldPcs.insert(wrapPc(n));
        lowest = std::min(lowest, n);
    }
    const int bassPc = wrapPc(lowest);
    result.bassPc = bassPc;

    // Candidate types: the 19 pad types (suffix + pitch-class set,
    // relative to the candidate root) plus the detection-only 7(b9).
    struct Candidate { std::string suffix; std::set<int> pcs; };
    static const std::vector<Candidate> candidates = []
    {
        std::vector<Candidate> list;
        for (int t = 0; t < (int) ChordType::NumTypes; ++t)
            list.push_back({ suffixFor((ChordType) t), pitchClassSetFor((ChordType) t) });
        list.push_back({ "7(b9)", { 0, 1, 4, 7, 10 } });
        return list;
    }();

    int bestScore = -1000000;
    int bestRoot = 0;
    std::string bestSuffix;

    for (int root = 0; root < 12; ++root)
    {
        for (const auto& cand : candidates)
        {
            std::set<int> candPcs;
            for (int pc : cand.pcs)
                candPcs.insert(wrapPc(pc + root));

            int matched = 0;
            for (int pc : candPcs)
                if (heldPcs.count(pc) != 0)
                    ++matched;
            const int missing = (int) candPcs.size() - matched;
            const int extra   = (int) heldPcs.size() - matched;

            int score;
            if (missing == 0 && extra == 0)
            {
                // Exact set match: wins outright. Symmetric chords
                // (dim7, aug) match at several roots — prefer the one
                // whose root is the bass note.
                score = 10000 + matched * 10 + (root == bassPc ? 50 : 0);
            }
            else
            {
                if (matched < 3)
                    continue;
                score = matched * 10 - missing * 5 - extra * 7
                      + (root == bassPc ? 12 : 0)
                      + (heldPcs.count(root) != 0 ? 6 : 0);
                if (score < 20)
                    continue;
            }

            if (score > bestScore)
            {
                bestScore = score;
                bestRoot = root;
                bestSuffix = cand.suffix;
            }
        }
    }

    if (bestScore <= -999999)
        return result; // nothing sensible

    result.valid = true;
    result.root = bestRoot;
    result.suffix = bestSuffix;
    return result;
}

//==============================================================================
std::vector<int> arpeggioPool(const std::vector<int>& notes, int octaves)
{
    std::vector<int> pool;
    const int range = std::max(1, std::min(2, octaves));
    for (int octave = 0; octave < range; ++octave)
        for (int note : notes)
        {
            const int expanded = note + octave * 12;
            if (expanded >= 0 && expanded <= 127)
                pool.push_back(expanded);
        }
    std::sort(pool.begin(), pool.end());
    pool.erase(std::unique(pool.begin(), pool.end()), pool.end());
    return pool;
}

std::vector<int> arpeggioOrder(const std::vector<int>& notes,
                               ArpPattern pattern, int octaves)
{
    auto pool = arpeggioPool(notes, octaves);
    if (pool.size() < 2)
        return pool;

    switch (pattern)
    {
        case ArpPattern::Down:
            std::reverse(pool.begin(), pool.end());
            return pool;
        case ArpPattern::UpDown:
        {
            auto order = pool;
            for (int i = (int) pool.size() - 2; i >= 1; --i)
                order.push_back(pool[(size_t) i]);
            return order;
        }
        case ArpPattern::Up:
        case ArpPattern::Random:
        default:
            return pool;
    }
}

std::vector<int> arpeggioSequence(const std::vector<int>& notes,
                                  ArpPattern pattern, int octaves,
                                  int steps, std::uint32_t seed)
{
    std::vector<int> sequence;
    if (steps <= 0)
        return sequence;

    if (pattern != ArpPattern::Random)
    {
        const auto order = arpeggioOrder(notes, pattern, octaves);
        if (order.empty())
            return sequence;
        for (int i = 0; i < steps; ++i)
            sequence.push_back(order[(size_t) i % order.size()]);
        return sequence;
    }

    const auto pool = arpeggioPool(notes, octaves);
    if (pool.empty())
        return sequence;

    std::mt19937 rng(seed);
    std::uniform_int_distribution<size_t> pick(0, pool.size() - 1);
    int previous = -1;
    for (int i = 0; i < steps; ++i)
    {
        int note = pool[pick(rng)];
        while (pool.size() > 1 && note == previous)
            note = pool[pick(rng)];
        sequence.push_back(note);
        previous = note;
    }
    return sequence;
}

//==============================================================================
std::vector<unsigned char> buildMidiFileBytes(
    const std::vector<MidiNoteEvent>& events)
{
    struct TimedMessage
    {
        int tick;
        bool isNoteOn;
        int note;
        int velocity;
    };

    std::vector<TimedMessage> messages;
    for (const auto& event : events)
    {
        if (event.note < 0 || event.note > 127)
            continue;
        const int start = std::max(0, event.startTicks);
        const int length = std::max(1, event.lengthTicks);
        messages.push_back({ start, true, event.note, event.velocity });
        messages.push_back({ start + length, false, event.note, 0 });
    }
    std::sort(messages.begin(), messages.end(),
              [] (const TimedMessage& a, const TimedMessage& b)
              {
                  if (a.tick != b.tick) return a.tick < b.tick;
                  if (a.isNoteOn != b.isNoteOn) return ! a.isNoteOn; // offs first
                  return a.note < b.note;
              });

    // Variable-length quantity (MIDI delta time), most significant
    // group first, continuation bit on all but the last byte.
    auto appendVLQ = [] (std::vector<unsigned char>& out, unsigned int value)
    {
        unsigned char groups[5];
        int count = 0;
        groups[count++] = (unsigned char) (value & 0x7f);
        value >>= 7;
        while (value > 0 && count < 5)
        {
            groups[count++] = (unsigned char) ((value & 0x7f) | 0x80);
            value >>= 7;
        }
        while (count > 0)
            out.push_back(groups[--count]);
    };

    std::vector<unsigned char> track;
    int lastTick = 0;
    for (const auto& message : messages)
    {
        appendVLQ(track, (unsigned int) std::max(0, message.tick - lastTick));
        lastTick = message.tick;
        track.push_back(message.isNoteOn ? 0x90 : 0x80); // channel 1
        track.push_back((unsigned char) message.note);
        track.push_back(message.isNoteOn
                            ? (unsigned char) std::max(1, std::min(127, message.velocity))
                            : (unsigned char) 0);
    }
    appendVLQ(track, 0);
    track.push_back(0xff);                 // meta: End-of-Track
    track.push_back(0x2f);
    track.push_back(0x00);

    std::vector<unsigned char> file;
    auto appendText = [&file] (const char* text)
    {
        while (*text != '\0')
            file.push_back((unsigned char) *text++);
    };
    auto appendU32 = [&file] (unsigned int value)
    {
        file.push_back((unsigned char) (value >> 24));
        file.push_back((unsigned char) (value >> 16));
        file.push_back((unsigned char) (value >> 8));
        file.push_back((unsigned char) value);
    };
    auto appendU16 = [&file] (unsigned int value)
    {
        file.push_back((unsigned char) (value >> 8));
        file.push_back((unsigned char) value);
    };

    appendText("MThd");
    appendU32(6);
    appendU16(0);                          // format 0
    appendU16(1);                          // one track
    appendU16(480);                        // 480 PPQ
    appendText("MTrk");
    appendU32((unsigned int) track.size());
    file.insert(file.end(), track.begin(), track.end());
    return file;
}

std::vector<unsigned char> buildMidiFileBytes(const std::vector<int>& notes,
                                              int lengthTicks,
                                              int velocity)
{
    std::vector<MidiNoteEvent> events;
    for (int note : notes)
        events.push_back({ note, 0, std::max(1, lengthTicks), velocity });
    return buildMidiFileBytes(events);
}

std::vector<unsigned char> buildProgressionMidiBytes(
    const std::vector<Chord>& chords, bool rootless, bool bassMode,
    const ProgressionArpSettings& arp)
{
    constexpr int ticksPerBeat = 480;
    std::vector<MidiNoteEvent> events;

    const int stepTicks = std::max(
        1, (int) std::lround(ticksPerBeat * arp.stepBeats));
    // Steps start inside the beat (dotted rates included: 1/8D starts
    // at 0 and 360 ticks); a step crossing the beat line is cut at
    // the line, exactly as the SEQ preview sounds it.
    const int stepsPerBeat = std::max(
        1, (ticksPerBeat + stepTicks - 1) / stepTicks);
    const int gateTicks = std::max(
        1, (int) std::lround(stepTicks * arp.gateFraction));

    for (size_t i = 0; i < chords.size(); ++i)
    {
        const int beatStart = (int) i * ticksPerBeat;
        const auto notes = chords[i].soundingNotes(rootless, bassMode);

        if (! arp.enabled)
        {
            for (int note : notes)
                events.push_back({ note, beatStart, ticksPerBeat, arp.velocity });
        }
        else
        {
            // A different seed per chord so Random does not repeat the
            // same instance every beat.
            const auto sequence = arpeggioSequence(
                notes, arp.pattern, arp.octaves, stepsPerBeat,
                arp.seed + (std::uint32_t) i * 2654435761u);
            for (int s = 0; s < (int) sequence.size(); ++s)
            {
                const int start = s * stepTicks;
                if (start >= ticksPerBeat)
                    break;
                const int length = std::min(gateTicks,
                                            ticksPerBeat - start);
                events.push_back({ sequence[(size_t) s],
                                   beatStart + start, length, arp.velocity });
            }
        }
    }
    return buildMidiFileBytes(events);
}

std::vector<unsigned char> buildArpeggioMidiBytes(
    const std::vector<int>& notes, int lengthTicks,
    const ProgressionArpSettings& arp)
{
    const int stepTicks = std::max(
        1, (int) std::lround(480.0 * arp.stepBeats));
    const int steps = std::max(1, lengthTicks / stepTicks);
    const int gateTicks = std::max(
        1, (int) std::lround(stepTicks * arp.gateFraction));
    const auto sequence = arpeggioSequence(notes, arp.pattern, arp.octaves,
                                           steps, arp.seed);

    std::vector<MidiNoteEvent> events;
    for (int i = 0; i < (int) sequence.size(); ++i)
        events.push_back({ sequence[(size_t) i], i * stepTicks,
                           gateTicks, arp.velocity });
    return buildMidiFileBytes(events);
}

} // namespace chordpad
