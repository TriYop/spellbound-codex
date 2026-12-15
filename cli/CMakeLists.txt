add_library(library_commands STATIC library_commands.cpp)
target_include_directories(library_commands PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(library_commands PUBLIC preset_builder_core)

# The whole command-line application, so tests can drive it without a process.
add_library(cli_app STATIC cli_app.cpp)
target_include_directories(cli_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(cli_app PUBLIC mastertweak_core library_commands cli11)

add_executable(mastertweak main.cpp)
target_link_libraries(mastertweak PRIVATE cli_app)

if(MASTERTWEAK_STATIC)
    # The CLI links preset_builder_core (SQLite3, TagLib) on top of
    # mastertweak_core and has no Qt or ALSA deps. Fully static needs the .a of
    # sqlite3 (libsqlite3-dev) and TagLib (fetched by the root CMakeLists).
    # Verified on Linux: links fully static; the only linker warning is
    # sqlite3's dlopen (extension loading), which this app never uses.
    # Only libc remains dynamic (glibc ABI is stable across distros).
    target_link_options(mastertweak PRIVATE -static)
endif()
