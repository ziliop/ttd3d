#pragma once

#include "sim_core/DeterministicRng.hpp"
#include "sim_core/TrackNetwork.hpp"
#include "sim_core/Types.hpp"

#include <cstdint>
#include <vector>

namespace ttd3d::sim {

class SimulationEngine;

enum class TerrainType : uint8_t {
    Grass = 0,
    Water = 1,
    Forest = 2,
    Hill = 3,
    FarmField = 4,
};

struct TileData {
    uint8_t height = 1;
    TerrainType terrain = TerrainType::Grass;

    constexpr bool operator==(const TileData&) const noexcept = default;
};

class WorldMap {
public:
    static constexpr int32_t kDefaultWidth = 64;
    static constexpr int32_t kDefaultHeight = 64;
    static constexpr uint8_t kMaxHeight = 8;

    void Generate(uint64_t seed, int32_t width = kDefaultWidth, int32_t height = kDefaultHeight);

    [[nodiscard]] bool IsInBounds(TileCoord c) const noexcept {
        return c.x >= 0 && c.y >= 0 && c.x < width_ && c.y < height_;
    }

    [[nodiscard]] TileData GetTile(TileCoord c) const noexcept {
        if (!IsInBounds(c)) {
            return TileData{0, TerrainType::Water};
        }
        return tiles_[static_cast<size_t>(c.y) * static_cast<size_t>(width_) +
                      static_cast<size_t>(c.x)];
    }

    [[nodiscard]] uint8_t GetHeight(TileCoord c) const noexcept {
        return GetTile(c).height;
    }

    [[nodiscard]] uint8_t GetCornerHeight(int32_t cx, int32_t cy) const noexcept {
        if (width_ <= 0 || height_ <= 0 || corner_heights_.empty()) {
            return 0u;
        }
        const int32_t clamped_x = (cx < 0) ? 0 : (cx > width_ ? width_ : cx);
        const int32_t clamped_y = (cy < 0) ? 0 : (cy > height_ ? height_ : cy);
        return corner_heights_[static_cast<size_t>(clamped_y) * static_cast<size_t>(width_ + 1) +
                               static_cast<size_t>(clamped_x)];
    }

    [[nodiscard]] bool IsBuildable(TileCoord c) const noexcept {
        if (!IsInBounds(c)) {
            return false;
        }
        return GetTile(c).terrain != TerrainType::Water;
    }

    [[nodiscard]] SlopeType ComputeSlope(TileCoord from, TileCoord to) const noexcept {
        const uint8_t h_from = GetHeight(from);
        const uint8_t h_to = GetHeight(to);
        if (h_to > h_from) {
            return SlopeType::Up;
        }
        if (h_to < h_from) {
            return SlopeType::Down;
        }
        return SlopeType::Flat;
    }

    void SetTile(TileCoord c, TileData data) noexcept;

    bool RaiseTile(TileCoord c);
    bool LowerTile(TileCoord c);
    int32_t LevelArea(TileCoord a, TileCoord b);
    bool PlantTree(TileCoord c);
    bool ClearTileTerrain(TileCoord c);

    [[nodiscard]] int32_t Width() const noexcept { return width_; }
    [[nodiscard]] int32_t Height() const noexcept { return height_; }
    [[nodiscard]] uint64_t MapVersion() const noexcept { return map_version_; }
    [[nodiscard]] const std::vector<TileData>& Tiles() const noexcept { return tiles_; }
    [[nodiscard]] const std::vector<uint8_t>& CornerHeights() const noexcept { return corner_heights_; }

    void Serialize(BinaryWriter& w) const;
    bool Deserialize(BinaryReader& r);

private:
    void SyncTilesFromCorners() noexcept;
    void PropagateCornerConstraint(int32_t cx, int32_t cy, bool raising);

    int32_t width_ = 0;
    int32_t height_ = 0;
    uint64_t map_version_ = 0;
    std::vector<TileData> tiles_{};
    std::vector<uint8_t> corner_heights_{};
};

void PopulateStarterWorld(
    SimulationEngine& engine,
    uint64_t seed,
    int32_t width = WorldMap::kDefaultWidth,
    int32_t height = WorldMap::kDefaultHeight,
    bool with_starter_line = true);

}  // namespace ttd3d::sim
