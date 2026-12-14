#include "BundledPacks.h"

#include <cstddef>

// Generated at configure time from the files in CHORDENGINE_BUNDLED_PACKS
// (see CMakeLists.txt, Tools/EmbedPacks.cmake).
namespace chordengine::packs::generated
{
struct EmbeddedPack
{
    const char* slug;
    const unsigned char* bytes;
    std::size_t size;
};
extern const EmbeddedPack embeddedPacks[];
extern const std::size_t embeddedPackCount;
} // namespace chordengine::packs::generated

namespace chordengine::packs
{
std::vector<BundledPackFile> bundledPackFiles()
{
    std::vector<BundledPackFile> files;
    for (std::size_t index = 0; index < generated::embeddedPackCount; ++index)
    {
        const auto& embedded = generated::embeddedPacks[index];
        files.push_back({ embedded.slug,
                          std::string(reinterpret_cast<const char*>(embedded.bytes), embedded.size) });
    }
    return files;
}

const std::vector<PackDefinition>& bundledPacks()
{
    static const std::vector<PackDefinition> packs = []
    {
        std::vector<PackDefinition> result;
        for (const auto& file : bundledPackFiles())
        {
            std::string error;
            auto pack = parse(file.json, error);
            if (!pack || pack->slug != file.slug || pack->isStock)
                continue;
            pack->isBundled = true;
            result.push_back(std::move(*pack));
        }
        return result;
    }();
    return packs;
}
} // namespace chordengine::packs
