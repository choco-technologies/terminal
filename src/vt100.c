#include "vt100.h"
#include "terminal_palette.h"
#include <string.h>

_Static_assert(VT_ROWS <= 64, "The dirty-row mask must cover the screen");

enum state { GROUND, ESCAPE, CSI, CHARSET, LINE_SIZE, IGNORE_STRING, STRING_ESCAPE };

static unsigned min(unsigned a, unsigned b) { return a < b ? a : b; }

static void mark(vt100_t *vt, unsigned row) { vt->dirty |= UINT64_C(1) << row; }

static void blank(vt100_t *vt, unsigned row, unsigned start, unsigned end, vt_style_t style)
{
    for (unsigned x = start; x < end; ++x)
        vt->cells[row][x] = (vt_cell_t){' ', style};
    mark(vt, row);
}

/* Erased cells keep the effective background, including SGR reverse video. */
static vt_style_t erase_style(const vt100_t *vt)
{
    vt_style_t style = vt->cursor.style;
    style.attr &= VT_REVERSE | VT_BOLD;
    return style;
}

void vt100_set_history(vt100_t *vt, vt_history_line_t *lines, unsigned capacity)
{
    vt->history = lines;
    vt->history_capacity = lines != NULL ? capacity : 0;
    vt->history_head = 0;
    vt->history_count = 0;
    vt->history_offset = 0;
    vt->viewport_dirty = true;
}

static const vt_history_line_t *history_line(const vt100_t *vt, unsigned index)
{
    return &vt->history[(vt->history_head + index) % vt->history_capacity];
}

void vt100_scroll_view(vt100_t *vt, int delta)
{
    int64_t offset = (int64_t)vt->history_offset + delta;
    unsigned next = offset < 0 ? 0 : offset > vt->history_count ? vt->history_count : (unsigned)offset;
    if (next != vt->history_offset)
    {
        vt->history_offset = next;
        vt->viewport_dirty = true;
    }
}

vt_view_line_t vt100_view_line(const vt100_t *vt, unsigned row)
{
    if (row >= vt->rows)
        return (vt_view_line_t){0};
    unsigned index = vt->history_count - vt->history_offset + row;
    if (index < vt->history_count)
    {
        const vt_history_line_t *line = history_line(vt, index);
        return (vt_view_line_t){line->cells, line->attributes};
    }
    unsigned live_row = index - vt->history_count;
    return (vt_view_line_t){vt->cells[live_row], vt->line_attributes[live_row]};
}

static void remember(vt100_t *vt, unsigned count)
{
    if (vt->history_capacity == 0)
        return;
    for (unsigned row = 0; row < count; ++row)
    {
        unsigned index = (vt->history_head + vt->history_count) % vt->history_capacity;
        vt_history_line_t *line = &vt->history[index];
        memcpy(line->cells, vt->cells[row], sizeof(line->cells));
        line->attributes = vt->line_attributes[row];
        if (vt->history_count == vt->history_capacity)
            vt->history_head = (vt->history_head + 1) % vt->history_capacity;
        else
            ++vt->history_count;
    }
    /* Keep a scrolled viewport anchored when live output advances. */
    if (vt->history_offset != 0)
    {
        unsigned offset = vt->history_offset + count;
        vt->history_offset = min(vt->history_count, offset);
        if (vt->history_offset < offset)
            vt->viewport_dirty = true;
    }
}

static void scroll(vt100_t *vt, unsigned top, unsigned bottom, unsigned count, bool down)
{
    count = min(count, bottom - top + 1);
    unsigned remaining = bottom - top + 1 - count;
    if (down)
    {
        if (remaining)
        {
            memmove(vt->cells[top + count], vt->cells[top], remaining * sizeof(vt->cells[0]));
            memmove(vt->line_attributes + top + count, vt->line_attributes + top, remaining);
        }
    }
    else
    {
        if (remaining)
        {
            memmove(vt->cells[top], vt->cells[top + count], remaining * sizeof(vt->cells[0]));
            memmove(vt->line_attributes + top, vt->line_attributes + top + count, remaining);
        }
    }
    unsigned first = down ? top : bottom + 1 - count;
    for (unsigned y = first; y < first + count; ++y)
    {
        blank(vt, y, 0, VT_COLS, erase_style(vt));
        vt->line_attributes[y] = 0;
    }
    for (unsigned y = top; y <= bottom; ++y)
        mark(vt, y);
}

