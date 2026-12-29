#pragma once

#include <filesystem>
#include <string>

namespace rex::kernel {
class GuestMemory;
}

namespace onechanbara {

/**
 * Adds the shaders and pipelines the game is known to use to ReXGlue's shader cache, so that all of them are
 * built while the game starts and not one by one in the middle of a fight, each time holding the frame until
 * the graphics driver is done. The shaders are taken from the loaded game; src/shader_list.bin only says where
 * they are (made by bench/shader_list.py). Call once the game is loaded and before it runs. Returns what it
 * added for the log, or an empty string when the cache had it all. Never throws.
 */
std::string AddKnownShaders(const rex::kernel::GuestMemory& memory, const std::filesystem::path& cache_root);

}  // namespace onechanbara
