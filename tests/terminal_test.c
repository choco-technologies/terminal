#define DMOD_ENABLE_REGISTRATION ON
#include "dmod_test.h"
#include "vt100.h"
#include <string.h>

static vt100_t vt;

static size_t feed(const char *text, char reply[24])
{
    size_t result = 0;
    while (*text)
        result = vt100_feed(&vt, (uint8_t)*text++, reply);
    return result;
}

DMOD_TEST_STEP(cursor_erase_and_wrap)
{
    char reply[24];
    vt100_init(&vt, 5, 3);
    feed("abcdeF", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[1][0].glyph, 'F');
    feed("\033[1;3H\033[1D \033[1D", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][1].glyph, ' ');
    DMOD_TEST_EXPECT_EQ(vt.cells[0][2].glyph, 'c');
    DMOD_TEST_EXPECT_EQ(vt.cursor.x, 1);
    feed("\033[K", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][4].glyph, ' ');
    feed("\033[?7l\033[1;5Hxy", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][4].glyph, 'y');
    DMOD_TEST_EXPECT_EQ(vt.cursor.y, 0);
}

DMOD_TEST_STEP(scrolling_origin_and_resize)
{
    char reply[24];
    vt100_init(&vt, 10, 4);
    feed("header\r\nold\r\nnew\r\nfooter", reply);
    feed("\033[2;3r\033[?6h\033[2;1H\nlast", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][0].glyph, 'h');
    DMOD_TEST_EXPECT_EQ(vt.cells[1][0].glyph, 'n');
    DMOD_TEST_EXPECT_EQ(vt.cells[2][0].glyph, 'l');
    DMOD_TEST_EXPECT_EQ(vt.cells[3][0].glyph, 'f');
    vt100_resize(&vt, 8, 2);
    DMOD_TEST_EXPECT_EQ(vt.cells[1][0].glyph, 'l');
    DMOD_TEST_EXPECT_EQ(vt.rows, 2);
    vt100_init(&vt, VT_COLS, VT_ROWS);
    feed("\033[32S", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[VT_ROWS - 1][VT_COLS - 1].glyph, ' ');
}

DMOD_TEST_STEP(attributes_charset_and_reports)
{
    char reply[24];
    vt100_init(&vt, 20, 6);
    feed("\033[1;4;5;7mX\0337\033[0m\033[3;9H\0338\033(0lqk\033(B", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][0].style.attr, VT_BOLD | VT_UNDERLINE | VT_BLINK | VT_REVERSE);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][1].glyph, 0x250c);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][2].glyph, 0x2500);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][3].glyph, 0x2510);
    DMOD_TEST_EXPECT_EQ(feed("\033[6n", reply), 6);
    DMOD_TEST_EXPECT_TRUE(memcmp(reply, "\033[1;5R", 6) == 0);
    DMOD_TEST_EXPECT_EQ(feed("\033Z", reply), 7);
    DMOD_TEST_EXPECT_TRUE(memcmp(reply, "\033[?1;0c", 7) == 0);
    feed("\033[?1h\033=", reply);
    DMOD_TEST_EXPECT_TRUE(vt.application_cursor && vt.application_keypad);
    feed("\033[4;1H\tX", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[3][8].glyph, 'X');
}

DMOD_TEST_STEP(byte_stream_boundaries)
{
    char reply[24];
    vt100_init(&vt, 20, 6);
    feed("A\033]ignored", reply);
    feed("\033\\B\xc4", reply);
    feed("\x85", reply);
    feed("\033[12\030C", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][0].glyph, 'A');
    DMOD_TEST_EXPECT_EQ(vt.cells[0][1].glyph, 'B');
    DMOD_TEST_EXPECT_EQ(vt.cells[0][2].glyph, 0x105);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][3].glyph, 'C');
}

