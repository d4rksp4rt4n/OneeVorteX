// onechanbara - copies of the saves, made as the game starts.

#include "save_backup.h"

#include <algorithm>
#include <ctime>
#include <exception>
#include <fstream>
#include <iterator>
#include <string_view>
#include <vector>

namespace onechanbara {
namespace {

namespace fs = std::filesystem;

constexpr size_t kKeep = 10;
constexpr std::string_view kStamp = "0000-00-00 00-00-00";  // 0: any digit
constexpr std::string_view kPartial = ".partial";

// Only folders named by this file are ever removed; one the player renamed stays.
bool IsStamp(std::string_view name) {
  return std::ranges::equal(name, kStamp, [](char c, char pattern) {
    return pattern == '0' ? c >= '0' && c <= '9' : c == pattern;
  });
}

std::string NameOf(const fs::path& path) {
  const auto name = path.filename().u8string();
  return {name.begin(), name.end()};
}

// The files worth keeping, relative to root: saves (00000001) with their headers, not DLC or caches.
std::vector<fs::path> SaveFiles(const fs::path& root) {
  std::vector<fs::path> files;
  auto add = [&](const fs::path& dir) {
    if (!fs::is_directory(dir)) return;
    for (const auto& e : fs::recursive_directory_iterator(dir))
      if (e.is_regular_file()) files.push_back(e.path().lexically_relative(root));
  };
  for (const auto& profile : fs::directory_iterator(root)) {
    if (!profile.is_directory()) continue;
    add(profile.path() / "445007EA" / "00000001");
    add(profile.path() / "445007EA" / "Headers" / "00000001");
  }
  if (files.empty()) return files;
  const fs::path achievements = fs::path("achievements") / "445007EA.toml";
  if (fs::is_regular_file(root / achievements)) files.push_back(achievements);
  std::ranges::sort(files);
  return files;
}

std::string Bytes(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  in.exceptions(std::ios::badbit);
  if (!in) throw fs::filesystem_error("cannot read", file, std::make_error_code(std::errc::io_error));
  return {std::istreambuf_iterator<char>(in), {}};
}

}  // namespace

std::string BackUpSaves(const fs::path& user_root) try {
  if (!fs::is_directory(user_root)) return {};
  const std::vector<fs::path> files = SaveFiles(user_root);
  if (files.empty()) return {};

  const fs::path backups = user_root / "backups";
  fs::create_directories(backups);
  std::vector<fs::path> kept, partial;
  for (const auto& e : fs::directory_iterator(backups)) {
    if (!e.is_directory()) continue;
    const std::string name = NameOf(e.path());
    if (IsStamp(name)) kept.push_back(e.path());
    else if (name.ends_with(kPartial) && IsStamp(name.substr(0, name.size() - kPartial.size())))
      partial.push_back(e.path());
  }
  std::ranges::sort(kept);
  for (const fs::path& p : partial) fs::remove_all(p);

  // Copies of an unchanged save would push the older, different ones out.
  if (!kept.empty() && SaveFiles(kept.back()) == files &&
      std::ranges::all_of(files, [&](const fs::path& f) {
        return Bytes(user_root / f) == Bytes(kept.back() / f);
      }))
    return {};

  const std::time_t now = std::time(nullptr);
  char stamp[32];
  std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H-%M-%S", std::localtime(&now));
  const fs::path to = backups / stamp, temp = backups / (stamp + std::string(kPartial));
  for (const fs::path& f : files) {
    fs::create_directories((temp / f).parent_path());
    fs::copy_file(user_root / f, temp / f);
  }
  fs::rename(temp, to);  // a copy that was cut short never counts as one
  kept.push_back(to);
  std::ranges::sort(kept);
  for (size_t i = 0; i + kKeep < kept.size(); ++i) fs::remove_all(kept[i]);
  return "Saves backed up to backups/" + std::string(stamp);
} catch (const std::exception& e) {
  return std::string("Saves not backed up: ") + e.what();
}

}  // namespace onechanbara
