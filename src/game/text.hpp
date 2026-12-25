// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>

namespace okvr_game {
// MyGUI marks colours as #RRGGBB and a literal hash as ##.
inline bool colourCodeAt(const std::string& text, size_t hash) {
    return hash + 6 < text.size()
        && text.find_first_not_of("0123456789abcdefABCDEF", hash + 1) >= hash + 7;
}

// Where text of this length must end so as not to split a UTF-8 character.
inline size_t wholeCharacters(const char* text, size_t length, size_t capacity) {
    if (length + 1 == capacity)
        while (length && (static_cast<unsigned char>(text[length - 1]) & 0xc0) == 0x80)
            --length;
    if (length && length + 2 >= capacity
        && (static_cast<unsigned char>(text[length - 1]) & 0xc0) == 0xc0)
        --length;
    return length;
}

// Copies what a reader would see of a native text.
template <size_t N>
void copyText(char (&out)[N], const std::string& raw) {
    size_t n = 0;
    for (size_t i = 0; i < raw.size() && n + 1 < N; ++i) {
        const char c = raw[i];
        if (c == '#' && i + 1 < raw.size() && raw[i + 1] == '#')
            ++i;
        else if (c == '#' && colourCodeAt(raw, i)) {
            i += 6;
            continue;
        }
        if (c != '\r')
            out[n++] = c == '\t' ? ' ' : c;
    }
    out[wholeCharacters(out, n, N)] = 0;
}
} // namespace okvr_game
