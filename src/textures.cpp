// onechanbara - the textures inside the game's archives: export them, and put edited ones in.

#include "textures.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <fstream>
#include <map>
#include <optional>

namespace onechanbara {
namespace {

namespace fs = std::filesystem;

// The fields of a DDS file the game's textures use: 128 bytes of header, then for each face its mipmaps,
// largest first.
constexpr size_t kHeader = 128, kDx10Header = 20;
constexpr size_t kFlags = 8, kHeight = 12, kWidth = 16, kMips = 28, kFormatFlags = 80, kFourCC = 84,
                 kBits = 88, kRedMask = 92, kBlueMask = 100, kCaps = 108, kCaps2 = 112;
constexpr uint32_t kHasMips = 0x20000, kCapsMips = 0x400000, kIsFourCC = 4, kIsCube = 0x200;
constexpr std::string_view kMagic{"DDS \x7c\0\0\0", 8};

uint32_t Get(std::string_view b, size_t at) {
  uint32_t v;
  std::memcpy(&v, b.data() + at, 4);
  return v;
}
void Put(std::string& b, size_t at, uint32_t v) { std::memcpy(b.data() + at, &v, 4); }

enum class Format { kDxt3, kDxt5, kBgra, kRgba };

struct Dds {
  uint32_t width, height, mips, faces;
  Format format;
  size_t data = kHeader;

