#pragma once

#include "ttd3d_bridge_protocol.h"

#include <cctype>
#include <cstdint>
#include <string_view>

namespace ttd3d::presentation {

enum class NativeFleetSortField : uint8_t {
    Number,
    Name,
    Age,
    CurrentProfit,
    PreviousProfit,
    CargoCapacity,
    Reliability,
    MaximumSpeed,
    Model,
    Value,
    Length,
    RemainingLifetime,
    TimetableDelay,
    Count,
};

inline int CompareNativeVehicleNames(std::string_view lhs, std::string_view rhs) noexcept {
    size_t i = 0;
    size_t j = 0;
    while (i < lhs.size() && j < rhs.size()) {
        const unsigned char a = static_cast<unsigned char>(lhs[i]);
        const unsigned char b = static_cast<unsigned char>(rhs[j]);
        if (std::isdigit(a) != 0 && std::isdigit(b) != 0) {
            size_t end_i = i;
            size_t end_j = j;
            while (end_i < lhs.size() && lhs[end_i] == '0') ++end_i;
            while (end_j < rhs.size() && rhs[end_j] == '0') ++end_j;
            size_t digits_i = end_i;
            size_t digits_j = end_j;
            while (digits_i < lhs.size() && std::isdigit(static_cast<unsigned char>(lhs[digits_i])) != 0) ++digits_i;
            while (digits_j < rhs.size() && std::isdigit(static_cast<unsigned char>(rhs[digits_j])) != 0) ++digits_j;
            const size_t length_i = digits_i - end_i;
            const size_t length_j = digits_j - end_j;
            if (length_i != length_j) return length_i < length_j ? -1 : 1;
            for (size_t n = 0; n < length_i; ++n) {
                if (lhs[end_i + n] != rhs[end_j + n]) return lhs[end_i + n] < rhs[end_j + n] ? -1 : 1;
            }
            const size_t whole_i = digits_i - i;
            const size_t whole_j = digits_j - j;
            if (whole_i != whole_j) return whole_i < whole_j ? -1 : 1;
            i = digits_i;
            j = digits_j;
            continue;
        }
        const unsigned char lower_a = static_cast<unsigned char>(std::tolower(a));
        const unsigned char lower_b = static_cast<unsigned char>(std::tolower(b));
        if (lower_a != lower_b) return lower_a < lower_b ? -1 : 1;
        ++i;
        ++j;
    }
    if (i == lhs.size() && j == rhs.size()) return 0;
    return i == lhs.size() ? -1 : 1;
}

template <typename T>
inline int Compare(T lhs, T rhs) noexcept {
    return lhs < rhs ? -1 : lhs > rhs ? 1 : 0;
}

inline int CompareNativeFleetVehicles(
    const Ttd3dBridge::VehicleRecord& lhs,
    const Ttd3dBridge::VehicleDetailRecord* lhs_detail,
    const Ttd3dBridge::VehicleRecord& rhs,
    const Ttd3dBridge::VehicleDetailRecord* rhs_detail,
    NativeFleetSortField field) noexcept {
    int order = 0;
    switch (field) {
        case NativeFleetSortField::Number: {
            const uint32_t a = lhs_detail ? lhs_detail->unit_number : lhs.id;
            const uint32_t b = rhs_detail ? rhs_detail->unit_number : rhs.id;
            order = a < b ? -1 : a > b ? 1 : 0;
            break;
        }
        case NativeFleetSortField::Name: {
            const std::string_view a = lhs_detail ? lhs_detail->display_name : "";
            const std::string_view b = rhs_detail ? rhs_detail->display_name : "";
            order = CompareNativeVehicleNames(a, b);
            break;
        }
        case NativeFleetSortField::Age:
            order = Compare(lhs_detail ? lhs_detail->age_days : 0u, rhs_detail ? rhs_detail->age_days : 0u);
            break;
        case NativeFleetSortField::CurrentProfit:
            order = Compare(lhs_detail ? lhs_detail->profit_this_year : 0, rhs_detail ? rhs_detail->profit_this_year : 0);
            break;
        case NativeFleetSortField::PreviousProfit:
            order = Compare(lhs_detail ? lhs_detail->profit_last_year : 0, rhs_detail ? rhs_detail->profit_last_year : 0);
            break;
        case NativeFleetSortField::CargoCapacity:
            if (lhs_detail && rhs_detail) {
                for (size_t cargo = 0; cargo < 64; ++cargo) {
                    order = Compare(lhs_detail->cargo_capacity_by_type[cargo], rhs_detail->cargo_capacity_by_type[cargo]);
                    if (order != 0) break;
                }
            }
            break;
        case NativeFleetSortField::Reliability:
            order = Compare(lhs_detail ? lhs_detail->reliability : 0u, rhs_detail ? rhs_detail->reliability : 0u);
            break;
        case NativeFleetSortField::MaximumSpeed:
            order = Compare(lhs_detail ? lhs_detail->max_speed : 0u, rhs_detail ? rhs_detail->max_speed : 0u);
            break;
        case NativeFleetSortField::Model:
            order = Compare(lhs.engine_id, rhs.engine_id);
            break;
        case NativeFleetSortField::Value:
            order = Compare(lhs_detail ? lhs_detail->total_value : 0, rhs_detail ? rhs_detail->total_value : 0);
            break;
        case NativeFleetSortField::Length:
            order = Compare(lhs_detail ? lhs_detail->total_length : 0u, rhs_detail ? rhs_detail->total_length : 0u);
            break;
        case NativeFleetSortField::RemainingLifetime:
            order = Compare(lhs_detail ? lhs_detail->time_to_live_days : 0u, rhs_detail ? rhs_detail->time_to_live_days : 0u);
            break;
        case NativeFleetSortField::TimetableDelay:
            order = Compare(lhs_detail ? lhs_detail->lateness_counter : 0, rhs_detail ? rhs_detail->lateness_counter : 0);
            break;
        case NativeFleetSortField::Count:
            break;
    }
    if (order != 0) return order;

    const uint32_t lhs_number = lhs_detail ? lhs_detail->unit_number : lhs.id;
    const uint32_t rhs_number = rhs_detail ? rhs_detail->unit_number : rhs.id;
    if (lhs_number != rhs_number) return lhs_number < rhs_number ? -1 : 1;
    return lhs.id < rhs.id ? -1 : lhs.id > rhs.id ? 1 : 0;
}

}  // namespace ttd3d::presentation