/* Only upward scrolling of the entire screen contributes to history. */
static void scroll_output(vt100_t *vt, unsigned count)
{
    if (vt->top == 0 && vt->bottom == vt->rows - 1)
        remember(vt, min(count, vt->rows));
    scroll(vt, vt->top, vt->bottom, count, false);
}

static unsigned line_cols(const vt100_t *vt)
{
    return vt->line_attributes[vt->cursor.y] ? (vt->cols + 1) / 2 : vt->cols;
}

static void move(vt100_t *vt, unsigned x, unsigned y)
{
    mark(vt, vt->cursor.y);
    vt->cursor.y = min(y, vt->rows - 1);
    vt->cursor.x = min(x, line_cols(vt) - 1);
    vt->cursor.wrap_pending = false;
    mark(vt, vt->cursor.y);
}

static void index_line(vt100_t *vt, bool reverse)
{
    unsigned y = vt->cursor.y;
    if (reverse && y == vt->top)
        scroll(vt, vt->top, vt->bottom, 1, true);
    else if (!reverse && y == vt->bottom)
        scroll_output(vt, 1);
    else if (reverse && y != 0)
        --y;
    else if (!reverse && y + 1 < vt->rows)
        ++y;
    move(vt, vt->cursor.x, y);
}

void vt100_init(vt100_t *vt, unsigned cols, unsigned rows)
{
    memset(vt, 0, sizeof(*vt));
    vt->cols = cols ? min(cols, VT_COLS) : 1;
    vt->rows = rows ? min(rows, VT_ROWS) : 1;
    vt->bottom = vt->rows - 1;
    for (unsigned col = 8; col < VT_COLS; col += 8)
        vt->tabs[col] = true;
    vt->wrap = vt->cursor_visible = true;
    vt->viewport_dirty = true;
    for (unsigned y = 0; y < VT_ROWS; ++y)
        blank(vt, y, 0, VT_COLS, (vt_style_t){0});
}

static void restore_history(vt100_t *vt, unsigned rows)
{
    unsigned count = min(rows - vt->rows, vt->history_count);
    if (count != 0)
    {
        memmove(vt->cells[count], vt->cells[0], vt->rows * sizeof(vt->cells[0]));
        memmove(vt->line_attributes + count, vt->line_attributes, vt->rows);
        vt->history_count -= count;
        for (unsigned row = 0; row < count; ++row)
        {
            const vt_history_line_t *line = history_line(vt, vt->history_count + row);
            memcpy(vt->cells[row], line->cells, sizeof(vt->cells[row]));
            vt->line_attributes[row] = line->attributes;
        }
        vt->history_offset = min(vt->history_offset, vt->history_count);
        vt->cursor.y += count;
        vt->saved.y = min(rows - 1, vt->saved.y + count);
    }
    for (unsigned row = vt->rows + count; row < rows; ++row)
    {
        blank(vt, row, 0, VT_COLS, (vt_style_t){0});
        vt->line_attributes[row] = 0;
    }
}

void vt100_resize(vt100_t *vt, unsigned cols, unsigned rows)
{
    cols = cols ? min(cols, VT_COLS) : 1;
    rows = rows ? min(rows, VT_ROWS) : 1;
    if (cols == vt->cols && rows == vt->rows)
        return;
    if (vt->cursor.y >= rows)
    {
        unsigned shift = vt->cursor.y + 1 - rows;
        remember(vt, shift);
        scroll(vt, 0, vt->rows - 1, shift, false);
        vt->cursor.y -= shift;
        vt->saved.y = vt->saved.y > shift ? vt->saved.y - shift : 0;
    }
    else if (rows > vt->rows)
        restore_history(vt, rows);
    for (unsigned y = rows; y < VT_ROWS; ++y)
    {
        blank(vt, y, 0, VT_COLS, (vt_style_t){0});
        vt->line_attributes[y] = 0;
    }
    if (cols < vt->cols)
        for (unsigned y = 0; y < rows; ++y)
            blank(vt, y, cols, VT_COLS, (vt_style_t){0});
    vt->rows = rows;
    vt->cols = cols;
    vt->top = 0;
    vt->bottom = rows - 1;
    move(vt, vt->cursor.x, vt->cursor.y);
    vt->viewport_dirty = true;
}

