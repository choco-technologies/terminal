# Terminal for dmodOS

Terminal opens a local `dmell` session on its own pseudoterminal. PhoneUI
discovers it by its launcher icon and passes it a display rent. Terminal opens
the `ptmx` path announced by devfs, obtains the slave path through an ioctl and
connects dmell's input, output, errors and logs to that path. Terminal reads and writes the master
handle and sets the grid size through an ioctl.

## Keys

Type via PhoneUI's on-screen keyboard or a physical keyboard. **Kbd** toggles
the on-screen keyboard. **Tab** sends completion, and the arrows send cursor
sequences. Tap **Ctrl** and then one character to send a control byte, or use
the physical Ctrl key. Applications running in the TTY interpret those
control bytes. PhoneUI owns the physical Escape key as its back shortcut.
The **Esc** button sends Escape to the terminal session. Tap the **54** or
**80** button to switch between the standard and compact grids. On Elecrow
both modes reach the indicated width. Narrower displays use the number of
columns that fit. New sessions start in standard mode.

## Scrollback

Drag the terminal text down to see older output and up to return to the
current screen. Typing also returns to live output. Hiding the on-screen
keyboard enlarges the grid and brings earlier lines back into view.

Terminal keeps 128 history lines per session by default. To change the limit
for the launcher, set `TERMINAL_SCROLLBACK_LINES` in PhoneUI's environment.
The `--scrollback-lines N` option overrides it for a manual launch. The
range is 0–1024 lines, and 0 disables history. History is kept in memory
and preserves the colors of the saved lines.

## Build and install

Use the `dmtty` package with the PTY API (1.5 or later) and firmware that
initializes `dmtty` and includes `dmell`. During development, pass
`-DDMOD_DMM_URL=/path/to/modules.dmm` with a manifest that includes the
locally built `dmtty` package for the selected architecture.

```sh
cmake -S . -B build -DDMOD_TOOLS_NAME=arch/xtensa/esp32s3
cmake --build build
```

Include the `terminal` package in the dmod-boot external module list. It
installs the executable, launcher icon, view and monospace font. PhoneUI
launches it with `--display <display/rent>`. A valid rent is required. The
optional `--view <path>` selects the view shown within that rent. Closing
it hangs up the TTY and disposes of the shell.

## Emulation

The emulator handles VT100 cursor movement and save/restore, erase, scroll
regions and origin mode, tabs, wrapping, DEC line graphics and character sets,
bold, underline, blink, reverse video, numeric keypad and cursor modes,
device attributes and cursor/status reports. The character grid resizes with
the PhoneUI rent. The font includes printable ASCII, Latin characters and
DEC line graphics.

ANSI SGR supports the 16 standard foreground and background colors, including
the bright variants. Indexed and RGB color sequences are mapped to the
nearest color in that palette. Erased cells keep the active background.

The first version uses a fixed-size glyph font. DEC double-width and
double-height line commands reserve two cells per glyph with regular-height
text.

Run native tests with `ctest --test-dir build --output-on-failure` after
configuring the x86-64 build.
