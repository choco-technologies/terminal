#include "dmod.h"
#include "dmdrvi_ioctl.h"
#include "dmosi.h"
#include "dmtty.h"
#include "libdmview.h"
#include "vt100.h"
#include <errno.h>
#include <string.h>

#define EXTERNAL_VIEW "/ext/views/terminal/terminal.dmv"
#define EMBEDDED_VIEW "/eviews/terminal/terminal.dmv"
#define SHELL "dmell"
#define WAIT_MS 25
#define DEFAULT_SCROLLBACK_LINES 128u
#define MAX_SCROLLBACK_LINES 1024u
#define COLOR_DEFAULT_FG (VT_BRIGHT_WHITE + 1)
#define COLOR_BOLD_FG (VT_BRIGHT_WHITE + 2)
#define COLOR_COUNT (COLOR_BOLD_FG + 1)
#define BACKGROUND_GROUPS ((VT_COLS + TERMINAL_BG_GROUP_SIZE - 1) / TERMINAL_BG_GROUP_SIZE)

/* The dmview "mods" event uses libinput's modifier bits. */
#define MOD_SHIFT 1u
#define MOD_CTRL 2u
#define MOD_ALT 4u

typedef struct {
    uint32_t claim;
    void *tty;
    int pid;
    bool stopped, keyboard, soft_ctrl, blink, input_full, compact;
    unsigned width, height;
    unsigned modifiers;
    int drag_pixels;
    bool browsing_history;
    uint32_t blink_at;
    uint8_t input[256];
    size_t input_size;
    vt100_t vt;
    uint32_t foregrounds[VT_ROWS];
    int32_t backgrounds[VT_ROWS][BACKGROUND_GROUPS];
    bool underlined[VT_ROWS];
} terminal_t;

static void append_input(terminal_t *term, const void *bytes, size_t count)
{
    if (term->tty == NULL || term->stopped)
        return;
    if (count > sizeof(term->input) - term->input_size)
    {
        term->input_full = true;
        (void)libdmview_prop_set_string(term->claim, "status", "Input queue full");
        return;
    }
    memcpy(term->input + term->input_size, bytes, count);
    term->input_size += count;
}

static void send_input(terminal_t *term, const void *bytes, size_t count)
{
    vt100_scroll_view(&term->vt, -(int)term->vt.history_offset);
    append_input(term, bytes, count);
}

static void send_string(terminal_t *term, const char *text)
{
    send_input(term, text, strlen(text));
}

static void send_character(terminal_t *term, uint32_t glyph)
{
    unsigned modifiers = term->modifiers | (term->soft_ctrl ? MOD_CTRL : 0);
    if (term->soft_ctrl)
    {
        term->soft_ctrl = false;
        (void)libdmview_prop_set_int(term->claim, "ctrl", 0);
    }
    if (modifiers & MOD_CTRL)
    {
        if (glyph >= 'a' && glyph <= 'z') glyph -= 'a' - 'A';
        if (glyph >= '@' && glyph <= '_') glyph &= 31;
        else if (glyph == ' ') glyph = 0;
        else if (glyph == '?') glyph = 127;
    }
    char data[5];
    unsigned n = 0;
    if (modifiers & MOD_ALT)
        data[n++] = 27;
    if (glyph > 0xffff && glyph <= 0x10ffff)
    {
        data[n++] = (char)(0xf0 | (glyph >> 18));
        data[n++] = (char)(0x80 | ((glyph >> 12) & 63));
        data[n++] = (char)(0x80 | ((glyph >> 6) & 63));
        data[n++] = (char)(0x80 | (glyph & 63));
    }
    else
        n += vt100_utf8(glyph <= 0xffff ? glyph : '?', data + n);
    send_input(term, data, n);
}