static uint16_t graphics(uint8_t byte)
{
    static const uint16_t table[] = {
        0x25c6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0x00b0, 0x00b1,
        0x2424, 0x240b, 0x2518, 0x2510, 0x250c, 0x2514, 0x253c, 0x23ba,
        0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c, 0x2524, 0x2534, 0x252c,
        0x2502, 0x2264, 0x2265, 0x03c0, 0x2260, 0x00a3, 0x00b7
    };
    return table[byte - 0x60];
}

static void put(vt100_t *vt, uint32_t glyph)
{
    if (vt->cursor.wrap_pending && vt->wrap)
    {
        vt->cursor.x = 0;
        index_line(vt, false);
    }
    unsigned x = vt->cursor.x, y = vt->cursor.y, cols = line_cols(vt);
    if (vt->insert && x + 1 < cols)
        memmove(&vt->cells[y][x + 1], &vt->cells[y][x], (cols - x - 1) * sizeof(vt_cell_t));
    unsigned charset = vt->cursor.graphic_sets[vt->cursor.charset];
    if (charset == 1 && glyph >= 0x60 && glyph <= 0x7e)
        glyph = graphics((uint8_t)glyph);
    else if (charset == 2 && glyph == '#')
        glyph = 0xa3;
    vt->cells[y][x] = (vt_cell_t){glyph <= UINT16_MAX ? (uint16_t)glyph : '?', vt->cursor.style};
    mark(vt, y);
    vt->cursor.wrap_pending = x + 1 == cols;
    if (!vt->cursor.wrap_pending)
        ++vt->cursor.x;
}

static void save(vt100_t *vt)
{
    vt->saved = vt->cursor;
    vt->saved.origin = vt->origin;
}

static void restore(vt100_t *vt)
{
    mark(vt, vt->cursor.y);
    vt->cursor = vt->saved;
    vt->origin = vt->saved.origin;
    unsigned y = vt->cursor.y;
    if (vt->origin)
        y = y < vt->top ? vt->top : min(y, vt->bottom);
    move(vt, vt->cursor.x, y);
    vt->cursor.wrap_pending = vt->saved.wrap_pending && vt->cursor.x + 1 == line_cols(vt);
}

static unsigned param(vt100_t *vt, unsigned i, unsigned fallback)
{
    return i < vt->params_count && vt->params[i] ? vt->params[i] : fallback;
}

static void erase(vt100_t *vt, bool display, unsigned mode)
{
    unsigned x = vt->cursor.x, y = vt->cursor.y;
    vt_style_t style = erase_style(vt);
    if (display && mode == 3)
    {
        vt100_set_history(vt, vt->history, vt->history_capacity);
        return;
    }
    if (mode > 2)
        return;
    if (!display)
    {
        blank(vt, y, mode == 0 ? x : 0, mode == 1 ? x + 1 : VT_COLS, style);
        return;
    }
    if (mode != 0)
        for (unsigned row = 0; row < y; ++row)
            blank(vt, row, 0, VT_COLS, style);
    if (mode != 1)
        for (unsigned row = y + 1; row < vt->rows; ++row)
            blank(vt, row, 0, VT_COLS, style);
    blank(vt, y, mode == 0 ? x : 0, mode == 1 ? x + 1 : VT_COLS, style);
}

static uint8_t nearest_color(unsigned red, unsigned green, unsigned blue)
{
    unsigned best = UINT32_MAX;
    uint8_t color = VT_BLACK;
    for (unsigned i = VT_BLACK; i <= VT_BRIGHT_WHITE; ++i)
    {
        unsigned rgb = ansi_palette[i - VT_BLACK];
        int dr = (int)red - (int)(rgb >> 16);
        int dg = (int)green - (int)((rgb >> 8) & 255);
        int db = (int)blue - (int)(rgb & 255);
        unsigned distance = (unsigned)(dr * dr + dg * dg + db * db);
        if (distance < best)
        {
            best = distance;
            color = i;
        }
    }
    return color;
}

static uint8_t indexed_color(unsigned index)
{
    if (index < 16)
        return VT_BLACK + index;
    if (index < 232)
    {
        static const uint8_t levels[] = {0, 95, 135, 175, 215, 255};
        index -= 16;
        return nearest_color(levels[index / 36], levels[index / 6 % 6], levels[index % 6]);
    }
    unsigned gray = 8 + (index - 232) * 10;
    return nearest_color(gray, gray, gray);
}

