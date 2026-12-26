#pragma once

#include <filesystem>
#include <string>

namespace onechanbara {

/**
 * Copies the saves and achievements under user_root to user_root/backups/<date and time>, laid out
 * the same, when they differ from the newest copy there. Keeps the last ten. Returns what it did for
 * the log, or an empty string when there was nothing to copy. Never throws.
 */
std::string BackUpSaves(const std::filesystem::path& user_root);

}  // namespace onechanbara
