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
    SOURCES host/redigitize_profile.cpp host/strings.cpp host/camera_driver.cpp host/gameplay_mods.cpp host/anime_mode.cpp host/anime_overlay.cpp)

enable_testing()

add_executable(redigitize_strings_tests
    tests/strings_tests.cpp
    host/strings.cpp)
target_compile_features(redigitize_strings_tests PRIVATE cxx_std_20)
target_include_directories(redigitize_strings_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/host")
set_target_properties(redigitize_strings_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
add_test(NAME redigitize_strings_tests COMMAND redigitize_strings_tests)

add_executable(redigitize_anime_mode_tests
    tests/anime_mode_tests.cpp
    host/anime_mode.cpp)
target_compile_features(redigitize_anime_mode_tests PRIVATE cxx_std_20)
target_include_directories(redigitize_anime_mode_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/host")
set_target_properties(redigitize_anime_mode_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
add_test(NAME redigitize_anime_mode_tests COMMAND redigitize_anime_mode_tests)

add_custom_command(TARGET ReDigitizeNative POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:ReDigitizeNative>/patches"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/operation-decoded/data/031400B3FEBB5C3B7CC5C83776C119F7_sub.xdelta"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/operation-decoded/data/031400B3FEBB5C3B7CC5C83776C119F7_dub.xdelta"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/operation-decoded/license.txt"
        "$<TARGET_FILE_DIR:ReDigitizeNative>/patches"
    COMMENT "Copying translation patches")
