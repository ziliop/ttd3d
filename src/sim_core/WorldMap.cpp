#include "sim_core/WorldMap.hpp"

#include "sim_core/SimulationEngine.hpp"
#include "sim_core/TtdConstants.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace ttd3d::sim {

namespace {

[[nodiscard]] int32_t Hash2D(int32_t x, int32_t y, uint64_t seed) noexcept {
    uint64_t h = seed ^ (static_cast<uint64_t>(static_cast<uint32_t>(x)) * 0x9E3779B97F4A7C15ULL);
    h ^= static_cast<uint64_t>(static_cast<uint32_t>(y)) * 0xBF58476D1CE4E5B9ULL;
    h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ULL;
    h = (h ^ (h >> 27)) * 0x94D049BB133111EBULL;
    h ^= (h >> 31);
    return static_cast<int32_t>(h & 0xFFFFu);
}

[[nodiscard]] int32_t SmoothValueNoise(int32_t x, int32_t y, int32_t cell_size, uint64_t seed) noexcept {
    const int32_t gx = x / cell_size;
    const int32_t gy = y / cell_size;
    const int32_t fx = x % cell_size;
    const int32_t fy = y % cell_size;

    const int32_t v00 = Hash2D(gx, gy, seed);
    const int32_t v10 = Hash2D(gx + 1, gy, seed);
    const int32_t v01 = Hash2D(gx, gy + 1, seed);
    const int32_t v11 = Hash2D(gx + 1, gy + 1, seed);

    const int32_t top = v00 + ((v10 - v00) * fx) / cell_size;
    const int32_t bot = v01 + ((v11 - v01) * fx) / cell_size;
    return top + ((bot - top) * fy) / cell_size;
}

[[nodiscard]] SubTileCoord TileCenterSubTileWithHeight(TileCoord tile, uint8_t h) noexcept {
    return SubTileCoord{
        tile.x * TILE_SIZE + TILE_SIZE / 2,
        tile.y * TILE_SIZE + TILE_SIZE / 2,
        static_cast<int32_t>(h) * TILE_HEIGHT,
    };
}

[[nodiscard]] Direction DirectionBetween(TileCoord a, TileCoord b) noexcept {
    const int32_t dx = b.x - a.x;
    const int32_t dy = b.y - a.y;
    if (dx > 0 && dy == 0) return Direction::E;
    if (dx < 0 && dy == 0) return Direction::W;
    if (dx == 0 && dy > 0) return Direction::S;
    if (dx == 0 && dy < 0) return Direction::N;
    if (dx > 0 && dy < 0) return Direction::NE;
    if (dx > 0 && dy > 0) return Direction::SE;
    if (dx < 0 && dy > 0) return Direction::SW;
    return Direction::NW;
}

}  // namespace

