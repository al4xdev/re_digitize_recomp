// sceUtilityGamedataInstall*: the shell's "install game data" dialog.
//
// On a console this copies the disc's PSP_GAME/INSDIR folder to the memory
// stick, as it is on the disc (the files are PGD containers and stay that
// way). The game then opens them from ms0:PSP/SAVEDATA/<disc id>INS/ and its
// sceIoIoctl(0x04100001) call hands the driver the key, which PortableKit's
// IoFileMgrForUser already decrypts through a file filter. So the copy is
// byte for byte, and nothing here knows about PGD.
//
// PortableKit's own dialog completes without copying, so this wraps all five
// calls: a request is answered here from InitStart on, and with none active
// they are the framework's.
//
// What is not established: the layout of the parameter block. No run has
// reached the call yet (the game offers the install from a menu this module
// has not been taken to), so the destination is the disc id plus "INS", which
// is the folder the game opens, rather than a name read from the block. With
// <prefix>_TRACE_SAVEDATA the block is dumped so the layout can be read off
// the game's own request once it is made. <prefix>_PREINSTALL=1 runs the same
// copy at start-up, which is how the result can be tested without the menu.

#include "registrations.hpp"

#include "hle/utility_dialog.hpp"
#include "install/user_data.hpp"
#include "kernel/iso_image.hpp"
#include "profile.hpp"
#include "save_data/save_transfer.hpp"
#include "save_data/savedata_store.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace redigitize {
namespace {

namespace ext = portablekit::hle_extension;
namespace dialog_status = portablekit::dialog_status;

constexpr const char *kSourceFolder = "PSP_GAME/INSDIR";
// The error a copy that could not finish leaves in the block's result field.
// Not traced; the generic "an error happened" the utility family uses.
constexpr std::uint32_t kInstallFailed = 0x80110301u;

struct InstallResult {
    bool ok{};
    std::size_t files{};
    std::size_t skipped{};
    std::uint64_t bytes{};
    std::string error;
};

std::filesystem::path destination_folder() {
    const std::string name = std::string(portablekit::game().disc_id) + "INS";
    return portablekit::savedata::savedata_root(portablekit::savedata::memory_stick()) / name;
}

// The disc image the port was set up with: settings.ini in the data directory
// that holds ms0.
std::filesystem::path disc_image_path() {
    const std::filesystem::path data_dir = portablekit::savedata::memory_stick().parent_path();
    const auto installation = portablekit::install::find_installation(data_dir);
    return installation ? installation->disc_image : std::filesystem::path{};
}

// Copies every file of INSDIR that is not already there with its size. A
// folder half copied by an earlier, interrupted install is completed, not
// started again; a file of the right size is trusted.
InstallResult copy_install_folder(const std::atomic<bool> &cancel) {
    InstallResult result;
    try {
        const std::filesystem::path image = disc_image_path();
        if (image.empty()) {
            result.error = "no disc image is set up";
            return result;
        }
        portablekit::IsoImage iso(image);
        const std::filesystem::path target = destination_folder();
        std::error_code error;
        std::filesystem::create_directories(target, error);
        if (error) {
            result.error = "cannot create " + target.string() + ": " + error.message();
            return result;
        }
        std::vector<std::uint8_t> chunk(1u << 20u);
        for (const std::string &name : iso.list(kSourceFolder)) {
            if (cancel.load()) {
                result.error = "cancelled";
                return result;
            }
            const auto entry = iso.find(std::string(kSourceFolder) + "/" + name);
            if (!entry || entry->directory) continue;
            const std::filesystem::path out_path = target / name;
            if (std::filesystem::is_regular_file(out_path, error) &&
                std::filesystem::file_size(out_path, error) == entry->size) {
                ++result.skipped;
                continue;
            }
            // Written beside the final name and renamed, so a copy cut short
            // never leaves a file that looks complete.
            const std::filesystem::path partial = out_path.string() + ".part";
            {
                std::ofstream out(partial, std::ios::binary | std::ios::trunc);
                if (!out) {
                    result.error = "cannot write " + partial.string();
                    return result;
                }
                std::uint64_t done = 0u;
                const std::uint64_t base = static_cast<std::uint64_t>(entry->lba) * portablekit::IsoImage::kSectorSize;
                while (done < entry->size) {
                    const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(chunk.size(), entry->size - done));
                    const std::size_t got = iso.read(base + done, std::span<std::uint8_t>(chunk.data(), want));
                    if (got != want) {
                        result.error = "short read of " + name + " from the disc image";
                        return result;
                    }
                    out.write(reinterpret_cast<const char *>(chunk.data()), static_cast<std::streamsize>(got));
                    done += got;
                }
                out.flush();
                if (!out) {
                    result.error = "cannot write " + partial.string();
                    return result;
                }
            }
            std::filesystem::rename(partial, out_path, error);
            if (error) {
                result.error = "cannot rename " + partial.string() + ": " + error.message();
                return result;
            }
            ++result.files;
            result.bytes += entry->size;
        }
        result.ok = true;
    } catch (const std::exception &e) {
        result.error = e.what();
    }
    return result;
}

void report(const InstallResult &result, double seconds) {
    if (result.ok)
        std::cerr << "[redigitize] game data installed into " << destination_folder().string() << ": "
                  << result.files << " files copied (" << result.bytes / (1024u * 1024u) << " MiB), "
                  << result.skipped << " already there, " << static_cast<int>(seconds * 10.0) / 10.0 << " s\n";
    else
        std::cerr << "[redigitize] game data install failed: " << result.error << "\n";
}

