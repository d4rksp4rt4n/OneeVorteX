// Launcher: runs in the game window before the title boots.

#include "launcher.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cfloat>
#include <cstring>
#include <format>
#include <initializer_list>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <winhttp.h>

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

// The commit checked out in the source folder the game was built in, or "" (a copy without .git).
// The source's commit, not the build's: after an update whose build failed there is no
// notice. Stamp the commit into the exe if that matters.
std::string SourceCommit() {
  std::error_code ec;
  for (fs::path dir = ExeDir(); !dir.empty(); dir = dir.parent_path()) {
    if (fs::exists(dir / "onechanbara_manifest.toml", ec)) {
      std::string head, line;
      std::getline(std::ifstream(dir / ".git" / "HEAD"), head);
      if (head.starts_with("ref: ")) {
        const std::string ref = head.substr(5);
        head.clear();
        if (!std::getline(std::ifstream(dir / ".git" / ref), head)) {
          std::ifstream packed(dir / ".git" / "packed-refs");
          while (std::getline(packed, line))
            if (line.ends_with(" " + ref)) head = line.substr(0, 40);
        }
      }
      const bool valid = head.size() == 40 && std::ranges::all_of(head, [](char ch) {
        return std::isxdigit(u8(ch)) != 0;
      });
      return valid ? head : std::string();
    }
    if (dir == dir.parent_path()) break;
  }
  return {};
}

// The body of a page of api.github.com, or "" on any failure (offline, rate limited, 404).
std::string GitHubGet(const std::wstring& path) {
  std::string body;
  HINTERNET session = WinHttpOpen(L"OneeVorteX-launcher", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (session) WinHttpSetTimeouts(session, 5000, 5000, 5000, 5000);
  HINTERNET connection =
      session ? WinHttpConnect(session, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
  HINTERNET request = connection ? WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr,
                                                      WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                      WINHTTP_FLAG_SECURE)
                                 : nullptr;
  DWORD status = 0, size = sizeof(status);
  if (request && WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) &&
      WinHttpReceiveResponse(request, nullptr) &&
      WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                          &status, &size, nullptr) &&
      status == 200) {
    char chunk[8192];
    DWORD read = 0;
    while (body.size() < (1 << 20) && WinHttpReadData(request, chunk, sizeof(chunk), &read) && read)
      body.append(chunk, read);
  }
  if (request) WinHttpCloseHandle(request);
  if (connection) WinHttpCloseHandle(connection);
  if (session) WinHttpCloseHandle(session);
  return body;
}

