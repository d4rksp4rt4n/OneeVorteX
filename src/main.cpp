// onechanbara - ReXGlue Recompiled Project

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>
#include <utility>

#include <rl_achievements.h>

#include <rex/app/title_app.h>
#include <rex/hid/input_system.h>
#include <rex/kernel/heap.h>
#include <rex/kernel/title_paths.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/xam/achievement_manager.h>
#include <rex/path_settings.h>
#include <rex/platform.h>
#include <rex/settings_registry.h>
#if REX_PLATFORM_WIN32
#include <windows.h>  // GetAsyncKeyState
// After windows.h
#include <psapi.h>
#endif

#include "generated/default/onechanbara_init.h"
#include "launcher.h"
#include "mods.h"
#include "port_settings.h"
#include "save_backup.h"
#include "shader_list.h"
#include "textures.h"
#include "translation.h"

#if REX_PLATFORM_WIN32
// Windows reads a program from the drive in small pieces, each when it is first needed. Some drives
// now and then take half a second to answer, and that froze the picture the first time an attack or
// effect was used. Reads all of it before the game starts instead.
void LoadWholeProgram() {
  std::array<HMODULE, 512> modules;
  DWORD bytes = 0;
  if (!EnumProcessModules(GetCurrentProcess(), modules.data(), sizeof(modules), &bytes)) return;
  const size_t count = std::min<size_t>(bytes / sizeof(HMODULE), modules.size());
  for (size_t i = 0; i < count; ++i) {
    MODULEINFO info;
    if (!GetModuleInformation(GetCurrentProcess(), modules[i], &info, sizeof(info))) continue;
    WIN32_MEMORY_RANGE_ENTRY range{info.lpBaseOfDll, info.SizeOfImage};
    PrefetchVirtualMemory(GetCurrentProcess(), 1, &range, 0);
  }
}
#endif

class OnechanbaraApp : public rex::app::TitleApp {
 public:
  OnechanbaraApp() : TitleApp("onechanbara", kPPCImageConfig) {}

  bool skip_launcher = false, force_launcher = false;
  std::filesystem::path export_text;

 protected:
  // Defaults for a fresh folder with no config file; onechanbara.toml overrides each one.
  rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    static constexpr std::pair<const char*, const char*> kDefaults[] = {
        {"gpu.resolution_scale_x", "2"},
        {"gpu.resolution_scale_y", "2"},
        {"gpu.anisotropic_override", "5"},             // 16x
        {"gpu.xenos.generate_missing_mips", "true"},   // the game ships textures without mips
        {"gpu.xenos.resolve_to_textures", "true"},     // much less GPU work above 720p
        {"gpu.xenos.tiled_depth_resolve_fix", "true"}, // depth-of-field mask reads real depth
        // The orb glow is a flat quad at ground height with no depth bias; on uneven ground the
        // floor hid all or part of it. Bias only that vertex shader's draws toward the camera.
        {"gpu.xenos.depth_bias_vertex_shaders", "1D105254AC07FFEB:-4:-1024"},
        // Draws whose pipeline is still compiling are skipped; with an empty shader cache that
        // left geometry missing for the rest of a mission. Compile in place instead.
        {"gpu.xenos.async_shader_compilation", "false"},
        {"hid.drivers", "xinput,sdl3"},                // XInput keeps the pad after alt-tab
        {"kernel.license_mask", "4294967295"},         // installed DLC counts as owned
        // No key: once open, the developer console takes every key press, its own key included, so
        // hitting it by accident looked like a hang.
        {"ui.bind.console", ""},
    };
    settings_ = &settings;
    if (auto r = onechanbara::RegisterSettings(settings); !r) return r;
    for (const auto& [name, value] : kDefaults)
      if (auto r = settings.SetText(rex::SettingLayer::kTitle, name, value); !r) return r;
    return {};
  }

  // gpu.xenos.tiled_depth_resolve_fix writes the scene depth to memory the game never touches.
  rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    using namespace rex::kernel;
#if REX_PLATFORM_WIN32
    LoadWholeProgram();
