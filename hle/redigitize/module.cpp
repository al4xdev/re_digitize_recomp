#include "registrations.hpp"

PORTABLEKIT_HLE_EXTENSION(redigitize) {
    redigitize::add_system_fillins(registry);
    redigitize::add_secure_savedata(registry);
    redigitize::add_gamedata_install(registry);
    redigitize::add_psmf_player(registry);
    redigitize::add_pad_script(registry);
}