static void send_key(terminal_t *term, unsigned code)
{
    if ((term->modifiers & MOD_CTRL) && code >= DMDRVI_KEY_A && code <= DMDRVI_KEY_Z)
    {
        send_character(term, 'a' + code - DMDRVI_KEY_A);
        return;
    }
    if (code >= DMDRVI_KEY_RIGHT && code <= DMDRVI_KEY_UP)
    {
        const char directions[] = {'C', 'D', 'B', 'A'};
        const char sequence[] = {27, term->vt.application_cursor ? 'O' : '[', directions[code - DMDRVI_KEY_RIGHT]};
        send_input(term, sequence, sizeof(sequence));
        return;
    }
    if (code >= 0x3a && code <= 0x3d)
    {
        const char sequence[] = {27, 'O', (char)('P' + code - 0x3a)};
        send_input(term, sequence, sizeof(sequence));
        return;
    }
    if (code >= 0x59 && code <= 0x63)
    {
        if (term->vt.application_keypad)
        {
            const char sequence[] = {27, 'O', code == 0x63 ? 'n' : code == 0x62 ? 'p' : (char)('q' + code - 0x59)};
            send_input(term, sequence, sizeof(sequence));
        }
        else
            send_character(term, code == 0x63 ? '.' : code == 0x62 ? '0' : '1' + code - 0x59);
        return;
    }
    switch (code)
    {
        case DMDRVI_KEY_ENTER: send_string(term, term->vt.newline ? "\r\n" : "\r"); break;
        case DMDRVI_KEY_ESCAPE: send_string(term, "\033"); break;
        case DMDRVI_KEY_BACKSPACE: send_string(term, "\177"); break;
        case DMDRVI_KEY_TAB: send_string(term, (term->modifiers & MOD_SHIFT) ? "\033[Z" : "\t"); break;
        case DMDRVI_KEY_DELETE: send_string(term, "\033[3~"); break;
        case 0x4a: send_string(term, "\033[H"); break;  /* Home */
        case 0x4d: send_string(term, "\033[F"); break;  /* End */
        case 0x4b: send_string(term, "\033[5~"); break; /* Page Up */
        case 0x4e: send_string(term, "\033[6~"); break; /* Page Down */
        case 0x58: send_string(term, term->vt.application_keypad ? "\033OM" : "\r"); break;
        default: break;
    }
}

static void keyboard(terminal_t *term, bool wanted)
{
    if (term->keyboard == wanted)
        return;
    if (libdmview_rent_request_text(term->claim, wanted) == 0)
    {
        term->keyboard = wanted;
        (void)libdmview_prop_set_int(term->claim, "keyboard", wanted);
    }
}

static void resize(terminal_t *term, unsigned width, unsigned height)
{
    term->width = width;
    term->height = height;
    unsigned padding = term->compact ? 0 : 2 * TERMINAL_STANDARD_PADDING;
    unsigned cell_width = term->compact ? TERMINAL_COMPACT_CELL_WIDTH : TERMINAL_STANDARD_CELL_WIDTH;
    unsigned limit = term->compact ? VT_COLS : TERMINAL_STANDARD_COLS;
    unsigned cols = width > padding ? (width - padding) / cell_width : 1;
    unsigned rows = height > TERMINAL_CONTENT_TOP ? (height - TERMINAL_CONTENT_TOP) / TERMINAL_ROW_HEIGHT : 1;
    if (cols > limit)
        cols = limit;
    vt100_resize(&term->vt, cols, rows);
    if (term->tty != NULL)
    {
        dmtty_size_t size = {term->vt.cols, term->vt.rows};
        (void)Dmod_Ioctl(term->tty, dmtty_ioctl_cmd_set_size, &size);
    }
}

static void toggle_columns(terminal_t *term)
{
    bool compact = !term->compact;
    if (libdmview_prop_set_int(term->claim, "compact", compact) == 0)
    {
        term->compact = compact;
        resize(term, term->width, term->height);
    }
}

