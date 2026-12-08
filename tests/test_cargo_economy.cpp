#include <catch2/catch_test_macros.hpp>

#include "sim_core/Economy/CargoEconomy.hpp"
#include "sim_core/TtdConstants.hpp"
#include "sim_core/Types.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

using namespace ttd3d::sim;

TEST_CASE("TTD_SIM_SPEC section 8 exact numeric test vectors", "[economy][spec_vectors]") {
    ClassicV1Economy econ;
    const IEconomyModel& model = econ;

    // Vector 1: Cargo Payout — Coal (Medium Transit, Slope -1)
    // current_payment = 5916, p1 = 7, p2 = 255, dist = 100, num_pieces = 50, transit_periods = 10
    REQUIRE(ClassicV1Economy::ComputePayoutExact(5916, 100u, 10u, 7u, 255u, 50u) == 3554LL);
    REQUIRE(model.CalculateCargoPayout(CargoTypeId{1}, 50u, 100u, 10u, 5916LL) == 3554LL);

    // Vector 2: Cargo Payout — Passengers (Steep Decay, Slope -2)
    // current_payment = 3185, p1 = 0, p2 = 24, dist = 60, num_pieces = 40, transit_periods = 40
    REQUIRE(ClassicV1Economy::ComputePayoutExact(3185, 60u, 40u, 0u, 24u, 40u) == 725LL);
    REQUIRE(model.CalculateCargoPayout(CargoTypeId{0}, 40u, 60u, 40u, 3185LL) == 725LL);

    // Vector 3: Cargo Payout — Passengers (Asymptotic Tail)
    // current_payment = 3185, p1 = 0, p2 = 24, dist = 60, num_pieces = 40, transit_periods = 150
    REQUIRE(ClassicV1Economy::ComputePayoutExact(3185, 60u, 150u, 0u, 24u, 40u) == 42LL);
    REQUIRE(model.CalculateCargoPayout(CargoTypeId{0}, 40u, 60u, 150u, 3185LL) == 42LL);

    // Vector 4: Monthly Inflation — 1 Year (12 Months) at 4% (infl_amount = 4)
    uint64_t inf = INITIAL_INFLATION;
    for (int m = 0; m < 12; ++m) {
        inf = ClassicV1Economy::StepInflation(inf, 4u);
        econ.ApplyMonthlyInflation(4u, 4u);
    }
    REQUIRE(inf == 68170ULL);
    REQUIRE(econ.GetInflationPrices() == 68170ULL);
    REQUIRE(econ.GetInflationPayment() == 68170ULL);
}

