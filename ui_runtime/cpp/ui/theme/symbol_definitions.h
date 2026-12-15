#pragma once
#include <array>

namespace Icons {
// Codepoint zero denotes offline artwork; runtime line glyphs use the caller's foreground.
struct SymbolDefinition { const char *id; unsigned short codepoint; };
inline constexpr std::array<SymbolDefinition, 21> symbols = {{
    {"share",0xe72d},{"link",0xe71b},{"trash",0xe74d},{"download",0xe896},
    {"duplicate",0xf5ed},{"folder",0xe8de},{"copy",0xe8c8},{"more",0xe712},
    {"close-action",0xe711},{"details",0xe90a},{"file",0xe8a5},{"people",0xe716},
    {"plus",0xe710},{"devices",0xe902},{"help",0xe897},{"apps",0x0000},
    {"eye",0xe890},{"eye-off",0x0000},{"star",0xe734},{"settings",0x0000},{"console",0x0000}
}};
}
