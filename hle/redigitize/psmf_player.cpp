// scePsmfPlayerSetPsmfCB: the game opens its movies with this one, not with
// scePsmfPlayerSetPsmf, and PortableKit's NID table does not name it, so it is
// bound to a logging stub that answers 0 and leaves the player in its initial
// state. The movie then never starts and the screen stays black.
//
// The two take the same arguments (player, path); the "CB" variant only
// differs in running the console's callbacks while it waits, which nothing here
// needs. The NID is the first four bytes of SHA-1 of the name, read as a
// little-endian word, and it matches the one the game imports (0x58B83577).
// So the call is passed to PortableKit's SetPsmf, bound under its own NID.

#include "registrations.hpp"

namespace redigitize {
namespace {

namespace ext = portablekit::hle_extension;

constexpr std::uint32_t kSetPsmf = 0x3D6D25A9u;

} // namespace

void add_psmf_player(ext::Registry &registry) {
    registry.add("scePsmfPlayer", 0x58B83577u, "scePsmfPlayerSetPsmfCB",
                 [](ext::Runtime &rt, ext::AllegrexContext &ctx) {
                     rt.invoke_import("scePsmfPlayer", kSetPsmf, ctx);
                 });
}

} // namespace redigitize
