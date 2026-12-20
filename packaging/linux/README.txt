ReDigitizeNative for Linux (x86-64)
===================================

A native port of Digimon World Re:Digitize for the PSP, built on PortableKit.
ReDigitizeNative does not include any game assets or original game files. You
must provide your own legally obtained copy of the Japanese release
(NPJH-50588, UMD or PSN) or an Operation Decoded v1.1 patched .iso disc image.

Start it with:

    ./redigitize-native

The first start asks for your disc image, optionally applies the Operation
Decoded English patch, and prepares the game in ~/.local/share/ReDigitizeNative.
Saves are kept in the same directory under ms0/PSP/SAVEDATA.

    ./redigitize-native --install /path/to/image.iso   set up from a terminal
    ./redigitize-native --help                         all options

Needs: an x86-64 Linux with a recent glibc, a Vulkan driver, and Wayland or X11.
Third-party software and its licenses: licenses/THIRD_PARTY_NOTICES.md