static void rendition(vt100_t *vt)
{
    vt_style_t *style = &vt->cursor.style;
    for (unsigned i = 0; i < vt->params_count; ++i)
    {
        unsigned value = vt->params[i];
        if (value == 38 || value == 48)
        {
            uint8_t *color = value == 38 ? &style->fg : &style->bg;
            if (++i == vt->params_count)
                break;
            unsigned format = vt->params[i];
            unsigned count = format == 5 ? 1 : format == 2 ? 3 : 0;
            if (count == 0 || count >= vt->params_count - i)
                break;
            const unsigned *components = vt->params + i + 1;
            if (format == 5 && components[0] <= 255)
                *color = indexed_color(components[0]);
            else if (format == 2 && components[0] <= 255 && components[1] <= 255 && components[2] <= 255)
                *color = nearest_color(components[0], components[1], components[2]);
            i += count;
            continue;
        }
        if (value >= 30 && value <= 37)
            style->fg = VT_BLACK + value - 30;
        else if (value >= 40 && value <= 47)
            style->bg = VT_BLACK + value - 40;
        else if (value >= 90 && value <= 97)
            style->fg = VT_BRIGHT_BLACK + value - 90;
        else if (value >= 100 && value <= 107)
            style->bg = VT_BRIGHT_BLACK + value - 100;
        else
            switch (value)
            {
                case 0: *style = (vt_style_t){0}; break;
                case 1: style->attr |= VT_BOLD; break;
                case 4: style->attr |= VT_UNDERLINE; break;
                case 5: style->attr |= VT_BLINK; break;
                case 7: style->attr |= VT_REVERSE; break;
                case 22: style->attr &= ~VT_BOLD; break;
                case 24: style->attr &= ~VT_UNDERLINE; break;
                case 25: style->attr &= ~VT_BLINK; break;
                case 27: style->attr &= ~VT_REVERSE; break;
                case 39: style->fg = VT_DEFAULT; break;
                case 49: style->bg = VT_DEFAULT; break;
            }
    }
}

static void edit_characters(vt100_t *vt, uint8_t command, unsigned count)
{
    unsigned x = vt->cursor.x, y = vt->cursor.y, cols = line_cols(vt);
    vt_cell_t *line = vt->cells[y];
    count = min(count, cols - x);
    unsigned end = x + count;
    if (command == '@')
        memmove(line + end, line + x, (cols - end) * sizeof(*line));
    else if (command == 'P')
    {
        memmove(line + x, line + end, (cols - end) * sizeof(*line));
        x = cols - count;
        end = cols;
    }
    blank(vt, y, x, end, erase_style(vt));
    vt->cursor.wrap_pending = false;
}

static void mode(vt100_t *vt, unsigned value, bool on)
{
    if (vt->private_mode != '?')
    {
        if (vt->private_mode == 0)
        {
            if (value == 4) vt->insert = on;
            if (value == 20) vt->newline = on;
        }
        return;
    }
    switch (value)
    {
        case 1: vt->application_cursor = on; break;
        case 5: vt->reverse = on; vt->viewport_dirty = true; break;
        case 6: vt->origin = on; move(vt, 0, on ? vt->top : 0); break;
        case 7: vt->wrap = on; vt->cursor.wrap_pending = false; break;
        case 25: vt->cursor_visible = on; mark(vt, vt->cursor.y); break;
    }
}

static char *decimal(char *out, unsigned value)
{
    if (value >= 10)
        *out++ = (char)('0' + value / 10);
    *out++ = (char)('0' + value % 10);
    return out;
}

static size_t report(vt100_t *vt, uint8_t final, char *reply)
{
    if (final == 'c' && vt->params[0] == 0)
    {
        memcpy(reply, "\033[?1;0c", 7);
        return 7;
    }
    if (final == 'n' && vt->params[0] == 5)
    {
        memcpy(reply, "\033[0n", 4);
        return 4;
    }
    if (final == 'n' && vt->params[0] == 6)
    {
        reply[0] = 27;
        reply[1] = '[';
        char *end = decimal(reply + 2, vt->cursor.y + 1 - (vt->origin ? vt->top : 0));
        *end++ = ';';
        end = decimal(end, vt->cursor.x + 1);
        *end++ = 'R';
        return (size_t)(end - reply);
    }
    return 0;
}

