#pragma once

#include "presentation_3d/NativeRoadSurface.hpp"

namespace ttd3d::presentation {

enum class NativeOverheadKind : uint8_t { Rail, Road };

// Directional masks come from OpenTTD. A zero mask emits no geometry.
struct NativeCatenaryTile {
    NativeRoadTileInput surface{};
    uint8_t rail_track_bits = 0;
    uint8_t road_bits = 0;
    uint8_t tram_bits = 0;
    bool allow_rail_masts = true;
    bool detailed = true;
};

void AppendNativeTileCatenary(const NativeCatenaryTile& tile, MeshData& mesh);

// Endpoints are at the surface or deck rather than wire height. The route is
// supplied by the native endpoint geometry, including the visible tunnel mouth.
void AppendNativeCatenaryStraight(Vec3f start, Vec3f end, NativeOverheadKind kind,
    bool add_mast, bool detailed, MeshData& mesh);

} // namespace ttd3d::presentation
