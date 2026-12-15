add_library(library_commands STATIC library_commands.cpp)
target_include_directories(library_commands PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(library_commands PUBLIC preset_builder_core)

add_executable(mastertweak main.cpp)

target_link_libraries(mastertweak
    PRIVATE
        mastertweak_core
        library_commands
        cli11
)

if(MASTERTWEAK_STATIC)
    # The CLI has no Qt or ALSA deps, so a fully static binary is viable.
    # Only libc remains dynamic (glibc ABI is stable across distros).
    target_link_options(mastertweak PRIVATE -static)
endif()
