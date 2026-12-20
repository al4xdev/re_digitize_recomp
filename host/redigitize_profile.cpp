// Everything PortableKit has to be told about Digimon World Re:Digitize (the
// Japanese release, NPJH-50588). The framework reads the rest out of the
// game's own executable.
//
// The numbers here were read off the player's disc: the disc id and title from
// PSP_GAME/PARAM.SFO, the hashes from the files themselves, the tag from
// offset 0xD0 of EBOOT.BIN.

#include "app_paths.hpp"
#include "camera_driver.hpp"
#include "gameplay_mods.hpp"
#include "gpu/frame_interpolation.hpp"
#include "install/user_data.hpp"
#include "profile.hpp"
#include "strings.hpp"

#include "psprecomp/elf32.hpp"

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

namespace portablekit {
namespace {

// The executable names both folders itself. "ms0:PSP/SAVEDATA/%sINS/" is the
// install data (the numbered NNNNNNNN.BIN files and INSTALL.BIN that
// sceUtilityGamedataInstall* copies from the disc's INSDIR, about 330 MB of
// cache it can rebuild), so an export leaves it out. The save slots are
// "SaveData%02d" with a DATA.BIN, read and written through sceUtilitySavedata
// in the game's own folder.
constexpr SaveFolder kSaveFolders[] = {
    {"NPJH50588", "Game data", true},
    {"NPJH50588INS", "Install data", false},
};

constexpr TriggerProfile kTriggerProfiles[] = {
    {"unassigned", "Unassigned (L / R on bumpers only)", 0u, 0u},
};

constexpr gpu::interpolation::CutThresholds kInterpolationThresholds = [] {
    gpu::interpolation::CutThresholds t{};
    t.through = true;
    return t;
}();

constexpr std::uint64_t kCodeUnitHashes[] = {
#include "code_unit_hashes.inc"
};

// The English fan translation (Operation Decoded 1.1). Its EBOOT.BIN is the
// plain, already relocated executable of the same module: a few hundred
// instruction words differ from the Japanese one (layout constants, message
// ids and some new routines), so it runs the Japanese corpus and the 16 KiB
// units that differ run under the patch corpus or interpreter. Its text comes
// from the disc image (ARCV0.BIN), whether patched during setup or supplied on
// an already-patched ISO.
constexpr ProfileVariant kVariants[] = {
    {
        .key = "en-operation-decoded",
        .name = "English translation (Operation Decoded 1.1)",
        .executable_sha256 = "281076c9e88876c72874e80e34f19bb0fef54abf8b4573c650768814f52816e9",
        .shares_main_corpus = true,
        .accept_at_install = true,
        .pre_patched = true,
    },
};

constexpr DiscPatchDelta kSubDeltas[] = {
    {
        // Clean Japanese UMD dump (MD5 031400B3FEBB5C3B7CC5C83776C119F7).
        .patch_file = "031400B3FEBB5C3B7CC5C83776C119F7_sub.xdelta",
        .source_sha256 = "2e103d07039f961079a78fe5abd9af3135587b78e3e98fb526a425818be8afc9",
        .target_sha256 = "b5eb7bdbb668def7b37101ceef014ae761b2c5277941ec5267ef8f973e743c9a",
        .source_size_bytes = 1060044800ull,
        .target_size_bytes = 1044400128ull,
    },
    {
        // Clean Japanese PSN dump (MD5 512BA70738889081F262CBAFE5E49143).
        .patch_file = "512BA70738889081F262CBAFE5E49143_sub.xdelta",
        .source_sha256 = "9bdc77a0f999be9cfcf8039d8b9e5492380002efa544c14946d693c4bdd9a1b2",
        .target_sha256 = "d6ed6e557690a34c25d2956cae6eb1bbea66b0c964ef0bfe78e70fc8e89c46cf",
        .source_size_bytes = 1060044800ull,
        .target_size_bytes = 1044254720ull,
    },
};

constexpr DiscPatchDelta kDubDeltas[] = {
    {
        .patch_file = "031400B3FEBB5C3B7CC5C83776C119F7_dub.xdelta",
        .source_sha256 = "2e103d07039f961079a78fe5abd9af3135587b78e3e98fb526a425818be8afc9",
        .target_sha256 = "423fa452c9b425713977aec07b80d96be27c16052a452861e93e58caefca073f",
        .source_size_bytes = 1060044800ull,
        .target_size_bytes = 1044406272ull,
    },
    {
        .patch_file = "512BA70738889081F262CBAFE5E49143_dub.xdelta",
        .source_sha256 = "9bdc77a0f999be9cfcf8039d8b9e5492380002efa544c14946d693c4bdd9a1b2",
        .target_sha256 = "a6fefd53137313770a1fd9db4eb467298d7d5ced581de62b295dd687f54b1db3",
        .source_size_bytes = 1060044800ull,
        .target_size_bytes = 1044260864ull,
    },
};

constexpr DiscPatch kDiscPatches[] = {
    {
        .key = "sub",
        .name = "English (Japanese voices)",
        .description = "Operation Decoded 1.1 translation with original Japanese voices.",
        .deltas = kSubDeltas,
    },
    {
        .key = "dub",
        .name = "English (English voices)",
        .description = "Operation Decoded 1.1 translation with dubbed voices.",
        .deltas = kDubDeltas,
    },
};

void init_strings() {
    auto &store = redigitize::strings();
    store.clear();
    const char *lang_env = portablekit::env("LANG");
    std::vector<std::string> chain =
        (lang_env != nullptr && *lang_env != '\0') ? redigitize::parse_language_list(lang_env)
                                                   : std::vector<std::string>{"en", "ja"};
    if (chain.empty()) chain = {"en", "ja"};
    store.set_fallback_chain(chain);

    std::vector<std::filesystem::path> dirs;
    if (const char *dir_env = portablekit::env("STRINGS_DIR"); dir_env != nullptr && *dir_env != '\0')
        dirs.push_back(portablekit::install::path_from_utf8(dir_env));
    dirs.push_back(portablekit::install::user_data_directory() / "strings");
    if (const auto exe_dir = portablekit::executable_directory(); !exe_dir.empty())
        dirs.push_back(exe_dir / "strings");

    std::error_code ec;
    for (const auto &dir : dirs) {
        const auto aliases = dir / "aliases.json";
        if (std::filesystem::is_regular_file(aliases, ec)) store.load_aliases_file(aliases);
    }

    std::vector<std::pair<std::string, std::size_t>> loaded;
    for (const std::string &lang : chain) {
        for (const auto &dir : dirs) {
            const auto file = dir / (lang + ".json");
            if (std::filesystem::is_regular_file(file, ec)) {
                loaded.emplace_back(lang, store.load_language_file(lang, file));
                break;
            }
        }
    }

    if (!loaded.empty()) {
        std::cout << "[strings] loaded ";
        for (std::size_t i = 0; i < loaded.size(); ++i) {
            if (i > 0u) std::cout << ", ";
            std::cout << loaded[i].first << " (" << loaded[i].second << ")";
        }
        std::cout << "; fallback: ";
        for (std::size_t i = 0; i < chain.size(); ++i) {
            if (i > 0u) std::cout << " -> ";
            std::cout << chain[i];
        }
        if (store.alias_count() > 0u) std::cout << "; aliases: " << store.alias_count();
        std::cout << "\n";
    }
}

void patch_loaded_image(psprecomp::Runtime &runtime, const psprecomp::Elf32Image &) {
    init_strings();
    redigitize::install_camera_hooks(runtime);
    redigitize::install_gameplay_mods(runtime);
}

} // namespace

const GameProfile &game() {
    static const GameProfile profile{
        .app_name = "ReDigitizeNative",
        .project_name = "ReDigitize",
        .env_prefix = "REDIGITIZE",
        .data_organization = "ReDigitize",
        .data_application = "DigimonWorldReDigitize",

        .disc_id = "NPJH50588",
        .disc_id_display = "NPJH-50588",
        .game_title = "Digimon World Re:Digitize",
        .executable_path_on_disc = "PSP_GAME/SYSDIR/EBOOT.BIN",
        .param_sfo_path_on_disc = "PSP_GAME/PARAM.SFO",
        .release_name = "the Japanese release",
        // PSP_GAME/SYSDIR/EBOOT.BIN of the UMD release, and the executable
        // both the UMD (d8cb49e1...) and PSN (32835c79...) EBOOT.BINs decrypt
        // to under decryption_tag 0xD91613F0 (module name P10_EXE).
        .encrypted_executable_sha256 = "d8cb49e1c0d7d8acb9a540f71b84d73602805e80ba94f8a91d0beb2aab019c19",
        .executable_sha256 = "e96163460bf71fa7171d268d38ca768cc9836749d07de231e7855868eec698d5",
        // The "~PSP" header's tag at offset 0xD0, and the key the published
        // tag tables give for it. The header layout is the framework's.
        .decryption_tag = 0xD91613F0u,
        .decryption_key = {0xEB, 0xFF, 0x40, 0xD8, 0xB4, 0x1A, 0xE1, 0x66,
                           0x91, 0x3B, 0x8F, 0x64, 0xB6, 0xFC, 0xB7, 0x12},
        .variants = kVariants,
        .disc_patches = kDiscPatches,

        // The executable is a relocatable PRX (ELF type 0xFFA0) whose image
        // spans 0x37FC00 bytes with a 67,968-byte BSS, so at the default user
        // base it ends at 0x08B83C00 and runs in the 32 MiB of a PSP-1000. It
        // makes its first allocations (UserSbrk, a 0x1326680-byte heap) right
        // after the image.
        .load_base = psprecomp::kDefaultPspUserLoadBase,
        .guest_ram_bytes = 32u * 1024u * 1024u,
        .boot_path = "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN",
        // No code overlays: the one executable carries all of the game's code,
        // and the only modules it loads are library/psmf.prx and
        // library/libpsmfplayer.prx. Its data is in ARCV0.BIN.
        .overlay_slots = {},

        .save_game_name = "NPJH50588",
        .save_folders = kSaveFolders,

        .adhoc_product_code = "NPJH50588",

        .trigger_profiles = kTriggerProfiles,
        .trigger_profiles_note = "Unassigned: leaves LT and RT free so only LB and RB press L and R.",
        .patch_loaded_image = &patch_loaded_image,
        .camera = &redigitize::camera_driver(),
        .renderer_aspect_fill = true,
        .interpolation_thresholds = &kInterpolationThresholds,

        // The game's own frame is 3 vblanks long: the perf line reads
        // "game 20.0" at 100% speed in the menus and in the field alike. The
        // default of 2 assumes 30 frames a second, which is what frame
        // interpolation presents between.
        .frame_vblanks = 3,

        .code_unit_hashes = kCodeUnitHashes,
    };
    return profile;
}

} // namespace portablekit
