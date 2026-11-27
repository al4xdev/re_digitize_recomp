# HLE extension module for Digimon World Re:Digitize (docs/HLE_EXTENSIONS.md in
# PortableKit). Everything the framework does not implement for this game lives
# here, so the portablekit/ submodule stays untouched.
portablekit_add_hle_extension(redigitize
    TITLE "Re:Digitize HLE"
    VERSION "0.1"
    LICENSE "MIT"
    SOURCES
        module.cpp
        system_fillins.cpp
        savedata_secure.cpp
        gamedata_install.cpp
        psmf_player.cpp
        pad_script.cpp
    # The save store's headers reach past the stable interface (host/ is already
    # on the path); tiny_aes is one of their includes.
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/../../portablekit/third_party")
