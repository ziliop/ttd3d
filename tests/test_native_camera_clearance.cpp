#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeCameraClearance.hpp"

using namespace ttd3d::presentation;

TEST_CASE("NativeCameraClearance prevents camera eye from clipping into steep hills near MinZoom",
          "[presentation_3d][camera]") {
    // At MinZoom=1500cm, pitch=-22 deg, eye_offset_z ~= 561.9 cm.
    // Over flat ground (terrain Z = 0), root Z = 0 has > 560cm clearance -> unchanged.
    CHECK(ComputeTerrainSafeCameraRootZ(0.0, 0.0, 1500.0, -22.0, 260.0) == 0.0);

    // Over a steep hill (terrain Z = 900 cm) near MinZoom, eye at root Z = 0 would be
    // underground (561.9 < 900 + 260); root Z must rise to keep >= 260cm clearance.
    const double safe_z = ComputeTerrainSafeCameraRootZ(0.0, 900.0, 1500.0, -22.0, 260.0);
    const double resulting_eye_z = safe_z + CameraEyeOffsetZ(1500.0, -22.0);
    CHECK(safe_z > 590.0);
    CHECK(resulting_eye_z >= 900.0 + 260.0 - 1e-3);

    // When zoomed far out (arm = 12000cm, pitch = -45 deg), eye is high above terrain -> unchanged.
    CHECK(ComputeTerrainSafeCameraRootZ(0.0, 1200.0, 12000.0, -45.0, 260.0) == 0.0);
}
