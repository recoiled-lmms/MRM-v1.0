#pragma once
#include <stdint.h>

#define MRM_CURSOR_W 12
#define MRM_CURSOR_H 19
#define MRM_CURSOR_HOTSPOT_X 0
#define MRM_CURSOR_HOTSPOT_Y 0

/* 'X' = opaque black (#000000FF), 'o' = opaque white (#FFFFFFFF), '.' = transparent (#00000000). */
static const char *const MRM_CURSOR_ART[MRM_CURSOR_H] = {
    "X...........",
    "XX..........",
    "XoX.........",
    "XooX........",
    "XoooX.......",
    "XooooX......",
    "XoooooX.....",
    "XooooooX....",
    "XoooooooX...",
    "XooooooooX..",
    "XoooooooooX.",
    "XooooooXXXXX",
    "XoooXooX....",
    "XooXXooX....",
    "XoX..XooX...",
    "XX...XooX...",
    "X.....XooX..",
    "......XooX..",
    ".......XX...",
};

static inline void mrm_build_cursor_rgba(uint8_t out[MRM_CURSOR_W * MRM_CURSOR_H * 4]) {
    for (int row = 0; row < MRM_CURSOR_H; ++row) {
        for (int col = 0; col < MRM_CURSOR_W; ++col) {
            int idx = (row * MRM_CURSOR_W + col) * 4;
            char ch = MRM_CURSOR_ART[row][col];
            if (ch == 'X') {
                out[idx + 0] = 0x00;
                out[idx + 1] = 0x00;
                out[idx + 2] = 0x00;
                out[idx + 3] = 0xFF;
            } else if (ch == 'o') {
                out[idx + 0] = 0xFF;
                out[idx + 1] = 0xFF;
                out[idx + 2] = 0xFF;
                out[idx + 3] = 0xFF;
            } else {
                out[idx + 0] = 0x00;
                out[idx + 1] = 0x00;
                out[idx + 2] = 0x00;
                out[idx + 3] = 0x00;
            }
        }
    }
}

static inline int mrm_cursor_scale(int screen_height) {
    return (screen_height >= 1000) ? 2 : 1;
}
