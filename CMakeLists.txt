cmake_minimum_required(VERSION 3.16)
project(SWQ_RQDF_LOG VERSION 2.10.0 LANGUAGES C CXX)

# ─── C Standard ───────────────────────────────────────────────────────────────
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# ─── C++ Standard (for chart module with GDI+) ───────────────────────────────
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ─── Output directories ──────────────────────────────────────────────────────
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/bin)

# ─── Platform check ──────────────────────────────────────────────────────────
if(NOT WIN32)
    message(FATAL_ERROR "This project targets Windows only (Win32 API).")
endif()

# ─── Compiler flags ──────────────────────────────────────────────────────────
if(MSVC)
    add_compile_options(/W4 /WX- /utf-8 /D_CRT_SECURE_NO_WARNINGS)
    add_compile_options(/wd4100)  # unreferenced formal parameter (common in WndProc)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
elseif(CMAKE_C_COMPILER_ID STREQUAL "GNU" OR CMAKE_C_COMPILER_ID STREQUAL "Clang")
    add_compile_options(-Wall -Wextra -Wpedantic -Wno-unused-parameter)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
    # Static link C/C++ runtime so exe runs without MinGW DLLs
    add_link_options(-static -static-libgcc -static-libstdc++)
endif()

# ─── SQLite3 amalgamation source (downloaded on first configure) ─────────────
# lib/sqlite3.c (about 9 MB) is not stored in this repository. If it is missing,
# fetch the official SQLite 3.51.3 amalgamation and verify its checksum.
# (lib/sqlite3.h is committed and matches this version.)
set(SQLITE_AMALGAMATION_URL "https://www.sqlite.org/2026/sqlite-amalgamation-3510300.zip")
set(SQLITE_AMALGAMATION_SHA256 "acb1e6f5d832484bf6d32b681e858c38add8b2acdfd42ac5df24b8afb46552b4")
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/lib/sqlite3.c")
    set(_sqlite_zip "${CMAKE_BINARY_DIR}/sqlite-amalgamation-3510300.zip")
    message(STATUS "lib/sqlite3.c not found - downloading SQLite 3.51.3 amalgamation")
    file(DOWNLOAD "${SQLITE_AMALGAMATION_URL}" "${_sqlite_zip}"
         EXPECTED_HASH SHA256=${SQLITE_AMALGAMATION_SHA256}
         SHOW_PROGRESS STATUS _sqlite_dl)
    list(GET _sqlite_dl 0 _sqlite_dl_rc)
    if(NOT _sqlite_dl_rc EQUAL 0)
        message(FATAL_ERROR "Could not download SQLite amalgamation (${_sqlite_dl}). "
            "Download ${SQLITE_AMALGAMATION_URL}, extract sqlite3.c into lib/ and re-run CMake.")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E tar xf "${_sqlite_zip}"
                    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
    file(COPY "${CMAKE_BINARY_DIR}/sqlite-amalgamation-3510300/sqlite3.c"
         DESTINATION "${CMAKE_CURRENT_SOURCE_DIR}/lib")
endif()

