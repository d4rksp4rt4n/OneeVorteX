// onechanbara - translations: export the game's text, show another language, add letters to its font.

#include "translation.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <exception>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <rex/kernel/guest_memory.h>
#include <rex/logging/log_category.h>
#include <rex/platform.h>

#include "textures.h"

#if REX_PLATFORM_WIN32
#include <windows.h>
#endif

namespace onechanbara {
namespace {

namespace fs = std::filesystem;
using rex::kernel::GuestMemory;

// The text is UTF-16 in the program's read-only memory, reached through tables of pointers, one set for
// English and one for French. These are the English ones, in the order the .po file lists them.
struct Table {
  uint32_t begin, end;
  const char* name;
  uint32_t tip = 0;  // bytes per tip; 0: every pointer is a text of its own
};
constexpr Table kTables[] = {
    {0x828A6380, 0x828A63D0, "Story"},
    {0x828A0E34, 0x828A10C4, "Subtitles"},
    {0x828A12EC, 0x828A1318, "Who is speaking"},
    {0x828A1318, 0x828A2148, "Dialogue"},
    {0x828A5280, 0x828A5384, "Messages"},
    {0x828A55C8, 0x828A55E4, "Doors and exits"},
    {0x828A5678, 0x828A5790, "Menus"},
    {0x828A5610, 0x828A5640, "Results"},
    {0x8289D7D0, 0x8289D8B8, "Characters"},
    {0x8289D988, 0x8289D9D8, "Status"},
    {0x828A6040, 0x828A61D4, "Items"},
    {0x828A58B0, 0x828A5BD8, "Quests and bonuses"},
    {0x828A5120, 0x828A51C4, "Titles"},
    {0x828A5F08, 0x828A5FA0, "Costumes"},
    {0x828A6428, 0x828A65A8, "Places"},
    {0x828A6730, 0x828A68B0, "Places"},
    {0x828A30B0, 0x828A3314, "Tip", 68},
    {0x828A3584, 0x828A4348, "Tip", 72},
    {0x8289D984, 0x8289D988, "Extras"},
    {0x8289DA30, 0x8289DD88, "Extras"},
    {0x8289E0CC, 0x8289EF38, "Character viewer"},
    {0x8289FE68, 0x828A0440, "Character viewer"},
};
constexpr uint32_t kTipLines = 17;                                  // a pointer each, 0 for an empty line
constexpr uint32_t kTextBegin = 0x8203C000, kTextEnd = 0x820B0000;  // where the strings are

// The line with the two buttons. The game looks for it in the messages, to draw the buttons there.
constexpr std::string_view kYesNo = "A Yes B No";

std::string ToUtf8(const std::u16string& text) {
  const auto u8 = fs::path(text).u8string();
  return {u8.begin(), u8.end()};
}
std::u16string ToUtf16(std::string_view text) {  // throws when it isn't UTF-8
  return fs::path(std::u8string(text.begin(), text.end())).u16string();
}

template <typename T>
T Check(rex::Result<T> r) {
  if (!r) throw std::runtime_error(r.error().message);
  if constexpr (!std::is_void_v<T>) return std::move(*r);
}

struct Text {
  const Table& table;
  uint32_t slot;        // its pointer, or a tip's first one
  std::u16string text;  // the lines of a tip with a line break between them
};

std::vector<Text> ReadGameText(const GuestMemory& memory) {
  const auto line = [&](uint32_t slot) -> std::u16string {
    const uint32_t at = std::byteswap(Check(memory.Load<uint32_t>(slot)));
    return at >= kTextBegin && at < kTextEnd ? Check(memory.ReadString16(at)) : std::u16string();
  };
  std::vector<Text> out;
  for (const Table& t : kTables) {
    const uint32_t lines = t.tip ? kTipLines : 1;
    for (uint32_t slot = t.begin; slot + lines * 4 <= t.end; slot += t.tip ? t.tip : 4) {
      std::u16string text;
      for (uint32_t i = 0; i < lines; ++i) text += (i ? u"\n" : u"") + line(slot + i * 4);
      if (t.tip) text.erase(text.find_last_not_of(u'\n') + 1);
      // Leaves out numbers, lone punctuation and the Japanese text nobody sees.
      const auto letter = [](char16_t c) { return (c | 32) >= 'a' && (c | 32) <= 'z'; };
      const auto kana = [](char16_t c) { return c >= 0x3041 && c < 0x3100; };
      if (std::ranges::any_of(text, letter) && std::ranges::none_of(text, kana))
        out.push_back({t, slot, std::move(text)});
    }
  }
  return out;
}

// Some screens copy a text to a fixed buffer without checking: 512 characters for the message boxes, 256 for the
// items, 64 for the status screen, and 128 for three short texts and a number together.
size_t LongestTranslation(const Text& t) {
  if (t.table.tip) return 4000;
  if (t.slot == 0x828A5694) return 20;  // "PLAYER", with a number in 30 characters
  if (t.slot == 0x828A5380) return 24;  // "%s was obtained", with a name in 64
  return std::max<size_t>(40, t.text.size() * 3 / 2);
}

// ---- .po files -------------------------------------------------------------------------------------------

std::string Quote(std::string_view text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '\n') out += "\\n";
    else if (c == '\t') out += "\\t";
    else if (c == '"' || c == '\\') (out += '\\') += c;
    else out += c;
  }
  return out + '"';
}

