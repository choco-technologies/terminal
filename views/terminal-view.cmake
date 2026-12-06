# Keep the DMView layout and the emulator's grid on the same cell metrics.
set(TERMINAL_STANDARD_COLS 54)
set(TERMINAL_COMPACT_COLS 80)
set(TERMINAL_STANDARD_CELL_WIDTH 8)
set(TERMINAL_COMPACT_CELL_WIDTH 6)
set(TERMINAL_STANDARD_PADDING 8)
set(TERMINAL_VIEW_HEIGHT 800)
set(TERMINAL_ROW_HEIGHT 18)
set(TERMINAL_CONTENT_TOP 50)
set(TERMINAL_BG_GROUP_SIZE 6)
math(EXPR TERMINAL_RENDER_ROWS "(${TERMINAL_VIEW_HEIGHT} - ${TERMINAL_CONTENT_TOP}) / ${TERMINAL_ROW_HEIGHT}")

configure_file(src/terminal_layout.h.in terminal_layout.h @ONLY)

math(EXPR TERMINAL_STANDARD_WIDTH "${TERMINAL_STANDARD_COLS} * ${TERMINAL_STANDARD_CELL_WIDTH}")
math(EXPR TERMINAL_COMPACT_WIDTH "${TERMINAL_COMPACT_COLS} * ${TERMINAL_COMPACT_CELL_WIDTH}")
math(EXPR terminal_last_row "${TERMINAL_RENDER_ROWS} - 1")
math(EXPR terminal_last_group "(${TERMINAL_COMPACT_COLS} - 1) / ${TERMINAL_BG_GROUP_SIZE}")
math(EXPR terminal_fg_capacity "${TERMINAL_COMPACT_COLS} * 3 + 1")
math(EXPR terminal_ul_capacity "${TERMINAL_COMPACT_COLS} + 1")

# ANSI normal and bright colors, in SGR order. The view and the emulator
# share these values so extended colors can be mapped to the displayed palette.
set(ansi_colors
    080B0E D94C55 63BA78 D6B957 638FE0 BA75C9 55B8BC C2CBD0
    7B8A96 FF757E 8DE6A0 FFE281 97B8FF EF9BFC 8AEAF0 FFFFFF)
set(palette_entries "")
foreach(color IN LISTS ansi_colors)
    string(APPEND palette_entries "    0x${color}u,
")
endforeach()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/terminal_palette.h"
    "#include <stdint.h>

static const uint32_t ansi_palette[] = {
${palette_entries}};
")

set(terminal_colors 10161B ${ansi_colors} B6D2C3 FFFFFF)
set(TERMINAL_BACKGROUND "#10161B")
set(TERMINAL_PROPERTIES "")
set(TERMINAL_ROWS "")
set(TERMINAL_BACKGROUND_COLORS "")
foreach(color RANGE 1 18)
    string(APPEND TERMINAL_BACKGROUND_COLORS "        JEQ $bg_color, ${color}, .color_${color}\n")
endforeach()
string(APPEND TERMINAL_BACKGROUND_COLORS "        JMP .next\n")
foreach(color RANGE 1 18)
    list(GET terminal_colors ${color} rgb)
    string(APPEND TERMINAL_BACKGROUND_COLORS
        ".color_${color}:\n"
        "        RECT $bg_x, 0, $cell_width, ${TERMINAL_ROW_HEIGHT}, #${rgb}\n"
        "        JMP .next\n")
endforeach()

foreach(row RANGE 0 ${terminal_last_row})
    math(EXPR top "${row} * ${TERMINAL_ROW_HEIGHT}")
    string(APPEND TERMINAL_ROWS
        "        BOX @row${row}, 0, ${top}, ${TERMINAL_COMPACT_WIDTH}, ${TERMINAL_ROW_HEIGHT}, OPAQUE\n"
        "        FILL  ${TERMINAL_BACKGROUND}\n"
        "        CALL grid_geometry\n")
    # Each integer encodes six background colors in base 19.
    foreach(group RANGE 0 ${terminal_last_group})
        math(EXPR first_col "${group} * ${TERMINAL_BG_GROUP_SIZE}")
        string(APPEND TERMINAL_PROPERTIES ".prop $bg${row}_${group}, int, 0, \"bg${row}.${group}\"\n")
        string(APPEND TERMINAL_ROWS
            "        JEQ $bg${row}_${group}, 0, .skip_bg${row}_${group}\n"
            "        SET $bg_pack, $bg${row}_${group}\n"
            "        SET $bg_x, ${first_col}\n"
            "        CALL background_group\n"
            ".skip_bg${row}_${group}:\n")
    endforeach()
    foreach(layer RANGE 0 18)
        string(APPEND TERMINAL_PROPERTIES ".prop $fg${row}_${layer}, str[${terminal_fg_capacity}], \"\", \"fg${row}.${layer}\"\n")
    endforeach()
    string(APPEND TERMINAL_PROPERTIES ".prop $ul${row}, str[${terminal_ul_capacity}], \"\", \"ul${row}.0\"\n")
    string(APPEND TERMINAL_ROWS "        JNE $compact, 0, .compact_${row}\n")
    foreach(font mono compact_mono)
        if(font STREQUAL compact_mono)
            set(align MIDDLE)
            string(APPEND TERMINAL_ROWS ".compact_${row}:\n")
        else()
            set(align TOP)
        endif()
        foreach(layer RANGE 0 18)
            list(GET terminal_colors ${layer} color)
            string(APPEND TERMINAL_ROWS
                "        TEXT $line_left, 0, $line_width, ${TERMINAL_ROW_HEIGHT}, $fg${row}_${layer}, ${font}, #${color}, LEFT|${align}\n")
        endforeach()
        string(APPEND TERMINAL_ROWS
            "        TEXT $line_left, 0, $line_width, ${TERMINAL_ROW_HEIGHT}, $ul${row}, ${font}, #82CFAA, LEFT|${align}\n")
        if(font STREQUAL mono)
            string(APPEND TERMINAL_ROWS "        JMP .end_${row}\n")
        endif()
    endforeach()
    string(APPEND TERMINAL_ROWS ".end_${row}:\n        END\n")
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
        "        TEXT 0, 5, $key_width, 18, ${label}, mono, #E0F3E7, CENTER|TOP\n"
        "        END\n"
        "        ADD $key_x, $key_width\n")
    string(APPEND TERMINAL_KEY_HANDLERS
        "press_${id}:\n        EMIT \"${event}\", ${code}\n        RET\n")
endmacro()

terminal_key(kbd [["Kbd"]] keyboard 0 keyboard)
terminal_key(tab [["Tab"]] send 43 "")
terminal_key(ctrl [["Ctrl"]] ctrl 0 ctrl)
terminal_key(esc [["Esc"]] send 41 "")
terminal_key(left [["←"]] send 80 "")
terminal_key(up [["↑"]] send 82 "")
terminal_key(down [["↓"]] send 81 "")
terminal_key(right [["→"]] send 79 "")
terminal_key(columns [[$columns_label]] columns 0 compact)

set(terminal_views "${CMAKE_CURRENT_BINARY_DIR}/terminal-view")
configure_file(views/terminal.dmvs.in "${terminal_views}/terminal.dmvs" @ONLY)
configure_file(views/assets/DejaVuSansMono.ttf "${terminal_views}/DejaVuSansMono.ttf" COPYONLY)
configure_file(views/assets/DejaVuSansMono.ttf.ini "${terminal_views}/DejaVuSansMono.ttf.ini" COPYONLY)

set(DMOD_ASSETS_PATHS "${terminal_views}")