# ─── Application icon (stored as base64 text, decoded on first configure) ────
# On Windows, certutil -decode is used. On Linux/macOS (e.g. a MinGW cross
# build), base64 -d is used instead.
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/app.ico")
    message(STATUS "src/app.ico not found - decoding src/app.ico.b64")
    set(_ico_rc 1)
    if(WIN32)
        execute_process(
            COMMAND certutil -f -decode "${CMAKE_CURRENT_SOURCE_DIR}/src/app.ico.b64"
                                        "${CMAKE_CURRENT_SOURCE_DIR}/src/app.ico"
            RESULT_VARIABLE _ico_rc OUTPUT_QUIET ERROR_QUIET)
    endif()
    if(NOT _ico_rc EQUAL 0 OR NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/app.ico")
        # Fallback for Unix hosts (and a second try if certutil is missing).
        find_program(_BASE64_TOOL NAMES base64)
        if(_BASE64_TOOL)
            execute_process(
                COMMAND ${_BASE64_TOOL} -d "${CMAKE_CURRENT_SOURCE_DIR}/src/app.ico.b64"
                OUTPUT_FILE "${CMAKE_CURRENT_SOURCE_DIR}/src/app.ico"
                RESULT_VARIABLE _ico_rc)
        endif()
    endif()
    if(NOT _ico_rc EQUAL 0 OR NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/app.ico")
        message(FATAL_ERROR "Could not decode src/app.ico.b64. On Windows run: "
            "certutil -decode src\\app.ico.b64 src\\app.ico  "
            "On Linux/macOS run: base64 -d src/app.ico.b64 > src/app.ico  "
            "(or place any 32x32 .ico at src/app.ico)")
    endif()
endif()

# ─── SQLite3 amalgamation (statically compiled) ──────────────────────────────
add_library(sqlite3 STATIC
    lib/sqlite3.c
)
target_include_directories(sqlite3 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/lib)
target_compile_definitions(sqlite3 PRIVATE
    SQLITE_THREADSAFE=1
    SQLITE_ENABLE_FTS5
    SQLITE_ENABLE_JSON1
    SQLITE_ENABLE_COLUMN_METADATA
    SQLITE_DQS=0
)
if(MSVC)
    target_compile_options(sqlite3 PRIVATE /W0)
else()
    target_compile_options(sqlite3 PRIVATE -w)
endif()

# ─── cJSON library ────────────────────────────────────────────────────────────
add_library(cjson STATIC
    lib/cJSON.c
)
target_include_directories(cjson PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/lib)
if(MSVC)
    target_compile_options(cjson PRIVATE /W0)
else()
    target_compile_options(cjson PRIVATE -w)
endif()

# ─── Main application ────────────────────────────────────────────────────────
add_executable(SWQ_RQDF_LOG WIN32
    src/main.c
    src/constants.c
    src/database.c
    src/gui.c
    src/chart.cpp
    src/functions.c
    src/settings.c
    src/utils.c
)

target_include_directories(SWQ_RQDF_LOG PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/lib
)

target_link_libraries(SWQ_RQDF_LOG PRIVATE
    sqlite3
    cjson
    comctl32      # Common controls (Tab, ListView, DateTimePicker)
    comdlg32      # Common dialogs (Open/Save file, Print)
    shell32       # ShellExecute for opening attachments
    shlwapi       # Path utility functions
    gdi32         # GDI drawing
    user32        # Window management
    kernel32      # Threads, file I/O, memory
    advapi32      # CryptoAPI for password hashing
    dwmapi        # DWM for dark title bar
    uxtheme       # Scrollbars and menu follow the chosen theme
    gdiplus       # GDI+ for modern anti-aliased chart rendering
    msimg32       # AlphaBlend for chart fade-in animation
    ole32         # COM initialization for GDI+
)

# ─── Manifest for common controls v6 + DPI awareness ─────────────────────────
if(MSVC)
    set_target_properties(SWQ_RQDF_LOG PROPERTIES
        LINK_FLAGS "/MANIFEST:EMBED /MANIFESTINPUT:\"${CMAKE_CURRENT_SOURCE_DIR}/src/app.manifest\""
    )
else()
    # MinGW: embed manifest via resource file
    target_sources(SWQ_RQDF_LOG PRIVATE src/app.rc)
endif()

# ─── SerialCodes unit tests (console) ────────────────────────────────────────
add_executable(test_serial_codes
    tests/test_serial_codes.c
    src/database.c
    src/utils.c
    src/constants.c
)
target_include_directories(test_serial_codes PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/lib
)
target_link_libraries(test_serial_codes PRIVATE
    sqlite3
    cjson
    advapi32
    comdlg32
    comctl32
    shlwapi
)
set_target_properties(test_serial_codes PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/bin
    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/bin
)

# ─── Install ──────────────────────────────────────────────────────────────────
install(TARGETS SWQ_RQDF_LOG RUNTIME DESTINATION bin)