// msgid "..." or, for more than one line, an empty string and a string for each line.
std::string PoString(std::string_view keyword, std::string_view text) {
  std::string out = std::string(keyword) + ' ';
  if (text.find('\n') == text.npos) return out + Quote(text) + '\n';
  out += "\"\"\n";
  while (!text.empty()) {
    const size_t n = std::min(text.find('\n'), text.size() - 1) + 1;
    out += Quote(text.substr(0, n)) + '\n';
    text.remove_prefix(n);
  }
  return out;
}

// Adds the file's translations to out. Skips what isn't translated, and the header.
void ReadPo(std::string_view po, std::map<std::string, std::string>& out) {
  std::string id, str, ignored, *into = &ignored;
  const auto store = [&] {
    if (!id.empty() && !str.empty()) out[id] = str;
    id.clear();
    str.clear();
  };
  if (po.starts_with("\xEF\xBB\xBF")) po.remove_prefix(3);
  for (int number = 1; !po.empty(); ++number) {
    std::string_view line = po.substr(0, po.find('\n'));
    po.remove_prefix(std::min(po.size(), line.size() + 1));
    line.remove_prefix(std::min(line.size(), line.find_first_not_of(" \t")));
    line = line.substr(0, line.find_last_not_of(" \t\r") + 1);
    if (line.empty() || line[0] == '#') continue;
    if (line[0] != '"') {
      const std::string_view keyword = line.substr(0, line.find_first_of(" \t\""));
      if (keyword == "msgid") {
        store();
        into = &id;
      } else {
        into = keyword == "msgstr" ? &str : &ignored;
      }
      line.remove_prefix(std::min(line.find('"'), line.size()));
    }
    if (line.size() < 2 || line.back() != '"')
      throw std::runtime_error(std::format("line {} has a quotation mark missing", number));
    line = line.substr(1, line.size() - 2);
    for (size_t i = 0; i < line.size(); ++i) {
      if (line[i] != '\\' || i + 1 == line.size()) *into += line[i];
      else if (const char c = line[++i]; c == 'n') *into += '\n';
      else if (c == 't') *into += '\t';
      else if (c != 'r') *into += c;
    }
  }
  store();
}

// ---- The font --------------------------------------------------------------------------------------------

// The font has a page of 16 x 12 cells for each Shift-JIS lead byte or so. This one has rows of empty cells.
constexpr uint32_t kCell = 32, kPage = 512;
constexpr std::string_view kLatinPage = "f8240.dds", kEmptyPage = "f8440.dds";
constexpr uint32_t kFirstEmpty = 32, kEmptyCells = 160, kEmptyPageCode = 0x8440;

