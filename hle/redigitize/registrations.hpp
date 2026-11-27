#pragma once

#include "portablekit/hle_extension.hpp"

namespace redigitize {

// Each adds the functions of one area to the module's registry.
void add_system_fillins(portablekit::hle_extension::Registry &registry);
void add_secure_savedata(portablekit::hle_extension::Registry &registry);
void add_pad_script(portablekit::hle_extension::Registry &registry);
void add_psmf_player(portablekit::hle_extension::Registry &registry);
// Runs the install copy now when <prefix>_PREINSTALL is set; for testing.
void run_preinstall_if_requested();
void add_gamedata_install(portablekit::hle_extension::Registry &registry);

} // namespace redigitize