TEST_CASE("Cargo payout regimes, boundaries, and zero/invalid guards", "[economy]") {
    ClassicV1Economy econ;

    // Constant grace period: transit_periods <= p1 gives time_factor = 255
    const int64_t coal_tp0 = econ.CalculateCargoPayout(CargoTypeId{1}, 50u, 100u, 0u, 5916LL);
    const int64_t coal_tp5 = econ.CalculateCargoPayout(CargoTypeId{1}, 50u, 100u, 5u, 5916LL);
    const int64_t coal_tp7 = econ.CalculateCargoPayout(CargoTypeId{1}, 50u, 100u, 7u, 5916LL);
    // (5916 * 100 * 255 * 50) >> 21 = 7542900000 >> 21 = 3596
    REQUIRE(coal_tp0 == 3596LL);
    REQUIRE(coal_tp5 == coal_tp0);
    REQUIRE(coal_tp7 == coal_tp0);
    // At p1 + 1 = 8, slope -1 starts: (5916 * 100 * 254 * 50) >> 21 = 3582
    REQUIRE(econ.CalculateCargoPayout(CargoTypeId{1}, 50u, 100u, 8u, 5916LL) == 3582LL);

    // Boundary between slope -1 and slope -2 at p1 + p2 (Livestock: p1 = 4, p2 = 18)
    // tp = 22 -> periods_over_p1 = 18, periods_over_p2 = 0 -> time_factor = 255 - 18 = 237
    // tp = 23 -> periods_over_p1 = 19, periods_over_p2 = 1 -> time_factor = 255 - 19 - 1 = 235
    // (4322 * 80 * 237 * 30) >> 21 = 1172; (4322 * 80 * 235 * 30) >> 21 = 1162
    REQUIRE(econ.CalculateCargoPayout(CargoTypeId{4}, 30u, 80u, 22u, 4322LL) == 1172LL);
    REQUIRE(econ.CalculateCargoPayout(CargoTypeId{4}, 30u, 80u, 23u, 4322LL) == 1162LL);

    // Exact boundary periods_over_max == 0 vs periods_over_max > 0:
    // Case A1 (p2 <= 224, even p2=24): periods_over_max = -224 + 2*tp - 24 = 2*tp - 248.
    // At tp = 124, periods_over_max == 0 (Linear branch, time_factor = 31):
    //   (3185 * 60 * 31 * 40) >> 21 = 236964000 >> 21 = 112
    // At tp = 125, periods_over_max == 2 (Asymptotic branch, time_factor = 15872 / 34 = 466):
    //   (3185 * 60 * 466 * 40) >> 25 = 3562104000 >> 25 = 106
    REQUIRE(ClassicV1Economy::ComputePayoutExact(3185, 60u, 124u, 0u, 24u, 40u) == 112LL);
    REQUIRE(ClassicV1Economy::ComputePayoutExact(3185, 60u, 125u, 0u, 24u, 40u) == 106LL);

    // Case A2 (p2 <= 224, odd p2=25): periods_over_max == -1 at tp=124 (tf=32 -> 116),
    //   and periods_over_max == +1 at tp=125 (Asymptotic branch, time_factor = 15872 / 33 = 480 -> 109).
    REQUIRE(ClassicV1Economy::ComputePayoutExact(3185, 60u, 124u, 0u, 25u, 40u) == 116LL);
    REQUIRE(ClassicV1Economy::ComputePayoutExact(3185, 60u, 125u, 0u, 25u, 40u) == 109LL);

    // Case B (p2 > 224): Coal p1 = 7, p2 = 255 -> periods_over_max = -224 + (tp - 7) = tp - 231.
    // At tp = 231, periods_over_max == 0 (Linear branch, time_factor = 31):
    //   (5916 * 100 * 31 * 50) >> 21 = 916980000 >> 21 = 437
    // At tp = 232, periods_over_max == 1 (Asymptotic branch, time_factor = 15872 / 33 = 480):
    //   (5916 * 100 * 480 * 50) >> 25 = 14198400000 >> 25 = 423
    REQUIRE(econ.CalculateCargoPayout(CargoTypeId{1}, 50u, 100u, 231u, 5916LL) == 437LL);
    REQUIRE(econ.CalculateCargoPayout(CargoTypeId{1}, 50u, 100u, 232u, 5916LL) == 423LL);

    // Asymptotic floor: time_factor >= 1 even at huge transit_periods
    // With high payment * dist * num_pieces, time_factor == 1 yields positive payout instead of 0
    const int64_t floor_payout =
        econ.CalculateCargoPayout(CargoTypeId{1}, 1000u, 1000u, 65535u, 5916LL);
    // (5916 * 1000 * 1 * 1000) >> 25 = 176
    REQUIRE(floor_payout == 176LL);

    // Zero distance, zero pieces, non-positive payment, invalid cargo -> 0
    REQUIRE(econ.CalculateCargoPayout(CargoTypeId{0}, 0u, 60u, 10u, 3185LL) == 0LL);
    REQUIRE(econ.CalculateCargoPayout(CargoTypeId{0}, 40u, 0u, 10u, 3185LL) == 0LL);
    REQUIRE(econ.CalculateCargoPayout(CargoTypeId{0}, 40u, 60u, 10u, 0LL) == 0LL);
    REQUIRE(econ.CalculateCargoPayout(CargoTypeId{0}, 40u, 60u, 10u, -100LL) == 0LL);
    REQUIRE(econ.CalculateCargoPayout(CargoTypeId{NUM_CLASSIC_CARGO_TYPES}, 40u, 60u, 10u, 3185LL) == 0LL);
    REQUIRE(econ.CalculateCargoPayout(CargoTypeId::Invalid(), 40u, 60u, 10u, 3185LL) == 0LL);
}