static size_t csi(vt100_t *vt, uint8_t final, char *reply)
{
    if (vt->private_mode && final != 'h' && final != 'l')
        return 0;
    unsigned x = vt->cursor.x, y = vt->cursor.y, n = param(vt, 0, 1);
    unsigned top = (vt->origin || (y >= vt->top && y <= vt->bottom)) ? vt->top : 0;
    unsigned bottom = (vt->origin || (y >= vt->top && y <= vt->bottom)) ? vt->bottom : vt->rows - 1;
    switch (final)
    {
        case 'A': move(vt, x, n > y - top ? top : y - n); break;
        case 'B': move(vt, x, min(y + n, bottom)); break;
        case 'C': move(vt, x + n, y); break;
        case 'D': move(vt, n > x ? 0 : x - n, y); break;
        case 'G': move(vt, n - 1, y); break;
        case 'H':
        case 'f': move(vt, param(vt, 1, 1) - 1, vt->origin ? min(vt->top + n - 1, vt->bottom) : n - 1); break;
        case 'J': erase(vt, true, vt->params[0]); break;
        case 'K': erase(vt, false, vt->params[0]); break;
        case '@': case 'P': case 'X': edit_characters(vt, final, n); break;
        case 'L': if (y >= vt->top && y <= vt->bottom) scroll(vt, y, vt->bottom, n, true); break;
        case 'M': if (y >= vt->top && y <= vt->bottom) scroll(vt, y, vt->bottom, n, false); break;
        case 'S': scroll_output(vt, n); break;
        case 'T': scroll(vt, vt->top, vt->bottom, n, true); break;
        case 'g':
            if (vt->params[0] == 0) vt->tabs[x] = false;
            else if (vt->params[0] == 3) memset(vt->tabs, 0, sizeof(vt->tabs));
            break;
        case 'm':
            rendition(vt);
            break;
        case 'h':
        case 'l':
            for (unsigned i = 0; i < vt->params_count; ++i) mode(vt, vt->params[i], final == 'h');
            break;
        case 'r':
            bottom = min(param(vt, 1, vt->rows), vt->rows);
            if (n < bottom)
            {
                vt->top = n - 1;
                vt->bottom = bottom - 1;
                move(vt, 0, vt->origin ? vt->top : 0);
            }
            break;
        case 's': save(vt); break;
        case 'u': restore(vt); break;
        case 'c':
        case 'n': return report(vt, final, reply);
        default: break;
    }
    return 0;
}

static void control(vt100_t *vt, uint8_t byte)
{
    unsigned x = vt->cursor.x;
    switch (byte)
    {
        case 8: move(vt, x ? x - 1 : 0, vt->cursor.y); break;
        case 9:
            do { ++x; } while (x < line_cols(vt) && !vt->tabs[x]);
            move(vt, x, vt->cursor.y);
            break;
        case 10: case 11: case 12:
            if (vt->newline) vt->cursor.x = 0;
            index_line(vt, false);
            break;
        case 13: move(vt, 0, vt->cursor.y); break;
        case 14: vt->cursor.charset = 1; break;
        case 15: vt->cursor.charset = 0; break;
    }
}

static void escape(vt100_t *vt, uint8_t byte)
{
    switch (byte)
    {
        case '[':
            vt->state = CSI;
            vt->params_count = 1;
            vt->private_mode = 0;
            memset(vt->params, 0, sizeof(vt->params));
            break;
        case ']': case 'P': case '^': case '_': vt->state = IGNORE_STRING; break;
        case '(': case ')': vt->charset_target = byte == ')'; vt->state = CHARSET; break;
        case '#': vt->state = LINE_SIZE; break;
        case '7': save(vt); break;
        case '8': restore(vt); break;
        case 'D': index_line(vt, false); break;
        case 'E': vt->cursor.x = 0; index_line(vt, false); break;
        case 'H': vt->tabs[vt->cursor.x] = true; break;
        case 'M': index_line(vt, true); break;
        case '=': vt->application_keypad = true; break;
        case '>': vt->application_keypad = false; break;
        case 'c':
        {
            vt_history_line_t *lines = vt->history;
            unsigned capacity = vt->history_capacity;
            vt100_init(vt, vt->cols, vt->rows);
            vt100_set_history(vt, lines, capacity);
            break;
        }
        default: break;
    }
}

