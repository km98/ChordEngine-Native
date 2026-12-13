#include "ChordPresetSystem.h"

#include <algorithm>
#include <array>

namespace chordengine::core
{
namespace
{
#include "ChordPresetMaps.inc"

constexpr std::array<ChordPresetDefinition, ChordPresetSystem::presetCount> presets {{
    { ChordPresetId::basic, "Basic", "close", triggerMaps[0].data() },
    { ChordPresetId::pop, "Pop", "close", triggerMaps[1].data() },
    { ChordPresetId::piano, "Piano", "close", triggerMaps[2].data() },
    { ChordPresetId::emotional, "Emotional", "close", triggerMaps[3].data() },
    { ChordPresetId::dreamy, "Dreamy", "close", triggerMaps[4].data() },
    { ChordPresetId::cinematic, "Cinematic", "spread", triggerMaps[5].data() },
    { ChordPresetId::rAndB, "R&B", "close", triggerMaps[6].data() },
    { ChordPresetId::neoSoul, "Neo Soul", "close", triggerMaps[7].data() },
    { ChordPresetId::loFi, "Lo-Fi", "close", triggerMaps[8].data() },
    { ChordPresetId::house, "House", "close", triggerMaps[9].data() },
    { ChordPresetId::deep, "Deep", "close", triggerMaps[10].data() },
    { ChordPresetId::ambient, "Ambient", "open", triggerMaps[11].data() }
}};
}

const ChordPresetDefinition* ChordPresetSystem::get(ChordPresetId id) noexcept
{
    const auto index = static_cast<std::size_t>(id);
    return index < presets.size() ? &presets[index] : nullptr;
}

const ChordPresetDefinition* ChordPresetSystem::findByIndex(int index) noexcept
{
    return index >= 0 && index < static_cast<int>(presets.size())
        ? &presets[static_cast<std::size_t>(index)] : nullptr;
}

const ChordPresetDefinition* ChordPresetSystem::findByName(std::string_view name) noexcept
{
    for (const auto& preset : presets)
        if (preset.name == name)
            return &preset;
    return nullptr;
}

const ChordTemplateDefinition* ChordPresetSystem::chordTemplate(std::size_t index) noexcept
{
    return index < templates.size() ? &templates[index] : nullptr;
}

std::optional<std::uint8_t> ChordPresetSystem::triggerCode(ChordPresetId preset, int midiNote) noexcept
{
    const auto* definition = get(preset);
    if (definition == nullptr || midiNote < triggerLow || midiNote > triggerHigh)
        return std::nullopt;
    const auto mapIndex = static_cast<std::size_t>(midiNote - triggerLow);
    return definition->triggerMap[mapIndex];
}

std::optional<ResolvedChord> ChordPresetSystem::resolve(ChordPresetId preset, int midiNote,
                                                         ScaleId scaleId, int keyIndex,
                                                         ChordSize size) noexcept
{
    const auto* presetDefinition = get(preset);
    if (presetDefinition == nullptr)
        return std::nullopt;
    return resolve(presetDefinition->triggerMap, midiNote, scaleId, keyIndex, size);
}

std::optional<ResolvedChord> ChordPresetSystem::stackedChord(ScaleId scaleId, int keyIndex, int degree,
                                                             int noteCount) noexcept
{
    const auto* scale = ScaleSystem::find(scaleId);
    if (scale == nullptr || !ScaleSystem::keyOffset(keyIndex) || degree < 1 || degree > 7
        || noteCount < 3 || noteCount > 5)
        return std::nullopt;
    const auto& offsets = scale->semitoneOffsetsFromRoot;
    const int base = static_cast<int>(offsets[static_cast<std::size_t>(degree - 1)]);
    // Interval of the chord tone `stack` thirds above the degree's root.
    const auto interval = [&](int stack) noexcept
    {
        const int step = degree - 1 + 2 * stack;
        return static_cast<int>(offsets[static_cast<std::size_t>(step % 7)]) + 12 * (step / 7) - base;
    };

    ResolvedChord result;
    result.scaleDegree = static_cast<std::uint8_t>(degree);
    result.rootMidiNote = 48 + keyIndex + base;
    for (int stack = 0; stack < std::min(noteCount, 4); ++stack)
        result.intervals[result.intervalCount++] = static_cast<std::uint8_t>(interval(stack));
    if (noteCount == 5)
    {
        const int third = result.intervals[1];
        const int seventh = result.intervals[3];
        const int ninth = interval(4);
        const int eleventh = interval(5);
        int fifthNote = 12;
        if (ninth == 14 || (third == 4 && seventh == 10))
            fifthNote = ninth;
        else if (eleventh == 17 && third == 3)
            fifthNote = eleventh;
        result.intervals[result.intervalCount++] = static_cast<std::uint8_t>(fifthNote);
    }
    return result;
}

int ChordPresetSystem::displayTriggerForDegree(const std::uint8_t* triggerMap, int degree) noexcept
{
    if (triggerMap == nullptr || degree < 1 || degree > 7)
        return -1;
    const auto degreeOf = [triggerMap](int note)
    {
        return static_cast<int>(triggerMap[static_cast<std::size_t>(note - triggerLow)] % 7) + 1;
    };
    const auto isWhite = [](int note)
    {
        const int pitchClass = note % 12;
        return pitchClass == 0 || pitchClass == 2 || pitchClass == 4 || pitchClass == 5
            || pitchClass == 7 || pitchClass == 9 || pitchClass == 11;
    };
    // C4 first, then the octaves around it, nearest first.
    constexpr std::array<int, 6> octaveStarts {{ 60, 48, 72, 36, 84, 24 }};
    for (const int start : octaveStarts)
        for (const bool white : { true, false })
            for (int note = start; note < start + 12; ++note)
                if (note >= triggerLow && note <= triggerHigh && isWhite(note) == white
                    && degreeOf(note) == degree)
                    return note;
    if (degreeOf(triggerHigh) == degree)
        return triggerHigh;
    return -1;
}

bool CustomChordPreset::valid() const noexcept
{
    for (const auto code : triggerMap)
        if (code > ChordPresetSystem::maximumTriggerCode)
            return false;
    return voicingStyle == "close" || voicingStyle == "spread" || voicingStyle == "open";
}

std::optional<ResolvedChord> ChordPresetSystem::resolve(const std::uint8_t* triggerMap, int midiNote,
                                                         ScaleId scaleId, int keyIndex,
                                                         ChordSize size) noexcept
{
    const auto* scale = ScaleSystem::find(scaleId);
    if (triggerMap == nullptr || midiNote < triggerLow || midiNote > triggerHigh
        || scale == nullptr || !ScaleSystem::keyOffset(keyIndex))
        return std::nullopt;
    const auto code = std::optional<std::uint8_t>(triggerMap[static_cast<std::size_t>(midiNote - triggerLow)]);

    const int degree = static_cast<int>(*code % 7) + 1;
    if (size != ChordSize::preset)
        return stackedChord(scaleId, keyIndex, degree,
                            size == ChordSize::three ? 3 : size == ChordSize::four ? 4 : 5);
    const auto templateIndex = static_cast<std::size_t>(*code / 7);
    const auto* chord = chordTemplate(templateIndex);
    if (chord == nullptr || chord->toneCount == 0)
        return std::nullopt;

    ResolvedChord result;
    result.scaleDegree = static_cast<std::uint8_t>(degree);
    result.rootMidiNote = 48 + keyIndex
        + scale->semitoneOffsetsFromRoot[static_cast<std::size_t>(degree - 1)];

    const auto resolveInterval = [scale, degree](const ChordToneTemplate& tone) noexcept
    {
        if (tone.intervalOverride != 0)
            return static_cast<int>(tone.intervalOverride);
        const int step = degree - 1 + 2 * static_cast<int>(tone.stack);
        return static_cast<int>(scale->semitoneOffsetsFromRoot[static_cast<std::size_t>(step % 7)])
            + 12 * (step / 7)
            - static_cast<int>(scale->semitoneOffsetsFromRoot[static_cast<std::size_t>(degree - 1)]);
    };

    int third = 0;
    for (std::size_t index = 0; index < chord->toneCount; ++index)
    {
        const auto& tone = chord->tones[index];
        if (tone.stack >= 4)
            continue;
        const int interval = resolveInterval(tone);
        if (result.intervalCount >= result.intervals.size())
            return std::nullopt;
        result.intervals[result.intervalCount++] = static_cast<std::uint8_t>(interval);
        if (interval == 4)
            third = 4;
        else if (interval == 3 && third == 0)
            third = 3;
    }

    for (std::size_t index = 0; index < chord->toneCount; ++index)
    {
        const auto& tone = chord->tones[index];
        if (tone.stack < 4)
            continue;
        const int interval = resolveInterval(tone);
        const int pitchClass = interval % 12;
        const bool keep = pitchClass == 2 || pitchClass == 9
            || (pitchClass == 5 && third == 3)
            || (pitchClass == 6 && third == 4);
        if (keep && result.intervalCount < result.intervals.size())
            result.intervals[result.intervalCount++] = static_cast<std::uint8_t>(interval);
    }

    if (result.intervalCount < 3)
        return std::nullopt;
    return result;
}
} // namespace chordengine::core
