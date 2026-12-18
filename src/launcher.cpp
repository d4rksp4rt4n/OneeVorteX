// Launcher: runs in the game window before the title boots.

#include "launcher.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstring>
#include <format>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <windows.h>
#include <bcrypt.h>
#include <shobjidl.h>

#include <imgui.h>

#include <rex/app/title_app.h>
#include <rex/filesystem/file_system_factory.h>
#include <rex/filesystem/stfs.h>
#include <rex/module.h>
#include <rex/path_settings.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_system.h>

namespace onechanbara {
namespace {

namespace fs = std::filesystem;
using rex::u8;
using rex::u32;
using rex::u64;

// SHA-1 of the image data of the default.xex the code was recompiled from (Onechanbara: Bikini
// Samurai Squad, USA/Europe disc), everything after the header. Any other revision would run
// mismatched code. The header is left out: copies of the same disc can differ there.
constexpr const char* kXexImageSha1 = "CB2CED07372D5F55745F4666B7D5F073B2A948ED";
constexpr u32 kTitleId = 0x445007EA;
// "Single Pack Data" holds all nine individual DLC packs; installing both lists every item twice.
constexpr const char* kBundlePackage = "0E41D24F6DF2392835CE40B32CE630F900222C0444";

std::string Utf8(const fs::path& p) {
  const std::u8string s = p.u8string();
  return {s.begin(), s.end()};
}

std::string Utf8(const std::u16string& s) {
  const int n = WideCharToMultiByte(CP_UTF8, 0, reinterpret_cast<const wchar_t*>(s.data()),
                                    int(s.size()), nullptr, 0, nullptr, nullptr);
  std::string out(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, reinterpret_cast<const wchar_t*>(s.data()), int(s.size()),
                      out.data(), n, nullptr, nullptr);
  return out;
}

std::string Sha1Hex(std::span<const u8> data) {
  std::array<u8, 20> digest{};
  if (BCryptHash(BCRYPT_SHA1_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(data.data()),
                 ULONG(data.size()), digest.data(), ULONG(digest.size())) != 0) {
    return {};
  }
  std::string hex;
  for (u8 b : digest) hex += std::format("{:02X}", b);
  return hex;
}

bool IsSupportedXex(std::span<const u8> xex) {
  if (xex.size() < 12) return false;
  const u32 data = u32(xex[8]) << 24 | u32(xex[9]) << 16 | u32(xex[10]) << 8 | xex[11];
  return data < xex.size() && Sha1Hex(xex.subspan(data)) == kXexImageSha1;
}

std::vector<u8> ReadAll(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}

bool GameDataReady(const fs::path& root) {
  std::error_code ec;
  if (root.empty() || !fs::is_directory(root / "Media", ec)) return false;
  const auto xex = ReadAll(root / "default.xex");
  return IsSupportedXex(xex);
}

fs::path ExeDir() {
  wchar_t buf[MAX_PATH];
  GetModuleFileNameW(nullptr, buf, MAX_PATH);
  return fs::path(buf).parent_path();
}

// The exe folder and its parents, for finding a disc image or DLC folder the player put nearby.
template <typename Pred>
fs::path FindNear(Pred pred) {
  std::error_code ec;
  fs::path dir = ExeDir();
  for (int depth = 0; depth < 6 && !dir.empty(); ++depth, dir = dir.parent_path()) {
    for (const auto& e : fs::directory_iterator(dir, ec))
      if (pred(e)) return e.path();
    if (dir == dir.parent_path()) break;
  }
  return {};
}

bool IContains(std::string s, std::string_view needle) {
  for (char& c : s) c = char(tolower(u8(c)));
  return s.find(needle) != std::string::npos;
}

std::optional<fs::path> Browse(bool folder) {
  const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  std::optional<fs::path> result;
  IFileOpenDialog* dlg = nullptr;
  if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                 IID_PPV_ARGS(&dlg)))) {
    if (folder) {
      dlg->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    } else {
      const COMDLG_FILTERSPEC filter[] = {{L"Xbox 360 disc image (*.iso)", L"*.iso"},
                                          {L"All files", L"*.*"}};
      dlg->SetFileTypes(2, filter);
    }
    IShellItem* item = nullptr;
    if (SUCCEEDED(dlg->Show(GetActiveWindow())) && SUCCEEDED(dlg->GetResult(&item))) {
      PWSTR name = nullptr;
      if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name))) {
        result = fs::path(name);
        CoTaskMemFree(name);
      }
      item->Release();
    }
    dlg->Release();
  }
  if (SUCCEEDED(init)) CoUninitialize();
  return result;
}

