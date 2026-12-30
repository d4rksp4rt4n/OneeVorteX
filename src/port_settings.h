// onechanbara - the port's own settings, [onechanbara] in onechanbara.toml.
#pragma once

#include <rex/setting.h>
#include <rex/settings_registry.h>

namespace onechanbara {

class PortSettings final : public rex::SettingOwner {
 public:
  PortSettings() : SettingOwner("onechanbara") {}

  REX_SETTING(bool, proportional_text, true,
              "Space letters by their width in the game's text (the console spaces them evenly)");
  REX_SETTING(bool, depth_of_field, true,
              "The game's depth of field, which blurs the distance; restart to apply");
  REX_SETTING(i32, frame_rate, 60,
              "Frames per second during play, experimental above 60; menus and story scenes stay at 60",
              rex::Range{60, 144});
  REX_SETTING(i32, fov_scale, 100,
              "Field of view in percent of the game's own; above 100 shows more around the character",
              rex::Range{50, 150});
  REX_SETTING(i32, camera_speed, 100,
              "How fast the right stick turns the camera, in percent of the game's own speed",
              rex::Range{50, 200});
  REX_SETTING(bool, wide_camera_range, false,
              "The camera can go higher, and lower with a closer look up at the character");
  REX_SETTING(bool, camera_pull_in, true,
              "Near walls the camera moves closer, where the game keeps it from turning or swings it away");
  REX_SETTING(bool, mouse_camera, false,
              "The mouse turns the camera, when keyboard and mouse are on (hid.mnk_mode); restart to apply");
  REX_SETTING(i32, mouse_sensitivity, 100, "How far the mouse turns the camera, in percent",
              rex::Range{10, 400});
  REX_SETTING(bool, skip_intro, false,
              "Start at the title screen, without the logos and notices before it or the opening movie "
              "that plays when it is left alone");
  REX_SETTING(bool, show_launcher, true,
              "Open the launcher at startup; off starts the game directly (hold Shift or pass "
              "--launcher to see it again)");
};

PortSettings& Settings();

// Adds the port's settings to the registry (TitleApp::OnConfigure).
rex::Result<void> RegisterSettings(rex::SettingsRegistry& registry);

}  // namespace onechanbara