void WorldMap::Generate(uint64_t seed, int32_t width, int32_t height) {
    width_ = std::max<int32_t>(8, width);
    height_ = std::max<int32_t>(8, height);
    tiles_.assign(static_cast<size_t>(width_) * static_cast<size_t>(height_), TileData{});
    corner_heights_.assign(
        static_cast<size_t>(width_ + 1) * static_cast<size_t>(height_ + 1),
        uint8_t{1});

    const int32_t river_center_y = height_ / 2;
    for (int32_t cy = 0; cy <= height_; ++cy) {
        const int32_t river_bend =
            (SmoothValueNoise(cy, 0, 8, seed ^ 0x12345678ULL) % 9) - 4;
        const int32_t river_y = river_center_y + river_bend;

        for (int32_t cx = 0; cx <= width_; ++cx) {
            const int32_t n1 = SmoothValueNoise(cx, cy, 16, seed);
            const int32_t n2 = SmoothValueNoise(cx, cy, 8, seed ^ 0xA5A5A5A5ULL);
            const int32_t n3 = SmoothValueNoise(cx, cy, 4, seed ^ 0x5A5A1234ULL);
            const int32_t combined = (n1 * 4 + n2 * 3 + n3 * 1) / 8;

            uint8_t h = static_cast<uint8_t>(1 + (combined * 6) / 65536);
            if (h > 7u) h = 7u;

            const int32_t dist_river = std::abs(cy - river_y);
            if (dist_river <= 1 && (cx < width_ / 3 || cx > (width_ * 2) / 3)) {
                h = 0u;
            } else if (dist_river == 2 && (cx < width_ / 3 || cx > (width_ * 2) / 3)) {
                h = std::min<uint8_t>(h, 1u);
            }
            corner_heights_[static_cast<size_t>(cy) * static_cast<size_t>(width_ + 1) +
                            static_cast<size_t>(cx)] = h;
        }
    }

    // Enforce TTD max +-1 height difference between adjacent corners via relaxation passes.
    for (int pass = 0; pass < 6; ++pass) {
        for (int32_t cy = 0; cy <= height_; ++cy) {
            for (int32_t cx = 0; cx <= width_; ++cx) {
                uint8_t& c = corner_heights_[static_cast<size_t>(cy) * static_cast<size_t>(width_ + 1) +
                                             static_cast<size_t>(cx)];
                auto clamp_neighbor = [&](int32_t nx, int32_t ny) {
                    if (nx < 0 || ny < 0 || nx > width_ || ny > height_) return;
                    const uint8_t nh = corner_heights_[static_cast<size_t>(ny) * static_cast<size_t>(width_ + 1) +
                                                       static_cast<size_t>(nx)];
                    if (c > nh + 1u) c = static_cast<uint8_t>(nh + 1u);
                };
                clamp_neighbor(cx - 1, cy);
                clamp_neighbor(cx + 1, cy);
                clamp_neighbor(cx, cy - 1);
                clamp_neighbor(cx, cy + 1);
            }
        }
    }

    // Seed clustered forest groves & OpenTTD patchwork farm fields before SyncTilesFromCorners.
    for (int32_t y = 0; y < height_; ++y) {
        for (int32_t x = 0; x < width_; ++x) {
            const int32_t parcel_hash = Hash2D(x / 4, y / 4, seed ^ 0xF412345ULL) % 100;
            const int32_t forest_macro = SmoothValueNoise(x, y, 6, seed ^ 0xCAFEBABEULL) % 100;
            const int32_t tree_hash = Hash2D(x, y, seed ^ 0xDEADBEEFULL) % 100;
            TileData& td = tiles_[static_cast<size_t>(y) * static_cast<size_t>(width_) +
                                  static_cast<size_t>(x)];
            if (parcel_hash < 44) {
                td.terrain = TerrainType::FarmField;
            } else if (forest_macro > 62 && tree_hash < 55) {
                td.terrain = TerrainType::Forest;
            } else if (tree_hash < 10) {
                td.terrain = TerrainType::Forest;
            }
        }
    }

    SyncTilesFromCorners();
    ++map_version_;
}

void WorldMap::SyncTilesFromCorners() noexcept {
    if (width_ <= 0 || height_ <= 0 || corner_heights_.empty()) {
        return;
    }
    for (int32_t y = 0; y < height_; ++y) {
        for (int32_t x = 0; x < width_; ++x) {
            const uint8_t h00 = GetCornerHeight(x, y);
            const uint8_t h10 = GetCornerHeight(x + 1, y);
            const uint8_t h11 = GetCornerHeight(x + 1, y + 1);
            const uint8_t h01 = GetCornerHeight(x, y + 1);
            const uint8_t min_h = std::min({h00, h10, h11, h01});
            const uint8_t max_h = std::max({h00, h10, h11, h01});

            TileData& t = tiles_[static_cast<size_t>(y) * static_cast<size_t>(width_) +
                                 static_cast<size_t>(x)];
            t.height = min_h;
            if (max_h == 0u) {
                t.terrain = TerrainType::Water;
            } else if (max_h >= 3u) {
                t.terrain = TerrainType::Hill;
            } else if (t.terrain == TerrainType::Water || t.terrain == TerrainType::Hill) {
                t.terrain = TerrainType::Grass;
            }
        }
    }
}

