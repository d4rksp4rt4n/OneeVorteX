#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace onechanbara {

/** A DDS image inside one of the game's .can, .cat and .bin archives. */
struct PackedTexture {
  size_t offset = 0, size = 0;
  std::string name; /**< Lower case and unique in the archive, such as arm00.dds or arm00 (2).dds. */
};

std::vector<PackedTexture> FindTextures(std::string_view archive);

/**
 * Puts a DDS file in the place of a texture. It must have the original's width and height, and a format
 * that takes the same space. Returns why it can't, or an empty string.
 */
std::string ReplaceTexture(std::string& archive, const PackedTexture& texture, std::string_view dds);

/**
 * Writes every texture to textures/Media/<archive>/<name>, beside the game's Media, laid out as a mod is.
 * Files already there are left alone. Prints its progress. Returns the exit code.
 */
int ExportTextures(const std::filesystem::path& game_root);

/** Whether a file name ends like the archives that hold textures. */
bool IsArchive(const std::filesystem::path& file);

/** The whole file. Throws std::filesystem::filesystem_error. */
std::string ReadFile(const std::filesystem::path& file);

/** Writes the file under another name first, so one that was cut short is never taken for it. */
void WriteFile(const std::filesystem::path& file, std::string_view bytes);

}  // namespace onechanbara