static void event_received(terminal_t *term, const libdmview_event_t *event)
{
    if (strcmp(event->name, "char") == 0)
        send_character(term, (uint32_t)event->value);
    else if (strcmp(event->name, "key") == 0 || strcmp(event->name, "send") == 0)
        send_key(term, (unsigned)event->value);
    else if (strcmp(event->name, "mods") == 0)
        term->modifiers = (unsigned)event->value;
    else if (strcmp(event->name, "rent.focus") == 0 && !event->value)
        term->modifiers = 0;
    else if (strcmp(event->name, "rent.size") == 0)
        resize(term, (uint32_t)event->value >> 16, (uint16_t)event->value);
    else if (strcmp(event->name, "scroll.begin") == 0)
        term->drag_pixels = 0;
    else if (strcmp(event->name, "scroll.drag") == 0)
    {
        const int64_t pixels = (int64_t)term->drag_pixels + event->value;
        vt100_scroll_view(&term->vt, (int)(pixels / TERMINAL_ROW_HEIGHT));
        term->drag_pixels = (int)(pixels % TERMINAL_ROW_HEIGHT);
    }
    else if (strcmp(event->name, "keyboard") == 0 && !term->stopped)
        keyboard(term, !term->keyboard);
    else if (strcmp(event->name, "columns") == 0)
        toggle_columns(term);
    else if (strcmp(event->name, "ctrl") == 0 && !term->stopped)
    {
        term->soft_ctrl = !term->soft_ctrl;
        (void)libdmview_prop_set_int(term->claim, "ctrl", term->soft_ctrl);
    }
}

/* A missing glyph in DMView has zero advance. Substitute normalized symbols
 * for DEC scan lines and keep unsupported Unicode aligned with the grid. */
static uint16_t display_glyph(uint16_t glyph)
{
    if (glyph >= 0x23ba && glyph <= 0x23bd)
        return 0x2500;
    if ((glyph >= 0x20 && glyph <= 0x7e) || (glyph >= 0xa0 && glyph <= 0x17f) ||
        (glyph >= 0x2500 && glyph <= 0x257f) || (glyph >= 0x2190 && glyph <= 0x2193) ||
        glyph == 0x3c0 || glyph == 0x2260 || glyph == 0x2264 || glyph == 0x2265 ||
        glyph == 0x2588 || glyph == 0x2592 || glyph == 0x25c6)
        return glyph;
    return '?';
}

typedef struct {
    uint16_t glyph;
    uint8_t fg, bg;
    bool underline;
} paint_cell_t;

static paint_cell_t paint_cell(const terminal_t *term, const vt_cell_t *cell, unsigned row, unsigned col, unsigned scale)
{
    const vt100_t *vt = &term->vt;
    vt_style_t style = cell->style;
    bool bold = (style.attr & VT_BOLD) != 0;
    unsigned fg = style.fg;
    if (fg == VT_DEFAULT)
        fg = bold ? COLOR_BOLD_FG : COLOR_DEFAULT_FG;
    else if (bold && fg < VT_BRIGHT_BLACK)
        fg += VT_BRIGHT_BLACK - VT_BLACK;
    unsigned bg = style.bg;
    bool live = vt->history_offset == 0;
    bool cursor = live && vt->cursor_visible && term->blink && row == vt->cursor.y && col / scale == vt->cursor.x;
    bool reverse = ((style.attr & VT_REVERSE) != 0) ^ vt->reverse ^ cursor;
    bool visible = col % scale == 0 && (!live || !(style.attr & VT_BLINK) || term->blink);
    return (paint_cell_t){
        .glyph = visible ? display_glyph(cell->glyph) : ' ',
        .fg = reverse ? bg : fg,
        .bg = reverse ? fg : bg,
        .underline = visible && (style.attr & VT_UNDERLINE)
    };
}

static void paint_layer(terminal_t *term, const paint_cell_t *cells, unsigned cols,
                        unsigned row, int color)
{
    char text[VT_COLS * 3 + 1], prop[16];
    unsigned length = 0, visible = 0;
    for (unsigned col = 0; col < cols; ++col)
    {
        const paint_cell_t *cell = &cells[col];
        uint16_t glyph = ' ';
        if (color < 0 && cell->underline)
            glyph = '_';
        else if (color == cell->fg)
            glyph = cell->glyph;
        length += vt100_utf8(glyph, text + length);
        if (glyph != ' ')
            visible = length;
    }
    text[visible] = '\0';
    if (color < 0)
        Dmod_SnPrintf(prop, sizeof(prop), "ul%u.0", row);
    else
        Dmod_SnPrintf(prop, sizeof(prop), "fg%u.%u", row, (unsigned)color);
    (void)libdmview_prop_set_string(term->claim, prop, text);
}

