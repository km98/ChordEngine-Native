// Preset pack content - the musical check for every downloadable pack listed
// in Tests/Fixtures/PresetPackChords.json.
//
// For each pack the shipped file Resources/Packs/<slug>.json must:
//   - pass the plug-in's own validator (packs::parse) and be in canonical
//     toJson form (byte-identical, so its SHA-256 is reproducible);
//   - hold the presets the fixture lists, in that order;
//   - have trigger maps that differ from each other, from the stock presets
//     and from every other pack's presets;
//   - resolve every trigger note to a chord in every scale;
//   - play, for the key and scale each preset is written for, exactly the
//     chord the fixture names on every trigger note 24..96 (the chord name is
//     parsed into pitch classes and compared with the engine's own
//     ChordPresetSystem::resolve output);
//   - play the authored progression on the white keys of octave 48..59 in
//     order of first appearance.

#include "Core/ChordPresetSystem.h"
#include "Core/ScaleSystem.h"
#include "Packs/PackFormat.h"
#include "TestSupport.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#ifndef CHORDENGINE_SOURCE_DIR
 #error "CHORDENGINE_SOURCE_DIR must point at the repository root"
#endif

namespace
{
namespace core = chordengine::core;
namespace packs = chordengine::packs;
using chordengine::test::require;

std::filesystem::path repoFile(const std::string& relative)
{
    return std::filesystem::path(CHORDENGINE_SOURCE_DIR) / relative;
}

std::size_t rootLength(const std::string& name)
{
    return name.size() > 1 && (name[1] == '#' || name[1] == 'b') ? 2 : 1;
}

// Root pitch class of a chord symbol or key name (C C# Db ... Bb B), or -1.
int rootOf(const std::string& name)
{
    static const std::map<std::string, int> roots {
        { "C", 0 }, { "C#", 1 }, { "Db", 1 }, { "D", 2 }, { "D#", 3 }, { "Eb", 3 }, { "E", 4 },
        { "F", 5 }, { "F#", 6 }, { "Gb", 6 }, { "G", 7 }, { "G#", 8 }, { "Ab", 8 }, { "A", 9 },
        { "A#", 10 }, { "Bb", 10 }, { "B", 11 }
    };
    const auto found = roots.find(name.substr(0, rootLength(name)));
    return found == roots.end() ? -1 : found->second;
}

// Chord symbol -> pitch classes, e.g. "Fmaj7" -> {F, A, C, E}.
std::optional<std::set<int>> chordPitchClasses(const std::string& name)
{
    static const std::map<std::string, std::vector<int>> qualities {
        { "", { 0, 4, 7 } }, { "m", { 0, 3, 7 } }, { "dim", { 0, 3, 6 } }, { "aug", { 0, 4, 8 } },
        { "5", { 0, 7 } }, { "sus2", { 0, 2, 7 } }, { "sus4", { 0, 5, 7 } }, { "7sus4", { 0, 5, 7, 10 } },
        { "7", { 0, 4, 7, 10 } }, { "maj7", { 0, 4, 7, 11 } }, { "m7", { 0, 3, 7, 10 } },
        { "m7b5", { 0, 3, 6, 10 } }, { "dim7", { 0, 3, 6, 9 } }, { "m(maj7)", { 0, 3, 7, 11 } },
        { "maj7#5", { 0, 4, 8, 11 } }, { "9", { 0, 4, 7, 10, 2 } }, { "maj9", { 0, 4, 7, 11, 2 } },
        { "m9", { 0, 3, 7, 10, 2 } }, { "m(maj9)", { 0, 3, 7, 11, 2 } }, { "maj9#5", { 0, 4, 8, 11, 2 } },
        { "m11", { 0, 3, 7, 10, 5 } }, { "maj7#11", { 0, 4, 7, 11, 6 } }, { "13", { 0, 4, 7, 10, 9 } },
        { "maj13", { 0, 4, 7, 11, 9 } }, { "m13", { 0, 3, 7, 10, 9 } }, { "m7b5(11)", { 0, 3, 6, 10, 5 } }
    };
    const int root = rootOf(name);
    const auto quality = qualities.find(name.substr(rootLength(name)));
    if (root < 0 || quality == qualities.end())
        return std::nullopt;
    std::set<int> pitchClasses;
    for (const auto interval : quality->second)
        pitchClasses.insert((root + interval) % 12);
    return pitchClasses;
}

std::set<int> resolvedPitchClasses(const packs::PackPreset& preset, int note, core::ScaleId scale, int key,
                                   int& rootPitchClass)
{
    const auto chord = core::ChordPresetSystem::resolve(preset.triggerMap.data(), note, scale, key);
    require(chord.has_value(), preset.name + " resolves note " + std::to_string(note));
    std::set<int> pitchClasses;
    for (std::size_t index = 0; index < chord->intervalCount; ++index)
        pitchClasses.insert((chord->rootMidiNote + chord->intervals[index]) % 12);
    rootPitchClass = chord->rootMidiNote % 12;
    return pitchClasses;
}
} // namespace

