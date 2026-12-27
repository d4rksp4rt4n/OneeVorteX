#pragma once

#include <filesystem>

namespace rex::filesystem {
class IFileSystem;
}
namespace rex::kernel {
class GuestMemory;
}

namespace onechanbara {

/**
 * Makes the game read the files under mods/<mod>/Media instead of its own of the same path. A folder named
 * after one of the game's archives holds textures to put in it (textures.h); the archive with them is
 * written to cache. The mods folder is beside the game's Media. A later mod by name wins over an earlier
 * one. A mod can also translate the game, with a text.po (translation.h). Call after the game is loaded and
 * before it runs. Returns whether any of the game's files are replaced; a translation alone doesn't count.
 */
bool LoadMods(rex::filesystem::IFileSystem& files, rex::kernel::GuestMemory& memory,
              const std::filesystem::path& game_root, const std::filesystem::path& cache);

}  // namespace onechanbara