DMOD_TEST_STEP(ansi_colors_and_vt100_cursor)
{
    char reply[24];
    vt100_init(&vt, 20, 6);
    feed("\033[35;1mH\033[37;1m@\033[34;1m/\033[0m> ", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][0].style.fg, 6);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][0].style.attr, VT_BOLD);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][1].style.fg, 8);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][2].style.fg, 5);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][3].style.fg, VT_DEFAULT);
    feed("\033[2;3H\033[91;104;7mX\0337\033[0m\033[1;1H\0338Y", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[1][3].glyph, 'Y');
    DMOD_TEST_EXPECT_EQ(vt.cells[1][3].style.fg, 10);
    DMOD_TEST_EXPECT_EQ(vt.cells[1][3].style.bg, 13);
    DMOD_TEST_EXPECT_EQ(vt.cells[1][3].style.attr, VT_REVERSE);
    feed("\033[39mZ\033[49;27mN", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[1][4].style.fg, VT_DEFAULT);
    DMOD_TEST_EXPECT_EQ(vt.cells[1][4].style.bg, 13);
    DMOD_TEST_EXPECT_EQ(vt.cells[1][5].style.attr, 0);
    DMOD_TEST_EXPECT_EQ(vt.cells[1][5].style.bg, VT_DEFAULT);
    DMOD_TEST_EXPECT_EQ(feed("\033[6n", reply), 6);
    DMOD_TEST_EXPECT_TRUE(memcmp(reply, "\033[2;7R", 6) == 0);
}

DMOD_TEST_STEP(extended_colors_and_edits)
{
    char reply[24];
    vt100_init(&vt, 10, 4);
    feed("\033[38;5;196;48;2;0;0;255;4mAB", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][0].style.fg, 2);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][0].style.bg, 5);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][0].style.attr, VT_UNDERLINE);
    feed("\033[1;2H\033[@", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][1].glyph, ' ');
    DMOD_TEST_EXPECT_EQ(vt.cells[0][1].style.bg, 5);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][2].glyph, 'B');
    feed("\033[P", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][1].glyph, 'B');
    feed("\033[X", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][1].glyph, ' ');
    DMOD_TEST_EXPECT_EQ(vt.cells[0][1].style.bg, 5);
    feed("\033[38;2;31mC", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][1].style.fg, 2);
    feed("\033[4;1H\033[44m\n", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[3][0].glyph, ' ');
    DMOD_TEST_EXPECT_EQ(vt.cells[3][0].style.bg, 5);
}

DMOD_TEST_STEP(switch_to_80_columns)
{
    char reply[24];
    vt100_init(&vt, TERMINAL_STANDARD_COLS, 4);
    feed("prompt", reply);
    vt100_resize(&vt, VT_COLS, 4);
    DMOD_TEST_EXPECT_EQ(vt.cols, 80);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][5].glyph, 't');
    feed("\033[1;64H\tA\tB", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][64].glyph, 'A');
    DMOD_TEST_EXPECT_EQ(vt.cells[0][72].glyph, 'B');
    feed("\033[2;80HXZ", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[1][79].glyph, 'X');
    DMOD_TEST_EXPECT_EQ(vt.cells[2][0].glyph, 'Z');
    feed("\033[4;76H\033H\033[4;73H\tC", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[3][75].glyph, 'C');
    feed("\033[4;76H\033[g\033[4;73H\tD", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[3][79].glyph, 'D');
    vt100_resize(&vt, TERMINAL_STANDARD_COLS, 4);
    DMOD_TEST_EXPECT_EQ(vt.cols, 54);
    DMOD_TEST_EXPECT_EQ(vt.cursor.x, 53);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][5].glyph, 't');
    vt100_resize(&vt, VT_COLS, 4);
    DMOD_TEST_EXPECT_EQ(vt.cells[1][79].glyph, ' ');
}

