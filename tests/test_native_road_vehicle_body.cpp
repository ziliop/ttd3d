#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeRoadVehicleBody.hpp"

using ttd3d::presentation::NativeRoadVehicleBody;
using ttd3d::presentation::SelectNativeRoadVehicleBody;
using ttd3d::presentation::kCargoClassLiquid;
using ttd3d::presentation::kCargoClassBulk;

TEST_CASE("Native road vehicle body selection", "[road][body]")
{
    // Bus role wins over any cargo class
    CHECK(SelectNativeRoadVehicleBody(0x04, 0) == NativeRoadVehicleBody::Bus);
    CHECK(SelectNativeRoadVehicleBody(0x04, kCargoClassLiquid) == NativeRoadVehicleBody::Bus);
    CHECK(SelectNativeRoadVehicleBody(0x04, kCargoClassBulk) == NativeRoadVehicleBody::Bus);
    CHECK(SelectNativeRoadVehicleBody(0x05, kCargoClassLiquid | kCargoClassBulk) == NativeRoadVehicleBody::Bus);

    // Liquid → tank (before bulk)
    CHECK(SelectNativeRoadVehicleBody(0, kCargoClassLiquid) == NativeRoadVehicleBody::Tank);
    CHECK(SelectNativeRoadVehicleBody(0, kCargoClassLiquid | kCargoClassBulk) == NativeRoadVehicleBody::Tank);
    CHECK(SelectNativeRoadVehicleBody(0x01, kCargoClassLiquid) == NativeRoadVehicleBody::Tank);

    // Bulk → tipper
    CHECK(SelectNativeRoadVehicleBody(0, kCargoClassBulk) == NativeRoadVehicleBody::BulkTipper);
    CHECK(SelectNativeRoadVehicleBody(0x02, kCargoClassBulk) == NativeRoadVehicleBody::BulkTipper);

    // Box / piece / mail / missing metadata
    CHECK(SelectNativeRoadVehicleBody(0, 0) == NativeRoadVehicleBody::Box);
    CHECK(SelectNativeRoadVehicleBody(0, 1u << 1) == NativeRoadVehicleBody::Box); // mail
    CHECK(SelectNativeRoadVehicleBody(0, 1u << 5) == NativeRoadVehicleBody::Box); // piece goods
    CHECK(SelectNativeRoadVehicleBody(0, 1u << 2) == NativeRoadVehicleBody::Box); // express
    CHECK(SelectNativeRoadVehicleBody(0x03, 0) == NativeRoadVehicleBody::Box);
}