int main()
{
    const auto fixture = chordengine::test::parseJson(
        chordengine::test::readText(repoFile("Tests/Fixtures/PresetPackChords.json")));
    require(fixture["packs"].isArray() && fixture["packs"].size() > 0, "fixture lists packs");

    std::vector<std::array<std::uint8_t, packs::triggerCount>> seenMaps;
    for (const auto& stockPreset : packs::makeStockPack().presets)
        seenMaps.push_back(stockPreset.triggerMap);
    std::set<std::string> slugs;
    int presetsChecked = 0;

    static const std::array<int, 7> whiteKeys { 0, 2, 4, 5, 7, 9, 11 };

    for (const auto& packEntry : fixture["packs"].items())
    {
        const auto slug = packEntry["slug"].asString();
        require(slugs.insert(slug).second, "fixture lists " + slug + " once");
        const auto text = chordengine::test::readText(repoFile("Resources/Packs/" + slug + ".json"));
        std::string error;
        const auto pack = packs::parse(text, error);
        require(pack.has_value(), slug + " passes the plug-in validator: " + error);
        require(pack->slug == slug && !pack->isStock, slug + " header");
        require(packs::toJson(*pack) == text, slug + " is in canonical toJson form");

        const auto& expectedPresets = packEntry["presets"].items();
        require(pack->presets.size() == expectedPresets.size(), slug + " preset list matches the fixture");

        for (std::size_t presetIndex = 0; presetIndex < pack->presets.size(); ++presetIndex)
        {
            const auto& preset = pack->presets[presetIndex];
            const auto& expected = expectedPresets[presetIndex];
            require(preset.name == expected["name"].asString(), slug + ": preset order/name " + preset.name);

            for (const auto& other : seenMaps)
                require(preset.triggerMap != other, preset.name + " differs from every other preset");
            seenMaps.push_back(preset.triggerMap);

            for (const auto code : preset.triggerMap)
            {
                const auto* chord = core::ChordPresetSystem::chordTemplate(code / 7u);
                require(code <= core::ChordPresetSystem::maximumTriggerCode && chord != nullptr
                            && chord->toneCount >= 3,
                        preset.name + ": every code names a real chord template");
            }
            for (int scale = 0; scale <= static_cast<int>(core::ScaleId::harmonicMinor); ++scale)
                for (int key = 0; key < 12; ++key)
                    for (int note = core::ChordPresetSystem::triggerLow; note <= core::ChordPresetSystem::triggerHigh; ++note)
                        require(core::ChordPresetSystem::resolve(preset.triggerMap.data(), note,
                                                                 static_cast<core::ScaleId>(scale), key).has_value(),
                                preset.name + " resolves every note in every scale and key");

            const auto* scale = core::ScaleSystem::findByName(expected["scale"].asString());
            require(scale != nullptr, preset.name + ": fixture scale " + expected["scale"].asString());
            const int key = rootOf(expected["key"].asString());
            require(key >= 0, preset.name + ": fixture key");

            const auto& chords = expected["chords"].items();
            require(chords.size() == packs::triggerCount, preset.name + ": fixture names all 73 notes");
            for (int note = core::ChordPresetSystem::triggerLow; note <= core::ChordPresetSystem::triggerHigh; ++note)
            {
                const auto name = chords[static_cast<std::size_t>(note - core::ChordPresetSystem::triggerLow)].asString();
                const auto wanted = chordPitchClasses(name);
                require(wanted.has_value(), preset.name + ": parsable chord name " + name);
                int root = -1;
                const auto got = resolvedPitchClasses(preset, note, scale->id, key, root);
                require(got == *wanted, preset.name + ": note " + std::to_string(note) + " plays " + name);
                require(root == rootOf(name), preset.name + ": note " + std::to_string(note) + " is rooted on " + name);
            }

            // The authored progression on the white keys of 48..59, in order of
            // first appearance.
            std::vector<std::string> distinct;
            for (const auto& step : expected["progression"].items())
            {
                bool seen = false;
                for (const auto& known : distinct)
                    seen = seen || (chordPitchClasses(known) == chordPitchClasses(step.asString())
                                    && rootOf(known) == rootOf(step.asString()));
                if (!seen)
                    distinct.push_back(step.asString());
            }
            require(!distinct.empty() && distinct.size() <= whiteKeys.size(), preset.name + ": progression fits the white keys");
            for (std::size_t step = 0; step < distinct.size(); ++step)
            {
                int root = -1;
                const auto got = resolvedPitchClasses(preset, 48 + whiteKeys[step], scale->id, key, root);
                require(got == *chordPitchClasses(distinct[step]) && root == rootOf(distinct[step]),
                        preset.name + ": white key " + std::to_string(step + 1) + " plays " + distinct[step]);
            }
            ++presetsChecked;
        }
        std::cout << "PASS: " << slug << " (" << pack->name << ")\n";
    }
    std::cout << "PASS: " << presetsChecked << " pack presets checked\n";
    return 0;
}
