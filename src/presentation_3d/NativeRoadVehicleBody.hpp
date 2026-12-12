#pragma once

#include <cstdint>

namespace ttd3d::presentation {

/** Presentation-only body selection for native road vehicles.
 *  Does not affect simulation or cargo rules.
 *
 *  Precedence (explicit policy):
 *  1. Bus role (VehicleRecord.role_flags & 0x04) → Bus
 *  2. Liquid cargo class (CargoClasses bit 6) → Tank
 *  3. Bulk cargo class (CargoClasses bit 4) → Bulk tipper
 *  4. Otherwise (piece goods, mail, express, missing metadata, etc.) → Box
 *
 *  Mixed masks: liquid is checked before bulk.
 *  Cargo numeric IDs and localized names are never used.
 */
enum class NativeRoadVehicleBody : uint8_t {
    Bus = 0,
    Tank = 1,      // BuildTruckMesh(3)
    BulkTipper = 2, // BuildTruckMesh(1)
    Box = 3        // BuildTruckMesh(5) / default enclosed
};

inline constexpr uint16_t kCargoClassLiquid = 1u << 6;
inline constexpr uint16_t kCargoClassBulk   = 1u << 4;

inline NativeRoadVehicleBody SelectNativeRoadVehicleBody(uint8_t role_flags, uint16_t cargo_classes) noexcept
{
    if ((role_flags & 0x04u) != 0) return NativeRoadVehicleBody::Bus;
    if ((cargo_classes & kCargoClassLiquid) != 0) return NativeRoadVehicleBody::Tank;
    if ((cargo_classes & kCargoClassBulk) != 0) return NativeRoadVehicleBody::BulkTipper;
    return NativeRoadVehicleBody::Box;
}

} // namespace ttd3d::presentation