// What sub_8262DA50 finds a cell for by itself, besides A-Z, a-z and 0-9.
constexpr std::u16string_view kGameLetters =
    u"!#$'()&*+,-./:;<=>?@[\\]^_{|}\"\u00C9\u00C0\u00C8\u00D9\u00C2\u00CA\u00CE\u00D4\u00DB\u00CB\u00CF\u00DC"
    u"\u00C7\u0152\u00E9\u00E0\u00E8\u00F9\u00E2\u00EA\u00EE\u00F4\u00FB\u00EB\u00EF\u00FC\u00E7\u0153\u00F6"
    u"\u00E4\u00AE\u00A9\uFF5E \u3000\t\n";

std::array<uint8_t, 0x10000> letter_index;  // 1-based into letters; the hooks look up every character
std::vector<AddedLetter> letters;
std::u16string letter_chars;
bool translated = false;

bool InFont(char16_t c) {
  return (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || (c >= 0x2460 && c <= 0x2473) ||
         kGameLetters.contains(c);
}

using Cell = std::array<uint8_t, kCell * kCell>;  // alpha

// The bytes of a cell's 4 x 4 blocks in a DXT5 page, 8 x 8 of them.
constexpr size_t BlockAt(uint32_t cell, uint32_t bx, uint32_t by) {
  const uint32_t per_row = kPage / 4;
  return 128 + ((cell / 16 * 8 + by) * per_row + cell % 16 * 8 + bx) * 16;
}

Cell ReadCell(std::string_view page, uint32_t cell) {
  Cell out;
  for (uint32_t by = 0; by < 8; ++by)
    for (uint32_t bx = 0; bx < 8; ++bx) {
      const auto* b = reinterpret_cast<const uint8_t*>(page.data()) + BlockAt(cell, bx, by);
      uint64_t bits = 0;
      for (int i = 0; i < 6; ++i) bits |= uint64_t(b[2 + i]) << (8 * i);
      for (uint32_t i = 0; i < 16; ++i, bits >>= 3) {
        const uint32_t k = bits & 7, a = b[0], z = b[1];
        const uint32_t v = k == 0 ? a : k == 1 ? z : a > z ? ((8 - k) * a + (k - 1) * z) / 7
                                                  : k == 6 ? 0 : k == 7 ? 255 : ((6 - k) * a + (k - 1) * z) / 5;
        out[(by * 4 + i / 4) * kCell + bx * 4 + i % 4] = uint8_t(v);
      }
    }
  return out;
}

void WriteCell(std::span<char> page, uint32_t cell, const Cell& in) {
  for (uint32_t by = 0; by < 8; ++by)
    for (uint32_t bx = 0; bx < 8; ++bx) {
      uint8_t b[16] = {255, 0, 0, 0, 0, 0, 0, 0, 255, 255, 255, 255};  // from 255 to 0, all white
      uint64_t bits = 0;
      for (uint32_t i = 0; i < 16; ++i) {
        const uint32_t level = (in[(by * 4 + i / 4) * kCell + bx * 4 + i % 4] * 7 + 127) / 255;
        bits |= uint64_t(level == 7 ? 0 : level == 0 ? 1 : 8 - level) << (3 * i);
      }
      for (int i = 0; i < 6; ++i) b[2 + i] = uint8_t(bits >> (8 * i));
      std::memcpy(page.data() + BlockAt(cell, bx, by), b, sizeof(b));
    }
}

Ink InkIn(const Cell& cell) {
  uint32_t left = kCell, right = 0;
  for (uint32_t i = 0; i < cell.size(); ++i)
    if (cell[i] > 48) left = std::min(left, i % kCell), right = std::max(right, i % kCell + 1);
  return right ? Ink{uint8_t(left), uint8_t(right)} : Ink{0, 0};
}

// A letter and its accent apart, the accent 0 when there is none.
std::pair<wchar_t, wchar_t> SplitAccent(uint32_t ch) {
  const wchar_t in = wchar_t(ch);
#if REX_PLATFORM_WIN32
  wchar_t out[4] = {};
  if (FoldStringW(MAP_COMPOSITE, &in, 1, out, 4) >= 2) return {out[0], out[1]};
#endif
  return {in, L'\0'};
}

#if REX_PLATFORM_WIN32
// Letters in Segoe UI, at the size and on the line of the game's accented ones.
class LetterPainter {
 public:
  LetterPainter() {
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(info.bmiHeader), LONG(kCell), -LONG(kCell), 1, 32, BI_RGB};
    void* bits = nullptr;
    bitmap_ = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap_) throw std::runtime_error("the letters can't be drawn");
    pixels_ = static_cast<const uint8_t*>(bits);
    SelectObject(dc_, bitmap_);
    SelectObject(dc_, font_);
    SetTextAlign(dc_, TA_CENTER | TA_BASELINE);
    SetTextColor(dc_, RGB(255, 255, 255));
    SetBkMode(dc_, TRANSPARENT);
  }
  ~LetterPainter() {
    DeleteDC(dc_);
    DeleteObject(bitmap_);
    DeleteObject(font_);
  }
  LetterPainter(const LetterPainter&) = delete;
  LetterPainter& operator=(const LetterPainter&) = delete;

  Cell Draw(char16_t ch) {
    const RECT all{0, 0, LONG(kCell), LONG(kCell)};
    FillRect(dc_, &all, HBRUSH(GetStockObject(BLACK_BRUSH)));
    const wchar_t text = wchar_t(ch);
    TextOutW(dc_, kCell / 2, 26, &text, 1);
    GdiFlush();
    Cell out;
    for (size_t i = 0; i < out.size(); ++i) out[i] = pixels_[i * 4 + 1];
    return out;
  }

 private:
  HDC dc_ = CreateCompatibleDC(nullptr);
  HFONT font_ = CreateFontW(-28, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                            CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
  HBITMAP bitmap_ = nullptr;
  const uint8_t* pixels_ = nullptr;
};