// One install at a time. The copy runs on a worker thread so the emulated
// system keeps running while it goes (330 MB take a while on a slow disk);
// the dialog reports VISIBLE until the worker is done.
class Install {
public:
    void start(std::uint32_t params) {
        join();
        cancel_ = false;
        done_ = false;
        params_ = params;
        status_ = dialog_status::kInit;
        worker_ = std::thread([this] {
            const auto begin = std::chrono::steady_clock::now();
            result_ = copy_install_folder(cancel_);
            report(result_, std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count());
            done_ = true;
        });
    }

    [[nodiscard]] bool active() const { return status_ != dialog_status::kNone; }

    // The status to report for this poll, advanced as the framework's dialogs do.
    std::uint32_t poll(ext::GuestMemory &memory) {
        const std::uint32_t reported = status_;
        if (status_ == dialog_status::kInit) {
            status_ = dialog_status::kVisible;
        } else if (status_ == dialog_status::kVisible && done_) {
            join();
            memory.store32(params_ + portablekit::dialog_common::kResultOffset, result_.ok ? 0u : kInstallFailed);
            status_ = dialog_status::kQuit;
        } else if (status_ == dialog_status::kFinished) {
            status_ = dialog_status::kNone;
        }
        return reported;
    }

    void shutdown() {
        if (status_ == dialog_status::kQuit) status_ = dialog_status::kFinished;
    }

    void abort() {
        cancel_ = true;
        join();
        status_ = dialog_status::kQuit;
    }

    ~Install() {
        cancel_ = true;
        join();
    }

private:
    void join() {
        if (worker_.joinable()) worker_.join();
    }

    std::thread worker_;
    std::atomic<bool> cancel_{false};
    std::atomic<bool> done_{false};
    InstallResult result_;
    std::uint32_t params_{};
    std::uint32_t status_{dialog_status::kNone};
};

Install &install() {
    static Install instance;
    return instance;
}

void dump_params(const ext::GuestMemory &memory, std::uint32_t params) {
    const std::uint32_t size = memory.load32(params);
    std::cerr << "[redigitize] gamedata InitStart params=0x" << std::hex << params << std::dec << " size=" << size << "\n";
    for (std::uint32_t offset = 0u; offset < std::min<std::uint32_t>(size, 0x100u); offset += 16u) {
        char line[80];
        int length = std::snprintf(line, sizeof line, "[redigitize]   +%03x", offset);
        for (std::uint32_t i = 0u; i < 16u; ++i)
            length += std::snprintf(line + length, sizeof line - static_cast<std::size_t>(length), " %02x",
                                    memory.load8(params + offset + i));
        std::cerr << line << "\n";
    }
}

void init_start(ext::Runtime &rt, ext::AllegrexContext &ctx, const ext::Handler &previous) {
    (void)previous;
    const std::uint32_t params = ext::arg(ctx, 0);
    if (install().active()) {
        // The status code the utilities answer a second InitStart with.
        ext::finish(ctx, portablekit::kErrorUtilityInvalidStatus);
        return;
    }
    if (params != 0u && ext::env("TRACE_SAVEDATA") != nullptr) dump_params(rt.memory(), params);
    if (params != 0u) rt.memory().store32(params + portablekit::dialog_common::kResultOffset, 0u);
    install().start(params);
    ext::finish(ctx, 0u);
}

void get_status(ext::Runtime &rt, ext::AllegrexContext &ctx, const ext::Handler &previous) {
    if (!install().active()) return previous(rt, ctx);
    ext::finish(ctx, install().poll(rt.memory()));
}

void update(ext::Runtime &rt, ext::AllegrexContext &ctx, const ext::Handler &previous) {
    if (!install().active()) return previous(rt, ctx);
    (void)install().poll(rt.memory());
    ext::finish(ctx, 0u);
}

void shutdown_start(ext::Runtime &rt, ext::AllegrexContext &ctx, const ext::Handler &previous) {
    if (!install().active()) return previous(rt, ctx);
    install().shutdown();
    ext::finish(ctx, 0u);
}

void abort_install(ext::Runtime &rt, ext::AllegrexContext &ctx, const ext::Handler &previous) {
    if (!install().active()) return previous(rt, ctx);
    install().abort();
    ext::finish(ctx, 0u);
}

} // namespace

void run_preinstall_if_requested() {
    static std::once_flag once;
    std::call_once(once, [] {
        const char *flag = ext::env("PREINSTALL");
        if (flag == nullptr || *flag == '\0' || *flag == '0') return;
        const std::atomic<bool> never{false};
        const auto begin = std::chrono::steady_clock::now();
        report(copy_install_folder(never), std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count());
    });
}

void add_gamedata_install(ext::Registry &registry) {
    registry.override_chained("sceUtility", 0x24AC31EBu, "sceUtilityGamedataInstallInitStart", init_start);
    registry.override_chained("sceUtility", 0x4AECD179u, "sceUtilityGamedataInstallUpdate", update);
    registry.override_chained("sceUtility", 0xB57E95D9u, "sceUtilityGamedataInstallGetStatus", get_status);
    registry.override_chained("sceUtility", 0x32E32DCBu, "sceUtilityGamedataInstallShutdownStart", shutdown_start);
    registry.override_chained("sceUtility", 0x180F7B62u, "sceUtilityGamedataInstallAbort", abort_install);
}

} // namespace redigitize