static void paint_background(terminal_t *term, const paint_cell_t *cells, unsigned cols, unsigned row)
{
    for (unsigned group = 0; group < BACKGROUND_GROUPS; ++group)
    {
        int32_t packed = 0;
        unsigned first = group * TERMINAL_BG_GROUP_SIZE;
        for (unsigned offset = TERMINAL_BG_GROUP_SIZE; offset > 0; --offset)
        {
            unsigned col = first + offset - 1;
            packed = packed * COLOR_COUNT + (col < cols ? cells[col].bg : VT_DEFAULT);
        }
        if (term->backgrounds[row][group] != packed)
        {
            char prop[16];
            Dmod_SnPrintf(prop, sizeof(prop), "bg%u.%u", row, group);
            (void)libdmview_prop_set_int(term->claim, prop, packed);
            term->backgrounds[row][group] = packed;
        }
    }
}

/* Only send layers in use or layers that have just become empty. DMView
 * compares property values and invalidates the corresponding row box. */
static void paint_row(terminal_t *term, unsigned row)
{
    const vt100_t *vt = &term->vt;
    const vt_view_line_t line = vt100_view_line(vt, row);
    unsigned cols = line.cells != NULL ? vt->cols : 0;
    unsigned scale = line.attributes ? 2 : 1;
    paint_cell_t cells[VT_COLS];
    uint32_t foregrounds = 0;
    bool underlined = false;
    for (unsigned col = 0; col < cols; ++col)
    {
        paint_cell_t cell = paint_cell(term, &line.cells[col / scale], row, col, scale);
        cells[col] = cell;
        if (cell.glyph != ' ')
            foregrounds |= UINT32_C(1) << cell.fg;
        underlined |= cell.underline;
    }
    paint_background(term, cells, cols, row);
    for (unsigned color = VT_DEFAULT; color < COLOR_COUNT; ++color)
        if ((foregrounds | term->foregrounds[row]) & (UINT32_C(1) << color))
            paint_layer(term, cells, cols, row, (int)color);
    if (underlined || term->underlined[row])
        paint_layer(term, cells, cols, row, -1);
    term->foregrounds[row] = foregrounds;
    term->underlined[row] = underlined;
}

static void paint(terminal_t *term, uint32_t now)
{
    vt100_t *vt = &term->vt;
    const bool browsing = vt->history_offset != 0;
    if (browsing != term->browsing_history)
    {
        (void)libdmview_prop_set_int(term->claim, "history", browsing);
        term->browsing_history = browsing;
    }

    if (now - term->blink_at >= 500)
    {
        term->blink = !term->blink;
        term->blink_at = now;
        if (!browsing)
        {
            vt->dirty |= UINT64_C(1) << vt->cursor.y;
            for (unsigned y = 0; y < vt->rows; ++y)
                for (unsigned x = 0; x < vt->cols; ++x)
                    if (vt->cells[y][x].style.attr & VT_BLINK)
                    {
                        vt->dirty |= UINT64_C(1) << y;
                        break;
                    }
        }
    }

    /* Live row zero appears below any history rows at the top of the viewport. */
    uint64_t dirty = 0;
    if (vt->viewport_dirty)
        dirty = UINT64_MAX;
    else if (vt->history_offset < VT_ROWS)
        dirty = vt->dirty << vt->history_offset;
    for (unsigned row = 0; row < VT_ROWS; ++row)
        if (dirty & (UINT64_C(1) << row))
            paint_row(term, row);
    vt->dirty = 0;
    vt->viewport_dirty = false;
}

