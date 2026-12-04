# (the test is not an application: it has no view and no icon)
set(DMOD_ASSETS_PATHS       "")
set(DMOD_ICON_PATH          "")
unset(DMOD_DMR_PATH)

set(DMOD_MODULE_NAME        test_terminal)
set(DMOD_MODULE_VERSION     ${PROJECT_VERSION})
set(DMOD_AUTHOR_NAME        "Patryk Kubiak")
set(DMOD_STACK_SIZE         4096)
set(DMOD_PRIORITY           0)

dmod_add_test(${DMOD_MODULE_NAME} ${DMOD_MODULE_VERSION}
    terminal_test.c
    ../src/vt100.c
)
target_include_directories(test_terminal PRIVATE ../src "${PROJECT_BINARY_DIR}")

# These tests only need the DMOD loader and the module under test.
find_program(DMOD_LOADER_EXECUTABLE dmod_loader HINTS ${DMOD_TOOLS_BIN_DIR} PATHS ENV PATH)
if(DMOD_LOADER_EXECUTABLE)
    add_test(NAME test_terminal
        COMMAND "${DMOD_LOADER_EXECUTABLE}" "${DMOD_DMF_DIR}/test_terminal.dmf")
endif()
