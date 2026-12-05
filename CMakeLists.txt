cmake_minimum_required(VERSION 3.20)

project(GraphicsTabletDriver
        VERSION 1.0.0
        DESCRIPTION "Pen tablet HID driver with a web configuration UI"
        LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Emit build/compile_commands.json so editors (VS Code C/C++, clangd) use the
# exact compiler, standard and include paths instead of guessing.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(GTD_BUILD_TOOLS "Build the helper tools in tools/" ON)
option(GTD_COPY_TO_BIN "Copy built binaries into bin/" ON)

# ---------------------------------------------------------------------------
# Layout
#   include/   public headers
#   src/       implementation
#   tools/     standalone diagnostic tools
#   web/       web UI sources, embedded into the executable
#   scripts/   build helpers
# ---------------------------------------------------------------------------
set(GTD_INCLUDE_DIR  "${CMAKE_CURRENT_SOURCE_DIR}/include")
set(GTD_WEB_DIR      "${CMAKE_CURRENT_SOURCE_DIR}/web")
set(GTD_GENERATED    "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(GTD_WEBUI_H      "${GTD_GENERATED}/webui.h")

# The web UI (index.html / style.css / app.js) is compiled into the binary so
# the driver stays a single self-contained executable.
find_program(GTD_PWSH NAMES pwsh powershell)
if(NOT GTD_PWSH)
    message(FATAL_ERROR "PowerShell is required to embed the web UI (scripts/embed.ps1).")
endif()

add_custom_command(
    OUTPUT  "${GTD_WEBUI_H}"
    COMMAND "${GTD_PWSH}" -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed.ps1"
            -WebDir "${GTD_WEB_DIR}" -OutFile "${GTD_WEBUI_H}"
    DEPENDS "${GTD_WEB_DIR}/index.html" "${GTD_WEB_DIR}/style.css" "${GTD_WEB_DIR}/i18n.js"
            "${GTD_WEB_DIR}/app.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed.ps1"
    COMMENT "Embedding web UI into generated/webui.h"
    VERBATIM)

# ---------------------------------------------------------------------------
# Driver
# ---------------------------------------------------------------------------
add_executable(gtd
    src/main.cpp
    src/common.cpp
    src/json.cpp
    src/config.cpp
    src/tablet.cpp
    src/inject.cpp
    src/driver.cpp
    src/web.cpp
    "${GTD_WEBUI_H}")

set_source_files_properties("${GTD_WEBUI_H}" PROPERTIES HEADER_FILE_ONLY TRUE)

target_include_directories(gtd PRIVATE "${GTD_INCLUDE_DIR}" "${GTD_GENERATED}")

target_compile_definitions(gtd PRIVATE
    UNICODE
    _UNICODE
    _CRT_SECURE_NO_WARNINGS
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
    WIN32_LEAN_AND_MEAN
    NOMINMAX)

target_link_libraries(gtd PRIVATE
    user32 gdi32 advapi32 shell32 ole32 hid setupapi ws2_32)

if(MSVC)
    target_compile_options(gtd PRIVATE /W3 /utf-8 /permissive-)
    target_link_options(gtd PRIVATE /SUBSYSTEM:CONSOLE)
else()
    target_compile_options(gtd PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-unused-function)
    if(MINGW)
        # keep the executable self-contained (no libstdc++/libgcc DLLs needed)
        target_link_options(gtd PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
endif()

if(GTD_COPY_TO_BIN)
    add_custom_command(TARGET gtd POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/bin"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:gtd>" "${CMAKE_CURRENT_SOURCE_DIR}/bin/gtd.exe"
        COMMENT "Copying gtd.exe to bin/"
        VERBATIM)
endif()

install(TARGETS gtd RUNTIME DESTINATION .)

# ---------------------------------------------------------------------------
# Diagnostic tools
#   hidprobe       lists HID collections and dumps what each one emits
#   penscope       shows what a Windows Ink (WM_POINTER) app receives
#   rawinputprobe  logs raw input (mouse/keyboard/HID) with device names
# ---------------------------------------------------------------------------
if(GTD_BUILD_TOOLS)
    foreach(tool hidprobe penscope rawinputprobe)
        add_executable(${tool} "tools/${tool}.cpp")
        target_compile_definitions(${tool} PRIVATE _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN NOMINMAX)
    endforeach()

    target_link_libraries(hidprobe      PRIVATE hid setupapi)
    target_link_libraries(penscope      PRIVATE user32 gdi32)
    target_link_libraries(rawinputprobe PRIVATE hid user32)

    if(GTD_COPY_TO_BIN)
        foreach(tool hidprobe penscope rawinputprobe)
            add_custom_command(TARGET ${tool} POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/bin"
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                        "$<TARGET_FILE:${tool}>" "${CMAKE_CURRENT_SOURCE_DIR}/bin/${tool}.exe"
                COMMENT "Copying ${tool}.exe to bin/"
                VERBATIM)
        endforeach()
    endif()

    install(TARGETS hidprobe penscope rawinputprobe RUNTIME DESTINATION .)
endif()