void WorldMap::SetTile(TileCoord c, TileData data) noexcept {
    if (!IsInBounds(c)) {
        return;
    }
    tiles_[static_cast<size_t>(c.y) * static_cast<size_t>(width_) +
           static_cast<size_t>(c.x)] = data;
    if (!corner_heights_.empty()) {
        const auto set_c = [&](int32_t cx, int32_t cy) {
            corner_heights_[static_cast<size_t>(cy) * static_cast<size_t>(width_ + 1) +
                            static_cast<size_t>(cx)] = data.height;
        };
        set_c(c.x, c.y);
        set_c(c.x + 1, c.y);
        set_c(c.x + 1, c.y + 1);
        set_c(c.x, c.y + 1);
    }
    ++map_version_;
}

void WorldMap::PropagateCornerConstraint(int32_t cx, int32_t cy, bool raising) {
    struct Pos { int32_t x; int32_t y; };
    std::vector<Pos> stack;
    stack.push_back({cx, cy});
    while (!stack.empty()) {
        const Pos p = stack.back();
        stack.pop_back();
        const uint8_t h = GetCornerHeight(p.x, p.y);
        static constexpr int32_t kDx[4] = {-1, 1, 0, 0};
        static constexpr int32_t kDy[4] = {0, 0, -1, 1};
        for (int i = 0; i < 4; ++i) {
            const int32_t nx = p.x + kDx[i];
            const int32_t ny = p.y + kDy[i];
            if (nx < 0 || ny < 0 || nx > width_ || ny > height_) continue;
            uint8_t& nh = corner_heights_[static_cast<size_t>(ny) * static_cast<size_t>(width_ + 1) +
                                          static_cast<size_t>(nx)];
            if (raising && h > nh + 1u) {
                nh = static_cast<uint8_t>(h - 1u);
                stack.push_back({nx, ny});
            } else if (!raising && nh > h + 1u) {
                nh = static_cast<uint8_t>(h + 1u);
                stack.push_back({nx, ny});
            }
        }
    }
}

bool WorldMap::RaiseTile(TileCoord c) {
    if (!IsInBounds(c) || corner_heights_.empty()) {
        return false;
    }
    bool changed = false;
    static constexpr int32_t kOx[4] = {0, 1, 1, 0};
    static constexpr int32_t kOy[4] = {0, 0, 1, 1};
    for (int i = 0; i < 4; ++i) {
        const int32_t cx = c.x + kOx[i];
        const int32_t cy = c.y + kOy[i];
        uint8_t& ch = corner_heights_[static_cast<size_t>(cy) * static_cast<size_t>(width_ + 1) +
                                      static_cast<size_t>(cx)];
        if (ch < kMaxHeight) {
            ++ch;
            PropagateCornerConstraint(cx, cy, true);
            changed = true;
        }
    }
    if (changed) {
        SyncTilesFromCorners();
        ++map_version_;
    }
    return changed;
}

bool WorldMap::LowerTile(TileCoord c) {
    if (!IsInBounds(c) || corner_heights_.empty()) {
        return false;
    }
    bool changed = false;
    static constexpr int32_t kOx[4] = {0, 1, 1, 0};
    static constexpr int32_t kOy[4] = {0, 0, 1, 1};
    for (int i = 0; i < 4; ++i) {
        const int32_t cx = c.x + kOx[i];
        const int32_t cy = c.y + kOy[i];
        uint8_t& ch = corner_heights_[static_cast<size_t>(cy) * static_cast<size_t>(width_ + 1) +
                                      static_cast<size_t>(cx)];
        if (ch > 0u) {
            --ch;
            PropagateCornerConstraint(cx, cy, false);
            changed = true;
        }
    }
    if (changed) {
        SyncTilesFromCorners();
        ++map_version_;
    }
    return changed;
}

