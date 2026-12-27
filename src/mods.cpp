// onechanbara - replacement game files, textures and text from the mods folder.

#include "mods.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <exception>
#include <format>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#include <rex/filesystem/file_system.h>
#include <rex/logging/log_category.h>

#include "textures.h"
#include "translation.h"

namespace onechanbara {
namespace {

namespace fs = std::filesystem;

constexpr const char *kFont = "media\\sys\\font.bin", *kText = "text.po";

std::string GuestPath(const fs::path& path) {
  const auto text = path.u8string();
  std::string out(text.begin(), text.end());
  std::ranges::replace(out, '/', '\\');
  return out;
}

std::string Lower(std::string text) {
  std::ranges::transform(text, text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  return text;
}

// The mod file for each of the game's files, and for each texture of an archive. Paths of the game are in
// lower case.
struct Replacements {
  std::map<std::string, fs::path> files;
  std::map<std::string, std::map<std::string, fs::path>> textures;
};

template <typename Map>
void Use(Map& map, const std::string& name, const fs::path& file) {
  const auto [it, first] = map.try_emplace(name, file);
  if (first) return;
  REXLOG_WARN("Mods: {} is used instead of {}", GuestPath(file), GuestPath(it->second));
  it->second = file;
}

size_t Collect(rex::filesystem::IFileSystem& files, const fs::path& root, Replacements& out) {
  size_t count = 0;
  if (!fs::is_directory(root / "Media")) return count;
  for (auto it = fs::recursive_directory_iterator(root / "Media"); it != fs::end(it); ++it) {
    const bool folder = it->is_directory();
    if (folder ? !IsArchive(it->path()) : !it->is_regular_file()) continue;
    const std::string path = Lower(GuestPath(it->path().lexically_relative(root)));
    const bool known = bool(files.Stat("game:\\" + path));
    if (!known)
      REXLOG_WARN("Mods: the game has no {}, skipping {}", path, GuestPath(it->path()));
    if (folder) {
      it.disable_recursion_pending();
      if (!known) continue;
      for (const auto& e : fs::directory_iterator(it->path())) {
        if (!e.is_regular_file()) continue;
        Use(out.textures[path], Lower(GuestPath(e.path().filename())), e.path());
        ++count;
      }
    } else if (known) {
      Use(out.files, path, it->path());
      ++count;
    }
  }
  return count;
}

// The whole file, from the game's folder or disc image.
std::string ReadGameFile(rex::filesystem::IFileSystem& files, const std::string& path) {
  auto opened = files.Open("game:\\" + path, {});
  if (!opened) throw std::runtime_error(opened.error().message);
  std::string bytes(size_t(opened->file->GetInfo().size), '\0');
  for (size_t at = 0; at < bytes.size();) {
    const auto read = opened->file->Read(
        {reinterpret_cast<rex::u8*>(bytes.data()) + at, bytes.size() - at}, at);
    if (!read) throw std::runtime_error(read.error().message);
    if (!*read) throw std::runtime_error("the file is cut short");
    at += *read;
  }
  return bytes;
}

// The archive with the textures in it, in a folder of cache named after its contents, so that it is written
// only once. It keeps its own name: the game's files only open one that is also in the original folder.
// The font also gets the letters a translation needs. Empty when none of the textures could be used.
fs::path Patch(std::string archive, const std::string& path, const std::map<std::string, fs::path>& textures,
               const fs::path& cache) {
  std::map<std::string, PackedTexture> found;
  for (PackedTexture& t : FindTextures(archive)) found.emplace(t.name, t);
  size_t used = 0;
  for (const auto& [texture, file] : textures) {
    const auto it = found.find(texture);
    const std::string problem = it == found.end()
                                    ? "the archive has no texture of that name"
                                    : ReplaceTexture(archive, it->second, ReadFile(file));
    if (problem.empty()) ++used;
    else REXLOG_WARN("Mods: {} not used: {}", GuestPath(file), problem);
  }
  if (path == kFont && HasAddedLetters()) {
    if (const std::string problem = DrawAddedLetters(archive); problem.empty()) ++used;
    else REXLOG_WARN("Translation: letters are missing from the font: {}", problem);
  }
  if (!used) return {};
  uint64_t hash = 0xCBF29CE484222325;  // FNV-1a
  for (const unsigned char c : archive) hash = (hash ^ c) * 0x100000001B3;
  const fs::path file = cache / std::format("{:016x}", hash) / path.substr(path.rfind('\\') + 1);
  std::error_code ec;
  if (fs::file_size(file, ec) != archive.size() || ec) {
    fs::create_directories(file.parent_path());
    WriteFile(file, archive);
  }
  return file;
}

}  // namespace

bool LoadMods(rex::filesystem::IFileSystem& files, rex::kernel::GuestMemory& memory, const fs::path& game_root,
              const fs::path& cache) try {
  const fs::path mods = (fs::is_directory(game_root) ? game_root : game_root.parent_path()) / "mods";
  const auto disc = files.FindLink("game:");
  if (!disc) return false;

  // A Media folder right in mods counts as a mod too, the first one.
  std::vector<fs::path> roots;
  if (fs::is_directory(mods))
    for (const auto& e : fs::directory_iterator(mods))
      if (e.is_directory() && (fs::is_directory(e.path() / "Media") || fs::exists(e.path() / kText)))
        roots.push_back(e.path());
  std::ranges::sort(roots);
  if (fs::is_directory(mods / "Media") || fs::exists(mods / kText)) roots.insert(roots.begin(), mods);

  Replacements found;
  std::vector<fs::path> translations;
  for (const fs::path& root : roots) {
    const size_t count = Collect(files, root, found);
    REXLOG_INFO("Mods: {}, {} files", root == mods ? "Media" : GuestPath(root.filename()), count);
    if (fs::exists(root / kText)) translations.push_back(root / kText);
  }
  const bool replaced = !found.files.empty() || !found.textures.empty();
  LoadTranslations(memory, translations);
  if (HasAddedLetters()) found.textures[kFont];

  // Textures go into the archive of a mod that replaces it whole, or else into the game's.
  std::set<fs::path> patched;
  for (const auto& [path, textures] : found.textures) {
    const auto whole = found.files.find(path);
    try {
      const fs::path file =
          Patch(whole != found.files.end() ? ReadFile(whole->second) : ReadGameFile(files, path),
                path, textures, cache);
      if (file.empty()) continue;
      patched.insert(file.parent_path().filename());
      found.files[path] = file;
    } catch (const std::exception& e) {
      REXLOG_ERROR("Mods: {}: {}", path, e.what());
    }
  }
  std::error_code ec;
  if (fs::is_directory(cache, ec))  // archives of mods that changed or are gone
    for (const auto& e : fs::directory_iterator(cache, ec))
      if (!patched.contains(e.path().filename())) fs::remove_all(e.path(), ec);
  if (found.files.empty()) return false;

  // The first link that matches a path is followed, then the result is looked up again. So a link from
  // the file's place on the disc is enough, however the game names the drive.
  const std::string mods_mount = "\\Device\\Mods", cache_mount = "\\Device\\ModCache";
  using enum rex::filesystem::ProviderType;
  if (auto r = files.Mount({mods_mount, kHostDirectory, mods, {}, {}}); !r) {
    REXLOG_ERROR("Mods: {}", r.error().message);
    return false;
  }
  if (!patched.empty())
    if (auto r = files.Mount({cache_mount, kHostDirectory, cache, {}, {}}); !r)
      REXLOG_ERROR("Mods: {}", r.error().message);
  size_t linked = 0;
  for (const auto& [path, file] : found.files) {
    const bool in_cache = file.parent_path().parent_path() == cache;
    const std::string target = in_cache ? cache_mount + "\\" + GuestPath(file.lexically_relative(cache))
                                        : mods_mount + "\\" + GuestPath(file.lexically_relative(mods));
    if (auto r = files.Link(*disc + "\\" + path, target); r) ++linked;
    else REXLOG_ERROR("Mods: {}", r.error().message);
  }
  return replaced && linked;
} catch (const std::exception& e) {
  REXLOG_ERROR("Mods: {}", e.what());
  return false;
}

}  // namespace onechanbara