  size_t MipSize(uint32_t mip) const {
    const size_t w = std::max(1u, width >> mip), h = std::max(1u, height >> mip);
    return format == Format::kDxt3 || format == Format::kDxt5 ? (w + 3) / 4 * ((h + 3) / 4) * 16
                                                              : w * h * 4;
  }
  size_t FaceSize(uint32_t levels) const {
    size_t size = 0;
    for (uint32_t m = 0; m < levels; ++m) size += MipSize(m);
    return size;
  }
  size_t Size() const { return data + FaceSize(mips) * faces; }
};

// The header at the start of b, or nothing when it isn't a DDS image of a kind the game uses.
std::optional<Dds> Parse(std::string_view b) {
  if (b.size() < kHeader || !b.starts_with(kMagic)) return {};
  Dds d{Get(b, kWidth), Get(b, kHeight), std::max(1u, Get(b, kMips)),
        Get(b, kCaps2) & kIsCube ? 6u : 1u, Format::kBgra};
  if (!d.width || !d.height || d.width > 8192 || d.height > 8192 || d.mips > 14) return {};
  if (Get(b, kFormatFlags) & kIsFourCC) {
    const std::string_view code = b.substr(kFourCC, 4);
    if (code == "DXT3") d.format = Format::kDxt3;
    else if (code == "DXT5") d.format = Format::kDxt5;
    else if (code == "DX10" && b.size() >= kHeader + kDx10Header) {
      d.data += kDx10Header;
      switch (Get(b, kHeader)) {  // DXGI_FORMAT, each with its sRGB twin
        case 74: case 75: d.format = Format::kDxt3; break;
        case 77: case 78: d.format = Format::kDxt5; break;
        case 87: case 91: d.format = Format::kBgra; break;
        case 28: case 29: d.format = Format::kRgba; break;
        default: return {};
      }
    } else return {};
  } else {
    if (Get(b, kBits) != 32) return {};
    if (Get(b, kRedMask) == 0xFF && Get(b, kBlueMask) == 0xFF0000) d.format = Format::kRgba;
    else if (Get(b, kRedMask) != 0xFF0000 || Get(b, kBlueMask) != 0xFF) return {};
  }
  return d;
}

std::string Utf8(const fs::path& path) {
  const auto text = path.generic_u8string();
  return {text.begin(), text.end()};
}

}  // namespace

bool IsArchive(const fs::path& file) {
  std::string ext = Utf8(file.extension());
  std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  return ext == ".can" || ext == ".cat" || ext == ".bin";
}

std::string ReadFile(const fs::path& file) {
  std::string bytes(size_t(fs::file_size(file)), '\0');
  std::ifstream in(file, std::ios::binary);
  if (!in.read(bytes.data(), std::streamsize(bytes.size())))
    throw fs::filesystem_error("cannot read", file, std::make_error_code(std::errc::io_error));
  return bytes;
}

void WriteFile(const fs::path& file, std::string_view bytes) {
  fs::path partial = file;
  partial += ".partial";
  {
    std::ofstream out(partial, std::ios::binary);
    out.write(bytes.data(), std::streamsize(bytes.size()));
    out.close();
    if (!out) throw fs::filesystem_error("cannot write", file, std::make_error_code(std::errc::io_error));
  }
  fs::rename(partial, file);
}

std::vector<PackedTexture> FindTextures(std::string_view archive) {
  std::vector<PackedTexture> found;
  std::map<std::string, int> uses;
  for (size_t at = archive.find(kMagic); at != archive.npos;) {
    const auto dds = Parse(archive.substr(at));
    if (!dds || at + dds->Size() > archive.size()) {
      at = archive.find(kMagic, at + 4);
      continue;
    }
    const size_t end = at + dds->Size();
    // The name comes right after the image, in all archives but the ones of the 2D menus and effects.
    std::string name;
    for (size_t i = end; i < archive.size() && name.size() < 60; ++i) {
      const unsigned char c = archive[i];
      if (!std::isalnum(c) && c != '_' && c != '-' && c != '.') {
        if (c) name.clear();
        break;
      }
      name += char(std::tolower(c));
    }
    if (name.size() < 5 || !name.ends_with(".dds")) {
      const std::string number = std::to_string(found.size() + 1);
      name = "texture" + std::string(3 - std::min<size_t>(3, number.size()), '0') + number + ".dds";
    }
    // Not "~2": Windows gives long names a short one like that, and the two would be the same file.
    if (const int n = ++uses[name]; n > 1) name.insert(name.size() - 4, " (" + std::to_string(n) + ")");
    found.push_back({at, end - at, std::move(name)});
    at = archive.find(kMagic, end);
  }
  return found;
}

std::string ReplaceTexture(std::string& archive, const PackedTexture& texture, std::string_view dds) {
  const std::string_view original = std::string_view(archive).substr(texture.offset, texture.size);
  const auto to = Parse(original);
  const auto from = Parse(dds);
  if (!to) return "the original can't be read";
  const bool packed = to->format == Format::kDxt3 || to->format == Format::kDxt5;
  const std::string wanted = to->format == Format::kDxt3 ? "DXT3 (BC2)"
                             : packed                    ? "DXT5 (BC3)"
                                                         : "32-bit with alpha (A8R8G8B8)";
  if (!from) return "it isn't a DDS image saved as " + wanted;
  if (from->width != to->width || from->height != to->height)
    return "it must be " + std::to_string(to->width) + " x " + std::to_string(to->height);
  const bool from_packed = from->format == Format::kDxt3 || from->format == Format::kDxt5;
  if (from_packed != packed) return "it must be saved as " + wanted;
  if (from->faces != to->faces) return to->faces == 6 ? "it must be a cube map" : "it can't be a cube map";
  if (dds.size() < from->Size()) return "the file is cut short";

  // The same size as the original: extra mipmaps are left out, and missing ones leave a gap at the end.
  const uint32_t mips = std::min(from->mips, to->mips);
  std::string out(original.substr(0, kHeader));
  for (uint32_t face = 0; face < to->faces; ++face)
    out += dds.substr(from->data + face * from->FaceSize(from->mips), from->FaceSize(mips));
  if (from->format == Format::kRgba)
    for (size_t i = kHeader; i + 3 < out.size(); i += 4) std::swap(out[i], out[i + 2]);
  if (packed) std::memcpy(out.data() + kFourCC, from->format == Format::kDxt3 ? "DXT3" : "DXT5", 4);
  if (mips < to->mips) {
    Put(out, kMips, mips > 1 ? mips : 0);
    if (mips == 1) {
      Put(out, kFlags, Get(out, kFlags) & ~kHasMips);
      Put(out, kCaps, Get(out, kCaps) & ~kCapsMips);
    }
  }
  out.resize(texture.size);
  archive.replace(texture.offset, texture.size, out);
  return {};
}

int ExportTextures(const fs::path& game_root) try {
  const fs::path media = game_root / "Media", to = game_root / "textures" / "Media";
  if (!fs::is_directory(media)) {
    std::printf("There is no Media folder in %s\n", Utf8(game_root).c_str());
    return 1;
  }
  std::vector<fs::path> archives;
  for (const auto& e : fs::recursive_directory_iterator(media))
    if (e.is_regular_file() && IsArchive(e.path())) archives.push_back(e.path());
  std::ranges::sort(archives);

  fs::create_directories(to);
  if (fs::space(to).available < (2ull << 30)) {
    std::printf("The textures need 2 GB of free space.\n");
    return 1;
  }
  size_t written = 0, there = 0, shown = 0;
  for (size_t i = 0; i < archives.size(); ++i) {
    const std::string archive = ReadFile(archives[i]);
    const fs::path folder = to / archives[i].lexically_relative(media);
    for (const PackedTexture& t : FindTextures(archive)) {
      const fs::path file = folder / t.name;
      if (fs::exists(file)) {
        ++there;  // may have been edited
        continue;
      }
      fs::create_directories(folder);
      WriteFile(file, std::string_view(archive).substr(t.offset, t.size));
      ++written;
    }
    if (const size_t percent = (i + 1) * 100 / archives.size(); percent >= shown + 10) {
      shown = percent / 10 * 10;
      std::printf("Exporting textures: %zu%%\n", shown);
      std::fflush(stdout);
    }
  }
  WriteFile(to.parent_path() / "How to use an edited texture.txt",
            "Texture mods are experimental.\r\n\r\n"
            "The game doesn't read this folder. Save the texture you edited in the mods folder, beside this one,\r\n"
            "in a folder for your mod, with the same path as here:\r\n\r\n"
            "  textures\\Media\\Cast\\m0000010.can\\body00.dds\r\n"
            "  mods\\My mod\\Media\\Cast\\m0000010.can\\body00.dds\r\n\r\n"
            "Keep its width, height and format. Then start the game again.\r\n");
  std::printf("%zu textures exported to the textures folder, beside Media.\n", written);
  if (there) std::printf("%zu were already there and were left as they are.\n", there);
  return 0;
} catch (const std::exception& e) {
  std::printf("Couldn't export the textures: %s\n", e.what());
  return 1;
}

}  // namespace onechanbara