// A background task with progress the dialog polls every frame.
struct Job {
  std::atomic<bool> busy{false};
  std::atomic<u64> done{0}, total{0};
  std::mutex mutex;
  std::string message;
  bool ok = false;
  bool finished = false;  // set by the worker, consumed by the dialog
  std::jthread thread;

  template <typename Fn>
  void Start(Fn fn) {
    done = 0;
    total = 0;
    busy = true;
    thread = std::jthread([this, fn = std::move(fn)](std::stop_token stop) {
      std::string msg;
      const bool result = fn(stop, msg);
      std::lock_guard lock(mutex);
      message = std::move(msg);
      ok = result;
      finished = true;
      busy = false;
    });
  }
  void SetMessage(std::string msg) {
    std::lock_guard lock(mutex);
    message = std::move(msg);
  }
  std::string Message() {
    std::lock_guard lock(mutex);
    return message;
  }
  bool TakeFinished() {
    std::lock_guard lock(mutex);
    return std::exchange(finished, false);
  }
};

// Checks the disc's default.xex against the recompiled one, then copies default.xex and Media\
// (the rest of the disc is the console system update) to dest. Files already there with the
// right size are kept, so an interrupted copy resumes.
bool InstallGameData(std::stop_token stop, Job& job, rex::filesystem::IFileSystemFactory& factory,
                     const fs::path& iso, const fs::path& dest, std::string& msg) {
  auto opened = factory.OpenContainer(iso);
  if (!opened || (*opened)->GetType() != rex::filesystem::ContainerType::kGDFX) {
    msg = "Not an Xbox 360 disc image.";
    return false;
  }
  const auto& disc = **opened;
  const rex::filesystem::ContainerNode* xex = disc.Find("default.xex");
  if (!xex) {
    msg = "No default.xex on this disc.";
    return false;
  }
  job.SetMessage("Verifying...");
  std::vector<u8> xex_bytes(xex->info.size);
  for (u64 offset = 0; offset < xex_bytes.size();) {  // Read stops at extent ends
    auto got = disc.Read(*xex, offset, std::span(xex_bytes).subspan(offset));
    if (!got || *got == 0) break;
    offset += *got;
  }
  if (!IsSupportedXex(xex_bytes)) {
    msg = "This disc is not the supported release of Onechanbara: Bikini Samurai Squad.";
    return false;
  }

  std::vector<const rex::filesystem::ContainerNode*> files;
  u64 needed = 0;
  std::error_code ec;
  for (const auto& node : disc.GetNodes()) {
    const std::string path = disc.GetNodePath(node);
    const bool dir = (u32(node.info.attributes) & u32(rex::filesystem::FileAttributes::kDirectory));
    const bool wanted = path == "default.xex" || IContains(path.substr(0, 6), "media\\");
    if (dir || !wanted) continue;
    files.push_back(&node);
    job.total += node.info.size;
    if (fs::file_size(dest / path, ec) != node.info.size) needed += node.info.size;
  }
  fs::create_directories(dest, ec);
  const auto space = fs::space(dest, ec);
  if (!ec && space.available < needed) {
    msg = std::format("Not enough free space: {:.1f} GB needed.", needed / 1e9);
    return false;
  }

  std::vector<u8> buffer(4 << 20);
  for (const auto* node : files) {
    if (stop.stop_requested()) {
      msg = "Cancelled.";
      return false;
    }
    const std::string rel = disc.GetNodePath(*node);
    const fs::path out = dest / rel;
    if (fs::file_size(out, ec) == node->info.size) {
      job.done += node->info.size;
      continue;
    }
    job.SetMessage("Copying " + rel);
    fs::create_directories(out.parent_path(), ec);
    std::ofstream f(out, std::ios::binary | std::ios::trunc);
    for (u64 offset = 0; offset < node->info.size;) {
      auto got = disc.Read(*node, offset, buffer);
      if (!got || *got == 0 || !f.write(reinterpret_cast<const char*>(buffer.data()), *got)) {
        f.close();
        fs::remove(out, ec);
        msg = "Could not copy " + rel + ".";
        return false;
      }
      offset += *got;
      job.done += *got;
    }
  }
  msg = "Game data installed.";
  return true;
}

