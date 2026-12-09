#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeFleetSort.hpp"

#include <cstring>

using namespace ttd3d::presentation;

TEST_CASE("Native fleet sorter covers all OpenTTD individual vehicle criteria", "[native][fleet][sorting]") {
    Ttd3dBridge::VehicleRecord lower{};
    Ttd3dBridge::VehicleRecord higher{};
    Ttd3dBridge::VehicleDetailRecord lower_detail{};
    Ttd3dBridge::VehicleDetailRecord higher_detail{};
    lower.id = 5;
    higher.id = 8;
    lower.engine_id = 3;
    higher.engine_id = 7;
    lower_detail.unit_number = 2;
    higher_detail.unit_number = 10;
    lower_detail.age_days = 100;
    higher_detail.age_days = 200;
    lower_detail.profit_this_year = -20;
    higher_detail.profit_this_year = 40;
    lower_detail.profit_last_year = -30;
    higher_detail.profit_last_year = 50;
    lower_detail.cargo_capacity_by_type[2] = 20;
    higher_detail.cargo_capacity_by_type[2] = 40;
    lower_detail.reliability = 100;
    higher_detail.reliability = 200;
    lower_detail.max_speed = 80;
    higher_detail.max_speed = 120;
    lower_detail.total_value = 1000;
    higher_detail.total_value = 2000;
    lower_detail.total_length = 80;
    higher_detail.total_length = 100;
    lower_detail.time_to_live_days = 500;
    higher_detail.time_to_live_days = 700;
    lower_detail.lateness_counter = -12;
    higher_detail.lateness_counter = 35;
    std::memcpy(lower_detail.display_name, "Train 2", sizeof("Train 2"));
    std::memcpy(higher_detail.display_name, "Train 10", sizeof("Train 10"));

    const NativeFleetSortField all_fields[] = {
        NativeFleetSortField::Number,
        NativeFleetSortField::Name,
        NativeFleetSortField::Age,
        NativeFleetSortField::CurrentProfit,
        NativeFleetSortField::PreviousProfit,
        NativeFleetSortField::CargoCapacity,
        NativeFleetSortField::Reliability,
        NativeFleetSortField::MaximumSpeed,
        NativeFleetSortField::Model,
        NativeFleetSortField::Value,
        NativeFleetSortField::Length,
        NativeFleetSortField::RemainingLifetime,
        NativeFleetSortField::TimetableDelay,
    };
    for (const NativeFleetSortField field : all_fields) {
        CHECK(CompareNativeFleetVehicles(lower, &lower_detail, higher, &higher_detail, field) < 0);
        CHECK(CompareNativeFleetVehicles(higher, &higher_detail, lower, &lower_detail, field) > 0);
    }
}

TEST_CASE("Native fleet names sort naturally and ties use the native vehicle number", "[native][fleet][sorting]") {
    CHECK(CompareNativeVehicleNames("Train 2", "Train 10") < 0);
    CHECK(CompareNativeVehicleNames("train 10", "Train 10") == 0);
    CHECK(CompareNativeVehicleNames("Train 10", "Train 2") > 0);

    Ttd3dBridge::VehicleRecord lhs{};
    Ttd3dBridge::VehicleRecord rhs{};
    Ttd3dBridge::VehicleDetailRecord lhs_detail{};
    Ttd3dBridge::VehicleDetailRecord rhs_detail{};
    lhs.id = 9;
    rhs.id = 1;
    lhs_detail.unit_number = 3;
    rhs_detail.unit_number = 3;
    std::memcpy(lhs_detail.display_name, "Equal", sizeof("Equal"));
    std::memcpy(rhs_detail.display_name, "Equal", sizeof("Equal"));
    CHECK(CompareNativeFleetVehicles(lhs, &lhs_detail, rhs, &rhs_detail, NativeFleetSortField::Name) > 0);
}