TEST_CASE("IEconomyModel payments, independent inflation, and MAX_INFLATION cap", "[economy]") {
    std::unique_ptr<IEconomyModel> model = std::make_unique<ClassicV1Economy>();

    REQUIRE(model->GetInflationPrices() == INITIAL_INFLATION);
    REQUIRE(model->GetInflationPayment() == INITIAL_INFLATION);
    for (uint8_t c = 0; c < NUM_CLASSIC_CARGO_TYPES; ++c) {
        REQUIRE(model->GetCurrentPayment(CargoTypeId{c}) == kClassicCargoSpecs[c].initial_payment);
    }
    REQUIRE(model->GetCurrentPayment(CargoTypeId{NUM_CLASSIC_CARGO_TYPES}) == 0LL);
    REQUIRE(model->GetCurrentPayment(CargoTypeId::Invalid()) == 0LL);

    // Separate inflation rates for prices vs payments
    model->ApplyMonthlyInflation(4u, 2u);
    REQUIRE(model->GetInflationPrices() > model->GetInflationPayment());
    const uint64_t expected_pay_inf = ClassicV1Economy::StepInflation(INITIAL_INFLATION, 2u);
    REQUIRE(model->GetInflationPayment() == expected_pay_inf);
    for (uint8_t c = 0; c < NUM_CLASSIC_CARGO_TYPES; ++c) {
        const int64_t expected_p =
            (kClassicCargoSpecs[c].initial_payment * static_cast<int64_t>(expected_pay_inf)) >> 16;
        REQUIRE(model->GetCurrentPayment(CargoTypeId{c}) == expected_p);
    }

    // MAX_INFLATION clamping
    REQUIRE(ClassicV1Economy::StepInflation(MAX_INFLATION, 255u) == MAX_INFLATION);
    REQUIRE(ClassicV1Economy::StepInflation(MAX_INFLATION - 10ULL, 255u) == MAX_INFLATION);
}

TEST_CASE("ClassicV1Economy Serialize/Deserialize round-trip and malformed rejection",
          "[economy]") {
    ClassicV1Economy econ;
    for (int m = 0; m < 18; ++m) {
        econ.ApplyMonthlyInflation(5u, 3u);
    }

    std::vector<uint8_t> bytes;
    BinaryWriter w(bytes);
    econ.Serialize(w);

    ClassicV1Economy loaded;
    BinaryReader r(bytes);
    REQUIRE(loaded.Deserialize(r));
    REQUIRE(r.Ok());
    REQUIRE(r.Remaining() == 0u);
    REQUIRE(loaded == econ);

    // Polymorphic round-trip via IEconomyModel
    std::unique_ptr<IEconomyModel> poly = std::make_unique<ClassicV1Economy>();
    BinaryReader r_poly(bytes);
    REQUIRE(poly->Deserialize(r_poly));
    REQUIRE(poly->GetInflationPrices() == econ.GetInflationPrices());
    REQUIRE(poly->GetInflationPayment() == econ.GetInflationPayment());
    REQUIRE(poly->GetCurrentPayment(CargoTypeId{1}) == econ.GetCurrentPayment(CargoTypeId{1}));

    // Malformed: truncated buffer
    const ClassicV1Economy snapshot = loaded;
    std::vector<uint8_t> truncated(bytes.begin(), bytes.begin() + 20);
    BinaryReader r_trunc(truncated);
    REQUIRE_FALSE(loaded.Deserialize(r_trunc));
    REQUIRE(loaded == snapshot);

    // Malformed: invalid cargo_count != NUM_CLASSIC_CARGO_TYPES
    std::vector<uint8_t> bad_count = bytes;
    bad_count[16] = 99u;
    BinaryReader r_bad_count(bad_count);
    REQUIRE_FALSE(loaded.Deserialize(r_bad_count));
    REQUIRE(loaded == snapshot);

    // Malformed: inflation_prices > MAX_INFLATION
    std::vector<uint8_t> bad_prices;
    BinaryWriter w_bad_prices(bad_prices);
    w_bad_prices.WriteU64(MAX_INFLATION + 1ULL);
    w_bad_prices.WriteU64(INITIAL_INFLATION);
    w_bad_prices.WriteU8(NUM_CLASSIC_CARGO_TYPES);
    for (uint8_t c = 0; c < NUM_CLASSIC_CARGO_TYPES; ++c) {
        w_bad_prices.WriteI64(kClassicCargoSpecs[c].initial_payment);
    }
    BinaryReader r_bad_prices(bad_prices);
    REQUIRE_FALSE(loaded.Deserialize(r_bad_prices));
    REQUIRE(loaded == snapshot);

    // Malformed: inflation_payment > MAX_INFLATION
    std::vector<uint8_t> bad_payment;
    BinaryWriter w_bad_pay(bad_payment);
    w_bad_pay.WriteU64(INITIAL_INFLATION);
    w_bad_pay.WriteU64(MAX_INFLATION + 1ULL);
    w_bad_pay.WriteU8(NUM_CLASSIC_CARGO_TYPES);
    for (uint8_t c = 0; c < NUM_CLASSIC_CARGO_TYPES; ++c) {
        w_bad_pay.WriteI64(kClassicCargoSpecs[c].initial_payment);
    }
    BinaryReader r_bad_pay(bad_payment);
    REQUIRE_FALSE(loaded.Deserialize(r_bad_pay));
    REQUIRE(loaded == snapshot);
}