struct Package {
  fs::path file;
  std::string name;
  bool installed = false;
  bool in_bundle = false;  // the bundle is present, so this pack comes with it
};

class LauncherDialog final : public rex::ui::DialogBase {
 public:
  LauncherDialog() : settings_(rex::GetSettingsRegistry()) {
    factory_ = REX_INTERFACE(rex::filesystem::IFileSystemFactory);
    content_dir_ = REX_PATHS().user_root.Get() / "0000000000000000" / "445007EA" / "00000002";
    game_root_ = fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(
                                                 Text("title.game_root").c_str())));
    game_ready_ = GameDataReady(game_root_);

    Copy(iso_, FindNear([](const fs::directory_entry& e) {
      return e.is_regular_file() && IContains(Utf8(e.path().extension()), ".iso");
    }));
    const fs::path dlc = FindNear([](const fs::directory_entry& e) {
      return e.is_directory() && IContains(Utf8(e.path().filename()), "dlc");
    });
    Copy(dlc_, dlc);
    if (!dlc.empty()) Scan();

    scale_ = std::clamp(std::atoi(Text("gpu.resolution_scale_x").c_str()), 1, 3);
    aniso_ = std::clamp(std::atoi(Text("gpu.anisotropic_override").c_str()), -1, 5);
    mips_ = Text("gpu.xenos.generate_missing_mips") == "true";
    vsync_ = Text("gpu.vsync") == "true";
    fullscreen_ = Text("ui.fullscreen") == "true";
    spacing_ = Text("onechanbara.proportional_text") != "false";
    dof_ = Text("onechanbara.depth_of_field") != "false";
    keyboard_ = Text("hid.mnk_mode") == "true";
  }

  std::optional<bool> choice;  // true: play, false: quit

  bool Draw(ImGuiIO& io) override {
    PollJobs();
    ImGui::SetNextWindowPos({io.DisplaySize.x / 2, io.DisplaySize.y / 2}, ImGuiCond_Always,
                            {0.5f, 0.5f});
    s_ = std::clamp(io.DisplaySize.y / 600.f, 1.f, 3.f);  // readable on big screens
    ImGui::SetNextWindowSize({std::min(io.DisplaySize.x - 40, 820.f * s_), 0});
    ImGui::Begin("OneeVorteX - Onechanbara: Bikini Samurai Squad", nullptr,
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    ImGui::SetWindowFontScale(s_);
    const bool busy = game_job_.busy || dlc_job_.busy;
    DrawGameData(busy);
    ImGui::Separator();
    DrawDlc(busy);
    ImGui::Separator();
    DrawGraphics();
    ImGui::Separator();
    ImGui::BeginDisabled(busy || !game_ready_);
    if (ImGui::Button("Play", {160 * s_, 0})) Play();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Quit", {160 * s_, 0})) {
      game_job_.thread.request_stop();
      dlc_job_.thread.request_stop();
      choice = false;
    }
    if (!error_.empty()) ImGui::TextColored({1, 0.4f, 0.4f, 1}, "%s", error_.c_str());
    ImGui::End();
    return !choice;
  }

 private:
  static void Copy(std::array<char, 1024>& dst, const fs::path& p) {
    const std::string s = Utf8(p);
    std::strncpy(dst.data(), s.c_str(), dst.size() - 1);
  }
  static fs::path PathOf(const std::array<char, 1024>& src) {
    return fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(src.data())));
  }

  std::string Text(std::string_view name) const {
    auto s = settings_.Find(name);
    return s ? (*s)->GetText() : std::string();
  }

  bool Set(std::string_view name, const std::string& text) {
    if (auto r = settings_.SetText(name, text); !r) {
      error_ = std::format("Could not set {}: {}", name, r.error().message);
      return false;
    }
    return true;
  }

  bool SaveConfig() {
    if (auto r = settings_.Save(REX_PATHS().config_file.Get()); !r) {
      error_ = "Could not save settings: " + r.error().message;
      return false;
    }
    return true;
  }

  void DrawGameData(bool busy) {
    ImGui::TextUnformatted("Game data");
    if (game_ready_)
      ImGui::TextColored({0.5f, 1, 0.5f, 1}, "Ready: %s", Utf8(game_root_).c_str());
    else
      ImGui::TextColored({1, 0.8f, 0.3f, 1}, "Not installed. Pick your disc image (.iso).");
    ImGui::BeginDisabled(busy);
    ImGui::SetNextItemWidth(560 * s_);
    ImGui::InputText("##iso", iso_.data(), iso_.size());
    ImGui::SameLine();
    if (ImGui::Button("Browse##iso"))
      if (auto p = Browse(false)) Copy(iso_, *p);
    ImGui::SameLine();
    if (ImGui::Button(game_ready_ ? "Reinstall" : "Install")) {
      const fs::path iso = PathOf(iso_), dest = ExeDir() / "game";
      game_job_.Start([this, iso, dest](std::stop_token stop, std::string& msg) {
        return InstallGameData(stop, game_job_, *factory_, iso, dest, msg);
      });
      install_dest_ = dest;
    }
    ImGui::EndDisabled();
    DrawJob(game_job_);
  }

  void DrawDlc(bool busy) {
    ImGui::TextUnformatted("Downloadable content");
    ImGui::BeginDisabled(busy);
    ImGui::SetNextItemWidth(560 * s_);
    ImGui::InputText("##dlc", dlc_.data(), dlc_.size());
    ImGui::SameLine();
    if (ImGui::Button("Browse##dlc"))
      if (auto p = Browse(true)) {
        Copy(dlc_, *p);
        Scan();
      }
    ImGui::SameLine();
    if (ImGui::Button("Scan")) Scan();
    for (const Package& p : packages_) {
      const char* state = p.installed ? "installed" : p.in_bundle ? "in Single Pack" : "new";
      ImGui::BulletText("%s  (%s)", p.name.c_str(), state);
    }
    if (packages_.empty()) ImGui::TextDisabled("No packages found for this game.");
    const bool any_new = std::ranges::any_of(packages_, [](const Package& p) {
      return !p.installed && !p.in_bundle;
    });
    ImGui::BeginDisabled(!any_new);
    if (ImGui::Button("Install DLC")) InstallDlc();
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    DrawJob(dlc_job_);
  }

  void DrawGraphics() {
    ImGui::TextUnformatted("Graphics");
    ImGui::TextUnformatted("Resolution");
    for (int s = 1; s <= 3; ++s) {
      ImGui::SameLine();
      static constexpr const char* kLabels[] = {"", "720p", "1440p", "2160p (4K)"};
      ImGui::RadioButton(kLabels[s], &scale_, s);
    }
    ImGui::TextDisabled("1440p runs best in big fights; 4K also sharpens distant textures.");
    static constexpr const char* kAniso[] = {"Game default", "Off", "1x", "2x", "4x", "8x", "16x"};
    int aniso_index = aniso_ + 1;
    ImGui::SetNextItemWidth(200 * s_);
    if (ImGui::Combo("Texture filtering", &aniso_index, kAniso, IM_ARRAYSIZE(kAniso)))
      aniso_ = aniso_index - 1;
    ImGui::Checkbox("Generate missing mipmaps (less shimmer in the distance)", &mips_);
    ImGui::Checkbox("Depth of field (distance blur)", &dof_);
    ImGui::Checkbox("VSync", &vsync_);
    ImGui::SameLine();
    ImGui::Checkbox("Fullscreen", &fullscreen_);
    ImGui::Checkbox("Proportional text spacing", &spacing_);
    ImGui::Checkbox("Keyboard as controller", &keyboard_);
  }

  static void DrawJob(Job& job) {
    if (job.busy) {
      const u64 total = job.total;
      ImGui::ProgressBar(total ? float(double(job.done) / double(total)) : 0.f, {-1, 0});
    }
    const std::string msg = job.Message();
    if (!msg.empty()) ImGui::TextWrapped("%s", msg.c_str());
  }

  void PollJobs() {
    if (game_job_.TakeFinished() && game_job_.ok) {
      if (Set("title.game_root", Utf8(install_dest_)) && SaveConfig()) {
        game_root_ = install_dest_;
        game_ready_ = GameDataReady(game_root_);
      }
    }
    if (dlc_job_.TakeFinished()) Scan();
  }

  // Lists the packages of this game under the DLC folder, by their headers.
  void Scan() {
    packages_.clear();
    std::error_code ec;
    const fs::path root = PathOf(dlc_);
    for (auto it = fs::recursive_directory_iterator(
             root, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (ec) break;
      if (!it->is_regular_file(ec) || it->file_size(ec) < sizeof(rex::filesystem::XContentPackageHeader))
        continue;
      std::vector<u8> head(sizeof(rex::filesystem::XContentPackageHeader));
      std::ifstream(it->path(), std::ios::binary)
          .read(reinterpret_cast<char*>(head.data()), std::streamsize(head.size()));
      auto header = factory_->ReadPackageHeader(head);
      if (!header) continue;
      const auto& meta = header->metadata;
      if (u32(meta.execution_info.title_id) != kTitleId ||
          meta.content_type != rex::kernel::XContentType::kMarketplaceContent)
        continue;
      Package p{it->path(), Utf8(meta.GetDisplayName(rex::kernel::XLanguage::kEnglish))};
      if (p.name.empty()) p.name = Utf8(p.file.filename());
      packages_.push_back(std::move(p));
    }
    const bool bundle = std::ranges::any_of(packages_, [](const Package& p) {
      return p.file.filename() == kBundlePackage;
    });
    for (Package& p : packages_) {
      p.installed = fs::is_directory(content_dir_ / p.file.filename(), ec);
      p.in_bundle = bundle && p.file.filename() != kBundlePackage;
    }
  }

  // Extracts each new package to user\<profile>\445007EA\00000002\<package file name>, where the
  // content manager finds marketplace content.
  void InstallDlc() {
    std::vector<fs::path> todo;
    for (const Package& p : packages_)
      if (!p.installed && !p.in_bundle) todo.push_back(p.file);
    dlc_job_.Start([this, todo](std::stop_token stop, std::string& msg) {
      dlc_job_.total = todo.size();
      for (const fs::path& file : todo) {
        if (stop.stop_requested()) {
          msg = "Cancelled.";
          return false;
        }
        dlc_job_.SetMessage("Installing " + Utf8(file.filename()));
        auto opened = factory_->OpenContainer(file);
        if (!opened || !(*opened)->Extract(content_dir_ / file.filename())) {
          msg = "Could not install " + Utf8(file) + ".";
          return false;
        }
        ++dlc_job_.done;
      }
      msg = "DLC installed.";
      return true;
    });
  }

  void Play() {
    error_.clear();
    const std::string scale = std::to_string(scale_);
    if (!Set("gpu.resolution_scale_x", scale) || !Set("gpu.resolution_scale_y", scale) ||
        !Set("gpu.anisotropic_override", std::to_string(aniso_)) ||
        !Set("gpu.xenos.generate_missing_mips", mips_ ? "true" : "false") ||
        !Set("gpu.vsync", vsync_ ? "true" : "false") ||
        !Set("ui.fullscreen", fullscreen_ ? "true" : "false") ||
        !Set("onechanbara.proportional_text", spacing_ ? "true" : "false") ||
        !Set("onechanbara.depth_of_field", dof_ ? "true" : "false") ||
        !Set("hid.mnk_mode", keyboard_ ? "true" : "false") || !SaveConfig())
      return;
    if (!settings_.GetRestartPending().empty()) {
      rex::app::RequestRestart({"--play"});
      choice = false;
      return;
    }
    choice = true;
  }

  rex::SettingsRegistry& settings_;
  rex::filesystem::IFileSystemFactory* factory_ = nullptr;
  fs::path content_dir_, game_root_, install_dest_;
  bool game_ready_ = false;
  std::array<char, 1024> iso_{}, dlc_{};
  std::vector<Package> packages_;
  Job game_job_, dlc_job_;
  int scale_ = 2, aniso_ = 5;
  bool mips_ = true, vsync_ = true, fullscreen_ = true, spacing_ = true, dof_ = true,
       keyboard_ = false;
  std::string error_;
  float s_ = 1;
};

}  // namespace

bool RunLauncher(rex::app::TitleApp& app) {
  LauncherDialog dialog;
  {
    auto shown = app.GetUI().AddDialog(dialog);
    while (!dialog.choice && app.RunFrame()) {
    }
  }
  return dialog.choice.value_or(false) && !rex::app::IsShutdownRequested();
}

}  // namespace onechanbara
