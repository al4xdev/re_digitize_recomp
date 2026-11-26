cmake_minimum_required(VERSION 3.20)
project(ReDigitize VERSION 0.1.0 LANGUAGES CXX)

# PortableKit brings the recompiler, the runtime and the system layer, and
# defines portablekit_add_game(). The submodule tracks the zexk fork's "mgs"
# branch.
add_subdirectory(portablekit)

# Everything this game needs that the framework lacks, as an HLE extension
# module (portablekit/docs/HLE_EXTENSIONS.md); it must be added before the game.
add_subdirectory(hle/redigitize)

portablekit_add_game(ReDigitizeNative
    PROFILE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
    SOURCES host/redigitize_profile.cpp)