DMOD_TEST_STEP(scrollback_preserves_styles_and_follows_the_viewport)
{
    char reply[24];
    vt_history_line_t lines[3];
    vt100_init(&vt, 10, 3);
    vt100_set_history(&vt, lines, 3);

    feed("\033[31m\033#6A\033[0m\r\nB\r\nC\r\nD", reply);
    DMOD_TEST_EXPECT_EQ(vt.history_count, 1);
    DMOD_TEST_EXPECT_EQ(vt100_view_line(&vt, 0).cells[0].glyph, 'B');
    vt100_scroll_view(&vt, 8);
    vt_view_line_t first = vt100_view_line(&vt, 0);
    DMOD_TEST_EXPECT_EQ(vt.history_offset, 1);
    DMOD_TEST_EXPECT_EQ(first.cells[0].glyph, 'A');
    DMOD_TEST_EXPECT_EQ(first.cells[0].style.fg, VT_BLACK + 1);
    DMOD_TEST_EXPECT_EQ(first.attributes, 4);

    feed("\r\nE\r\nF", reply);
    DMOD_TEST_EXPECT_EQ(vt.history_offset, 3);
    DMOD_TEST_EXPECT_EQ(vt100_view_line(&vt, 0).cells[0].glyph, 'A');
    feed("\r\nG", reply);
    DMOD_TEST_EXPECT_EQ(vt.history_count, 3);
    DMOD_TEST_EXPECT_EQ(vt.history_offset, 3);
    DMOD_TEST_EXPECT_EQ(vt100_view_line(&vt, 0).cells[0].glyph, 'B');
    vt100_scroll_view(&vt, -8);
    DMOD_TEST_EXPECT_EQ(vt.history_offset, 0);
    DMOD_TEST_EXPECT_EQ(vt100_view_line(&vt, 2).cells[0].glyph, 'G');
}

DMOD_TEST_STEP(resize_restores_previous_output_and_keeps_the_cursor)
{
    char reply[24];
    vt_history_line_t lines[5];
    vt100_init(&vt, 10, 5);
    vt100_set_history(&vt, lines, 5);

    feed("A\r\nB\r\nC\r\nD\r\nE", reply);
    vt100_resize(&vt, 10, 2);
    DMOD_TEST_EXPECT_EQ(vt.history_count, 3);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][0].glyph, 'D');
    DMOD_TEST_EXPECT_EQ(vt.cursor.y, 1);
    feed("\r\nF", reply);
    vt100_resize(&vt, 10, 5);
    DMOD_TEST_EXPECT_EQ(vt.history_count, 1);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][0].glyph, 'B');
    DMOD_TEST_EXPECT_EQ(vt.cells[3][0].glyph, 'E');
    DMOD_TEST_EXPECT_EQ(vt.cells[4][0].glyph, 'F');
    DMOD_TEST_EXPECT_EQ(vt.cursor.y, 4);

    vt100_resize(&vt, 10, VT_ROWS);
    vt.dirty = 0;
    feed("\033[36;1HX", reply);
    DMOD_TEST_EXPECT_EQ(vt.cells[35][0].glyph, 'X');
    DMOD_TEST_EXPECT_TRUE((vt.dirty & (UINT64_C(1) << 35)) != 0);
}

DMOD_TEST_STEP(scrollback_ignores_scroll_regions_and_survives_reset)
{
    char reply[24];
    vt_history_line_t lines[2];
    vt100_init(&vt, 10, 4);
    vt100_set_history(&vt, lines, 2);
    feed("A\r\nB\r\nC\r\nD\r\nE", reply);
    DMOD_TEST_EXPECT_EQ(vt.history_count, 1);
    feed("\033[2;3r\033[3;1H\n\033[1;1H\033[M", reply);
    DMOD_TEST_EXPECT_EQ(vt.history_count, 1);
    vt100_scroll_view(&vt, 1);
    feed("\033[3J", reply);
    DMOD_TEST_EXPECT_EQ(vt.history_count, 0);
    DMOD_TEST_EXPECT_EQ(vt.history_offset, 0);
    DMOD_TEST_EXPECT_EQ(vt.cells[0][0].glyph, 'B');
    feed("\033cA\r\nB\r\nC\r\nD\r\nE", reply);
    DMOD_TEST_EXPECT_EQ(vt.history_capacity, 2);
    DMOD_TEST_EXPECT_EQ(vt.history_count, 1);
}