// The letter under an accent, when it is one the game has and the accent is above it.
char16_t BaseLetter(char16_t ch) {
  const auto [letter, accent] = SplitAccent(ch);
  const bool above = (accent >= 0x300 && accent <= 0x30C) || accent == 0x30F || accent == 0x311;
  // Over the tall small letters there is no room in the cell.
  return above && letter < 128 && !std::wstring_view(L"bdfhklt").contains(letter) ? char16_t(letter) : 0;
}

// The game's own letter with the accent on it, so that it looks like the rest of the text, or else all of
// it from Segoe UI.
Cell DrawLetter(LetterPainter& painter, std::string_view latin, char16_t ch) {
  Cell out = painter.Draw(ch);
  const char16_t base = latin.empty() ? 0 : BaseLetter(ch);
  if (!base) return out;
  const bool small = base >= 'a';
  // The page has the alphabet twice. The accented letters are of the second one.
  const Cell letter = ReadCell(latin, small ? 135 + (base - 'a') : 95 + (base - 'A'));
  const Ink ink = InkIn(letter);
  const int shift = (ink.left + ink.right) / 2 - int(kCell / 2);
  const Cell accent = out;
  const uint32_t top = small ? 11 : 6;  // the first row of the letter, below a dot
  for (uint32_t y = 0; y < kCell; ++y)
    for (uint32_t x = 0; x < kCell; ++x) {
      const int from = int(x) - shift;
      out[y * kCell + x] = y >= top                         ? letter[y * kCell + x]
                           : from >= 0 && from < int(kCell) ? accent[y * kCell + from]
                                                            : uint8_t(0);
    }
  return out;
}
#endif

void AddLetters(std::u16string_view text) {
  for (const char16_t c : text) {
    if (InFont(c) || letter_index[c]) continue;
    if (letters.size() == kEmptyCells) {
      REXLOG_WARN("Translation: no room in the font for {}", ToUtf8(std::u16string(1, c)));
      continue;
    }
    // Its ink is known once it is drawn.
    letters.push_back({uint16_t(kEmptyPageCode + kFirstEmpty + letters.size()), {0, 0}});
    letter_chars += c;
    letter_index[c] = uint8_t(letters.size());
  }
}

