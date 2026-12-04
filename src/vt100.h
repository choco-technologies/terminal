#ifndef TERMINAL_VT100_H
#define TERMINAL_VT100_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VT_COLS 54
#define VT_ROWS 32

enum vt_attr { VT_BOLD = 1, VT_UNDERLINE = 2, VT_BLINK = 4, VT_REVERSE = 8 };

enum vt_color { VT_DEFAULT = 0, VT_BLACK = 1, VT_BRIGHT_BLACK = 9, VT_BRIGHT_WHITE = 16 };

typedef struct {
    uint8_t attr, fg, bg;
} vt_style_t;

typedef struct {
    uint16_t glyph;
    vt_style_t style;
} vt_cell_t;

typedef struct {
    unsigned x, y;
    vt_style_t style;
    uint8_t charset;
    uint8_t graphic_sets[2];
    bool origin, wrap_pending;
} vt_cursor_t;

typedef struct {
    vt_cell_t cells[VT_ROWS][VT_COLS];
    vt_cursor_t cursor, saved;
    unsigned cols, rows, top, bottom;
    uint64_t tabs;
    uint32_t dirty;
    bool wrap, origin, insert, newline, reverse, cursor_visible, application_cursor, application_keypad;
    uint8_t state, private_mode, params_count, charset_target, utf_left, line_attributes[VT_ROWS];
    unsigned params[16];
    uint32_t utf_value, utf_min;
} vt100_t;

void vt100_init(vt100_t *vt, unsigned cols, unsigned rows);
void vt100_resize(vt100_t *vt, unsigned cols, unsigned rows);
size_t vt100_feed(vt100_t *vt, uint8_t byte, char reply[24]);
unsigned vt100_utf8(uint32_t glyph, char out[4]);

#endif
