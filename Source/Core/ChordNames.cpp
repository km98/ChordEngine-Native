#include "ChordNames.h"

#include <array>

namespace chordengine::core
{
namespace
{
std::string pitchClassName(int pitchClass)
{
    static const char* const names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return names[((pitchClass % 12) + 12) % 12];
}
} // namespace

std::string chordSuffix(const ResolvedChord& chord)
{
    bool minorThird = false, majorThird = false, diminishedFifth = false, augmentedFifth = false;
    bool perfectFifth = false, sus4 = false, sus2 = false, flatSeventh = false, majorSeventh = false;
    bool diminishedSeventh = false, flatNinth = false, sharpNinth = false;
    bool ninth = false, eleventh = false, thirteenth = false, sixth = false;
    for (std::size_t index = 0; index < chord.intervalCount; ++index)
    {
        const int interval = chord.intervals[index];
        const int pitchClass = interval % 12;
        minorThird |= interval == 3;
        majorThird |= pitchClass == 4;
        diminishedFifth |= pitchClass == 6;
        augmentedFifth |= pitchClass == 8;
        perfectFifth |= pitchClass == 7;
        sus4 |= pitchClass == 5;
        sus2 |= pitchClass == 2;
        flatSeventh |= interval == 10;
        majorSeventh |= interval == 11;
        diminishedSeventh |= interval == 9;
        flatNinth |= interval == 13;
        sharpNinth |= interval == 15;
        ninth |= interval == 14;
        eleventh |= interval == 17;
        thirteenth |= interval == 21;
    }
    // A minor third voiced an octave up (15) is still the chord's third when
    // there is no major third.
    if (!majorThird && sharpNinth)
    {
        minorThird = true;
        sharpNinth = false;
    }
    if (!flatSeventh && !majorSeventh)
        for (std::size_t index = 0; index < chord.intervalCount; ++index)
            sixth |= chord.intervals[index] % 12 == 9;

    if (majorThird)
    {
        if (augmentedFifth && !perfectFifth)
            return std::string(majorSeventh ? (ninth ? "maj9" : "maj7") : (flatSeventh ? (ninth ? "9" : "7") : ""))
                + (majorSeventh || flatSeventh ? "#5" : "aug");
        if (flatNinth) return majorSeventh ? "maj7b9" : (flatSeventh ? "7b9" : "addb9");
        if (sharpNinth) return majorSeventh ? "maj7#9" : (flatSeventh ? "7#9" : "add#9");
        if (thirteenth) return majorSeventh ? "maj13" : (flatSeventh ? "13" : "add13");
        if (eleventh) return majorSeventh ? "maj7#11" : (flatSeventh ? "7#11" : "add#11");
        if (ninth) return majorSeventh ? "maj9" : (flatSeventh ? "9" : "add9");
        if (majorSeventh) return "maj7";
        if (flatSeventh) return "7";
        if (sixth) return "6";
        return {};
    }
    if (minorThird)
    {
        if (diminishedFifth && !perfectFifth)
        {
            if (diminishedSeventh && !flatSeventh) return "dim7";
            if (flatSeventh) return eleventh ? "m11b5" : (ninth ? "m9b5" : "m7b5");
            return "dim";
        }
        if (thirteenth) return majorSeventh ? "mMaj13" : (flatSeventh ? "m13" : "madd13");
        if (ninth) return majorSeventh ? "mMaj9" : (flatSeventh ? "m9" : "madd9");
        if (eleventh) return majorSeventh ? "mMaj11" : (flatSeventh ? "m11" : "madd11");
        if (majorSeventh) return "mMaj7";
        if (flatSeventh) return "m7";
        if (sixth) return "m6";
        return "m";
    }
    if (sus4) return majorSeventh ? "maj7sus4" : (flatSeventh ? "7sus4" : "sus4");
    if (sus2) return majorSeventh ? "maj7sus2" : (flatSeventh ? "7sus2" : "sus2");
    if (diminishedFifth) return "dim";
    if (augmentedFifth) return "aug";
    return "5";
}

std::string chordSymbol(const ResolvedChord& chord)
{
    if (chord.intervalCount == 0)
        return "No Chord";
    return pitchClassName(chord.rootMidiNote) + chordSuffix(chord);
}

std::string romanNumeral(ScaleId scale, int degree)
{
    static constexpr std::array<const char*, 7> upper {{ "I", "II", "III", "IV", "V", "VI", "VII" }};
    static constexpr std::array<const char*, 7> lower {{ "i", "ii", "iii", "iv", "v", "vi", "vii" }};
    const auto triad = ChordPresetSystem::stackedChord(scale, 0, degree, 3);
    if (!triad)
        return {};
    const auto index = static_cast<std::size_t>(degree - 1);
    const int third = triad->intervals[1];
    const int fifth = triad->intervals[2];
    if (third == 3)
        return std::string(lower[index]) + (fifth == 6 ? "\xC2\xB0" : "");
    return std::string(upper[index]) + (fifth == 8 ? "+" : "");
}
} // namespace chordengine::core