size_t Count(std::string_view text, std::string_view what) {
  size_t n = 0;
  for (size_t at = 0; (at = text.find(what, at)) != text.npos; at += what.size()) ++n;
  return n;
}

// Why a translation can't be used, or an empty string.
std::string Problem(const Text& original, const std::string& id, const std::string& translation,
                    size_t length, const std::string& yes_no) {
  if (const size_t longest = LongestTranslation(original); length > longest)
    return std::format("it has {} characters, and there is room for {}", length, longest);
  if (const size_t names = Count(id, "%s");
      names && (Count(translation, "%s") != names || Count(translation, "%") != names))
    return "it must have %s where the name goes, and no other %";
  if (id.contains(kYesNo) && !translation.contains(yes_no))
    return std::format("it must have the line \"{}\" as it is translated on its own", yes_no);
  if (original.table.tip && Count(translation, "\n") >= kTipLines)
    return std::format("it has more than {} lines", kTipLines);
  return {};
}

}  // namespace

const AddedLetter* FindAddedLetter(uint32_t ch) {
  const uint8_t i = letter_index[ch & 0xFFFF];
  return i ? &letters[i - 1] : nullptr;
}

uint32_t MenuLetter(uint32_t ch) {
  if (!translated || ch < 'a') return ch;
#if REX_PLATFORM_WIN32
  wchar_t c = wchar_t(ch);
  CharUpperBuffW(&c, 1);
  ch = c;
#endif
  return SplitAccent(ch).first;
}

int ExportText(GuestMemory& memory, const fs::path& file) try {
  if (fs::exists(file)) {
    REXLOG_INFO("Text: {} is already there", ToUtf8(file.u16string()));
    return 0;
  }
  std::string po =
      "# The English text of the game. It is the game's: don't share this file as it is, only your translation.\n"
      "#\n"
      "# To translate it, copy this file to a folder of your own in mods, beside Media:\n"
      "#   mods\\My translation\\text.po\n"
      "# and write the translations in the msgstr lines, or open it with a program such as Poedit. What isn't\n"
      "# translated stays in English. The game reads it when it starts, and its log says what couldn't be used.\n"
      "#\n"
      "# The game breaks no lines by itself: put \\n where a line ends, and keep lines about as long as the\n"
      "# original's. Keep %s, which is where a name goes.\n"
      "#\n"
      "# The title screen, the main menu and the names of the chapters and quests are pictures, not text: QUEST and\n"
      "# OPTIONS here are the ones in the pause menu.\n"
      "msgid \"\"\n"
      "msgstr \"\"\n"
      "\"Content-Type: text/plain; charset=UTF-8\\n\"\n"
      "\"Content-Transfer-Encoding: 8bit\\n\"\n";
  std::set<std::u16string> seen;
  for (const Text& t : ReadGameText(memory)) {
    if (!seen.insert(t.text).second) continue;
    po += t.table.tip ? std::format("\n#. {}, up to {} lines.\n", t.table.name, kTipLines)
                      : std::format("\n#. {}, up to {} characters.\n", t.table.name, LongestTranslation(t));
    po += PoString("msgid", ToUtf8(t.text)) + "msgstr \"\"\n";
  }
  fs::create_directories(file.parent_path());
  WriteFile(file, po);
  REXLOG_INFO("Text: {} texts written to {}", seen.size(), ToUtf8(file.u16string()));
  return 0;
} catch (const std::exception& e) {
  REXLOG_ERROR("Text: {}", e.what());
  return 1;
}