int32_t WorldMap::LevelArea(TileCoord a, TileCoord b) {
    if (!IsInBounds(a) || !IsInBounds(b) || corner_heights_.empty()) {
        return 0;
    }
    const uint8_t target_h = GetHeight(a);
    const int32_t min_x = std::min(a.x, b.x);
    const int32_t max_x = std::max(a.x, b.x);
    const int32_t min_y = std::min(a.y, b.y);
    const int32_t max_y = std::max(a.y, b.y);

    int32_t modified = 0;
    for (int32_t y = min_y; y <= max_y; ++y) {
        for (int32_t x = min_x; x <= max_x; ++x) {
            const TileCoord cur{x, y, 0};
            while (GetHeight(cur) < target_h) {
                if (!RaiseTile(cur)) break;
                ++modified;
            }
            while (GetHeight(cur) > target_h) {
                if (!LowerTile(cur)) break;
                ++modified;
            }
        }
    }
    return modified;
}

bool WorldMap::PlantTree(TileCoord c) {
    if (!IsBuildable(c)) {
        return false;
    }
    TileData& t = tiles_[static_cast<size_t>(c.y) * static_cast<size_t>(width_) +
                         static_cast<size_t>(c.x)];
    if (t.terrain == TerrainType::Forest) {
        return false;
    }
    t.terrain = TerrainType::Forest;
    ++map_version_;
    return true;
}

bool WorldMap::ClearTileTerrain(TileCoord c) {
    if (!IsInBounds(c)) {
        return false;
    }
    TileData& t = tiles_[static_cast<size_t>(c.y) * static_cast<size_t>(width_) +
                         static_cast<size_t>(c.x)];
    if (t.terrain == TerrainType::Forest) {
        t.terrain = (t.height >= 3u) ? TerrainType::Hill : TerrainType::Grass;
        ++map_version_;
        return true;
    }
    return false;
}

void WorldMap::Serialize(BinaryWriter& w) const {
    w.WriteI32(width_);
    w.WriteI32(height_);
    w.WriteU64(map_version_);
    w.WriteU32(static_cast<uint32_t>(tiles_.size()));
    for (const TileData& t : tiles_) {
        w.WriteU8(t.height);
        w.WriteU8(static_cast<uint8_t>(t.terrain));
    }
    w.WriteU32(static_cast<uint32_t>(corner_heights_.size()));
    for (const uint8_t ch : corner_heights_) {
        w.WriteU8(ch);
    }
}

bool WorldMap::Deserialize(BinaryReader& r) {
    int32_t w_val = 0;
    int32_t h_val = 0;
    uint64_t ver = 0;
    uint32_t count = 0;
    if (!r.ReadI32(w_val) || !r.ReadI32(h_val) || !r.ReadU64(ver) || !r.ReadU32(count)) {
        return false;
    }
    if (w_val < 0 || h_val < 0) {
        return false;
    }
    if (static_cast<size_t>(count) != static_cast<size_t>(w_val) * static_cast<size_t>(h_val)) {
        return false;
    }
    if (static_cast<size_t>(count) > r.Remaining() / 2u) {
        return false;
    }

    std::vector<TileData> loaded(count);
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t h = 0;
        uint8_t t = 0;
        if (!r.ReadU8(h) || !r.ReadU8(t) || t > static_cast<uint8_t>(TerrainType::FarmField)) {
            return false;
        }
        loaded[i] = TileData{h, static_cast<TerrainType>(t)};
    }

    uint32_t corner_count = 0;
    if (!r.ReadU32(corner_count) || static_cast<size_t>(corner_count) > r.Remaining()) {
        return false;
    }
    std::vector<uint8_t> loaded_corners(corner_count);
    for (uint32_t i = 0; i < corner_count; ++i) {
        if (!r.ReadU8(loaded_corners[i])) {
            return false;
        }
    }

    width_ = w_val;
    height_ = h_val;
    map_version_ = ver;
    tiles_ = std::move(loaded);
    corner_heights_ = std::move(loaded_corners);
    return true;
}

