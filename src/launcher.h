#pragma once

namespace rex::app {
class TitleApp;
}

namespace onechanbara {

/**
 * Shows the launcher in the game window: game data setup from a disc image, DLC install and the
 * graphics settings. Returns true when the player chose Play and the title can launch in this
 * process; false when they quit, closed the window, or a setting needs the restart that is now
 * pending (the new process starts with --play and skips the launcher).
 */
bool RunLauncher(rex::app::TitleApp& app);

}  // namespace onechanbara