#endif
    u32 shadow = title.GetGuestHeap().AllocPhysical(8 << 20, 64 << 10,
                                                    kMemoryProtectRead | kMemoryProtectWrite, 0,
                                                    0x1FFFFFFF, 64 << 10);
    if (auto r = settings_->SetText(rex::SettingLayer::kRuntime,
                                    "gpu.xenos.tiled_depth_resolve_shadow",
                                    std::to_string(shadow & 0x1FFFFFFF));
        !r)
      return r;
    // For the setup: writes the game's text and quits. It is encrypted on the disc, so the game is loaded first.
    if (!export_text.empty()) std::_Exit(onechanbara::ExportText(title.GetGuestMemory(), export_text));
    modded_ = onechanbara::LoadMods(title.GetFileSystem(), title.GetGuestMemory(),
                                    title.GetTitlePaths().game_root.Get(),
                                    REX_PATHS().user_root.Get() / "cache" / "mods");
    if (auto done = onechanbara::AddKnownShaders(title.GetGuestMemory(), REX_PATHS().cache_root.Get()); !done.empty())
      REXLOG_INFO("{}", done);
    StartAchievements(title.GetAchievementManager());
    // The mouse camera reads the mouse's motion, which needs the pointer held in the window. From here
    // on, so that the launcher keeps its pointer. ReXGlue's own mouse stick would move the camera a
    // second time.
    if (GetInput().GetSettings().mnk_mode.Get() && onechanbara::Settings().mouse_camera.Get()) {
      if (auto r = settings_->SetText(rex::SettingLayer::kRuntime, "hid.mnk_mouse", "false"); !r)
        return r;
      GetInput().SetPointerMode(rex::PointerMode::kLocked);
    }
    // onechanbara.depth_of_field off: skip the pass that blends the blurred frame in.
    if (!onechanbara::Settings().depth_of_field.Get())
      return settings_->SetText(rex::SettingLayer::kRuntime, "gpu.xenos.skip_pixel_shaders",
                                "A56BA0A98E74515C");
    return {};
  }

  std::span<const rex::CLIAction> GetActions() const override { return kActions; }

  rex::Result<void> OnAction(const rex::CLIActionHit& hit) override {
    if (hit.action.name == "play") skip_launcher = true;
    if (hit.action.name == "launcher") force_launcher = true;
    return {};
  }

 private:
  // Recomp Achievements: started by RecompLauncher, hands it the game's achievements (names and
  // gamerscore only the runtime can read from the XEX) and each unlock as it happens. Outside the
  // launcher rl_ach_init returns 0 and nothing else runs.
  void StartAchievements(rex::xam::IAchievementManager& manager) {
    const auto list = manager.ListAchievements();
    for (const auto& a : list)
      rl_ach_native_define(a.id, a.label.c_str(), a.description.c_str(), a.gamerscore);
    if (!rl_ach_init("x360", nullptr, nullptr)) return;
    if (modded_) rl_ach_casual("mods");  // a mod can make the game easier: not Ranked
    REXLOG_INFO("Recomp Achievements: connected, {} achievements", list.size());
    for (const auto& a : list)  // saved before this session: kept as earlier, not Ranked
      if (manager.IsUnlocked(a.id)) rl_ach_native_earlier(a.id);
    achievement_listener_ = manager.RegisterNotificationCallback(
        [](const rex::xam::AchievementEvent& e) { rl_ach_native(e.achievement.id); });
    // Launcher messages, such as asking to hide ReXGlue's toast while it shows its own.
    std::thread([settings = settings_] {
      int quiet = -1;
      while (!rex::app::IsShutdownRequested()) {
        rl_ach_frame();
        if (int q = rl_ach_quiet_toasts(); q != quiet) {
          quiet = q;
          (void)settings->SetText(rex::SettingLayer::kRuntime, "ui.achievement_toasts",
                                  q ? "false" : "true");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
      }
    }).detach();
  }

  rex::ScopeGuard achievement_listener_;
  rex::SettingsRegistry* settings_ = nullptr;
  bool modded_ = false;
  static constexpr std::array<rex::CLIAction, 2> kActions = {
      REX_CLI_ACTION(play, "Skips the launcher and starts the game."),
      REX_CLI_ACTION(launcher, "Opens the launcher even when it is turned off.")};
};

int OnechanbaraMain(OnechanbaraApp& app, const rex::CLIArgList& args) {
  // For the setup: writes the game's textures as DDS files, without opening the window.
  const auto path = [](const auto& arg) {
    return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(arg->data()), arg->size()));
  };
  if (const auto root = args.Get("export-textures")) return onechanbara::ExportTextures(path(root));
  if (const auto file = args.Get("export-text")) {
    app.export_text = path(file);
    app.skip_launcher = true;
  }
  if (app.Init(args) && !rex::app::IsShutdownRequested()) {
    // onechanbara.show_launcher off skips it too, unless --launcher or Shift held at startup.
    bool show = !app.skip_launcher && onechanbara::Settings().show_launcher.Get();
#if REX_PLATFORM_WIN32
    show |= (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
#endif
    show |= app.force_launcher;
    if (!show || onechanbara::RunLauncher(app)) {
      if (auto done = onechanbara::BackUpSaves(REX_PATHS().user_root.Get()); !done.empty())
        REXLOG_INFO("{}", done);
      if (app.LaunchTitle()) app.Run();
    } else if (!rex::app::IsShutdownRequested()) {
      rex::app::RequestShutdown(0);
    }
  }
  return app.Shutdown();
}

REX_TITLE_APP_MAIN(OnechanbaraApp, OnechanbaraMain)
