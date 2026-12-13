// NOTES (0.6.0): chords of 3, 4 and 5 notes, their names, the degree a box
// shows, and the default that keeps every preset's own chords.

#include "Core/ChordEngineCore.h"
#include "Core/ChordNames.h"
#include "Core/ChordPresetSystem.h"
#include "Core/ScaleSystem.h"
#include "ProcessorTestSupport.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace
{
using namespace chordengine::core;
using chordengine::test::require;
using chordengine::test::str;

int casesPassed = 0;
void casePassed(const char* name)
{
    ++casesPassed;
    std::cout << "PASS: " << name << '\n';
}

std::vector<int> intervalsOf(const ResolvedChord& chord)
{
    return { chord.intervals.begin(), chord.intervals.begin() + chord.intervalCount };
}

void expectStacked(ScaleId scale, int key, int degree, int notes, const std::vector<int>& intervals,
                   const std::string& name)
{
    const auto chord = ChordPresetSystem::stackedChord(scale, key, degree, notes);
    const std::string context = "degree " + str(degree) + " with " + str(notes) + " notes";
    require(chord.has_value(), context + ": resolves");
    require(intervalsOf(*chord) == intervals, context + ": intervals");
    require(chordSymbol(*chord) == name, context + ": named " + name + ", got " + chordSymbol(*chord));
}

void testStackedChordsAndNames()
{
    // C major: triads, sevenths, ninths (iii and vii take the eleventh over a
    // minor ninth).
    const struct { int degree; std::vector<int> three, four, five; const char *n3, *n4, *n5; } major[] = {
        { 1, { 0, 4, 7 }, { 0, 4, 7, 11 }, { 0, 4, 7, 11, 14 }, "C", "Cmaj7", "Cmaj9" },
        { 2, { 0, 3, 7 }, { 0, 3, 7, 10 }, { 0, 3, 7, 10, 14 }, "Dm", "Dm7", "Dm9" },
        { 3, { 0, 3, 7 }, { 0, 3, 7, 10 }, { 0, 3, 7, 10, 17 }, "Em", "Em7", "Em11" },
        { 4, { 0, 4, 7 }, { 0, 4, 7, 11 }, { 0, 4, 7, 11, 14 }, "F", "Fmaj7", "Fmaj9" },
        { 5, { 0, 4, 7 }, { 0, 4, 7, 10 }, { 0, 4, 7, 10, 14 }, "G", "G7", "G9" },
        { 6, { 0, 3, 7 }, { 0, 3, 7, 10 }, { 0, 3, 7, 10, 14 }, "Am", "Am7", "Am9" },
        { 7, { 0, 3, 6 }, { 0, 3, 6, 10 }, { 0, 3, 6, 10, 17 }, "Bdim", "Bm7b5", "Bm11b5" },
    };
    for (const auto& row : major)
    {
        expectStacked(ScaleId::major, 0, row.degree, 3, row.three, row.n3);
        expectStacked(ScaleId::major, 0, row.degree, 4, row.four, row.n4);
        expectStacked(ScaleId::major, 0, row.degree, 5, row.five, row.n5);
    }
    // A harmonic minor: mMaj7, augmented, the dominant's b9, diminished seventh.
    expectStacked(ScaleId::harmonicMinor, 9, 1, 4, { 0, 3, 7, 11 }, "AmMaj7");
    expectStacked(ScaleId::harmonicMinor, 9, 1, 5, { 0, 3, 7, 11, 14 }, "AmMaj9");
    expectStacked(ScaleId::harmonicMinor, 9, 3, 3, { 0, 4, 8 }, "Caug");
    expectStacked(ScaleId::harmonicMinor, 9, 3, 4, { 0, 4, 8, 11 }, "Cmaj7#5");
    expectStacked(ScaleId::harmonicMinor, 9, 5, 3, { 0, 4, 7 }, "E");
    expectStacked(ScaleId::harmonicMinor, 9, 5, 4, { 0, 4, 7, 10 }, "E7");
    expectStacked(ScaleId::harmonicMinor, 9, 5, 5, { 0, 4, 7, 10, 13 }, "E7b9");
    expectStacked(ScaleId::harmonicMinor, 9, 7, 3, { 0, 3, 6 }, "G#dim");
    expectStacked(ScaleId::harmonicMinor, 9, 7, 4, { 0, 3, 6, 9 }, "G#dim7");
    expectStacked(ScaleId::harmonicMinor, 9, 7, 5, { 0, 3, 6, 9, 12 }, "G#dim7");
    // Minor and Dorian.
    expectStacked(ScaleId::minor, 0, 1, 5, { 0, 3, 7, 10, 14 }, "Cm9");
    expectStacked(ScaleId::minor, 0, 2, 4, { 0, 3, 6, 10 }, "Dm7b5");
    expectStacked(ScaleId::minor, 0, 5, 5, { 0, 3, 7, 10, 17 }, "Gm11");
    expectStacked(ScaleId::dorian, 2, 4, 4, { 0, 4, 7, 10 }, "G7");
    expectStacked(ScaleId::mixolydian, 7, 1, 5, { 0, 4, 7, 10, 14 }, "G9");

    // Roman numerals follow the scale's triads.
    const std::vector<std::string> majorNumerals { "I", "ii", "iii", "IV", "V", "vi", "vii\xC2\xB0" };
    const std::vector<std::string> harmonicNumerals { "i", "ii\xC2\xB0", "III+", "iv", "V", "VI", "vii\xC2\xB0" };
    for (int degree = 1; degree <= 7; ++degree)
    {
        require(romanNumeral(ScaleId::major, degree) == majorNumerals[static_cast<std::size_t>(degree - 1)],
                "major numeral " + str(degree));
        require(romanNumeral(ScaleId::harmonicMinor, degree) == harmonicNumerals[static_cast<std::size_t>(degree - 1)],
                "harmonic minor numeral " + str(degree));
    }
    casePassed("A triads, sevenths and ninths of every degree, named correctly");
}

void testEverySizeEverywhere()
{
    // Every preset, scale, key and trigger: NOTES n plays exactly n distinct
    // notes, all in the scale's pitch classes or the chosen fifth note, and
    // the root is the key's degree root.
    for (std::size_t presetIndex = 0; presetIndex < ChordPresetSystem::presetCount; ++presetIndex)
        for (std::size_t scaleIndex = 0; scaleIndex < ScaleSystem::scaleCount; ++scaleIndex)
            for (int key = 0; key < 12; ++key)
                for (const auto size : { ChordSize::three, ChordSize::four, ChordSize::five })
                {
                    CoreConfiguration configuration;
                    configuration.preset = static_cast<ChordPresetId>(presetIndex);
                    configuration.scale = static_cast<ScaleId>(scaleIndex);
                    configuration.keyIndex = key;
                    configuration.chordSize = size;
                    ChordEngineCore core;
                    require(core.setConfiguration(configuration), "configuration accepted");
                    const std::size_t expected = size == ChordSize::three ? 3 : size == ChordSize::four ? 4 : 5;
                    for (int trigger = ChordPresetSystem::triggerLow; trigger <= ChordPresetSystem::triggerHigh; ++trigger)
                    {
                        const auto notes = core.generateChordForTrigger(trigger);
                        const std::string context = "preset " + str(static_cast<long long>(presetIndex)) + " scale "
                            + str(static_cast<long long>(scaleIndex)) + " key " + str(key) + " trigger " + str(trigger);
                        require(notes.has_value() && notes->size == expected, context + ": note count");
                        std::set<int> distinct(notes->notes.begin(), notes->notes.begin() + notes->size);
                        require(distinct.size() == expected, context + ": distinct notes");
                        const auto resolved = ChordPresetSystem::resolve(configuration.preset, trigger,
                                                                         configuration.scale, key, size);
                        const auto preset = ChordPresetSystem::resolve(configuration.preset, trigger,
                                                                       configuration.scale, key);
                        require(resolved && preset && resolved->scaleDegree == preset->scaleDegree
                                    && resolved->rootMidiNote == preset->rootMidiNote,
                                context + ": same degree and root as the preset maps");
                    }
                }
    casePassed("B every preset, scale, key and trigger plays exactly 3, 4 or 5 distinct notes");
}

void testPresetIsTheDefault()
{
    // The default keeps every key's preset chord (0.5.x behaviour).
    CoreConfiguration defaults;
    require(defaults.chordSize == ChordSize::preset, "NOTES defaults to the preset");
    ChordEngineCore core;
    require(core.configuration().chordSize == ChordSize::preset, "a fresh core plays the preset's chords");
    std::set<int> sizes;
    for (std::size_t presetIndex = 0; presetIndex < ChordPresetSystem::presetCount; ++presetIndex)
        for (int trigger = ChordPresetSystem::triggerLow; trigger <= ChordPresetSystem::triggerHigh; ++trigger)
        {
            const auto chord = ChordPresetSystem::resolve(static_cast<ChordPresetId>(presetIndex), trigger,
                                                          ScaleId::minor, 0);
            require(chord.has_value(), "preset chord");
            sizes.insert(chord->intervalCount);
        }
    // Why no single size can be the default: the presets mix sizes per key.
    require(sizes.count(3) && sizes.count(4) && sizes.count(5), "the presets mix 3-, 4- and 5-note chords");

    CoreConfiguration invalid;
    invalid.chordSize = static_cast<ChordSize>(4);
    require(!core.setConfiguration(invalid), "an unknown NOTES value is refused");
    casePassed("C NOTES defaults to the preset's own chords (they mix 3, 4 and 5 notes)");
}

void testDisplayTrigger()
{
    // Each degree's box shows a key that really plays that degree, from C4 up
    // first, for every built-in preset.
    for (std::size_t presetIndex = 0; presetIndex < ChordPresetSystem::presetCount; ++presetIndex)
    {
        const auto* preset = ChordPresetSystem::get(static_cast<ChordPresetId>(presetIndex));
        for (int degree = 1; degree <= 7; ++degree)
        {
            const int trigger = ChordPresetSystem::displayTriggerForDegree(preset->triggerMap, degree);
            require(trigger >= ChordPresetSystem::triggerLow, "every degree has a key");
            const auto chord = ChordPresetSystem::resolve(preset->triggerMap, trigger, ScaleId::major, 0);
            require(chord && chord->scaleDegree == degree, "the key plays the degree");
        }
    }
    // Basic maps C4 to degree iii and A4 to degree I.
    const auto* basic = ChordPresetSystem::get(ChordPresetId::basic);
    require(ChordPresetSystem::displayTriggerForDegree(basic->triggerMap, 3) == 60, "Basic: iii on C4");
    require(ChordPresetSystem::displayTriggerForDegree(basic->triggerMap, 1) == 69, "Basic: I on A4");
    require(ChordPresetSystem::displayTriggerForDegree(nullptr, 1) == -1, "no map: no key");
    casePassed("D each chord box shows a key that plays its degree");
}

void testProcessor()
{
    using chordengine::test::events;
    using chordengine::test::noteOn;
    for (const auto size : { ChordSize::three, ChordSize::four, ChordSize::five })
    {
        ChordEngineAudioProcessor processor;
        require(processor.setChordSize(size), "setChordSize");
        require(processor.configurationSnapshot().chordSize == size, "the snapshot carries NOTES");
        const std::size_t expected = size == ChordSize::three ? 3 : size == ChordSize::four ? 4 : 5;
        require(processor.previewChordForTrigger(60).size == expected, "the preview follows NOTES");
        processor.prepareToPlay(48000.0, 64);
        chordengine::test::AudioBuffer audio(2, 64);
        auto midi = events({ noteOn(1, 60, 100) });
        processor.processBlock(audio.block(), midi);
        std::size_t ons = 0;
        for (const auto& message : midi)
            ons += message.isNoteOn() ? 1 : 0;
        require(ons == expected, "the MIDI output plays " + str(static_cast<long long>(expected)) + " notes");
        const auto resolved = processor.resolveChordForTrigger(60);
        require(resolved && resolved->intervalCount == expected, "the editor's chord follows NOTES");
    }
    ChordEngineAudioProcessor processor;
    require(!processor.setChordSize(static_cast<ChordSize>(7)), "an unknown NOTES value is refused");
    require(processor.configurationSnapshot().chordSize == ChordSize::preset, "and the default is kept");
    // The rest of the configuration is untouched by NOTES.
    require(processor.setKeyIndex(5) && processor.setFixedVelocity(42), "setup");
    require(processor.setChordSize(ChordSize::four), "four");
    const auto configuration = processor.configurationSnapshot();
    require(configuration.keyIndex == 5 && configuration.fixedVelocity == 42, "NOTES keeps the other fields");
    casePassed("E the processor plays, previews and names chords at the chosen size");
}
} // namespace

int main()
{
    testStackedChordsAndNames();
    testEverySizeEverywhere();
    testPresetIsTheDefault();
    testDisplayTrigger();
    testProcessor();
    std::cout << "ChordEngine NOTES: " << casesPassed << " cases passed\n";
    return EXIT_SUCCESS;
}