size_t vt100_feed(vt100_t *vt, uint8_t byte, char reply[24])
{
    if (vt->state == IGNORE_STRING || vt->state == STRING_ESCAPE)
    {
        if (byte == 7 || byte == 24 || byte == 26 || (vt->state == STRING_ESCAPE && byte == '\\'))
            vt->state = GROUND;
        else
            vt->state = byte == 27 ? STRING_ESCAPE : IGNORE_STRING;
        return 0;
    }
    if (vt->utf_left)
    {
        if ((byte & 0xc0) == 0x80)
        {
            vt->utf_value = (vt->utf_value << 6) | (byte & 0x3f);
            if (--vt->utf_left == 0)
            {
                uint32_t glyph = vt->utf_value;
                put(vt, glyph >= vt->utf_min && !(glyph >= 0xd800 && glyph <= 0xdfff) ? glyph : '?');
            }
            return 0;
        }
        vt->utf_left = 0;
        put(vt, '?');
    }
    if (byte == 27 || byte == 24 || byte == 26)
    {
        vt->state = byte == 27 ? ESCAPE : GROUND;
        return 0;
    }
    if (byte < 32)
    {
        control(vt, byte);
        return 0;
    }
    switch (vt->state)
    {
        case ESCAPE:
            vt->state = GROUND;
            if (byte == 'Z')
            {
                memcpy(reply, "\033[?1;0c", 7);
                return 7;
            }
            escape(vt, byte);
            break;
        case CHARSET:
            vt->cursor.graphic_sets[vt->charset_target] = byte == '0' ? 1 : byte == 'A' ? 2 : 0;
            vt->state = GROUND;
            break;
        case LINE_SIZE:
            if (byte >= '3' && byte <= '6')
            {
                vt->line_attributes[vt->cursor.y] = byte == '5' ? 0 : byte - '2';
                move(vt, vt->cursor.x, vt->cursor.y);
            }
            else if (byte == '8')
            {
                for (unsigned y = 0; y < vt->rows; ++y)
                    for (unsigned x = 0; x < vt->cols; ++x)
                        vt->cells[y][x] = (vt_cell_t){.glyph = 'E'};
                vt->dirty = UINT64_MAX;
            }
            vt->state = GROUND;
            break;
        case CSI:
            if (byte == '?' && vt->params_count == 1 && vt->params[0] == 0)
                vt->private_mode = byte;
            else if (byte == ';')
            {
                if (vt->params_count < sizeof(vt->params) / sizeof(vt->params[0]))
                    ++vt->params_count;
                else
                    vt->private_mode = 0xff;
            }
            else if (byte >= '0' && byte <= '9')
            {
                unsigned *p = &vt->params[vt->params_count - 1];
                *p = min(*p * 10 + byte - '0', 9999);
            }
            else if (byte >= 0x40 && byte <= 0x7e)
            {
                vt->state = GROUND;
                return csi(vt, byte, reply);
            }
            else
                vt->private_mode = 0xff;
            break;
        case GROUND:
            if (byte < 127)
                put(vt, byte);
            else if (byte >= 0xc2 && byte <= 0xf4)
            {
                vt->utf_left = byte < 0xe0 ? 1 : byte < 0xf0 ? 2 : 3;
                vt->utf_value = byte & (0x3f >> vt->utf_left);
                vt->utf_min = vt->utf_left == 1 ? 0x80 : vt->utf_left == 2 ? 0x800 : 0x10000;
            }
            else if (byte != 127)
                put(vt, '?');
            break;
        default: break;
    }
    return 0;
}

unsigned vt100_utf8(uint32_t glyph, char out[4])
{
    if (glyph < 0x80)
    {
        out[0] = (char)glyph;
        return 1;
    }
    if (glyph < 0x800)
    {
        out[0] = (char)(0xc0 | (glyph >> 6));
        out[1] = (char)(0x80 | (glyph & 0x3f));
        return 2;
    }
    out[0] = (char)(0xe0 | (glyph >> 12));
    out[1] = (char)(0x80 | ((glyph >> 6) & 0x3f));
    out[2] = (char)(0x80 | (glyph & 0x3f));
    return 3;
}
