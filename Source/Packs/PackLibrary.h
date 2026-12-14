#pragma once

#include "PackFormat.h"

#include <filesystem>
#include <string>
#include <vector>

namespace chordengine::packs
{
// ---------------------------------------------------------------------
// The installed Preset Packs.
//
// Downloaded packs live as <packsDirectory>/<slug>.chordpack (the pack JSON,
// byte-identical to what the store published). The stock pack is VIRTUAL:
// it is built from ChordPresetSystem, is always list()[0] and is never read
// from or written to disk, so no file operation can ever remove or replace
// the built-in presets.
//
// Not thread-safe: own and call it from one thread (the message thread).
// ---------------------------------------------------------------------
class PackLibrary
{
public:
    static constexpr const char* fileExtension = ".chordpack";

    // `builtIn`: packs shipped inside the plug-in (bundledPacks()). They are
    // listed right after the stock pack, usable by everyone, and never read
    // from, written to or removed from disk; a file on disk with one of their
    // slugs is ignored.
    explicit PackLibrary(std::filesystem::path packsDirectory, std::vector<PackDefinition> builtIn = {});

    // <Application Support>/Music-Prod/ChordEngine/Packs - beside auth.json,
    // the same root the licensing state uses.
    static std::filesystem::path defaultPacksDirectory();

    const std::filesystem::path& directory() const noexcept { return directory_; }
    std::filesystem::path fileFor(const std::string& slug) const;

    // Reloads every *.chordpack in the directory. A file that fails to parse,
    // or whose slug does not match its file name, is skipped (and reported in
    // scanErrors()) - one bad file never hides the others. Stale temporary
    // files from an interrupted install are deleted.
    void scan();
    const std::vector<std::string>& scanErrors() const noexcept { return scanErrors_; }

    // Verifies `bytes` against `expectedSha256` (lowercase hex), parses and
    // validates them, requires the pack's slug to equal `slug`, then writes
    // the file atomically (temp file + rename over the old one) and updates
    // the in-memory list. Returns "" on success, otherwise the reason; on
    // failure nothing on disk or in memory changes.
    std::string install(const std::string& slug, const platform::Bytes& bytes,
                         const std::string& expectedSha256);

    // Deletes an installed pack. Returns "" on success. The stock pack and
    // the built-in packs cannot be removed.
    std::string remove(const std::string& slug);

    // Stock first, then the built-in packs, then installed packs; each group
    // ordered by name.
    const std::vector<PackDefinition>& list() const noexcept { return packs_; }
    const PackDefinition* find(const std::string& slug) const noexcept;

    // The packs whose presets may be offered right now: the stock and
    // built-in packs always, downloaded packs only while the account is an active Music-Prod+ member
    // (`subscribed` of the cached, verified entitlement). This is a client
    // convenience; the store's download gate is the real one.
    std::vector<const PackDefinition*> usablePacks(bool memberActive) const;
    static bool isUsable(const PackDefinition& pack, bool memberActive) noexcept;

private:
    void sortAndPinStock();
    void resetToBuiltIn();
    bool isBuiltInSlug(const std::string& slug) const noexcept;

    std::filesystem::path directory_;
    std::vector<PackDefinition> builtIn_;
    std::vector<PackDefinition> packs_;
    std::vector<std::string> scanErrors_;

};
} // namespace chordengine::packs