size_t LoadTranslations(GuestMemory& memory, const std::vector<fs::path>& files) try {
  std::map<std::string, std::string> translations;
  for (const fs::path& file : files) {
    const std::string name = ToUtf8(file.parent_path().filename().u16string());
    try {
      ReadPo(ReadFile(file), translations);
      REXLOG_INFO("Translation: {}", name);
    } catch (const std::exception& e) {
      REXLOG_ERROR("Translation: {}: {}", name, e.what());
    }
  }
  if (translations.empty()) return 0;
  const auto yes_no_line = translations.find(std::string(kYesNo));
  const std::string yes_no(yes_no_line != translations.end() ? yes_no_line->second : kYesNo);

  // The new pointers, first as places in one block of memory with all the text.
  std::string block(16, '\0');  // place 0: no text
  std::vector<std::pair<uint32_t, uint32_t>> pointers;
  std::set<std::string> unused;
  for (const auto& [id, translation] : translations) unused.insert(id);
  std::set<std::string> reported;
  size_t changed = 0;
  for (const Text& t : ReadGameText(memory)) {
    const std::string id = ToUtf8(t.text);
    const auto it = translations.find(id);
    if (it == translations.end()) continue;
    unused.erase(id);
    std::string problem;
    std::u16string text;
    try {
      text = ToUtf16(it->second);
      std::ranges::replace(text, u'\u00A0', u' ');
      problem = Problem(t, id, it->second, text.size(), yes_no);
    } catch (const std::exception&) {
      problem = "it isn't UTF-8";
    }
    if (!problem.empty()) {
      if (reported.insert(id).second) REXLOG_WARN("Translation: \"{}\" not used: {}", it->second, problem);
      continue;
    }
    ++changed;
    AddLetters(text);
    const uint32_t lines = t.table.tip ? kTipLines : 1;
    for (uint32_t i = 0; i < lines; ++i) {
      const size_t end = t.table.tip ? std::min(text.find(u'\n'), text.size()) : text.size();
      const std::u16string line = text.substr(0, end);
      text.erase(0, end + 1);
      pointers.push_back({t.slot + i * 4, line.empty() ? 0 : uint32_t(block.size())});
      if (line.empty()) continue;
      for (const char16_t c : line) block += {char(c >> 8), char(c)};
      // More than the one that ends it: sub_8262E240 steps over two characters at a time off screen.
      block.append(6, '\0');
    }
  }
  for (const std::string& id : unused) REXLOG_WARN("Translation: the game has no text \"{}\"", id);
  if (pointers.empty()) return 0;

  const uint32_t at = Check(memory.Allocate(uint32_t(block.size()), 4096, rex::kernel::GuestProtect::kReadWrite,
                                            rex::kernel::GuestHeap::kSystem));
  Check(memory.CopyTo(at, std::as_bytes(std::span(block))));
  for (const auto& [slot, place] : pointers)
    Check(memory.Store<uint32_t>(slot, std::byteswap(place ? at + place : 0)));
  translated = true;
  REXLOG_INFO("Translation: {} texts, {} letters added to the font", changed, letters.size());
  return changed;
} catch (const std::exception& e) {
  REXLOG_ERROR("Translation: {}", e.what());
  return 0;
}

bool HasAddedLetters() { return !letters.empty(); }

std::string DrawAddedLetters(std::string& archive) {
#if REX_PLATFORM_WIN32
  const auto textures = FindTextures(archive);
  const auto page = [&](std::string_view name) -> std::span<char> {
    const auto it = std::ranges::find(textures, name, &PackedTexture::name);
    if (it == textures.end() || it->size < 128 + kPage * kPage) return {};
    const std::span<char> dds(archive.data() + it->offset, it->size);
    uint32_t size[2];
    std::memcpy(size, dds.data() + 12, sizeof(size));  // height, width
    const bool usable = size[0] == kPage && size[1] == kPage && !std::memcmp(dds.data() + 84, "DXT5", 4);
    return usable ? dds : std::span<char>();
  };
  const std::span<char> empty = page(kEmptyPage), latin = page(kLatinPage);
  if (empty.empty()) return "f8440.dds must be a DXT5 image of 512 x 512";
  LetterPainter painter;
  for (size_t i = 0; i < letters.size(); ++i) {
    const Cell cell = DrawLetter(painter, {latin.data(), latin.size()}, letter_chars[i]);
    letters[i].ink = InkIn(cell);
    WriteCell(empty, uint32_t(kFirstEmpty + i), cell);
  }
  return {};
#else
  (void)archive;
  return "drawing letters needs Windows";
#endif
}

}  // namespace onechanbara
