#pragma once

#include "PackFormat.h"

#include <string>
#include <vector>

// =====================================================================
// Preset packs shipped INSIDE the plug-in (0.6.1).
//
// The pack files listed in CHORDENGINE_BUNDLED_PACKS (CMakeLists.txt) are
// embedded byte for byte at build time (Resources/Packs/<slug>.json), so
// their presets are available to everyone right after installing, with no
// store and no download. They are listed after the stock pack, are usable
// without a membership, and the pack library never installs, replaces or
// removes them.
// =====================================================================
namespace chordengine::packs
{
// The embedded pack documents, in build order: { slug, exact file bytes }.
struct BundledPackFile
{
    std::string slug;
    std::string json;
};
std::vector<BundledPackFile> bundledPackFiles();

// The embedded packs, parsed and validated, each with isBundled set. A file
// that fails validation is left out (the tests fail the build on that).
const std::vector<PackDefinition>& bundledPacks();
} // namespace chordengine::packs
