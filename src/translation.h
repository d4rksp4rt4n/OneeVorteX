#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace rex::kernel {
class GuestMemory;
}

namespace onechanbara {

/** Ink columns [left, right) of a letter in its 32-texel font cell; right == 0: keep the whole cell. */
struct Ink {
  uint8_t left, right;
};

/** A letter the game's font lacks, put in one of its empty cells. */
struct AddedLetter {
  uint16_t code; /**< The Shift-JIS code of the cell. The game draws it as it is. */
  Ink ink;
};

/** The added letter for a UTF-16 character, or null. */
const AddedLetter* FindAddedLetter(uint32_t ch);

/**
 * What to show for a UTF-16 character in the two picture fonts of the menus, which in English have only plain
 * capitals: with a translation, that capital, so that no letter goes missing.
 */
uint32_t MenuLetter(uint32_t ch);

/**
 * Writes the game's English text to a gettext .po file, which translation programs can edit. Leaves a file
 * already there alone. Call once the game is loaded. Returns the exit code.
 */
int ExportText(rex::kernel::GuestMemory& memory, const std::filesystem::path& file);

/**
 * Makes the game show the translations in these .po files instead of its English text; a later file wins
 * over an earlier one. Call once the game is loaded and before it runs. Returns how many of the game's
 * strings it changed.
 */
size_t LoadTranslations(rex::kernel::GuestMemory& memory, const std::vector<std::filesystem::path>& files);

/** Whether the translations use letters the font lacks, which DrawAddedLetters has to add. */
bool HasAddedLetters();

/** Draws them into the game's font (Media/Sys/font.bin). Returns why it can't, or an empty string. */
std::string DrawAddedLetters(std::string& font_archive);

}  // namespace onechanbara
