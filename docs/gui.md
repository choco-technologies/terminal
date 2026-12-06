# PhoneUI integration

The graphical launcher passes Terminal the name of its rent using
`--display`. The app claims that rent with `libdmview_claim()`, requests
text input and uses the rent's size for the grid. The view and the model
are independent of any specific on-screen keyboard.

The view defines `status`, `keyboard`, `ctrl` and `history` along with the text and background layers per row.
The native view is generated from `views/terminal.dmvs.in` by CMake. The
layers draw normal and bold text, reverse background and foreground, and
underline at the same fixed-width coordinates. The VT100 model tracks the
cursor and recognizes control sequences independently of presentation.

The toolbar emits `keyboard`, `ctrl` and `send` events. `send` carries a USB
HID usage, the same namespace as the focused claim's `key` event. The
`char` and `mods` events carry translated Unicode characters and modifier
state. Keyboard visibility is decided by PhoneUI. Terminal sends only the
request and reacts to `rent.size`. The text area emits `scroll.begin`
and `scroll.drag` with the signed vertical motion in pixels. Terminal
converts this motion to rows in the history and renders that viewport.
When the rent grows, saved rows can move back into the live grid above
the cursor.

The PTY uses an ordinary dmtty slave for the shell. The master never reads
the system console and only sees bytes from its own session.