static int start_shell(terminal_t *term)
{
    char path[DMTTY_MAX_PATH_LEN + 1];
    int result = Dmod_Ioctl(term->tty, dmtty_ioctl_cmd_get_pty_path, path);
    if (result != 0)
        return result;
    Dmod_StreamRedirection_t redirects[] = {
        {DMOD_STDIN, path}, {DMOD_STDOUT, path}, {DMOD_STDERR, path}, {DMOD_STDLOG, path}
    };
    Dmod_StreamRedirections_t streams = {redirects, sizeof(redirects) / sizeof(redirects[0])};
    char *args[] = {SHELL};
    result = Dmod_SpawnModule(SHELL, 1, args, &streams);
    if (result <= 0)
        return result ? result : -ENOSYS;
    term->pid = result;
    (void)libdmview_prop_set_string(term->claim, "status", SHELL);
    return 0;
}

static void close_session(terminal_t *term)
{
    keyboard(term, false);
    if (term->tty != NULL)
        Dmod_FileClose(term->tty);
    term->tty = NULL;
    if (term->pid > 0)
    {
        dmosi_process_t child = dmosi_process_find_by_id(term->pid);
        if (child != NULL)
        {
            if (dmosi_process_get_state(child) != DMOSI_PROCESS_STATE_TERMINATED &&
                dmosi_process_wait(child, 250) != 0)
                (void)dmosi_process_kill(child, -ECANCELED);
            if (dmosi_process_get_state(child) == DMOSI_PROCESS_STATE_TERMINATED)
                dmosi_process_destroy(child);
        }
        term->pid = 0;
    }
    term->stopped = true;
}

static void failure(terminal_t *term, const char *message, int result)
{
    char text[64];
    Dmod_SnPrintf(text, sizeof(text), "%s (%d)", message, result);
    (void)libdmview_prop_set_string(term->claim, "status", text);
    close_session(term);
}

static void tick(terminal_t *term)
{
    uint32_t now = dmosi_get_tick_count();
    if (term->tty != NULL)
    {
        uint8_t output[256];
        size_t count = 0;
        for (unsigned i = 0; i < 8; ++i)
        {
            count = Dmod_FileRead(output, 1, sizeof(output), term->tty);
            if (count == 0)
                break;
            for (size_t j = 0; j < count; ++j)
            {
                char reply[24];
                size_t size = vt100_feed(&term->vt, output[j], reply);
                if (size != 0)
                    append_input(term, reply, size);
            }
        }
        if (term->input_size != 0)
        {
            size_t written = Dmod_FileWrite(term->input, 1, term->input_size, term->tty);
            term->input_size -= written;
            memmove(term->input, term->input + written, term->input_size);
            if (term->input_size == 0 && term->input_full)
            {
                term->input_full = false;
                (void)libdmview_prop_set_string(term->claim, "status", SHELL);
            }
        }
        dmosi_process_t child = dmosi_process_find_by_id(term->pid);
        if (count == 0 && (child == NULL || dmosi_process_get_state(child) == DMOSI_PROCESS_STATE_TERMINATED))
        {
            (void)libdmview_prop_set_string(term->claim, "status", "Shell exited");
            close_session(term);
        }
    }
    paint(term, now);
}

static bool parse_scrollback(const char *text, unsigned *lines)
{
    if (text == NULL || text[0] == '\0')
        return false;
    unsigned number = 0;
    for (const char *c = text; *c != '\0'; ++c)
    {
        if (*c < '0' || *c > '9')
            return false;
        number = 10 * number + (unsigned)(*c - '0');
        if (number > MAX_SCROLLBACK_LINES)
            return false;
    }
    *lines = number;
    return true;
}

static const char *installed_view(char *path, size_t size)
{
    char executable[DMOD_MAX_FILE_PATH_LENGTH];
    if (Dmod_FindModuleFile("terminal", NULL, executable, sizeof(executable)))
    {
        char *name = strrchr(executable, '/');
        if (name != NULL && name - executable >= 4 && memcmp(name - 4, "/bin", 4) == 0)
        {
            name[-4] = '\0';
            int length = Dmod_SnPrintf(path, size, "%s/views/terminal/terminal.dmv", executable);
            if (length > 0 && (size_t)length < size && Dmod_FileAvailable(path))
                return path;
        }
    }
    return Dmod_FileAvailable(EXTERNAL_VIEW) ? EXTERNAL_VIEW : EMBEDDED_VIEW;
}

