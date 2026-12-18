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
};

PortSettings& Settings();

// Adds the port's settings to the registry (TitleApp::OnConfigure).
rex::Result<void> RegisterSettings(rex::SettingsRegistry& registry);

}  // namespace onechanbara
