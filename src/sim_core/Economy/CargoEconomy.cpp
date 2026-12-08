#include "sim_core/Economy/CargoEconomy.hpp"

#include <algorithm>
#include <cstddef>

namespace ttd3d::sim {

ClassicV1Economy::ClassicV1Economy() noexcept {
    for (size_t i = 0; i < NUM_CLASSIC_CARGO_TYPES; ++i) {
        current_payments_[i] = kClassicCargoSpecs[i].initial_payment;
    }
}

int64_t ClassicV1Economy::ComputePayoutExact(int64_t current_payment,
                                             uint32_t dist,
                                             uint16_t transit_periods,
                                             uint8_t p1,
                                             uint8_t p2,
                                             uint32_t num_pieces) noexcept {
    if (current_payment <= 0 || dist == 0u || num_pieces == 0u) {
        return 0;
    }

    const int64_t tp = static_cast<int64_t>(transit_periods);
    const int64_t d1 = static_cast<int64_t>(p1);
    const int64_t d2 = static_cast<int64_t>(p2);

    const int64_t periods_over_p1 = std::max<int64_t>(tp - d1, 0);
    const int64_t periods_over_p2 = std::max<int64_t>(periods_over_p1 - d2, 0);

    int64_t periods_over_max = MIN_TIME_FACTOR - MAX_TIME_FACTOR;
    if (d2 > (MAX_TIME_FACTOR - MIN_TIME_FACTOR)) {
        periods_over_max += tp - d1;
    } else {
        periods_over_max += 2LL * (tp - d1) - d2;
    }

    if (periods_over_max <= 0) {
        const int64_t time_factor =
            std::max<int64_t>(MAX_TIME_FACTOR - periods_over_p1 - periods_over_p2, MIN_TIME_FACTOR);
        const int64_t income =
            (current_payment * static_cast<int64_t>(dist) * time_factor *
             static_cast<int64_t>(num_pieces)) >>
            21;
        return income;
    }

    constexpr int64_t kAsymptoticNumerator =
        2LL * MIN_TIME_FACTOR * TIME_FACTOR_FRAC * TIME_FACTOR_FRAC;
    const int64_t denominator = periods_over_max + 2LL * TIME_FACTOR_FRAC;
    const int64_t time_factor =
        std::max<int64_t>(kAsymptoticNumerator / denominator, 1LL);
    const int64_t income =
        (current_payment * static_cast<int64_t>(dist) * time_factor *
         static_cast<int64_t>(num_pieces)) >>
        (21 + TIME_FACTOR_FRAC_BITS);
    return income;
}

uint64_t ClassicV1Economy::StepInflation(uint64_t current_inflation,
                                         uint8_t infl_amount) noexcept {
    if (current_inflation >= MAX_INFLATION) {
        return MAX_INFLATION;
    }
    const uint64_t increment =
        (current_inflation * static_cast<uint64_t>(infl_amount) * 54ULL) >> 16;
    return std::min<uint64_t>(MAX_INFLATION, current_inflation + increment);
}

int64_t ClassicV1Economy::CalculateCargoPayout(CargoTypeId cargo_type,
                                               uint32_t num_pieces,
                                               uint32_t manhattan_distance,
                                               uint16_t transit_periods,
                                               int64_t current_payment) const {
    if (cargo_type.value >= NUM_CLASSIC_CARGO_TYPES ||
        num_pieces == 0u ||
        manhattan_distance == 0u) {
        return 0;
    }
    const CargoSpec& spec = kClassicCargoSpecs[cargo_type.value];
    return ComputePayoutExact(current_payment,
                              manhattan_distance,
                              transit_periods,
                              spec.days1,
                              spec.days2,
                              num_pieces);
}

void ClassicV1Economy::ApplyMonthlyInflation(uint8_t infl_amount_prices,
                                             uint8_t infl_amount_payment) {
    inflation_prices_ = StepInflation(inflation_prices_, infl_amount_prices);
    inflation_payment_ = StepInflation(inflation_payment_, infl_amount_payment);
    for (size_t i = 0; i < NUM_CLASSIC_CARGO_TYPES; ++i) {
        current_payments_[i] =
            (kClassicCargoSpecs[i].initial_payment * static_cast<int64_t>(inflation_payment_)) >> 16;
    }
}

int64_t ClassicV1Economy::GetCurrentPayment(CargoTypeId cargo_type) const {
    if (cargo_type.value >= NUM_CLASSIC_CARGO_TYPES) {
        return 0;
    }
    return current_payments_[cargo_type.value];
}

uint64_t ClassicV1Economy::GetInflationPrices() const noexcept {
    return inflation_prices_;
}

uint64_t ClassicV1Economy::GetInflationPayment() const noexcept {
    return inflation_payment_;
}

void ClassicV1Economy::Serialize(BinaryWriter& w) const {
    w.WriteU64(inflation_prices_);
    w.WriteU64(inflation_payment_);
    w.WriteU8(NUM_CLASSIC_CARGO_TYPES);
    for (int64_t payment : current_payments_) {
        w.WriteI64(payment);
    }
}

bool ClassicV1Economy::Deserialize(BinaryReader& r) {
    uint64_t loaded_prices = 0;
    uint64_t loaded_payment = 0;
    uint8_t cargo_count = 0;
    if (!r.ReadU64(loaded_prices) ||
        !r.ReadU64(loaded_payment) ||
        !r.ReadU8(cargo_count)) {
        return false;
    }
    if (cargo_count != NUM_CLASSIC_CARGO_TYPES ||
        loaded_prices > MAX_INFLATION ||
        loaded_payment > MAX_INFLATION) {
        return false;
    }
    if (r.Remaining() < static_cast<size_t>(cargo_count) * sizeof(int64_t)) {
        return false;
    }

    std::array<int64_t, NUM_CLASSIC_CARGO_TYPES> loaded_payments{};
    for (size_t i = 0; i < NUM_CLASSIC_CARGO_TYPES; ++i) {
        if (!r.ReadI64(loaded_payments[i])) {
            return false;
        }
    }
    if (!r.Ok()) {
        return false;
    }

    inflation_prices_ = loaded_prices;
    inflation_payment_ = loaded_payment;
    current_payments_ = loaded_payments;
    return true;
}

bool ClassicV1Economy::operator==(const ClassicV1Economy& other) const noexcept {
    return inflation_prices_ == other.inflation_prices_ &&
           inflation_payment_ == other.inflation_payment_ &&
           current_payments_ == other.current_payments_;
}

}  // namespace ttd3d::sim
