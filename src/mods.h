#pragma once

#include <cstddef>
#include <filesystem>

namespace rex::filesystem {
class IFileSystem;
}

namespace onechanbara {

/**
 * Makes the game read the files under mods/<mod>/Media instead of its own of the same path. A folder named
 * after one of the game's archives holds textures to put in it (textures.h); the archive with them is
 * written to cache. The mods folder is beside the game's Media. A later mod by name wins over an earlier
 * one. Call after the game's files are mounted and before it runs. Returns how many files are replaced.
 */
size_t LoadMods(rex::filesystem::IFileSystem& files, const std::filesystem::path& game_root,
                const std::filesystem::path& cache);

}  // namespace onechanbara
