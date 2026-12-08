#pragma once

#include "sim_core/TtdConstants.hpp"
#include "sim_core/Types.hpp"

#include <array>
#include <cstdint>

namespace ttd3d::sim {

class IEconomyModel {
public:
    virtual ~IEconomyModel() = default;

    [[nodiscard]] virtual int64_t CalculateCargoPayout(
        CargoTypeId cargo_type,
        uint32_t num_pieces,
        uint32_t manhattan_distance,
        uint16_t transit_periods,
        int64_t current_payment) const = 0;

    virtual void ApplyMonthlyInflation(uint8_t infl_amount_prices,
                                       uint8_t infl_amount_payment) = 0;

    [[nodiscard]] virtual int64_t GetCurrentPayment(CargoTypeId cargo_type) const = 0;
    [[nodiscard]] virtual uint64_t GetInflationPrices() const noexcept = 0;
    [[nodiscard]] virtual uint64_t GetInflationPayment() const noexcept = 0;

    virtual void Serialize(BinaryWriter& w) const = 0;
    virtual bool Deserialize(BinaryReader& r) = 0;
};

class ClassicV1Economy final : public IEconomyModel {
public:
    ClassicV1Economy() noexcept;

    [[nodiscard]] static int64_t ComputePayoutExact(
        int64_t current_payment,
        uint32_t dist,
        uint16_t transit_periods,
        uint8_t p1,
        uint8_t p2,
        uint32_t num_pieces) noexcept;

    [[nodiscard]] static uint64_t StepInflation(
        uint64_t current_inflation,
        uint8_t infl_amount) noexcept;

    [[nodiscard]] int64_t CalculateCargoPayout(
        CargoTypeId cargo_type,
        uint32_t num_pieces,
        uint32_t manhattan_distance,
        uint16_t transit_periods,
        int64_t current_payment) const override;

    void ApplyMonthlyInflation(uint8_t infl_amount_prices,
                               uint8_t infl_amount_payment) override;

    [[nodiscard]] int64_t GetCurrentPayment(CargoTypeId cargo_type) const override;
    [[nodiscard]] uint64_t GetInflationPrices() const noexcept override;
    [[nodiscard]] uint64_t GetInflationPayment() const noexcept override;

    void Serialize(BinaryWriter& w) const override;
    bool Deserialize(BinaryReader& r) override;

    [[nodiscard]] bool operator==(const ClassicV1Economy& other) const noexcept;

private:
    uint64_t inflation_prices_ = INITIAL_INFLATION;
    uint64_t inflation_payment_ = INITIAL_INFLATION;
    std::array<int64_t, NUM_CLASSIC_CARGO_TYPES> current_payments_{};
};

}  // namespace ttd3d::sim
