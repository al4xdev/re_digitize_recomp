#pragma once

namespace psprecomp {
class Runtime;
}

namespace portablekit {
struct CameraDriver;
}

namespace redigitize {

void install_camera_hooks(psprecomp::Runtime &runtime);
[[nodiscard]] const portablekit::CameraDriver &camera_driver();

} // namespace redigitize
