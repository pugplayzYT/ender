cmake_minimum_required(VERSION 3.18)
project(Ender VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ENDER_BUILD_TESTS "Build core unit tests" ON)

# --- Static vendored zlib (1.3.1 core in-memory deflate/inflate/gzip) ---
add_library(ender_zlib STATIC
    third_party/zlib/adler32.c
    third_party/zlib/compress.c
    third_party/zlib/crc32.c
    third_party/zlib/deflate.c
    third_party/zlib/infback.c
    third_party/zlib/inffast.c
    third_party/zlib/inflate.c
    third_party/zlib/inftrees.c
    third_party/zlib/trees.c
    third_party/zlib/uncompr.c
    third_party/zlib/zutil.c
)
target_include_directories(ender_zlib PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/third_party/zlib")
if(MSVC)
    target_compile_definitions(ender_zlib PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE)
    target_compile_options(ender_zlib PRIVATE /W0)
else()
    target_compile_options(ender_zlib PRIVATE -w)
endif()

# --- Core NBT / Anvil / World / Tweaker library ---
add_library(ender_core STATIC
    src/core/compression.cpp
    src/core/nbt.cpp
    src/core/anvil.cpp
    src/core/world.cpp
    src/core/tweaker.cpp
)
target_include_directories(ender_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(ender_core PUBLIC ender_zlib)
if(MSVC)
    target_compile_definitions(ender_core PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(ender_core PRIVATE /W4 /utf-8)
else()
    target_compile_options(ender_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# --- Standalone Win32 GUI Application ---
if(WIN32)
    add_executable(Ender WIN32
        src/ui/main.cpp
        src/ui/main_window.cpp
        src/ui/app.rc
    )
    target_include_directories(Ender PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(Ender PRIVATE
        UNICODE
        _UNICODE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _CRT_SECURE_NO_WARNINGS
    )
    target_link_libraries(Ender PRIVATE
        ender_core
        comctl32
        ole32
        uuid
        shell32
        comdlg32
        gdi32
        user32
    )

    if(MSVC)
        # Static CRT for single-file portable .exe; app.rc embeds the application manifest
        set_property(TARGET ender_zlib PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
        set_property(TARGET ender_core PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
        set_property(TARGET Ender      PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
        target_compile_options(Ender PRIVATE /W4 /utf-8)
        target_link_options(Ender PRIVATE /MANIFEST:NO)
    elseif(MINGW)
        target_compile_options(Ender PRIVATE -Wall -Wextra -municode)
        target_link_options(Ender PRIVATE -municode -static -static-libgcc -static-libstdc++)
    endif()
endif()

# --- Core Unit Tests ---
if(ENDER_BUILD_TESTS)
    enable_testing()
    add_executable(ender_tests tests/test_core.cpp)
    target_link_libraries(ender_tests PRIVATE ender_core)
    if(MSVC)
        set_property(TARGET ender_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
        target_compile_options(ender_tests PRIVATE /W4 /utf-8)
    elseif(MINGW)
        target_link_options(ender_tests PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
    add_test(NAME ender_core_tests COMMAND ender_tests)
endif()
