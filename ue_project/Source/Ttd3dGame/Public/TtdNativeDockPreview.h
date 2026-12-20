#pragma once
#include <cstdint>
#include "ttd3d_bridge_protocol.h"

struct FTtdNativeDockPreview
{
    int32_t Sequence = 0;
    int32_t HoverX = -1, HoverY = -1;
    uint32_t Generation = 0, Epoch = 0;
    int32_t ShoreX = 0, ShoreY = 0, WaterX = 0, WaterY = 0;
    int64_t Cost = 0;
    bool Active = false, Pending = false, Resolved = false, Valid = false;

    void Invalidate() { Active = Pending = Resolved = Valid = false; }
    void Begin(int32_t InSequence, int32_t X, int32_t Y, uint32_t InGeneration, uint32_t InEpoch)
    {
        Sequence = InSequence; HoverX = X; HoverY = Y; Generation = InGeneration; Epoch = InEpoch;
        Active = Pending = true; Resolved = Valid = false;
    }
    bool Matches(int32_t X, int32_t Y, uint32_t InGeneration, uint32_t InEpoch) const
    {
        return Active && HoverX == X && HoverY == Y && Generation != 0 && Epoch != 0 &&
            Generation == InGeneration && Epoch == InEpoch;
    }
    void Complete(int32_t InSequence, uint32_t InGeneration, uint32_t InEpoch, bool Success,
                  uint32_t Packed, uint32_t Width, uint32_t Height, int64_t InCost)
    {
        if (Sequence != InSequence) return;
        Sequence = 0;
        if (!Active || Generation != InGeneration || Epoch != InEpoch) { Invalidate(); return; }
        Pending = false; Resolved = true; Valid = false; Cost = InCost;
        if (!Success) return;
        if (Packed == Ttd3dBridge::DOCK_QUOTE_NONE || (Packed & Ttd3dBridge::DOCK_QUOTE_VALID) == 0 ||
            (Packed & 0xBC000000u) != 0) { Resolved = false; return; }
        ShoreX = Packed & Ttd3dBridge::DOCK_QUOTE_COORD_MASK;
        ShoreY = (Packed >> Ttd3dBridge::DOCK_QUOTE_Y_SHIFT) & Ttd3dBridge::DOCK_QUOTE_COORD_MASK;
        const uint32_t Dir = (Packed >> Ttd3dBridge::DOCK_QUOTE_DIRECTION_SHIFT) & 3u;
        static constexpr int32_t Dx[] = {-1, 0, 1, 0};
        static constexpr int32_t Dy[] = {0, 1, 0, -1};
        WaterX = ShoreX + Dx[Dir]; WaterY = ShoreY + Dy[Dir];
        Valid = ShoreX >= 0 && ShoreY >= 0 && WaterX >= 0 && WaterY >= 0 &&
            static_cast<uint32_t>(ShoreX) < Width && static_cast<uint32_t>(ShoreY) < Height &&
            static_cast<uint32_t>(WaterX) < Width && static_cast<uint32_t>(WaterY) < Height;
        if (!Valid) Resolved = false;
    }
};