int main(int argc, char **argv)
{
    const char *display = NULL, *view = NULL, *scrollback = NULL;
    for (int i = 1; i < argc; ++i)
    {
        if (!strcmp(argv[i], "--display") && i + 1 < argc)
            display = argv[++i];
        else if (!strcmp(argv[i], "--view") && i + 1 < argc)
            view = argv[++i];
        else if (!strcmp(argv[i], "--scrollback-lines") && i + 1 < argc)
            scrollback = argv[++i];
        else
            return -EINVAL;
    }
    if (scrollback == NULL)
        scrollback = Dmod_GetEnv("TERMINAL_SCROLLBACK_LINES");
    unsigned history_lines = DEFAULT_SCROLLBACK_LINES;
    if (scrollback != NULL && !parse_scrollback(scrollback, &history_lines))
    {
        DMOD_LOG_ERROR("terminal: scrollback must be 0..%u lines\n", MAX_SCROLLBACK_LINES);
        return -EINVAL;
    }

    const char *separator = display != NULL ? strrchr(display, '/') : NULL;
    if (separator == NULL || separator == display || separator[1] == '\0')
    {
        DMOD_LOG_ERROR("terminal: launch from PhoneUI or pass --display <display/rent>\n");
        return -EINVAL;
    }
    char view_path[DMOD_MAX_FILE_PATH_LENGTH];
    if (view == NULL)
        view = installed_view(view_path, sizeof(view_path));
    terminal_t *term = Dmod_Malloc(sizeof(*term));
    if (term == NULL)
        return -ENOMEM;
    memset(term, 0, sizeof(*term));
    int result = libdmview_claim(display, view, &term->claim);
    if (result != 0)
    {
        Dmod_Free(term);
        return result;
    }
    uint16_t width, height;
    result = libdmview_rent_get_size(term->claim, &width, &height);
    if (result != 0)
    {
        (void)libdmview_release(term->claim);
        Dmod_Free(term);
        return result;
    }
    DMOD_LOG_INFO("terminal: using display rent %s (%ux%u)\n", display, (unsigned)width, (unsigned)height);
    vt100_init(&term->vt, TERMINAL_STANDARD_COLS, VT_ROWS);
    if (history_lines != 0)
    {
        vt_history_line_t *history = Dmod_Malloc(history_lines * sizeof(*history));
        if (history == NULL)
        {
            (void)libdmview_release(term->claim);
            Dmod_Free(term);
            return -ENOMEM;
        }
        vt100_set_history(&term->vt, history, history_lines);
    }
    term->blink = true;
    term->blink_at = dmosi_get_tick_count();
    char ptmx_path[DMTTY_MAX_PATH_LEN + 1];
    result = dmtty_get_ptmx_path(ptmx_path, sizeof(ptmx_path));
    if (result == 0)
    {
        term->tty = Dmod_FileOpen(ptmx_path, "r+");
        if (term->tty == NULL)
            result = -ENODEV;
    }
    resize(term, width, height);
    if (result != 0)
        failure(term, "Cannot open PTY", result);
    else if ((result = start_shell(term)) != 0)
        failure(term, "Cannot start dmell", result);
    else
        keyboard(term, true);
    libdmview_event_t event;
    while ((result = libdmview_wait_event(term->claim, &event, WAIT_MS)) == 0 || result == -ETIMEDOUT)
    {
        if (result == 0)
            event_received(term, &event);
        tick(term);
    }
    close_session(term);
    (void)libdmview_release(term->claim);
    if (term->vt.history != NULL)
        Dmod_Free(term->vt.history);
    Dmod_Free(term);
    return result == -ENOENT ? 0 : result;
}