void PopulateStarterWorld(
    SimulationEngine& engine,
    uint64_t seed,
    int32_t width,
    int32_t height,
    bool with_starter_line) {
    engine.SetEconomyCostsEnabled(true);
    engine.Map().Generate(seed, width, height);
    const WorldMap& map = engine.Map();

    const CompanyId company = engine.AddCompany(250000, 100000, 500000);

    Pcg32 rng(seed ^ 0x51A7E123ULL);
    auto find_buildable_near = [&](int32_t target_x, int32_t target_y) -> TileCoord {
        const int32_t cx = std::clamp(target_x, 2, std::max(2, map.Width() - 3));
        const int32_t cy = std::clamp(target_y, 2, std::max(2, map.Height() - 3));
        for (int32_t r = 0; r < 10; ++r) {
            for (int32_t dy = -r; dy <= r; ++dy) {
                for (int32_t dx = -r; dx <= r; ++dx) {
                    const TileCoord c{cx + dx, cy + dy, 0};
                    if (map.IsBuildable(c)) {
                        return TileCoord{c.x, c.y, map.GetHeight(c)};
                    }
                }
            }
        }
        return TileCoord{cx, cy, map.GetHeight({cx, cy, 0})};
    };

    const std::array<std::pair<int32_t, int32_t>, 5> town_anchors{{
        {width / 4, height / 4},
        {(width * 3) / 4, height / 4},
        {width / 2, height / 2},
        {width / 4, (height * 3) / 4},
        {(width * 3) / 4, (height * 3) / 4},
    }};
    std::vector<TownId> town_ids;
    for (size_t i = 0; i < town_anchors.size(); ++i) {
        const int32_t jx = static_cast<int32_t>(rng.NextRange(5u)) - 2;
        const int32_t jy = static_cast<int32_t>(rng.NextRange(5u)) - 2;
        const TileCoord tpos = find_buildable_near(town_anchors[i].first + jx, town_anchors[i].second + jy);
        const uint32_t pop = 450u + rng.NextRange(900u);
        town_ids.push_back(engine.AddTown(tpos, pop));
    }

    const std::array<CargoTypeId, 6> ind_cargos{
        CargoTypeId{1},  // Coal
        CargoTypeId{8},  // Iron Ore
        CargoTypeId{7},  // Wood
        CargoTypeId{6},  // Grain
        CargoTypeId{9},  // Steel
        CargoTypeId{5},  // Goods
    };
    const std::array<std::pair<int32_t, int32_t>, 6> ind_anchors{{
        {width / 3, height / 3},
        {width / 2 + 8, height / 3},
        {width / 5, height / 2 + 4},
        {(width * 4) / 5, height / 2 - 4},
        {width / 3, (height * 2) / 3},
        {(width * 2) / 3, (height * 2) / 3},
    }};
    std::vector<TileCoord> ind_tiles;
    for (size_t i = 0; i < ind_anchors.size(); ++i) {
        const TileCoord ipos = find_buildable_near(ind_anchors[i].first, ind_anchors[i].second);
        ind_tiles.push_back(ipos);
        (void)engine.AddIndustry(ipos, ind_cargos[i], static_cast<uint16_t>(18u + (i % 3u) * 6u));
    }

    if (with_starter_line && !ind_tiles.empty() && !town_ids.empty()) {
        const TileCoord start_tile = ind_tiles[0];
        const TileCoord end_tile = engine.Towns()[town_ids[2].value].tile;

        const StationId st_mine = engine.AddStation(company, town_ids[0], start_tile, 4);
        const StationId st_town = engine.AddStation(company, town_ids[2], end_tile, 4);
        engine.Stations().GetStation(st_town).accepts_cargo[1] = true;
        engine.Stations().GetStation(st_town).accepts_cargo[0] = true;

        // Place a starter Depot adjacent to the Coal Mine station.
        const TileCoord depot_tile = find_buildable_near(start_tile.x - 1, start_tile.y);
        (void)engine.AddDepot(company, depot_tile, Direction::E);

        std::vector<TileCoord> path_tiles;
        TileCoord cur = start_tile;
        path_tiles.push_back(cur);
        while (cur.x != end_tile.x) {
            cur.x += (end_tile.x > cur.x) ? 1 : -1;
            cur.z = map.GetHeight(cur);
            path_tiles.push_back(cur);
        }
        while (cur.y != end_tile.y) {
            cur.y += (end_tile.y > cur.y) ? 1 : -1;
            cur.z = map.GetHeight(cur);
            path_tiles.push_back(cur);
        }

        if (path_tiles.size() >= 2u) {
            EdgeId first_edge = EdgeId::Invalid();
            NodeId prev_node = engine.Track().FindOrAddNode(
                path_tiles[0],
                TileCenterSubTileWithHeight(path_tiles[0], path_tiles[0].z));

            for (size_t i = 1; i < path_tiles.size(); ++i) {
                const TileCoord a = path_tiles[i - 1];
                const TileCoord b = path_tiles[i];
                const NodeId next_node = engine.Track().FindOrAddNode(
                    b,
                    TileCenterSubTileWithHeight(b, b.z));
                const Direction dir = DirectionBetween(a, b);
                const SlopeType slope = map.ComputeSlope(a, b);
                const auto [fwd, rev] =
                    engine.Track().AddBidirectionalEdgePair(prev_node, next_node, dir, slope);
                (void)rev;
                if (!first_edge.IsValid()) {
                    first_edge = fwd;
                }
                if (i == path_tiles.size() / 2u) {
                    (void)engine.Track().SetSignal(fwd, SignalKind::TwoWay);
                }
                prev_node = next_node;
            }

            if (first_edge.IsValid()) {
                (void)engine.AddTrain(
                    company,
                    first_edge,
                    CargoTypeId{1},
                    3,
                    40,
                    100,
                    24,
                    {
                        OrderEntry{st_mine, true, false},
                        OrderEntry{st_town, false, true},
                    });
            }
        }

        // Starter Town Road + Sonnville Cross-Street Grid + Road Depot + 2 City Buses
        const TileCoord road_start = engine.Towns()[town_ids[0].value].tile;
        const TileCoord road_end = engine.Towns()[town_ids[2].value].tile;

        // Build Sonnville cross-streets around Town 0 (matching classic TTD town grid)
        for (int32_t d = -3; d <= 3; ++d) {
            (void)engine.AddRoadTile(TileCoord{road_start.x + d, road_start.y, 0});
            (void)engine.AddRoadTile(TileCoord{road_start.x, road_start.y + d, 0});
        }
        (void)engine.AddRoadTile(TileCoord{road_start.x + 1, road_start.y - 2, 0});
        (void)engine.AddRoadTile(TileCoord{road_start.x + 2, road_start.y - 2, 0});

        std::vector<TileCoord> road_route;
        TileCoord rcur = road_start;
        road_route.push_back(rcur);
        (void)engine.AddRoadTile(rcur);
        while (rcur.x != road_end.x) {
            rcur.x += (road_end.x > rcur.x) ? 1 : -1;
            rcur.z = map.GetHeight(rcur);
            (void)engine.AddRoadTile(rcur);
            road_route.push_back(rcur);
        }
        while (rcur.y != road_end.y) {
            rcur.y += (road_end.y > rcur.y) ? 1 : -1;
            rcur.z = map.GetHeight(rcur);
            (void)engine.AddRoadTile(rcur);
            road_route.push_back(rcur);
        }
        if (road_route.size() >= 2u) {
            // Place starter Road Depot next to the N-S road, facing East onto the road
            const TileCoord rdep = find_buildable_near(road_start.x - 1, road_start.y - 2);
            (void)engine.AddRoadDepot(company, rdep, Direction::E);
            (void)engine.AddRoadVehicle(company, RoadVehicleKind::Bus, CargoTypeId{0}, road_route, 18u);
            std::vector<TileCoord> rev_route(road_route.rbegin(), road_route.rend());
            (void)engine.AddRoadVehicle(company, RoadVehicleKind::Bus, CargoTypeId{0}, std::move(rev_route), 16u);
        }
    }
}

}  // namespace ttd3d::sim
