// sceUtilitySavedata modes 13-21, the "data" family: MAKEDATA, READDATA,
// WRITEDATA, ERASE and DELETEDATA, each with a SECURE form that takes the
// game's key. A game uses them to read and write one file of its save without
// the dialog's list. PortableKit implements the dialog modes and answers every
// other mode with a parameter error; this module adds these and passes
// everything else on unchanged.
//
// What is measured and what is not:
//   * READDATASECURE (15) is what Re:Digitize sends first: its start-up looks
//     for save slot 0 with it. Its request layout was read off the game's own
//     parameter block (size 0x600, key at +0x5DC).
//   * The result codes are the console's, as three independent public
//     implementations agree on them (see MISSING.md).
//   * The write-side modes follow the same shape but nothing has called them
//     yet, so they are unverified until the game does.
//
// The files are the framework's own save store, so a save written here is a
// PSP-layout folder (PARAM.SFO + data file) the menu's import and export
// already handle.

#include "registrations.hpp"

#include "crypto_keys.hpp"
#include "hle/utility_dialog.hpp"
#include "save_data/savedata_store.hpp"
#include "save_data/save_transfer.hpp"
#include "save_data/savedata_crypto.hpp"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <string>

namespace redigitize {
namespace {

namespace ext = portablekit::hle_extension;
namespace sd = portablekit::savedata;

// SceUtilitySavedataParam after the common header; the same layout the
// framework reads (host/hle/hle_savedata.cpp).
constexpr std::uint32_t kSizeField = 0x00u;
constexpr std::uint32_t kResultField = 0x1Cu;
constexpr std::uint32_t kModeField = 0x30u;
constexpr std::uint32_t kGameNameField = 0x3Cu;   // char[13]
constexpr std::uint32_t kSaveNameField = 0x4Cu;   // char[20]
constexpr std::uint32_t kFileNameField = 0x64u;   // char[13]
constexpr std::uint32_t kDataBufField = 0x74u;
constexpr std::uint32_t kDataBufSizeField = 0x78u;
constexpr std::uint32_t kDataSizeField = 0x7Cu;
constexpr std::uint32_t kTitleField = 0x80u;          // char[128]
constexpr std::uint32_t kSavedataTitleField = 0x100u; // char[128]
constexpr std::uint32_t kDetailField = 0x180u;        // char[1024]
constexpr std::uint32_t kParentalLevelField = 0x580u;
constexpr std::uint32_t kKeyField = 0x5DCu;           // char[16]
constexpr std::uint32_t kSizeWithKey = 0x5ECu;        // a block larger than this carries the key

enum Mode : std::uint32_t {
    kMakeDataSecure = 13,
    kMakeData = 14,
    kReadDataSecure = 15,
    kReadData = 16,
    kWriteDataSecure = 17,
    kWriteData = 18,
    kEraseSecure = 19,
    kErase = 20,
    kDeleteData = 21,
};

const char *mode_name(std::uint32_t mode) {
    static const char *const names[] = {"MAKEDATASECURE", "MAKEDATA", "READDATASECURE", "READDATA",
                                        "WRITEDATASECURE", "WRITEDATA", "ERASESECURE", "ERASE", "DELETEDATA"};
    return names[mode - kMakeDataSecure];
}

bool handles(std::uint32_t mode) { return mode >= kMakeDataSecure && mode <= kDeleteData; }
bool is_secure(std::uint32_t mode) {
    return mode == kMakeDataSecure || mode == kReadDataSecure || mode == kWriteDataSecure || mode == kEraseSecure;
}

namespace code {
constexpr std::uint32_t kOk = 0u;
constexpr std::uint32_t kAccessError = 0x80110325u;
constexpr std::uint32_t kDataBroken = 0x80110326u;
constexpr std::uint32_t kNoData = 0x80110327u;      // there is no such save folder
constexpr std::uint32_t kBadParams = 0x80110328u;
constexpr std::uint32_t kFileNotFound = 0x80110329u; // the folder exists, the file does not
} // namespace code

// The lifecycle of a request this module answered. The framework's own dialog
// stays idle meanwhile, so status calls go to whichever one is active.
portablekit::DialogLifecycle &dialog() {
    static portablekit::DialogLifecycle lifecycle;
    return lifecycle;
}

bool trace() {
    static const bool enabled = ext::env("TRACE_SAVEDATA") != nullptr;
    return enabled;
}

sd::SaveFiles files_for(const ext::GuestMemory &memory, std::uint32_t params, std::uint32_t mode) {
    sd::SaveFiles files;
    files.game_name = ext::read_cstring(memory, params + kGameNameField, 13u);
    std::string save = ext::read_cstring(memory, params + kSaveNameField, 20u);
    files.save_name = save == "<>" ? std::string{} : save;
    files.file_name = ext::read_cstring(memory, params + kFileNameField, 13u);
    if (is_secure(mode) && memory.load32(params + kSizeField) > kSizeWithKey) {
        sd::Block key{};
        for (std::uint32_t i = 0; i < key.size(); ++i) key[i] = memory.load8(params + kKeyField + i);
        if (!sd::is_zero(key)) {
            // Without the console's keys the save is kept in the clear, which
            // the game cannot tell: it only ever sees the plain data.
            if (portablekit::savedata_keys_available()) files.key = key;
            sd::remember_game_key(files.game_name, key);
        }
    }
    return files;
}

std::vector<std::uint8_t> read_guest(const ext::GuestMemory &memory, std::uint32_t address, std::uint32_t size) {
    std::vector<std::uint8_t> bytes(size);
    for (std::uint32_t i = 0; i < size; ++i) bytes[i] = memory.load8(address + i);
    return bytes;
}

bool folder_exists(const sd::SaveFiles &files) {
    std::error_code error;
    return std::filesystem::is_directory(sd::save_folder(sd::memory_stick(), files), error);
}

std::uint32_t read_data(ext::GuestMemory &memory, std::uint32_t params, const sd::SaveFiles &files) {
    const std::uint32_t buffer = memory.load32(params + kDataBufField);
    const std::uint32_t capacity = memory.load32(params + kDataBufSizeField);
    if (files.game_name.empty() || files.file_name.empty() || buffer == 0u) return code::kBadParams;
    if (!folder_exists(files)) return code::kNoData;
    const sd::LoadResult loaded = sd::load_save(sd::memory_stick(), files);
    if (loaded.status == sd::LoadStatus::NoData) return code::kFileNotFound;
    if (loaded.status == sd::LoadStatus::Broken) {
        std::cerr << "[redigitize] broken save: " << loaded.reason << "\n";
        return code::kDataBroken;
    }
    const auto count = static_cast<std::uint32_t>(std::min<std::size_t>(loaded.contents.data.size(), capacity));
    memory.copy_in(buffer, std::span<const std::uint8_t>(loaded.contents.data.data(), count));
    memory.store32(params + kDataSizeField, count);
    return code::kOk;
}

// MAKEDATA creates the folder and its first file; WRITEDATA replaces a file
// in a folder that is already there.
std::uint32_t write_data(ext::GuestMemory &memory, std::uint32_t params, const sd::SaveFiles &files,
                         bool create) {
    const std::uint32_t buffer = memory.load32(params + kDataBufField);
    const std::uint32_t size = memory.load32(params + kDataSizeField);
    if (files.game_name.empty() || files.file_name.empty()) return code::kBadParams;
    if (!create && !folder_exists(files)) return code::kNoData;

    sd::SaveContents contents;
    if (!create) {
        // Keep what the folder says about itself (title, icons).
        const sd::LoadResult existing = sd::load_save(sd::memory_stick(), files);
        if (existing.status == sd::LoadStatus::Ok) contents = existing.contents;
    }
    if (create || contents.title.empty()) {
        contents.title = ext::read_cstring(memory, params + kTitleField, 128u);
        contents.savedata_title = ext::read_cstring(memory, params + kSavedataTitleField, 128u);
        contents.detail = ext::read_cstring(memory, params + kDetailField, 1024u);
        contents.parental_level = memory.load8(params + kParentalLevelField);
    }
    contents.data = buffer != 0u ? read_guest(memory, buffer, size) : std::vector<std::uint8_t>{};
    std::string error;
    if (!sd::write_save(sd::memory_stick(), files, contents, error)) {
        std::cerr << "[redigitize] save failed: " << error << "\n";
        return code::kAccessError;
    }
    return code::kOk;
}

std::uint32_t erase_data(const sd::SaveFiles &files) {
    if (files.game_name.empty() || files.file_name.empty()) return code::kBadParams;
    if (!folder_exists(files)) return code::kNoData;
    std::error_code error;
    const bool removed = std::filesystem::remove(sd::save_folder(sd::memory_stick(), files) / files.file_name, error);
    return removed ? code::kOk : code::kFileNotFound;
}

std::uint32_t run(ext::GuestMemory &memory, std::uint32_t params, std::uint32_t mode) {
    const sd::SaveFiles files = files_for(memory, params, mode);
    switch (mode) {
    case kReadDataSecure:
    case kReadData:
        return read_data(memory, params, files);
    case kMakeDataSecure:
    case kMakeData:
        return write_data(memory, params, files, true);
    case kWriteDataSecure:
    case kWriteData:
        return write_data(memory, params, files, false);
    default:
        return erase_data(files);
    }
}

void init_start(ext::Runtime &rt, ext::AllegrexContext &ctx, const ext::Handler &previous) {
    const std::uint32_t params = ext::arg(ctx, 0);
    if (params == 0u || !rt.memory().contains(params, 0x34u)) return previous(rt, ctx);
    const std::uint32_t mode = rt.memory().load32(params + kModeField);
    if (!handles(mode)) return previous(rt, ctx);

    ext::GuestMemory &memory = rt.memory();
    const sd::SaveFiles files = files_for(memory, params, mode);
    const std::uint32_t outcome = run(memory, params, mode);
    memory.store32(params + kResultField, outcome);
    std::cerr << "[redigitize] t=" << ext::now_us() / 1000u << "ms savedata " << mode_name(mode) << " (" << mode << ") game=\"" << files.game_name
              << "\" save=\"" << files.save_name << "\" file=\"" << files.file_name << "\" -> 0x" << std::hex
              << outcome << std::dec << (outcome == code::kOk ? "" : " (nothing read or written)") << "\n";
    if (trace())
        std::cerr << "[redigitize]   ra=0x" << std::hex << ctx.gpr[31] << std::dec
                  << " size=" << memory.load32(params + kSizeField)
                  << " bufSize=" << memory.load32(params + kDataBufSizeField)
                  << " dataSize=" << memory.load32(params + kDataSizeField) << "\n";
    dialog().start();
    ext::finish(ctx, 0u);
}

// Update and GetStatus advance the lifecycle of a request this module
// answered; with none active they are the framework's.
void get_status(ext::Runtime &rt, ext::AllegrexContext &ctx, const ext::Handler &previous) {
    if (!dialog().active()) return previous(rt, ctx);
    ext::finish(ctx, dialog().poll());
}

void update(ext::Runtime &rt, ext::AllegrexContext &ctx, const ext::Handler &previous) {
    if (!dialog().active()) return previous(rt, ctx);
    (void)dialog().poll();
    ext::finish(ctx, 0u);
}

void shutdown_start(ext::Runtime &rt, ext::AllegrexContext &ctx, const ext::Handler &previous) {
    if (!dialog().active()) return previous(rt, ctx);
    (void)dialog().shutdown();
    ext::finish(ctx, 0u);
}

} // namespace

void add_secure_savedata(ext::Registry &registry) {
    registry.override_chained("sceUtility", 0x50C4CD57u, "sceUtilitySavedataInitStart", init_start);
    registry.override_chained("sceUtility", 0xD4B95FFBu, "sceUtilitySavedataUpdate", update);
    registry.override_chained("sceUtility", 0x8874DBE0u, "sceUtilitySavedataGetStatus", get_status);
    registry.override_chained("sceUtility", 0x9790B33Cu, "sceUtilitySavedataShutdownStart", shutdown_start);
}

} // namespace redigitize
