# Each screen row shares one set of monospaced text layers. A property is large
# enough to hold even a full line of three-byte DEC graphics characters.
set(TERMINAL_PROPERTIES "")
set(TERMINAL_ROWS "")
set(terminal_colors "#B6D2C3" "#FFFFFF" "#B6D2C3" "#10161B" "#82CFAA")
foreach(row RANGE 0 31)
    math(EXPR top "50 + ${row} * 18")
    foreach(layer RANGE 0 4)
        list(GET terminal_colors ${layer} color)
        string(APPEND TERMINAL_PROPERTIES ".prop $r${row}_${layer}, str[163], \"\", \"r${row}.${layer}\"\n")
        string(APPEND TERMINAL_ROWS
            "        TEXT 8, ${top}, 432, 18, $r${row}_${layer}, mono, ${color}, LEFT|TOP\n")
    endforeach()
endforeach()

set(TERMINAL_KEYS "")
set(TERMINAL_KEY_HANDLERS "")
macro(terminal_key id label event code toggle)
    string(APPEND TERMINAL_KEYS
        "        BOX @${id}, $key_x, 20, $key_width, 28\n"
        "        ON CLICK, press_${id}\n"
        "        JNE $box.pressed, 0, .on_${id}\n")
    if(NOT "${toggle}" STREQUAL "")
        string(APPEND TERMINAL_KEYS "        JNE $${toggle}, 0, .on_${id}\n")
    endif()
    string(APPEND TERMINAL_KEYS
        "        RECT 0, 0, $key_width, 28, #20302B\n"
        "        JMP .label_${id}\n"
        ".on_${id}:\n"
        "        RECT 0, 0, $key_width, 28, #406F58\n"
        ".label_${id}:\n"
        "        TEXT 0, 5, $key_width, 18, \"${label}\", mono, #E0F3E7, CENTER|TOP\n"
        "        END\n"
        "        ADD $key_x, $key_width\n")
    string(APPEND TERMINAL_KEY_HANDLERS
        "press_${id}:\n        EMIT \"${event}\", ${code}\n        RET\n")
endmacro()

terminal_key(kbd "Kbd" keyboard 0 keyboard)
terminal_key(tab "Tab" send 43 "")
terminal_key(ctrl "Ctrl" ctrl 0 ctrl)
terminal_key(esc "Esc" send 41 "")
terminal_key(left "←" send 80 "")
terminal_key(up "↑" send 82 "")
terminal_key(down "↓" send 81 "")
terminal_key(right "→" send 79 "")

set(terminal_views "${CMAKE_CURRENT_BINARY_DIR}/terminal-view")
configure_file(views/terminal.dmvs.in "${terminal_views}/terminal.dmvs" @ONLY)
configure_file(views/assets/DejaVuSansMono.ttf "${terminal_views}/DejaVuSansMono.ttf" COPYONLY)
configure_file(views/assets/DejaVuSansMono.ttf.ini "${terminal_views}/DejaVuSansMono.ttf.ini" COPYONLY)
set(DMOD_ASSETS_PATHS "${terminal_views}")
