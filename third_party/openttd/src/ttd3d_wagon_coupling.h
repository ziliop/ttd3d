/* This file is part of OpenTTD and is licensed under GNU GPL version 2. */
#ifndef TTD3D_WAGON_COUPLING_H
#define TTD3D_WAGON_COUPLING_H
#include <cstdint>
namespace TTD3DBridge {
struct WagonCouplingSelection {
    uint32_t wagon;
    uint32_t front = UINT32_MAX;
    unsigned count = 0;
    constexpr explicit WagonCouplingSelection(uint32_t created) : wagon(created) {}
    constexpr void AddFront(uint32_t id) { front = id; ++count; }
    constexpr bool ShouldMove() const { return count == 1; }
};
}
#endif