// Sets the flag if GitHub's main branch has commits the source folder lacks. The thread is not
// waited for, so a slow network never delays Play.
std::shared_ptr<std::atomic<bool>> CheckForUpdate() {
  auto available = std::make_shared<std::atomic<bool>>(false);
  std::thread([available] {
    const std::string commit = SourceCommit();
    if (commit.empty()) return;
    // Page 2 leaves out the list of changed files, which can be large.
    const std::string body =
        GitHubGet(L"/repos/d4rksp4rt4n/OneeVorteX/compare/" +
                  std::wstring(commit.begin(), commit.end()) + L"...main?per_page=1&page=2");
    *available = body.find("\"status\":\"ahead\"") != std::string::npos;
  }).detach();
  return available;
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

// The setup's look: its palette, Segoe UI, section headers in the accent colour.
constexpr ImVec4 Rgb(int r, int g, int b, float a = 1) { return {r / 255.f, g / 255.f, b / 255.f, a}; }
constexpr ImVec4 kBg = Rgb(24, 20, 27), kCard = Rgb(36, 31, 40), kCardHover = Rgb(52, 46, 58),
                 kLine = Rgb(60, 50, 64), kFg = Rgb(234, 228, 238), kDim = Rgb(150, 142, 158),
                 kAccent = Rgb(196, 30, 46), kAccentHover = Rgb(220, 56, 72),
                 kGood = Rgb(110, 200, 120), kWarn = Rgb(240, 190, 90), kBad = Rgb(240, 100, 100);

// A Windows font, or null (the UI's own font then stands in, at the same size).
ImFont* WindowsFont(const char* file) {
  char win[MAX_PATH];
  if (!ImGui::GetCurrentContext() || !GetWindowsDirectoryA(win, MAX_PATH)) return nullptr;
  const std::string path = std::string(win) + "\\Fonts\\" + file;
  std::error_code ec;
  return fs::exists(path, ec) ? ImGui::GetIO().Fonts->AddFontFromFileTTF(path.c_str(), 16) : nullptr;
}

void ApplyTheme(ImGuiStyle& st, float scale) {
  st = ImGuiStyle();
  st.WindowPadding = {28, 22};
  st.FramePadding = {10, 6};
  st.ItemSpacing = {10, 8};
  st.ItemInnerSpacing = {8, 6};
  st.WindowRounding = 10;
  st.ChildRounding = st.FrameRounding = st.PopupRounding = st.GrabRounding = 5;
  st.WindowBorderSize = st.ChildBorderSize = 1;
  st.FrameBorderSize = 0;
  st.ScaleAllSizes(scale);
  ImVec4* c = st.Colors;
  c[ImGuiCol_Text] = kFg;
  c[ImGuiCol_TextDisabled] = kDim;
  c[ImGuiCol_WindowBg] = kBg;
  c[ImGuiCol_ChildBg] = kCard;
  c[ImGuiCol_PopupBg] = kCard;
  c[ImGuiCol_Border] = kLine;
  c[ImGuiCol_Separator] = kLine;
  c[ImGuiCol_FrameBg] = kCard;
  c[ImGuiCol_FrameBgHovered] = kCardHover;
  c[ImGuiCol_FrameBgActive] = kCardHover;
  c[ImGuiCol_Button] = kCard;
  c[ImGuiCol_ButtonHovered] = kCardHover;
  c[ImGuiCol_ButtonActive] = kLine;
  c[ImGuiCol_Header] = kCardHover;
  c[ImGuiCol_HeaderHovered] = kCardHover;
  c[ImGuiCol_HeaderActive] = kLine;
  c[ImGuiCol_CheckMark] = kAccent;
  c[ImGuiCol_SliderGrab] = kAccent;
  c[ImGuiCol_SliderGrabActive] = kAccentHover;
  c[ImGuiCol_PlotHistogram] = kAccent;
  c[ImGuiCol_TextSelectedBg] = Rgb(196, 30, 46, 0.45f);
  c[ImGuiCol_ScrollbarBg] = kCard;
  c[ImGuiCol_ScrollbarGrab] = kLine;
  c[ImGuiCol_NavCursor] = kAccent;
}

class LauncherDialog final : public rex::ui::DialogBase {
 public:
  explicit LauncherDialog(rex::ui::IUISystem& ui)
      : settings_(rex::GetSettingsRegistry()), ui_(ui) {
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
    fast_ = Text("gpu.xenos.resolve_to_textures") == "true";
    {
      const std::string effect = Text("gpu.xenos.present_effect");
      upscale_ = effect == "fsr" ? 1 : effect == "cas" ? 2 : 0;
      const std::string aa = Text("gpu.xenos.swap_post_effect");
      aa_ = aa == "fxaa" ? 1 : aa == "fxaa_extreme" ? 2 : 0;
      // FSR sharpness is stored as a reduction in hundredths of a stop, 0 to 200.
      fsr_sharpness_ = 100 - std::clamp(
          std::atoi(Text("gpu.xenos.present_fsr_sharpness_reduction").c_str()), 0, 200) / 2;
      cas_sharpness_ = std::clamp(std::atoi(Text("gpu.xenos.present_cas_sharpness").c_str()), 0, 100);
    }
    vsync_ = Text("gpu.vsync") == "true";
    fullscreen_ = Text("ui.fullscreen") == "true";
    monitor_ = std::atoi(Text("ui.monitor").c_str());
    frame_rate_ = std::clamp(std::atoi(Text("onechanbara.frame_rate").c_str()), 60, 144);
    quiet_ = Text("apu.mute_unfocused") == "true";
    spacing_ = Text("onechanbara.proportional_text") != "false";
    dof_ = Text("onechanbara.depth_of_field") != "false";
    fov_ = std::clamp(std::atoi(Text("onechanbara.fov_scale").c_str()), 50, 150);
    camera_speed_ = std::clamp(std::atoi(Text("onechanbara.camera_speed").c_str()), 50, 200);
    wide_camera_ = Text("onechanbara.wide_camera_range") == "true";
    pull_in_ = Text("onechanbara.camera_pull_in") != "false";
    show_launcher_ = Text("onechanbara.show_launcher") != "false";
    skip_intro_ = Text("onechanbara.skip_intro") == "true";
    keyboard_ = Text("hid.mnk_mode") == "true";
    apart_ = Text("hid.mnk_own_user") == "true";
  }

  std::optional<bool> choice;  // true: play, false: quit

  bool Draw(ImGuiIO& io) override {
    PollJobs();
    if (!fonts_loaded_) {  // here: the UI's context is current only while it draws
      regular_ = WindowsFont("segoeui.ttf");
      bold_ = WindowsFont("seguisb.ttf");
      fonts_loaded_ = true;
    }
    s_ = std::clamp(io.DisplaySize.y / 850.f, 0.9f, 3.f);  // readable on big screens
    // A dark backdrop with a faint red glow at the bottom, behind the panel.
    ImGui::GetBackgroundDrawList()->AddRectFilledMultiColor(
        {0, 0}, io.DisplaySize, ImGui::GetColorU32(Rgb(14, 11, 16)), ImGui::GetColorU32(Rgb(14, 11, 16)),
        ImGui::GetColorU32(Rgb(58, 10, 18)), ImGui::GetColorU32(Rgb(58, 10, 18)));

    // The global style is shared with the SDK's overlays: theme only this window.
    const ImGuiStyle saved = ImGui::GetStyle();
    ApplyTheme(ImGui::GetStyle(), s_);
    ImGui::PushFont(regular_, 16 * s_);
    ImGui::SetNextWindowPos({io.DisplaySize.x / 2, io.DisplaySize.y / 2}, ImGuiCond_Always,
                            {0.5f, 0.5f});
    ImGui::SetNextWindowSize({std::min(io.DisplaySize.x - 40, 860.f * s_), 0});
    ImGui::SetNextWindowSizeConstraints({0, 0}, {FLT_MAX, io.DisplaySize.y - 40});  // scrolls if taller
    ImGui::Begin("OneeVorteX", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoSavedSettings);  // height 0: fits the content
    const bool busy = game_job_.busy || dlc_job_.busy;
    // Only the options scroll when they don't fit: Quit, PLAY and an error always show.
    const ImGuiStyle& st = ImGui::GetStyle();
    const float footer = 48 * s_ + 2 * st.ItemSpacing.y +
                         (error_.empty() ? 0 : ImGui::GetTextLineHeight() + st.ItemSpacing.y);
    ImGui::SetNextWindowSizeConstraints(
        {0, 0}, {FLT_MAX, io.DisplaySize.y - 42 - 2 * st.WindowPadding.y - footer});
    ImGui::PushStyleColor(ImGuiCol_ChildBg, 0);
    ImGui::BeginChild("##options", {0, 0},
                      ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_NavFlattened);
    ImGui::PopStyleColor();
    DrawHeader();
    DrawUpdate(busy);
    DrawGameData(busy);
    DrawDlc(busy);
    DrawGraphics();
    ImGui::EndChild();
    DrawFooter(busy);
    ImGui::End();
    ImGui::PopFont();
    ImGui::GetStyle() = saved;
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

  void DrawHeader() {
    ImGui::PushFont(bold_, 34 * s_);
    ImGui::TextColored(kAccent, "OneeVorteX");
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 14 * s_);
    ImGui::TextColored(kDim, "Onechanbara: Bikini Samurai Squad");
    ImGui::Dummy({0, 2 * s_});
  }

  // Updating rebuilds the game, which the setup does with the game closed.
  void DrawUpdate(bool busy) {
    if (!*update_available_) return;
    if (!setup_searched_) {
      setup_searched_ = true;
      setup_ = FindNear([](const fs::directory_entry& e) {
        return e.is_regular_file() && IContains(Utf8(e.path().filename()), "onee") &&
               IContains(Utf8(e.path().filename()), "setup") &&
               IContains(Utf8(e.path().extension()), ".exe");
      });
    }
    const float y = ImGui::GetCursorPosY();
    ImGui::SetCursorPosY(y + ImGui::GetStyle().FramePadding.y);  // level with the button
    Status(kWarn, "Game update available: open the setup and press Set up and build.");
    ImGui::SameLine();
    ImGui::SetCursorPosY(y);
    ImGui::BeginDisabled(busy);
    if (ImGui::Button(setup_.empty() ? "Download the setup" : "Open the setup")) {
      const std::wstring target = setup_.empty()
                                      ? L"https://github.com/d4rksp4rt4n/OneeVorteX/releases/latest"
                                      : setup_.wstring();
      const std::wstring folder = setup_.parent_path().wstring();
      if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", target.c_str(), nullptr,
                                                  folder.empty() ? nullptr : folder.c_str(),
                                                  SW_SHOWNORMAL)) > 32)
        choice = false;
      else
        error_ = "Could not open the setup.";
    }
    ImGui::EndDisabled();
  }

  void Section(const char* title) {
    ImGui::Dummy({0, 4 * s_});
    ImGui::PushFont(bold_, 13 * s_);
    ImGui::TextColored(kAccent, "%s", title);
    ImGui::PopFont();
    ImGui::Separator();
    ImGui::Dummy({0, 2 * s_});
  }

  // A coloured dot and a line of text.
  void Status(const ImVec4& color, const char* text) {
    const float h = ImGui::GetTextLineHeight();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddCircleFilled({p.x + h * 0.3f, p.y + h * 0.55f}, h * 0.22f,
                                                ImGui::GetColorU32(color));
    ImGui::Dummy({h * 0.6f, h});
    ImGui::SameLine();
    ImGui::TextColored(color, "%s", text);
  }

  // The width left for a text field followed by these buttons on the same row.
  float FieldWidth(std::initializer_list<const char*> buttons) {
    float w = 0;
    for (const char* b : buttons)
      w += ImGui::CalcTextSize(b, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2 +
           ImGui::GetStyle().ItemSpacing.x;
    return ImGui::GetContentRegionAvail().x - w;
  }

  void DrawGameData(bool busy) {
    Section("GAME");
    if (game_ready_)
      Status(kGood, ("Ready: " + Utf8(game_root_)).c_str());
    else
      Status(kWarn, "Not installed: choose your disc image (.iso) and press Install.");
    ImGui::BeginDisabled(busy);
    const char* install = game_ready_ ? "Reinstall" : "Install";
    ImGui::SetNextItemWidth(FieldWidth({"Browse##iso", install}));
    ImGui::InputTextWithHint("##iso", "Disc image (.iso)", iso_.data(), iso_.size());
    ImGui::SameLine();
    if (ImGui::Button("Browse##iso"))
      if (auto p = Browse(false)) Copy(iso_, *p);
    ImGui::SameLine();
    if (ImGui::Button(install)) {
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
    Section("DOWNLOADABLE CONTENT");
    ImGui::BeginDisabled(busy);
    ImGui::SetNextItemWidth(FieldWidth({"Browse##dlc", "Scan"}));
    ImGui::InputTextWithHint("##dlc", "Folder with your DLC packages", dlc_.data(), dlc_.size());
    ImGui::SameLine();
    if (ImGui::Button("Browse##dlc"))
      if (auto p = Browse(true)) {
        Copy(dlc_, *p);
        Scan();
      }
    ImGui::SameLine();
    if (ImGui::Button("Scan")) Scan();
    const float row = ImGui::GetTextLineHeightWithSpacing();
    const int rows = std::clamp(int(packages_.size()), 1, 5);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {12 * s_, 8 * s_});
    ImGui::BeginChild("##packages", {0, rows * row + 16 * s_}, ImGuiChildFlags_Borders);
    if (packages_.empty()) ImGui::TextColored(kDim, "No packages of this game found in that folder.");
    if (ImGui::BeginTable("##list", 2, ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableSetupColumn("state", ImGuiTableColumnFlags_WidthFixed);
      for (const Package& p : packages_) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(p.name.c_str());
        ImGui::TableNextColumn();
        if (p.installed) ImGui::TextColored(kGood, "Installed");
        else if (p.in_bundle) ImGui::TextColored(kDim, "In Single Pack");
        else ImGui::TextColored(kWarn, "New");
      }
      ImGui::EndTable();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    const bool any_new = std::ranges::any_of(packages_, [](const Package& p) {
      return !p.installed && !p.in_bundle;
    });
    if (any_new && ImGui::Button("Install DLC")) InstallDlc();
    ImGui::EndDisabled();
    DrawJob(dlc_job_);
  }

  void DrawGraphics() {
    if (!ImGui::BeginTable("##options", 2, ImGuiTableFlags_SizingStretchSame)) return;
    ImGui::TableNextColumn();
    Section("GRAPHICS");
    static constexpr const char* kLabels[] = {"720p", "1440p", "4K"};
    for (int s = 1; s <= 3; ++s) {
      if (s > 1) ImGui::SameLine();
      ImGui::RadioButton(kLabels[s - 1], &scale_, s);
    }
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(kDim, "1440p runs best in big fights; 4K also sharpens distant textures.");
    ImGui::PopTextWrapPos();
    ImGui::SetNextItemWidth(150 * s_);
    if (ImGui::BeginCombo("Frame rate", std::format("{} FPS", frame_rate_).c_str())) {
      for (const int rate : {60, 120, 144})
        if (ImGui::Selectable(std::format("{} FPS", rate).c_str(), rate == frame_rate_))
          frame_rate_ = rate;
      ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Experimental above 60, the game's own. Menus and story scenes stay at 60.\n"
                          "Needs a screen and a graphics card that can keep up.");
    static constexpr const char* kAniso[] = {"Game default", "Off", "1x", "2x", "4x", "8x", "16x"};
    int aniso_index = aniso_ + 1;
    ImGui::SetNextItemWidth(150 * s_);
    if (ImGui::Combo("Texture filtering", &aniso_index, kAniso, IM_ARRAYSIZE(kAniso)))
      aniso_ = aniso_index - 1;
    static constexpr const char* kUpscale[] = {"Bilinear", "AMD FSR 1", "AMD CAS"};
    ImGui::SetNextItemWidth(150 * s_);
    ImGui::Combo("Upscaling", &upscale_, kUpscale, IM_ARRAYSIZE(kUpscale));
    ImGui::SetItemTooltip(
        "How the picture is scaled to your screen. FSR 1 keeps edges sharp when upscaling, so a "
        "low resolution such as 720p looks close to native; CAS sharpens. Bilinear is plain.");
    if (upscale_) {
      ImGui::SetNextItemWidth(150 * s_);
      ImGui::SliderInt("Sharpness", upscale_ == 1 ? &fsr_sharpness_ : &cas_sharpness_, 0, 100,
                       "%d%%", ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip(upscale_ == 1 ? "FSR sharpening. 90%% is AMD's default."
                                          : "Extra CAS sharpening on top of its own.");
    }
    static constexpr const char* kAa[] = {"Off", "FXAA", "FXAA extreme"};
    ImGui::SetNextItemWidth(150 * s_);
    ImGui::Combo("Anti-aliasing", &aa_, kAa, IM_ARRAYSIZE(kAa));
    ImGui::SetItemTooltip("Smooths jagged edges at the game's resolution, before upscaling.");
    ImGui::Checkbox("Generate missing mipmaps", &mips_);
    ImGui::SetItemTooltip("Less shimmer on distant surfaces.");
    ImGui::Checkbox("Faster rendering", &fast_);
    ImGui::SetItemTooltip("Much faster above 720p. Turn it off if the picture has glitches.");
    ImGui::Checkbox("Depth of field", &dof_);
    ImGui::SetItemTooltip("The game's distance blur.");
    ImGui::SameLine(150 * s_);
    ImGui::Checkbox("Proportional text spacing", &spacing_);
    ImGui::SetItemTooltip("Spaces letters by their width; off keeps the console's even spacing.");
    ImGui::SetNextItemWidth(150 * s_);
    ImGui::SliderInt("Field of view", &fov_, 50, 150, "%d%%", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip("100%% is the game's own view; higher shows more around you.");
    ImGui::TableNextColumn();
    Section("DISPLAY AND INPUT");
    ImGui::Checkbox("Fullscreen", &fullscreen_);
    ImGui::SameLine(150 * s_);
    ImGui::Checkbox("VSync", &vsync_);
    DrawMonitor();
    ImGui::Checkbox("Mute in the background", &quiet_);
    ImGui::SetItemTooltip("No sound while another window is in front.");
    ImGui::SetNextItemWidth(150 * s_);
    ImGui::SliderInt("Camera speed", &camera_speed_, 50, 200, "%d%%", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip("How fast the right stick turns the camera. 100%% is the game's own speed.");
    ImGui::Checkbox("Wider camera range", &wide_camera_);
    ImGui::SetItemTooltip("The camera can go higher, for a view from above, and lower,\n"
                          "moving closer to look up at the character.");
    ImGui::Checkbox("Closer camera near walls", &pull_in_);
    ImGui::SetItemTooltip("So it can still turn in tight places. From high up it keeps its distance.");
    ImGui::Checkbox("Keyboard and mouse", &keyboard_);
    ImGui::SetItemTooltip("Plays with them too. The Controls tab of OneeVorteXSetup.exe changes the keys.");
    ImGui::BeginDisabled(!keyboard_);
    ImGui::Checkbox("Co-op with keyboard and controller", &apart_);
    ImGui::SetItemTooltip("They are two players instead of one. The first to press Start is player 1.\n"
                          "Two controllers are always two players.");
    ImGui::EndDisabled();
    ImGui::Checkbox("Skip logos and opening movie", &skip_intro_);
    ImGui::SetItemTooltip("Starts at the title screen, and the movie doesn't play when you wait there.");
    ImGui::Checkbox("Show this launcher at startup", &show_launcher_);
    ImGui::SetItemTooltip("Off: the game starts directly. Hold Shift while starting it to see this again.");
    ImGui::EndTable();
  }

  // Only with more than one monitor, or when the one chosen before is not connected: it stays chosen.
  void DrawMonitor() {
    const auto displays = ui_.GetDisplays();
    if (displays.size() < 2 && monitor_ <= int(displays.size())) return;
    auto label = [](const rex::ui::Monitor& d) {
      return std::format("{}: {} ({} x {})", d.index, d.name, d.width, d.height);
    };
    std::string current = std::format("{}: not connected", monitor_);
    for (const auto& d : displays)
      if (d.index == std::max(monitor_, 1)) current = label(d);
    ImGui::SetNextItemWidth(230 * s_);
    if (ImGui::BeginCombo("Monitor", current.c_str())) {
      for (const auto& d : displays)
        if (ImGui::Selectable(label(d).c_str(), d.index == std::max(monitor_, 1)))
          monitor_ = d.index;
      ImGui::EndCombo();
    }
  }

  void DrawFooter(bool busy) {
    ImGui::Dummy({0, 8 * s_});
    if (!error_.empty()) ImGui::TextColored(kBad, "%s", error_.c_str());
    const ImVec2 size{170 * s_, 40 * s_};
    if (ImGui::Button("Quit", size)) {
      game_job_.thread.request_stop();
      dlc_job_.thread.request_stop();
      choice = false;
    }
    ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - size.x);
    ImGui::BeginDisabled(busy || !game_ready_);
    ImGui::PushStyleColor(ImGuiCol_Button, kAccent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccentHover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, kAccent);
    ImGui::PushFont(bold_, 18 * s_);
    if (ImGui::Button("PLAY", size)) Play();
    ImGui::PopFont();
    ImGui::PopStyleColor(3);
    ImGui::EndDisabled();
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
        !Set("gpu.xenos.resolve_to_textures", fast_ ? "true" : "false") ||
        !Set("gpu.xenos.present_effect", upscale_ == 1 ? "fsr" : upscale_ == 2 ? "cas" : "bilinear") ||
        !Set("gpu.xenos.present_fsr_sharpness_reduction", std::to_string((100 - fsr_sharpness_) * 2)) ||
        !Set("gpu.xenos.present_cas_sharpness", std::to_string(cas_sharpness_)) ||
        !Set("gpu.xenos.swap_post_effect", aa_ == 1 ? "fxaa" : aa_ == 2 ? "fxaa_extreme" : "none") ||
        !Set("gpu.vsync", vsync_ ? "true" : "false") ||
        !Set("ui.fullscreen", fullscreen_ ? "true" : "false") ||
        !Set("ui.monitor", std::to_string(monitor_)) ||
        !Set("onechanbara.frame_rate", std::to_string(frame_rate_)) ||
        !Set("apu.mute_unfocused", quiet_ ? "true" : "false") ||
        !Set("onechanbara.proportional_text", spacing_ ? "true" : "false") ||
        !Set("onechanbara.depth_of_field", dof_ ? "true" : "false") ||
        !Set("onechanbara.fov_scale", std::to_string(fov_)) ||
        !Set("onechanbara.camera_speed", std::to_string(camera_speed_)) ||
        !Set("onechanbara.wide_camera_range", wide_camera_ ? "true" : "false") ||
        !Set("onechanbara.camera_pull_in", pull_in_ ? "true" : "false") ||
        !Set("onechanbara.show_launcher", show_launcher_ ? "true" : "false") ||
        !Set("onechanbara.skip_intro", skip_intro_ ? "true" : "false") ||
        !Set("hid.mnk_mode", keyboard_ ? "true" : "false") ||
        !Set("hid.mnk_own_user", apart_ ? "true" : "false") || !SaveConfig())
      return;
    if (!settings_.GetRestartPending().empty()) {
      rex::app::RequestRestart({"--play"});
      choice = false;
      return;
    }
    choice = true;
  }

  rex::SettingsRegistry& settings_;
  rex::ui::IUISystem& ui_;
  rex::filesystem::IFileSystemFactory* factory_ = nullptr;
  fs::path content_dir_, game_root_, install_dest_;
  bool game_ready_ = false;
  std::array<char, 1024> iso_{}, dlc_{};
  std::vector<Package> packages_;
  Job game_job_, dlc_job_;
  int scale_ = 2, aniso_ = 5, upscale_ = 0, aa_ = 0, fsr_sharpness_ = 90, cas_sharpness_ = 0,
      fov_ = 100, camera_speed_ = 100, monitor_ = 0, frame_rate_ = 60;
  bool mips_ = true, fast_ = true, vsync_ = true, fullscreen_ = true, spacing_ = true, dof_ = true,
       wide_camera_ = false, pull_in_ = true, keyboard_ = false, apart_ = false, quiet_ = false,
       show_launcher_ = true, skip_intro_ = false;
  std::string error_;
  std::shared_ptr<std::atomic<bool>> update_available_ = CheckForUpdate();
  bool setup_searched_ = false;
  fs::path setup_;
  float s_ = 1;
  ImFont* regular_ = nullptr;
  ImFont* bold_ = nullptr;
  bool fonts_loaded_ = false;
};

}  // namespace

bool RunLauncher(rex::app::TitleApp& app) {
  LauncherDialog dialog(app.GetUI());
  {
    auto shown = app.GetUI().AddDialog(dialog);
    while (!dialog.choice && app.RunFrame()) {
    }
  }
  return dialog.choice.value_or(false) && !rex::app::IsShutdownRequested();
}

}  // namespace onechanbara
