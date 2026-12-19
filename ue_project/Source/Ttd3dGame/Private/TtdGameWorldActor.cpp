#include "TtdGameWorldActor.h"
#include "TtdNativeSpeedText.h"
#include "TtdNativeSnapshotPublication.h"
#include "TtdNativeSessionOwnership.h"
#include "TtdNativeWaypointRequestToken.h"
#include "presentation_3d/NativeTownAuthorityZone.hpp"
#include "presentation_3d/NativeStartupFraming.hpp"
#include "presentation_3d/NativeHeightmapOptions.hpp"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Containers/StringConv.h"
#include "HAL/PlatformMisc.h"

#include <array>
#include <bit>
#include <cstring>
#include <span>
#include "Misc/Crc.h"
#include "Misc/ConfigCacheIni.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshAttributes.h"
#include "TtdCameraPawn.h"
#include "TtdPlayerController.h"
#include "UObject/ConstructorHelpers.h"
#include "presentation_3d/FacilityModels.hpp"
#include "presentation_3d/ProceduralModels.hpp"
#include "presentation_3d/NativeRoadSurface.hpp"
#include "presentation_3d/NativeRoadStopPresentation.hpp"
#include "presentation_3d/NativeIndustryVisual.hpp"
#include "presentation_3d/NativeRoadVehicleBody.hpp"
#include "presentation_3d/NativePlacementPreview.hpp"
#include "presentation_3d/NativeRailPath.hpp"
#include "presentation_3d/NativeRailStationPresentation.hpp"
#include "presentation_3d/NativeBridgeSpan.hpp"
#include "presentation_3d/NativeClimatePalette.hpp"
#include "presentation_3d/NativeCatenary.hpp"
#include "presentation_3d/NativeTerrainAppearance.hpp"
#include "presentation_3d/NativeTerrainRefresh.hpp"
#include "presentation_3d/NativeDiagDirection.hpp"
#include "presentation_3d/NativeVehiclePresentation.hpp"
#include "presentation_3d/TownBuildingModels.hpp"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace
{
constexpr TCHAR NativeTransparencySection[] = TEXT("TTD3D.NativeTransparency");
const FName TransparentMaterialSlot(TEXT("AboveGround"));

ttd3d::presentation::Vec3f CatenaryPosition(const FVector& Position)
{
    return {static_cast<float>(Position.X), static_cast<float>(Position.Y), static_cast<float>(Position.Z)};
}

bool HasExpectedOpenTTDBridgeMarker(const FString& Executable)
{
    TArray<uint8> Image;
    if (!FFileHelper::LoadFileToArray(Image, *Executable)) return false;

    const char* Expected = Ttd3dBridge::SHARED_MEMORY_NAME;
    const int32 ExpectedLength = static_cast<int32>(std::strlen(Expected));
    const int32 LastOffset = Image.Num() - ExpectedLength;
    for (int32 Offset = 0; Offset <= LastOffset; ++Offset)
    {
        if (Image[Offset] == static_cast<uint8>(Expected[0]) &&
            std::memcmp(Image.GetData() + Offset, Expected, ExpectedLength) == 0)
        {
            return true;
        }
    }
    return false;
}

#if PLATFORM_WINDOWS
struct FHideProcessWindowContext
{
    DWORD ProcessId = 0;
    bool bFoundWindow = false;
};

BOOL CALLBACK HideProcessWindow(HWND Window, LPARAM Parameter)
{
    auto* Context = reinterpret_cast<FHideProcessWindowContext*>(Parameter);
    DWORD WindowProcessId = 0;
    GetWindowThreadProcessId(Window, &WindowProcessId);
    if (WindowProcessId != Context->ProcessId || (GetWindowLongPtr(Window, GWL_STYLE) & WS_CHILD) != 0)
        return static_cast<BOOL>(1);

    Context->bFoundWindow = true;
    if (IsWindowVisible(Window)) ShowWindow(Window, SW_HIDE);
    return static_cast<BOOL>(1);
}

bool HideProcessWindows(uint32 ProcessId)
{
    if (ProcessId == 0) return false;
    FHideProcessWindowContext Context{ProcessId, false};
    EnumWindows(HideProcessWindow, reinterpret_cast<LPARAM>(&Context));
    return Context.bFoundWindow;
}
#endif

FTransform ToUnrealTransform(const ttd3d::presentation::Transform3D& In)
{
    return FTransform(
        FQuat(In.rotation.x, In.rotation.y, In.rotation.z, In.rotation.w),
        FVector(In.position.x, In.position.y, In.position.z),
        FVector(In.scale.x, In.scale.y, In.scale.z));
}

UMaterialInstanceDynamic* CreateColoredMaterial(
    UObject* Outer,
    UMaterialInterface* BaseMat,
    const FLinearColor& Color)
{
    if (!BaseMat)
    {
        return nullptr;
    }
    UMaterialInstanceDynamic* Dyn = UMaterialInstanceDynamic::Create(BaseMat, Outer);
    if (Dyn)
    {
        Dyn->SetVectorParameterValue(TEXT("Color"), Color);
        Dyn->SetVectorParameterValue(TEXT("BaseColor"), Color);
    }
    return Dyn;
}

UStaticMesh* BuildRuntimeStaticMesh(
    UObject* Outer,
    const ttd3d::presentation::MeshData& AboveGround,
    UMaterialInterface* Mat,
    const ttd3d::presentation::MeshData* Ground = nullptr)
{
    if (!AboveGround.IsValid() || AboveGround.positions.empty())
    {
        return nullptr;
    }

    FMeshDescription Desc;
    FStaticMeshAttributes Attr(Desc);
    Attr.Register();

    TVertexAttributesRef<FVector3f> VertexPositions = Attr.GetVertexPositions();
    TVertexInstanceAttributesRef<FVector3f> VertexNormals = Attr.GetVertexInstanceNormals();
    TVertexInstanceAttributesRef<FVector3f> VertexTangents = Attr.GetVertexInstanceTangents();
    TVertexInstanceAttributesRef<float> VertexBinormalSigns = Attr.GetVertexInstanceBinormalSigns();
    TVertexInstanceAttributesRef<FVector2f> VertexUVs = Attr.GetVertexInstanceUVs();
    TVertexInstanceAttributesRef<FVector4f> VertexColors = Attr.GetVertexInstanceColors();

    auto AppendSection = [&](const ttd3d::presentation::MeshData& Data, FName SlotName)
    {
        const FPolygonGroupID PolyGroup = Desc.CreatePolygonGroup();
        Attr.GetPolygonGroupMaterialSlotNames()[PolyGroup] = SlotName;

        TArray<FVertexID> VertIDs;
        VertIDs.SetNum(static_cast<int32>(Data.positions.size()));
        for (size_t i = 0; i < Data.positions.size(); ++i)
        {
            const FVertexID Vid = Desc.CreateVertex();
            const auto& P = Data.positions[i];
            VertexPositions[Vid] = FVector3f(P.x, P.y, P.z);
            VertIDs[static_cast<int32>(i)] = Vid;
        }

        const bool bHasColors = (Data.colors.size() == Data.positions.size());
        for (size_t t = 0; t + 2 < Data.indices.size(); t += 3)
        {
            TArray<FVertexInstanceID> TriInsts;
            TriInsts.SetNum(3);
            for (int k = 0; k < 3; ++k)
            {
                const uint32_t idx = Data.indices[t + k];
                const FVertexInstanceID Vi = Desc.CreateVertexInstance(VertIDs[static_cast<int32>(idx)]);
                const auto& N = Data.normals[idx];
                const auto& UV = Data.uvs[idx];
                const FVector3f NormF(N.x, N.y, N.z);
                FVector3f TangF = FVector3f::CrossProduct(FVector3f(0.0f, 0.0f, 1.0f), NormF);
                if (TangF.SizeSquared() < 1e-4f)
                {
                    TangF = FVector3f(1.0f, 0.0f, 0.0f);
                }
                else
                {
                    TangF.Normalize();
                }
                VertexNormals[Vi] = NormF;
                VertexTangents[Vi] = TangF;
                VertexBinormalSigns[Vi] = 1.0f;
                VertexUVs.Set(Vi, 0, FVector2f(UV.x, UV.y));
                if (bHasColors)
                {
                    const auto& C = Data.colors[idx];
                    const float LinR = FMath::Pow(FMath::Clamp(C.x, 0.0f, 1.0f), 2.2f);
                    const float LinG = FMath::Pow(FMath::Clamp(C.y, 0.0f, 1.0f), 2.2f);
                    const float LinB = FMath::Pow(FMath::Clamp(C.z, 0.0f, 1.0f), 2.2f);
                    VertexColors[Vi] = FVector4f(LinR, LinG, LinB, 1.0f);
                }
                else
                {
                    VertexColors[Vi] = FVector4f(0.6f, 0.6f, 0.6f, 1.0f);
                }
                TriInsts[k] = Vi;
            }
            Desc.CreatePolygon(PolyGroup, TriInsts);
        }
    };
    static const FName AlwaysVisibleSlot(TEXT("Default"));
    const bool bHasGround = Ground && Ground->IsValid() && !Ground->positions.empty();
    if (bHasGround) AppendSection(*Ground, AlwaysVisibleSlot);
    AppendSection(AboveGround, bHasGround ? TransparentMaterialSlot : AlwaysVisibleSlot);

    UStaticMesh* Mesh = NewObject<UStaticMesh>(Outer);
    if (!Mesh)
    {
        return nullptr;
    }
    auto AddSlot = [&](FName SlotName)
    {
        FStaticMaterial Material(Mat, SlotName);
        Material.UVChannelData.bInitialized = true;
        Mesh->GetStaticMaterials().Add(Material);
    };
    AddSlot(AlwaysVisibleSlot);
    if (bHasGround) AddSlot(TransparentMaterialSlot);

    UStaticMesh::FBuildMeshDescriptionsParams Params;
    Params.bBuildSimpleCollision = false;
    Params.bFastBuild = true;
    TArray<const FMeshDescription*> Descs;
    Descs.Add(&Desc);
    Mesh->BuildFromMeshDescriptions(Descs, Params);
    for (FStaticMaterial& Material : Mesh->GetStaticMaterials())
        Material.UVChannelData.bInitialized = true;
    Mesh->CalculateExtendedBounds();
    return Mesh;
}

void UploadMeshToProcComp(
    UProceduralMeshComponent* Comp,
    const ttd3d::presentation::MeshData& Mesh,
    bool bCreateCollision)
{
    if (!Comp)
    {
        return;
    }
    if (!Mesh.IsValid() || Mesh.positions.empty())
    {
        Comp->ClearAllMeshSections();
        return;
    }

    TArray<FVector> Vertices;
    TArray<FVector> Normals;
    TArray<FVector2D> UVs;
    TArray<FColor> Colors;
    TArray<int32> Triangles;

    const int32 VCount = static_cast<int32>(Mesh.positions.size());
    Vertices.Reserve(VCount);
    Normals.Reserve(VCount);
    UVs.Reserve(VCount);
    Triangles.Reserve(static_cast<int32>(Mesh.indices.size()));

    const bool bHasColors = (Mesh.colors.size() == Mesh.positions.size());
    if (bHasColors)
    {
        Colors.Reserve(VCount);
    }

    for (size_t i = 0; i < Mesh.positions.size(); ++i)
    {
        const auto& P = Mesh.positions[i];
        const auto& N = Mesh.normals[i];
        const auto& UV = Mesh.uvs[i];
        Vertices.Emplace(P.x, P.y, P.z);
        Normals.Emplace(N.x, N.y, N.z);
        UVs.Emplace(UV.x, UV.y);
        if (bHasColors)
        {
            const auto& C = Mesh.colors[i];
            const uint8 R = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(C.x * 255.0f), 0, 255));
            const uint8 G = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(C.y * 255.0f), 0, 255));
            const uint8 B = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(C.z * 255.0f), 0, 255));
            Colors.Emplace(R, G, B, 255);
        }
    }

    for (const uint32_t Idx : Mesh.indices)
    {
        Triangles.Add(static_cast<int32>(Idx));
    }

    TArray<FProcMeshTangent> EmptyTangents;
    Comp->CreateMeshSection(
        0,
        Vertices,
        Triangles,
        Normals,
        UVs,
        Colors,
        EmptyTangents,
        bCreateCollision);
}

ttd3d::sim::Direction DirectionBetweenTiles(ttd3d::sim::TileCoord A, ttd3d::sim::TileCoord B)
{
    const int32 Dx = B.x - A.x;
    const int32 Dy = B.y - A.y;
    if (Dx > 0 && Dy == 0) return ttd3d::sim::Direction::E;
    if (Dx < 0 && Dy == 0) return ttd3d::sim::Direction::W;
    if (Dx == 0 && Dy > 0) return ttd3d::sim::Direction::S;
    if (Dx == 0 && Dy < 0) return ttd3d::sim::Direction::N;
    if (Dx > 0 && Dy < 0) return ttd3d::sim::Direction::NE;
    if (Dx > 0 && Dy > 0) return ttd3d::sim::Direction::SE;
    if (Dx < 0 && Dy > 0) return ttd3d::sim::Direction::SW;
    return ttd3d::sim::Direction::NW;
}

FLinearColor NativeTileColor(const Ttd3dBridge::TileRecord& Tile, uint8 Landscape = 0)
{
    // Layered value noise varies native ground smoothly across the map instead
    // of repeating the old four-tile color blocks. OpenTTD's tile classes still
    // select the land cover; noise only supplies low-amplitude natural detail.
    const float Variation = ttd3d::presentation::NativeTerrainColorVariation(Tile.x, Tile.y);
    const bool bSnow = (Tile.feature_flags & Ttd3dBridge::SurfaceSnow) != 0 && Tile.tile_type != 6;
    const bool bDesert = (Tile.feature_flags & Ttd3dBridge::SurfaceDesert) != 0 && Tile.tile_type != 6;
    const bool bRainforest = (Tile.feature_flags & Ttd3dBridge::SurfaceRainforest) != 0 && Tile.tile_type != 6;
    if (bSnow || bDesert)
    {
        const ttd3d::presentation::Vec3f C = ttd3d::presentation::NativeClimateGroundColor(
            Landscape, bSnow, bDesert, bRainforest, Tile.corner_north_height);
        return FLinearColor(C.x + Variation, C.y + Variation, C.z + Variation * 0.5f, 1.0f);
    }
    switch (Tile.tile_type)
    {
        case 0:
        {
            const uint8 Ground = Tile.reserved & Ttd3dBridge::CLEAR_GROUND_MASK;
            const uint8 Density = (Tile.reserved & Ttd3dBridge::CLEAR_DENSITY_MASK) >> Ttd3dBridge::CLEAR_DENSITY_SHIFT;
            if (Ground == 5) return FLinearColor(0.66f + Variation, 0.50f + Variation, 0.29f + Variation * 0.5f, 1.0f); // Desert
            if (Ground == 2) return FLinearColor(0.36f + Variation, 0.36f + Variation, 0.34f + Variation, 1.0f); // Rocks
            if (Ground == 1) return FLinearColor(0.31f + Variation, 0.34f + Variation, 0.23f + Variation, 1.0f); // Rough
            if (Ground == 3)
            {
                const uint32 Stage = Tile.entity_id & 0x0Fu;
                if (Stage == 0) return FLinearColor(0.40f + Variation, 0.31f + Variation, 0.18f + Variation * 0.5f, 1.0f); // Newly ploughed
                if (Stage <= 3) return FLinearColor(0.34f + Variation, 0.35f + Variation, 0.17f + Variation * 0.5f, 1.0f); // Young crop
                if (Stage <= 7) return FLinearColor(0.34f + Variation, 0.42f + Variation, 0.18f + Variation * 0.5f, 1.0f); // Growing crop
                return FLinearColor(0.50f + Variation, 0.40f + Variation, 0.20f + Variation * 0.5f, 1.0f); // Harvest / hay
            }
            if ((Tile.feature_flags & Ttd3dBridge::SurfaceRainforest) != 0)
                return FLinearColor(0.12f + Variation, 0.32f + Variation, 0.16f + Variation, 1.0f);
            const float GroundWear = static_cast<float>(Density) * 0.008f;
            const ttd3d::presentation::Vec3f C = ttd3d::presentation::NativeClimateGroundColor(
                Landscape, false, false, bRainforest, Tile.corner_north_height);
            return FLinearColor(C.x + Variation - GroundWear, C.y + Variation - GroundWear, C.z + Variation - GroundWear, 1.0f); // Grass
        }
        // Rail ballast/sleepers and road carriageways/curbs are rendered as 3D
        // geometry on top of the terrain. Keep the underlying terrain continuous
        // grass/ground (matching houses) so diagonal rails and roads do not create
        // solid grey square tile staircases.
        case 1:
        case 2:
        case 3:
        {
            const ttd3d::presentation::Vec3f C = ttd3d::presentation::NativeClimateGroundColor(
                Landscape, false, false, bRainforest, Tile.corner_north_height);
            return FLinearColor(C.x + Variation, C.y + Variation, C.z + Variation, 1.0f);
        }
        case 4: return FLinearColor(0.12f, 0.31f, 0.12f, 1.0f); // Trees
        case 5: return FLinearColor(0.40f, 0.39f, 0.35f, 1.0f); // Station
        case 6:
        {
            if ((Tile.reserved & 0x07u) == 2u) return FLinearColor(0.07f, 0.24f, 0.40f, 1.0f); // Lock basin
            const uint8 WaterClass = (Tile.reserved >> 3) & 0x03u;
            if (WaterClass == 0) return FLinearColor(0.035f, 0.16f, 0.32f, 1.0f); // Sea
            if (WaterClass == 2) return FLinearColor(0.08f, 0.31f, 0.38f, 1.0f); // River
            return FLinearColor(0.07f, 0.28f, 0.46f, 1.0f); // Canal
        }
        case 8: return FLinearColor(0.45f + Variation * 0.5f, 0.44f + Variation * 0.5f, 0.42f + Variation * 0.5f, 1.0f); // Industry compound apron
        case 9: return FLinearColor(0.36f, 0.34f, 0.31f, 1.0f); // Tunnel / bridge head
        case 10: return FLinearColor(0.33f, 0.38f, 0.32f, 1.0f); // Object
        default: return FLinearColor(0.35f, 0.35f, 0.35f, 1.0f);
    }
}

void AppendNativeTriangle(
    ttd3d::presentation::MeshData& Mesh,
    const FVector& A,
    const FVector& B,
    const FVector& C,
    const FLinearColor& ColorA,
    const FLinearColor& ColorB,
    const FLinearColor& ColorC,
    float UVScale)
{
    FVector Normal = FVector::CrossProduct(B - A, C - A).GetSafeNormal();
    if (Normal.Z < 0.0f) Normal *= -1.0f;
    const uint32 Base = static_cast<uint32>(Mesh.positions.size());
    const FVector Positions[] = {A, B, C};
    const FLinearColor Colors[] = {ColorA, ColorB, ColorC};
    for (int32 Corner = 0; Corner < 3; ++Corner)
    {
        const FVector& P = Positions[Corner];
        const FLinearColor& Color = Colors[Corner];
        Mesh.positions.push_back({static_cast<float>(P.X), static_cast<float>(P.Y), static_cast<float>(P.Z)});
        Mesh.normals.push_back({static_cast<float>(Normal.X), static_cast<float>(Normal.Y), static_cast<float>(Normal.Z)});
        // Use continuous world-space UVs so the terrain detail material actually
        // samples its textures and adjacent native chunks meet without seams.
        Mesh.uvs.push_back({static_cast<float>(P.X) * UVScale, static_cast<float>(P.Y) * UVScale});
        Mesh.colors.push_back({Color.R, Color.G, Color.B});
    }
    // Unreal's front-face test uses the opposite cross-product order from
    // CrossProduct(B - A, C - A). Keep the authored upward normal, but reverse
    // the native triangle indices so terrain and ribbons are not back-face culled.
    Mesh.indices.insert(Mesh.indices.end(), {Base, Base + 2, Base + 1});
}

void AppendNativeTriangle(
    ttd3d::presentation::MeshData& Mesh,
    const FVector& A,
    const FVector& B,
    const FVector& C,
    const FLinearColor& Color,
    float UVScale)
{
    AppendNativeTriangle(Mesh, A, B, C, Color, Color, Color, UVScale);
}

void AppendNativeBox(
    ttd3d::presentation::MeshData& Mesh,
    const FVector& Center,
    const FVector& Size,
    const FLinearColor& Color,
    float UVScale)
{
    const FVector H = Size * 0.5f;
    const FVector P000 = Center + FVector(-H.X, -H.Y, -H.Z);
    const FVector P100 = Center + FVector( H.X, -H.Y, -H.Z);
    const FVector P110 = Center + FVector( H.X,  H.Y, -H.Z);
    const FVector P010 = Center + FVector(-H.X,  H.Y, -H.Z);
    const FVector P001 = Center + FVector(-H.X, -H.Y,  H.Z);
    const FVector P101 = Center + FVector( H.X, -H.Y,  H.Z);
    const FVector P111 = Center + FVector( H.X,  H.Y,  H.Z);
    const FVector P011 = Center + FVector(-H.X,  H.Y,  H.Z);
    const auto Quad = [&](const FVector& A, const FVector& B, const FVector& C, const FVector& D)
    {
        AppendNativeTriangle(Mesh, A, B, C, Color, UVScale);
        AppendNativeTriangle(Mesh, A, C, D, Color, UVScale);
    };
    Quad(P001, P101, P111, P011);
    Quad(P000, P010, P110, P100);
    Quad(P000, P001, P011, P010);
    Quad(P100, P110, P111, P101);
    Quad(P010, P011, P111, P110);
    Quad(P000, P100, P101, P001);
}

void AppendNativeRibbon(
    ttd3d::presentation::MeshData& Mesh,
    const FVector& Start,
    const FVector& End,
    float Width,
    const FLinearColor& Color,
    float UVScale)
{
    FVector Direction = End - Start;
    Direction.Z = 0.0f;
    if (Direction.IsNearlyZero()) return;
    Direction.Normalize();
    const FVector Side(-Direction.Y, Direction.X, 0.0f);
    const FVector A = Start + Side * (Width * 0.5f);
    const FVector B = Start - Side * (Width * 0.5f);
    const FVector C = End - Side * (Width * 0.5f);
    const FVector D = End + Side * (Width * 0.5f);
    AppendNativeTriangle(Mesh, A, B, C, Color, UVScale);
    AppendNativeTriangle(Mesh, A, C, D, Color, UVScale);
}

void AppendNativeRailTrack(
    ttd3d::presentation::MeshData& Mesh,
    uint8 TrackBit,
    float X,
    float Y,
    float TileSize,
    float ZNorth,
    float ZEast,
    float ZSouth,
    float ZWest,
    float RailHeight,
    float Width,
    float UVScale,
    const FLinearColor& Color)
{
    using namespace ttd3d::presentation;
    if (TrackBit >= kNativeRailPaths.size()) return;
    const NativeRailPath& Path = kNativeRailPaths[TrackBit];
    auto WorldPoint = [&](Vec2f Local)
    {
        const float GroundZ = SampleNativeRailPathZ(Local, ZNorth, ZEast, ZSouth, ZWest);
        return FVector(X + Local.x * TileSize, Y + Local.y * TileSize, GroundZ + RailHeight);
    };
    auto TangentAt = [&Path](float T)
    {
        const Vec2f Tangent = Path.Tangent(T);
        return FVector2D(Tangent.x, Tangent.y).GetSafeNormal();
    };

    constexpr int32 RailSegments = 16;
    TArray<FVector> Centerline;
    Centerline.Reserve(RailSegments + 1);
    for (int32 Segment = 0; Segment <= RailSegments; ++Segment)
    {
        const float T = static_cast<float>(Segment) / static_cast<float>(RailSegments);
        Centerline.Add(WorldPoint(Path.Point(T)));
    }

    // Ballast bed, sampled through the centerline with a small +/-65cm end miter
    // overlap so 45-degree straight-to-diagonal junctions close cleanly with no V-gap.
    const FVector2D StartTangent = TangentAt(0.0f);
    const FVector2D EndTangent = TangentAt(1.0f);
    constexpr float EndMiterCm = 65.0f;
    const FVector StartExt(StartTangent.X * EndMiterCm, StartTangent.Y * EndMiterCm, 0.0f);
    const FVector EndExt(EndTangent.X * EndMiterCm, EndTangent.Y * EndMiterCm, 0.0f);
    for (int32 Segment = 1; Segment < Centerline.Num(); ++Segment)
    {
        const FVector A = (Segment == 1) ? (Centerline[0] - StartExt) : Centerline[Segment - 1];
        const FVector B = (Segment == Centerline.Num() - 1) ? (Centerline[Segment] + EndExt) : Centerline[Segment];
        AppendNativeRibbon(Mesh, A, B, Width, Color, UVScale);
    }

    const FLinearColor SleeperColor(0.20f, 0.11f, 0.05f, 1.0f);
    const FLinearColor RailColor(0.84f, 0.87f, 0.90f, 1.0f);
    float PathLength = 0.0f;
    for (int32 Segment = 1; Segment < Centerline.Num(); ++Segment)
    {
        PathLength += FVector::Dist2D(Centerline[Segment - 1], Centerline[Segment]);
    }

    const int32 SleeperCount = FMath::Max(2, FMath::RoundToInt(PathLength / 140.0f));
    for (int32 Sleeper = 0; Sleeper < SleeperCount; ++Sleeper)
    {
        const float T = (static_cast<float>(Sleeper) + 0.5f) / static_cast<float>(SleeperCount);
        const FVector CenterPoint = WorldPoint(Path.Point(T)) + FVector(0.0f, 0.0f, 10.0f);
        const FVector2D Tangent = TangentAt(T);
        const FVector2D Side(-Tangent.Y, Tangent.X);
        const FVector Across(Side.X * 145.0f, Side.Y * 145.0f, 0.0f);
        AppendNativeRibbon(Mesh, CenterPoint - Across, CenterPoint + Across, 42.0f, SleeperColor, UVScale);
    }

    constexpr float GaugeHalfWidth = 60.0f;
    for (float RailOffset : {-GaugeHalfWidth, GaugeHalfWidth})
    {
        for (int32 Segment = 1; Segment < Centerline.Num(); ++Segment)
        {
            const float T0 = static_cast<float>(Segment - 1) / static_cast<float>(RailSegments);
            const float T1 = static_cast<float>(Segment) / static_cast<float>(RailSegments);
            const FVector2D Side0(-TangentAt(T0).Y, TangentAt(T0).X);
            const FVector2D Side1(-TangentAt(T1).Y, TangentAt(T1).X);
            FVector RailStart = Centerline[Segment - 1] + FVector(Side0.X * RailOffset, Side0.Y * RailOffset, 24.0f);
            FVector RailEnd = Centerline[Segment] + FVector(Side1.X * RailOffset, Side1.Y * RailOffset, 24.0f);
            if (Segment == 1) RailStart -= StartExt * 0.55f;
            if (Segment == Centerline.Num() - 1) RailEnd += EndExt * 0.55f;
            AppendNativeRibbon(Mesh, RailStart, RailEnd, 22.0f, RailColor, UVScale);
        }
    }
}
}  // namespace

ATtdGameWorldActor::ATtdGameWorldActor()
{
    PrimaryActorTick.bCanEverTick = true;
    // The custom simulator remains available only as an explicit developer
    // demo. No level or Blueprint setting can silently substitute it for the
    // OpenTTD-authoritative game path.
    bConnectToOpenTTD = !FParse::Param(FCommandLine::Get(), TEXT("TTD3DDemoSimulation"));
    if (!bConnectToOpenTTD)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("TTD3D legacy simulation demo enabled by -TTD3DDemoSimulation; gameplay is not OpenTTD-authoritative."));
    }

    static ConstructorHelpers::FObjectFinder<UMaterialInterface> VColFinder(
        TEXT("/Game/Materials/M_TtdVertexColor.M_TtdVertexColor"));
    if (VColFinder.Succeeded())
    {
        CookedVertexColorMat = VColFinder.Object;
    }

    static ConstructorHelpers::FObjectFinder<UMaterialInterface> TerrainFinder(
        TEXT("/Game/Materials/M_TtdTerrain.M_TtdTerrain"));
    if (TerrainFinder.Succeeded())
    {
        CookedTerrainMat = TerrainFinder.Object;
    }

    static ConstructorHelpers::FObjectFinder<UMaterialInterface> WaterFinder(
        TEXT("/Game/Materials/M_TtdWater.M_TtdWater"));
    if (WaterFinder.Succeeded())
    {
        CookedWaterMat = WaterFinder.Object;
    }

    static ConstructorHelpers::FObjectFinder<UMaterialInterface> RoadFinder(
        TEXT("/Game/Materials/M_TtdRoad.M_TtdRoad"));
    if (RoadFinder.Succeeded())
    {
        CookedRoadMat = RoadFinder.Object;
    }

    static ConstructorHelpers::FObjectFinder<UMaterialInterface> BuildingFinder(
        TEXT("/Game/Materials/M_TtdBuilding.M_TtdBuilding"));
    if (BuildingFinder.Succeeded())
    {
        CookedBuildingMat = BuildingFinder.Object;
    }

    static ConstructorHelpers::FObjectFinder<UMaterialInterface> VehicleFinder(
        TEXT("/Game/Materials/M_TtdVehicle.M_TtdVehicle"));
    if (VehicleFinder.Succeeded())
    {
        CookedVehicleMat = VehicleFinder.Object;
    }

    static ConstructorHelpers::FObjectFinder<UMaterialInterface> GhostFinder(
        TEXT("/Game/Materials/M_TtdGhost.M_TtdGhost"));
    if (GhostFinder.Succeeded())
    {
        CookedGhostMat = GhostFinder.Object;
    }

    static ConstructorHelpers::FObjectFinder<UMaterialInterface> TransparencyFinder(
        TEXT("/Game/Materials/M_TtdTransparency.M_TtdTransparency"));
    if (TransparencyFinder.Succeeded())
    {
        CookedTransparencyMat = TransparencyFinder.Object;
    }

    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

    TerrainMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("TerrainMesh"));
    TerrainMeshComponent->SetupAttachment(RootComponent);
    TerrainMeshComponent->bUseAsyncCooking = true;

    WaterMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("NativeWaterMesh"));
    WaterMeshComponent->SetupAttachment(RootComponent);
    WaterMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);

    FarTerrainMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("NativeFarTerrainMesh"));
    FarTerrainMeshComponent->SetupAttachment(RootComponent);
    FarTerrainMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    FarTerrainMeshComponent->SetCanEverAffectNavigation(false);

    FarWaterMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("NativeFarWaterMesh"));
    FarWaterMeshComponent->SetupAttachment(RootComponent);
    FarWaterMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    FarWaterMeshComponent->SetCanEverAffectNavigation(false);

    TrackMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("TrackMesh"));
    TrackMeshComponent->SetupAttachment(RootComponent);
    TrackMeshComponent->bUseAsyncCooking = true;
    TrackMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);

    ReservationMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("NativeReservationMesh"));
    ReservationMeshComponent->SetupAttachment(RootComponent);
    ReservationMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ReservationMeshComponent->SetCanEverAffectNavigation(false);

    NativePreviewMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("NativePreviewMesh"));
    NativePreviewMeshComponent->SetupAttachment(RootComponent);
    NativePreviewMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    NativePreviewMeshComponent->SetCanEverAffectNavigation(false);
    NativePreviewMeshComponent->SetCastShadow(false);

    RoadMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("RoadMesh"));
    RoadMeshComponent->SetupAttachment(RootComponent);
    RoadMeshComponent->bUseAsyncCooking = true;
    RoadMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);

    StructureMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("NativeStructureMesh"));
    StructureMeshComponent->SetupAttachment(RootComponent);
    StructureMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);

    auto MakeSceneLayer = [this](const TCHAR* Name)
    {
        UProceduralMeshComponent* Component = CreateDefaultSubobject<UProceduralMeshComponent>(Name);
        Component->SetupAttachment(RootComponent);
        Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Component->SetCanEverAffectNavigation(false);
        return Component;
    };
    BridgeSpanMeshComponent = MakeSceneLayer(TEXT("NativeBridgeSpan"));
    BridgeTrackMeshComponent = MakeSceneLayer(TEXT("NativeBridgeTrack"));
    CatenaryMeshComponent = MakeSceneLayer(TEXT("NativeCatenary"));
    BridgeRoadCatenaryMeshComponent = MakeSceneLayer(TEXT("NativeBridgeRoadCatenary"));
    LowBridgeRailCatenaryMeshComponent = MakeSceneLayer(TEXT("NativeLowBridgeRailCatenary"));
    LowBridgeRoadCatenaryMeshComponent = MakeSceneLayer(TEXT("NativeLowBridgeRoadCatenary"));
    LowBridgeRailCatenaryMeshComponent->SetVisibility(false);
    LowBridgeRoadCatenaryMeshComponent->SetVisibility(false);

    auto make_ism = [&](const TCHAR* Name) -> UInstancedStaticMeshComponent*
    {
        UInstancedStaticMeshComponent* C = CreateDefaultSubobject<UInstancedStaticMeshComponent>(Name);
        C->SetupAttachment(RootComponent);
        C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        C->SetCanEverAffectNavigation(false);
        return C;
    };

    LocomotiveInstances = make_ism(TEXT("LocomotiveInstances"));
    LocomotiveDieselInstances = make_ism(TEXT("LocomotiveDieselInstances"));
    LocomotiveElectricInstances = make_ism(TEXT("LocomotiveElectricInstances"));
    LocomotiveMonorailInstances = make_ism(TEXT("LocomotiveMonorailInstances"));
    LocomotiveMaglevInstances = make_ism(TEXT("LocomotiveMaglevInstances"));
    WagonInstances = make_ism(TEXT("WagonInstances"));
    WagonPassengerInstances = make_ism(TEXT("WagonPassengerInstances"));
    WagonWoodInstances = make_ism(TEXT("WagonWoodInstances"));
    WagonGoodsInstances = make_ism(TEXT("WagonGoodsInstances"));
    WagonTankInstances = make_ism(TEXT("WagonTankInstances"));
    BusInstances = make_ism(TEXT("BusInstances"));
    TruckInstances = make_ism(TEXT("TruckInstances"));
    TankTruckInstances = make_ism(TEXT("TankTruckInstances"));
    BoxTruckInstances = make_ism(TEXT("BoxTruckInstances"));
    ShipInstances = make_ism(TEXT("ShipInstances"));
    AircraftInstances = make_ism(TEXT("AircraftInstances"));
    DepotInstances = make_ism(TEXT("DepotInstances"));
    RoadDepotInstances = make_ism(TEXT("RoadDepotInstances"));
    BusStopInstances = make_ism(TEXT("BusStopInstances"));
    DriveThroughBusStopInstances = make_ism(TEXT("DriveThroughBusStopInstances"));
    TruckStopInstances = make_ism(TEXT("TruckStopInstances"));
    DriveThroughTruckStopInstances = make_ism(TEXT("DriveThroughTruckStopInstances"));
    HqInstances = make_ism(TEXT("HqInstances"));
    TransmitterInstances = make_ism(TEXT("NativeTransmitterInstances"));
    LighthouseInstances = make_ism(TEXT("NativeLighthouseInstances"));
    StatueInstances = make_ism(TEXT("NativeStatueInstances"));
    NativeObjectProxyInstances = make_ism(TEXT("NativeObjectProxyInstances"));
    StationPlatformInstances = make_ism(TEXT("StationPlatformInstances"));
    WaypointInstances = make_ism(TEXT("WaypointInstances"));
    DockInstances = make_ism(TEXT("DockInstances"));
    ShipDepotInstances = make_ism(TEXT("ShipDepotInstances"));
    AirportInstances = make_ism(TEXT("AirportInstances"));
    AirportCityInstances = make_ism(TEXT("AirportCityInstances"));
    AirportInternationalInstances = make_ism(TEXT("AirportInternationalInstances"));
    AirportIntercontinentalInstances = make_ism(TEXT("AirportIntercontinentalInstances"));
    HeliportInstances = make_ism(TEXT("HeliportInstances"));
    HelidepotInstances = make_ism(TEXT("HelidepotInstances"));
    HelistationInstances = make_ism(TEXT("HelistationInstances"));
    OilRigInstances = make_ism(TEXT("OilRigInstances"));
    StationPropInstances = make_ism(TEXT("StationPropInstances"));
    SignalGreenInstances = make_ism(TEXT("SignalGreenInstances"));
    SignalRedInstances = make_ism(TEXT("SignalRedInstances"));
    PathSignalGreenInstances = make_ism(TEXT("PathSignalGreenInstances"));
    PathSignalRedInstances = make_ism(TEXT("PathSignalRedInstances"));
    SemaphoreGreenInstances = make_ism(TEXT("SemaphoreGreenInstances"));
    SemaphoreRedInstances = make_ism(TEXT("SemaphoreRedInstances"));
    BuoyInstances = make_ism(TEXT("BuoyInstances"));
    LevelCrossingInstances = make_ism(TEXT("LevelCrossingInstances"));
    TownHouse0Instances = make_ism(TEXT("TownHouse0Instances"));
    TownHouse1Instances = make_ism(TEXT("TownHouse1Instances"));
    TownHouse2Instances = make_ism(TEXT("TownHouse2Instances"));
    TownHouse3Instances = make_ism(TEXT("TownHouse3Instances"));
    TownHouse4Instances = make_ism(TEXT("TownHouse4Instances"));
    TownHouse5Instances = make_ism(TEXT("TownHouse5Instances"));
    TownHouseSnow0Instances = make_ism(TEXT("TownHouseSnow0Instances"));
    TownHouseSnow1Instances = make_ism(TEXT("TownHouseSnow1Instances"));
    TownHouseSnow2Instances = make_ism(TEXT("TownHouseSnow2Instances"));
    TownHouseSnow3Instances = make_ism(TEXT("TownHouseSnow3Instances"));
    TownHouseSnow4Instances = make_ism(TEXT("TownHouseSnow4Instances"));
    TownHouseSnow5Instances = make_ism(TEXT("TownHouseSnow5Instances"));
    StadiumInstances = make_ism(TEXT("StadiumInstances"));
    OfficeTowerInstances = make_ism(TEXT("OfficeTowerInstances"));
    ChurchInstances = make_ism(TEXT("ChurchInstances"));
    ShedPlotInstances = make_ism(TEXT("ShedPlotInstances"));
    TownFountainInstances = make_ism(TEXT("TownFountainInstances"));
    TownParkInstances = make_ism(TEXT("TownParkInstances"));
    TallFlatsInstances = make_ism(TEXT("TallFlatsInstances"));
    IndustryCoalInstances = make_ism(TEXT("IndustryCoalInstances"));
    IndustryIronInstances = make_ism(TEXT("IndustryIronInstances"));
    IndustryWoodInstances = make_ism(TEXT("IndustryWoodInstances"));
    IndustryForestInstances = make_ism(TEXT("IndustryForestInstances"));
    IndustryFarmInstances = make_ism(TEXT("IndustryFarmInstances"));
    IndustryFactoryInstances = make_ism(TEXT("IndustryFactoryInstances"));
    IndustrySteelInstances = make_ism(TEXT("IndustrySteelInstances"));
    IndustryPowerInstances = make_ism(TEXT("IndustryPowerInstances"));
    TreeInstances = make_ism(TEXT("TreeInstances"));
    BroadleafTreeInstances = make_ism(TEXT("BroadleafTreeInstances"));
    DyingTreeInstances = make_ism(TEXT("DyingTreeInstances"));
    DeadTreeInstances = make_ism(TEXT("DeadTreeInstances"));
    ConiferTreeInstances = make_ism(TEXT("ConiferTreeInstances"));
    PalmTreeInstances = make_ism(TEXT("PalmTreeInstances"));
    CactusInstances = make_ism(TEXT("CactusInstances"));

    const TArray<TPair<const TCHAR*, UInstancedStaticMeshComponent*>> BaseTreeFamilies = {
        {TEXT("Tree"), TreeInstances.Get()},
        {TEXT("BroadleafTree"), BroadleafTreeInstances.Get()},
        {TEXT("DyingTree"), DyingTreeInstances.Get()},
        {TEXT("DeadTree"), DeadTreeInstances.Get()},
        {TEXT("ConiferTree"), ConiferTreeInstances.Get()},
        {TEXT("PalmTree"), PalmTreeInstances.Get()},
        {TEXT("Cactus"), CactusInstances.Get()},
    };
    check(BaseTreeFamilies.Num() == static_cast<int32>(ttd3d::presentation::ProceduralModels::kNativeTreeFamilyCount));
    NativeTreeVariantInstances.Reserve(
        static_cast<int32>(ttd3d::presentation::ProceduralModels::kNativeTreeFamilyCount *
                           ttd3d::presentation::ProceduralModels::kTreeVariantCount));
    for (int32 FamilyIdx = 0; FamilyIdx < BaseTreeFamilies.Num(); ++FamilyIdx)
    {
        NativeTreeVariantInstances.Add(BaseTreeFamilies[FamilyIdx].Value);
        for (uint32 Variant = 1u; Variant < ttd3d::presentation::ProceduralModels::kTreeVariantCount; ++Variant)
        {
            const FString SubobjectName = FString::Printf(TEXT("%sVariant%uInstances"),
                BaseTreeFamilies[FamilyIdx].Key, Variant);
            NativeTreeVariantInstances.Add(make_ism(*SubobjectName));
        }
    }
}

UInstancedStaticMeshComponent* ATtdGameWorldActor::GetNativeTreeInstances(
    ttd3d::presentation::NativeTreeFamily Family,
    uint32_t Variant) const
{
    const uint32_t FamilyIdx = static_cast<uint32_t>(Family);
    if (FamilyIdx >= ttd3d::presentation::ProceduralModels::kNativeTreeFamilyCount)
    {
        return TreeInstances.Get();
    }
    const uint32_t VariantIdx = Variant % ttd3d::presentation::ProceduralModels::kTreeVariantCount;
    const int32 Slot = static_cast<int32>(
        FamilyIdx * ttd3d::presentation::ProceduralModels::kTreeVariantCount + VariantIdx);
    if (NativeTreeVariantInstances.IsValidIndex(Slot) && NativeTreeVariantInstances[Slot])
    {
        return NativeTreeVariantInstances[Slot].Get();
    }
    const int32 BaseSlot = static_cast<int32>(
        FamilyIdx * ttd3d::presentation::ProceduralModels::kTreeVariantCount);
    return NativeTreeVariantInstances.IsValidIndex(BaseSlot)
        ? NativeTreeVariantInstances[BaseSlot].Get()
        : TreeInstances.Get();
}

void ATtdGameWorldActor::BeginPlay()
{
    Super::BeginPlay();

    EnsureEnvironmentLighting();
    SetupProceduralVisuals();

    if (bConnectToOpenTTD)
    {
        // Native mode owns input from the first frame, including the period
        // before the bridge publishes its initial runtime snapshot.
        bNativeOpenTTDViewActive = true;
        LoadNativeTransparency();
        NativeOpenTTDClient = std::make_unique<FTtdOpenTTDClient>();
        SetNativeConnectionToast(TEXT("Connecting to bridge-enabled OpenTTD…"));
        if (UWorld* World = GetWorld())
        {
            if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(World->GetFirstPlayerController()))
            {
                PC->SetNativeOpenTTDViewportMode(true);
            }
        }
    }
    else
    {
        NewGame(WorldSeed);
    }
}

void ATtdGameWorldActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (NativeOpenTTDProcessHandle.IsValid())
    {
        // This actor created the hidden bridge-enabled companion. Leaving it
        // alive after the Unreal client exits strands the shared-memory owner
        // and prevents the next client launch from attaching cleanly.
        if (FPlatformProcess::IsProcRunning(NativeOpenTTDProcessHandle))
        {
            FPlatformProcess::TerminateProc(NativeOpenTTDProcessHandle, true);
        }
        FPlatformProcess::CloseProc(NativeOpenTTDProcessHandle);
        NativeOpenTTDProcessHandle.Reset();
        NativeOpenTTDProcessId = 0;
    }
    Super::EndPlay(EndPlayReason);
}

void ATtdGameWorldActor::NewGame(int64 NewSeed)
{
    if (bConnectToOpenTTD)
    {
        SetToast(TEXT("The 3D view uses OpenTTD as its world. Native new-game setup is not available yet."));
        return;
    }
    WorldSeed = NewSeed;
    Engine = std::make_unique<ttd3d::sim::SimulationEngine>(static_cast<uint64_t>(WorldSeed));
    ttd3d::sim::PopulateStarterWorld(
        *Engine,
        static_cast<uint64_t>(WorldSeed),
        MapSizeTiles,
        MapSizeTiles,
        true);
    Runner = std::make_unique<ttd3d::sim::SimulationRunner>(*Engine, 16u);

    LastTopologyVersion = UINT64_MAX;
    LastRoadVersion = UINT64_MAX;
    LastMapVersion = UINT64_MAX;
    BusStopTiles.Reset();
    TruckStopTiles.Reset();

    Runner->CaptureSnapshot(CachedSnapshot);
    RebuildTerrainMesh();
    RebuildStaticWorldMarkers();
    RebuildTrackMeshIfNeeded();
    RebuildRoadMeshIfNeeded();
    SyncDynamicEntities();

    if (UWorld* World = GetWorld())
    {
        if (APlayerController* PC = World->GetFirstPlayerController())
        {
            if (ATtdCameraPawn* Cam = Cast<ATtdCameraPawn>(PC->GetPawn()))
            {
                if (!CachedSnapshot.towns.empty())
                {
                    Cam->CenterOnWorldLocation(TileToWorldCenter(CachedSnapshot.towns[0].tile));
                }
            }
        }
    }
    SetToast(FString::Printf(TEXT("Started new world (Seed %lld)"), WorldSeed));
}

void ATtdGameWorldActor::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);

    if (bConnectToOpenTTD)
    {
        UpdateNativeVehiclePresentation(DeltaTime);
        UpdateNativeOpenTTDViewport(DeltaTime);
        if (bNativeQuitRequestPending && bNativeQuitRequestAccepted)
        {
            const bool bQuitSessionStopped = !NativeOpenTTDClient ||
                !NativeOpenTTDClient->IsServerEpochPresent(NativeQuitRequestEpoch);
            if (bQuitSessionStopped)
            {
                bNativeQuitRequestPending = false;
                bNativeQuitRequestAccepted = false;
                NativeQuitRequestEpoch = 0;
                FPlatformMisc::RequestExit(false);
                return;
            }
        }
        // OpenTTD is authoritative whenever native mode is selected. Keep the
        // custom simulator frozen while the bridge is connecting or recovering
        // so a stale local world can never advance behind the native view.
        return;
    }

    if (!Engine || !Runner)
    {
        return;
    }

    if (SimSpeedMultiplier > 0)
    {
        Runner->Update(static_cast<double>(DeltaTime) * static_cast<double>(SimSpeedMultiplier));
    }
    Runner->CaptureSnapshot(CachedSnapshot);

    if (Engine->Map().MapVersion() != LastMapVersion)
    {
        RebuildTerrainMesh();
        RebuildStaticWorldMarkers();
    }
    RebuildTrackMeshIfNeeded();
    RebuildRoadMeshIfNeeded();
    SyncDynamicEntities();
}

bool ATtdGameWorldActor::IsNativeBridgeConnected() const
{
    return NativeOpenTTDClient && NativeOpenTTDClient->IsConnected();
}

bool ATtdGameWorldActor::HasNativeRuntimeStateForCurrentSession() const
{
    return IsNativeBridgeConnected() && NativeSessionEpoch != 0 &&
        NativeOpenTTDClient->GetConnectedServerEpoch() == NativeSessionEpoch &&
        bNativeRuntimeStateSeen;
}

void ATtdGameWorldActor::UpdateNativeOpenTTDViewport(float DeltaTime)
{
    if (!NativeOpenTTDClient) return;

#if PLATFORM_WINDOWS
    if (NativeOpenTTDProcessHandle.IsValid())
    {
        NativeOpenTTDWindowHideCheckSeconds += DeltaTime;
        if (NativeOpenTTDWindowHideCheckSeconds >= 0.5f)
        {
            NativeOpenTTDWindowHideCheckSeconds = 0.0f;
            HideProcessWindows(NativeOpenTTDProcessId);
        }
    }
#endif

    // OpenTTD's confirmed-quit handler publishes the result immediately before
    // process exit. Read that exact acknowledgement before a reconnect attempt
    // can close the old mapping and discard its outstanding request sequence.
    if (!NativeOpenTTDClient->IsConnected())
    {
        bool bLateQuitResultSucceeded = false;
        if (NativeOpenTTDClient->TryConsumeConfirmedQuitResultAfterServerExit(bLateQuitResultSucceeded))
        {
            if (bLateQuitResultSucceeded)
            {
                bNativeQuitRequestAccepted = true;
            }
            else
            {
                bNativeQuitRequestPending = false;
                bNativeQuitRequestAccepted = false;
                NativeQuitRequestEpoch = 0;
                NativeQuitFailure = TEXT("OpenTTD could not complete its quit request.");
            }
        }
    }

    // Consume the late quit result above before discarding the old mapping.
    // Connect also discards its request sequences, even if the epoch is reused.
    if (!NativeOpenTTDClient->IsConnected() && TtdNativeSessionOwnership::ShouldInvalidate(NativeSessionEpoch, false, 0))
    {
        const bool bQuitWasAccepted = bNativeQuitRequestPending && bNativeQuitRequestAccepted;
        InvalidateNativeOpenTTDSession(bQuitWasAccepted
            ? TEXT("OpenTTD has quit.")
            : TEXT("OpenTTD bridge stopped; waiting for a compatible helper."));
        NativeSessionEpoch = 0;
    }
    NativeConnectElapsedSeconds += DeltaTime;
    NativeConnectRetrySeconds -= DeltaTime;
    if (!NativeOpenTTDClient->IsConnected() && NativeConnectRetrySeconds <= 0.0f)
    {
        NativeConnectRetrySeconds = 1.0f;
        if (NativeOpenTTDClient->Connect())
        {
            NativeConnectElapsedSeconds = 0.0f;
            bNativeOpenTTDConnectedOnce = true;
            if (NativeSessionEpoch == 0 && !bNativeQuitRequestAccepted)
            {
                bNativeQuitRequestPending = false;
                NativeQuitRequestEpoch = 0;
            }
            // A session that has connected once is not auto-launched again if
            // its externally managed helper later exits. Reconnect only to a
            // helper that another action starts.
            bNativeOpenTTDLaunchAttempted = true;
            UE_LOG(LogTemp, Display, TEXT("TTD3D connected to OpenTTD bridge: protocol=%u epoch=%u."),
                Ttd3dBridge::VERSION, NativeOpenTTDClient->GetConnectedServerEpoch());
        }
    }

    if (!NativeOpenTTDClient->IsConnected())
    {
        // Drop the client's mapping and release any request slot immediately.
        // The bridge singleton marker is absent, so the mapped bytes may only
        // be stale state retained by this client's own file-mapping handle.
        NativeOpenTTDClient->Disconnect();
        if (NativeSessionEpoch != 0)
        {
            const bool bQuitWasAccepted = bNativeQuitRequestPending && bNativeQuitRequestAccepted;
            InvalidateNativeOpenTTDSession(bQuitWasAccepted
                ? TEXT("OpenTTD has quit.")
                : TEXT("OpenTTD bridge stopped; waiting for a compatible helper."));
            NativeSessionEpoch = 0;
            bNativeRuntimeStateSeen = false;
        }
        if (!bNativeQuitRequestPending && !bNativeOpenTTDLaunchAttempted && NativeConnectElapsedSeconds >= 3.0f)
        {
            bNativeOpenTTDLaunchAttempted = true;
            TryLaunchNativeOpenTTD();
        }
        else if (!bNativeOpenTTDConnectedOnce && bNativeOpenTTDLaunchAttempted && NativeOpenTTDProcessHandle.IsValid())
        {
            NativeOpenTTDLaunchWaitSeconds += DeltaTime;
            if (!FPlatformProcess::IsProcRunning(NativeOpenTTDProcessHandle) && !bNativeOpenTTDLaunchTimeoutReported)
            {
                bNativeOpenTTDLaunchTimeoutReported = true;
                SetNativeConnectionToast(TEXT("The OpenTTD process exited before the 3D view connected."));
            }
            else if (NativeOpenTTDLaunchWaitSeconds >= 20.0f && !bNativeOpenTTDLaunchTimeoutReported)
            {
                bNativeOpenTTDLaunchTimeoutReported = true;
                UE_LOG(LogTemp, Warning, TEXT("No compatible OpenTTD bridge connected after %.1f seconds; expected protocol=%u."),
                    NativeOpenTTDLaunchWaitSeconds, Ttd3dBridge::VERSION);
                SetNativeConnectionToast(TEXT("OpenTTD is running, but its TTD3D bridge has not connected. Check the executable path and matching bridge build."));
            }
        }
        return;
    }

    const uint32 ConnectedEpoch = NativeOpenTTDClient->GetConnectedServerEpoch();
    if (TtdNativeSessionOwnership::ShouldInvalidate(NativeSessionEpoch, true, ConnectedEpoch))
    {
        InvalidateNativeOpenTTDSession(TEXT("OpenTTD restarted; synchronizing the new game session."));
    }
    NativeSessionEpoch = ConnectedEpoch;
    ConsumeNativeMapSigns();

    if (bNativeEntityDirectoryRequestPending)
    {
        NativeEntityDirectoryPendingSeconds += DeltaTime;
        if (NativeEntityDirectoryPendingSeconds > 7.0f)
        {
            bNativeEntityDirectoryRequestPending = false;
            NativeEntityDirectoryPendingSeconds = 0.0f;
        }
    }

    uint32 RefitOptionsVehicleId = UINT32_MAX;
    TArray<Ttd3dBridge::RefitOptionRecord> RefitOptions;
    if (NativeOpenTTDClient->TryConsumeRefitOptions(RefitOptionsVehicleId, RefitOptions))
    {
        NativeRefitOptionsVehicleId = RefitOptionsVehicleId;
        NativeRefitOptions = MoveTemp(RefitOptions);
    }

    if (!bNativeAutoReplaceCandidatesPending && NativeAutoReplaceCandidatesRequestedFromEngine != UINT16_MAX &&
        !NativeOpenTTDClient->HasOutstandingRequest())
        bNativeAutoReplaceCandidatesPending = NativeOpenTTDClient->RequestAutoReplaceCandidates(NativeAutoReplaceCandidatesRequestedFromEngine);
    if (bNativeAutoReplaceCandidatesPending)
    {
        uint32 FromEngineId = UINT32_MAX;
        FString FromEngineName;
        TArray<uint16> Candidates;
        bool bTruncated = false;
        if (NativeOpenTTDClient->TryConsumeAutoReplaceCandidates(FromEngineId, FromEngineName, Candidates, bTruncated))
        {
            bNativeAutoReplaceCandidatesPending = false;
            if (FromEngineId == NativeAutoReplaceCandidatesRequestedFromEngine)
            {
                NativeAutoReplaceCandidatesRequestedFromEngine = UINT16_MAX;
                NativeAutoReplaceCandidatesFromEngine = FromEngineId <= UINT16_MAX ? static_cast<uint16>(FromEngineId) : UINT16_MAX;
                NativeAutoReplaceCandidatesSourceName = MoveTemp(FromEngineName);
                NativeAutoReplaceCandidates = MoveTemp(Candidates);
                bNativeAutoReplaceCandidatesTruncated = bTruncated;
            }
        }
        else if (!NativeOpenTTDClient->HasOutstandingRequest())
        {
            bNativeAutoReplaceCandidatesPending = false;
            NativeAutoReplaceCandidatesRequestedFromEngine = UINT16_MAX;
        }
    }

    // Always drain the single request slot, including after a window closes or switches vehicles.
    UpdateNativeVehicleServiceSelection();
    Ttd3dBridge::VehicleServiceRecord ServiceResponse{};
    TtdNativeVehicleService::FTarget ServiceTarget;
    int32 ServiceSequence = 0;
    if (NativeOpenTTDClient->TryConsumeVehicleService(ServiceResponse, ServiceTarget, ServiceSequence))
        NativeVehicleService.Accept(ServiceTarget, ServiceSequence, ServiceResponse, FPlatformTime::Seconds());

    if (!bNativeTownDetailPending && NativeTownDetailRequestedId != UINT32_MAX &&
        !NativeOpenTTDClient->HasOutstandingRequest())
        bNativeTownDetailPending = NativeOpenTTDClient->RequestTownDetail(NativeTownDetailRequestedId);
    if (bNativeTownDetailPending)
    {
        Ttd3dBridge::TownDetailRecord Detail{};
        if (NativeOpenTTDClient->TryConsumeTownDetail(Detail))
        {
            bNativeTownDetailPending = false;
            if (Detail.valid != 0 && Detail.town_id == NativeTownDetailRequestedId)
            {
                NativeTownDetail = Detail;
                NativeTownDetailId = Detail.town_id;
                if (NativeTownRenameAwaitingReadbackIds.Contains(Detail.town_id))
                {
                    // OpenTTD accepts names by character count, while this
                    // bridge record has a byte-bounded UTF-8 field. A valid
                    // native response is authoritative even if a long
                    // multibyte name is truncated in the snapshot.
                    NativeTownRenamePendingNames.Remove(Detail.town_id);
                    NativeTownRenameAwaitingReadbackIds.Remove(Detail.town_id);
                }
                if (NativeTownAuthorityZoneTownId == Detail.town_id && IsNativeEntityDirectoryComplete() &&
                    NativeOpenTTDSnapshot.Tiles.Num() > 0) RebuildNativeOpenTTDWorld();
            }
            else if (Detail.valid == 0 && NativeTownDetailId == NativeTownDetailRequestedId)
            {
                NativeTownDetail = Ttd3dBridge::TownDetailRecord{};
                NativeTownDetailId = UINT32_MAX;
            }
            NativeTownDetailRequestedId = UINT32_MAX;
        }
        else if (!NativeOpenTTDClient->HasOutstandingRequest())
        {
            bNativeTownDetailPending = false;
            NativeTownDetailRequestedId = UINT32_MAX;
        }
    }

    if (!bNativeIndustryDetailPending && NativeIndustryDetailRequestedId != UINT32_MAX &&
        !NativeOpenTTDClient->HasOutstandingRequest())
        bNativeIndustryDetailPending = NativeOpenTTDClient->RequestIndustryDetail(NativeIndustryDetailRequestedId);
    if (bNativeIndustryDetailPending)
    {
        Ttd3dBridge::IndustryDetailRecord Detail{};
        if (NativeOpenTTDClient->TryConsumeIndustryDetail(Detail))
        {
            bNativeIndustryDetailPending = false;
            if (Detail.valid != 0 && Detail.industry_id == NativeIndustryDetailRequestedId)
            {
                NativeIndustryDetail = Detail;
                NativeIndustryDetailId = Detail.industry_id;
            }
            else if (Detail.valid == 0 && NativeIndustryDetailId == NativeIndustryDetailRequestedId)
            {
                NativeIndustryDetail = Ttd3dBridge::IndustryDetailRecord{};
                NativeIndustryDetailId = UINT32_MAX;
            }
            NativeIndustryDetailRequestedId = UINT32_MAX;
        }
        else if (!NativeOpenTTDClient->HasOutstandingRequest())
        {
            bNativeIndustryDetailPending = false;
            NativeIndustryDetailRequestedId = UINT32_MAX;
        }
    }

    if (bNativeWaypointDetailPending && (NativeWaypointDetailExpectedMapGeneration != NativeOpenTTDSnapshot.MapGeneration ||
        NativeWaypointDetailExpectedServerEpoch != GetNativeOpenTTDServerEpoch()))
    {
        bNativeWaypointDetailPending = false;
        NativeWaypointDetailRequestedId = UINT32_MAX;
        NativeWaypointDetailRequestedVehicleRevision = 0;
        NativeWaypointDetailExpectedServerEpoch = 0;
        NativeWaypointDetail = Ttd3dBridge::WaypointDetailRecord{};
        NativeWaypointDetailId = UINT32_MAX;
        NativeWaypointVehicles.Reset();
    }
    if (bNativeWaypointDetailRequestInFlight && !NativeOpenTTDClient->HasOutstandingRequest())
    {
        bNativeWaypointDetailRequestInFlight = false;
        NativeWaypointDetailInFlightId = UINT32_MAX;
    }
    if (bNativeWaypointDetailPending && !bNativeWaypointDetailRequestInFlight && !NativeOpenTTDClient->HasOutstandingRequest() &&
        NativeWaypointDetailRequestedId != UINT32_MAX)
    {
        if (NativeOpenTTDClient->RequestWaypointDetail(
            NativeWaypointDetailRequestedId, NativeWaypointDetailRequestedOffset,
            NativeWaypointDetailRequestedPageSize, NativeWaypointDetailRequestedVehicleRevision,
            NativeWaypointDetailExpectedMapGeneration))
        {
            bNativeWaypointDetailRequestInFlight = true;
            NativeWaypointDetailInFlightId = NativeWaypointDetailRequestedId;
            NativeWaypointDetailInFlightOffset = NativeWaypointDetailRequestedOffset;
            NativeWaypointDetailInFlightPageSize = NativeWaypointDetailRequestedPageSize;
            NativeWaypointDetailInFlightMapGeneration = NativeWaypointDetailExpectedMapGeneration;
            NativeWaypointDetailInFlightServerEpoch = GetNativeOpenTTDServerEpoch();
            NativeWaypointDetailInFlightVehicleRevision = NativeWaypointDetailRequestedVehicleRevision;
        }
    }
    if (bNativeWaypointDetailRequestInFlight)
    {
        Ttd3dBridge::WaypointDetailRecord Detail{};
        uint32 TotalCount = 0, VehicleOffset = 0, VehicleRevision = 0;
        TArray<Ttd3dBridge::VehicleRecord> Vehicles;
        if (NativeOpenTTDClient->TryConsumeWaypointDetail(Detail, TotalCount, VehicleOffset, VehicleRevision, Vehicles))
        {
            const uint32 CompletedId = NativeWaypointDetailInFlightId;
            const uint32 CompletedOffset = NativeWaypointDetailInFlightOffset;
            const uint32 CompletedMapGeneration = NativeWaypointDetailInFlightMapGeneration;
            const uint32 CompletedServerEpoch = NativeWaypointDetailInFlightServerEpoch;
            bNativeWaypointDetailRequestInFlight = false;
            NativeWaypointDetailInFlightId = UINT32_MAX;
            const TtdNativeWaypointRequestToken::FToken Submitted{
                CompletedId, CompletedOffset, NativeWaypointDetailInFlightPageSize,
                NativeWaypointDetailInFlightVehicleRevision, CompletedMapGeneration, CompletedServerEpoch};
            const TtdNativeWaypointRequestToken::FToken Desired{
                NativeWaypointDetailRequestedId, NativeWaypointDetailRequestedOffset,
                NativeWaypointDetailRequestedPageSize, NativeWaypointDetailRequestedVehicleRevision,
                NativeWaypointDetailExpectedMapGeneration, NativeWaypointDetailExpectedServerEpoch};
            const bool bStillDesired = bNativeWaypointDetailPending && TtdNativeWaypointRequestToken::IsStillDesired(
                Submitted, Desired, NativeOpenTTDSnapshot.MapGeneration, GetNativeOpenTTDServerEpoch());
            if (bStillDesired && (Detail.flags & Ttd3dBridge::WAYPOINT_DETAIL_VALID) != 0 &&
                Detail.id == CompletedId && VehicleRevision != 0 && VehicleOffset == CompletedOffset)
            {
                bNativeWaypointDetailPending = false;
                NativeWaypointDetail = Detail;
                NativeWaypointDetailId = Detail.id;
                NativeWaypointVehicleTotalCount = TotalCount;
                NativeWaypointVehicleOffset = VehicleOffset;
                NativeWaypointVehicleRevision = VehicleRevision;
                NativeWaypointVehicles = MoveTemp(Vehicles);
            }
            else if (bStillDesired)
            {
                bNativeWaypointDetailPending = false;
                NativeWaypointDetail = Ttd3dBridge::WaypointDetailRecord{};
                NativeWaypointDetailId = UINT32_MAX;
                NativeWaypointVehicles.Reset();
            }
            if (bStillDesired) NativeWaypointDetailRequestedId = UINT32_MAX;
        }
        else if (!NativeOpenTTDClient->HasOutstandingRequest())
        {
            bNativeWaypointDetailRequestInFlight = false;
            NativeWaypointDetailInFlightId = UINT32_MAX;
        }
    }

    uint32 ObjectSpecRegisteredCount = 0;
    uint32 ObjectSpecAvailableCount = 0;
    uint32 ObjectSpecOffset = 0;
    bool bObjectSpecsTruncated = false;
    TArray<Ttd3dBridge::ObjectSpecRecord> ObjectSpecPage;
    if (NativeOpenTTDClient->TryConsumeObjectSpecs(ObjectSpecRegisteredCount, ObjectSpecAvailableCount,
        ObjectSpecOffset, bObjectSpecsTruncated, ObjectSpecPage))
    {
        bNativeObjectSpecRequestPending = false;
        if (ObjectSpecOffset == 0)
        {
            NativeObjectSpecCatalog.Reset();
            NativeObjectSpecCatalogTotalCount = ObjectSpecAvailableCount;
        }
        if (ObjectSpecOffset == static_cast<uint32>(NativeObjectSpecCatalog.Num()))
            NativeObjectSpecCatalog.Append(ObjectSpecPage);
        NativeObjectSpecCatalogTotalCount = ObjectSpecAvailableCount;
        bNativeObjectSpecCatalogLoaded = NativeObjectSpecCatalog.Num() == static_cast<int32>(ObjectSpecAvailableCount);
        if (bNativeObjectSpecCatalogLoaded)
        {
            UE_LOG(LogTemp, Display, TEXT("Loaded %d of %u enabled native object specifications from OpenTTD (%u registered)."),
                NativeObjectSpecCatalog.Num(), ObjectSpecAvailableCount, ObjectSpecRegisteredCount);
        }
        if (!bNativeObjectSpecCatalogLoaded && ObjectSpecPage.IsEmpty())
        {
            UE_LOG(LogTemp, Error, TEXT("OpenTTD returned an empty object catalog page at offset %u of %u."),
                ObjectSpecOffset, ObjectSpecAvailableCount);
            bNativeObjectSpecCatalogLoaded = true;
        }
        (void)ObjectSpecRegisteredCount;
        (void)bObjectSpecsTruncated;
    }

    uint8 NewGRFKind = UINT8_MAX;
    uint32 NewGRFTotal = 0;
    bool bNewGRFTruncated = false;
    TArray<Ttd3dBridge::NewGRFRecord> NewGRFPage;
    if (NativeOpenTTDClient->TryConsumeNewGRFCatalog(NewGRFKind, NewGRFTotal, ObjectSpecOffset,
        bNewGRFTruncated, NewGRFPage))
    {
        TArray<Ttd3dBridge::NewGRFRecord>& Destination = NewGRFKind == 0 ? NativeActiveNewGRFs : NativeInstalledNewGRFs;
        if (ObjectSpecOffset == 0) Destination.Reset();
        if (ObjectSpecOffset == static_cast<uint32>(Destination.Num())) Destination.Append(NewGRFPage);
        NativeNewGRFTotals[NewGRFKind] = NewGRFTotal;
        PendingNativeNewGRFKind = UINT8_MAX;
        if (bNewGRFTruncated)
        {
            PendingNativeNewGRFKind = NewGRFKind;
            if (!NativeOpenTTDClient->RequestNewGRFCatalog(NewGRFKind, Destination.Num()))
                PendingNativeNewGRFKind = UINT8_MAX;
        }
    }

    uint32 ParameterGRFIndex = UINT32_MAX;
    uint32 ParameterTotal = 0;
    uint32 ParameterOffset = 0;
    uint32 ParameterFlags = 0;
    bool bParametersTruncated = false;
    TArray<Ttd3dBridge::NewGRFParameterRecord> ParameterPage;
    if (NativeOpenTTDClient->TryConsumeNewGRFParameters(ParameterGRFIndex, ParameterTotal, ParameterOffset,
		ParameterFlags, bParametersTruncated, ParameterPage))
    {
		if (NativeNewGRFParameterGRFIndex == ParameterGRFIndex)
		{
			if (ParameterOffset == 0) NativeNewGRFParameters.Reset();
			if (ParameterOffset == 0) NativeNewGRFParameterFlags = ParameterFlags;
			if (ParameterOffset == static_cast<uint32>(NativeNewGRFParameters.Num())) NativeNewGRFParameters.Append(ParameterPage);
			NativeNewGRFParameterTotal = ParameterTotal;
			if (bParametersTruncated && !NativeOpenTTDClient->RequestNewGRFParameters(ParameterGRFIndex,
				NativeNewGRFParameters.Num())) NativeNewGRFParameterGRFIndex = UINT32_MAX;
		}
	}
    uint32 ContentState = Ttd3dBridge::NewGRFContentIdle;
    uint32 ContentTotal = 0;
    uint32 ContentOffset = 0;
    uint32 DownloadTotalFiles = 0;
    uint32 DownloadCompletedFiles = 0;
    uint64 DownloadTotalBytes = 0;
    uint64 DownloadedBytes = 0;
    bool bContentTruncated = false;
    TArray<Ttd3dBridge::NewGRFContentRecord> ContentPage;
    const uint32 PreviousContentState = NativeNewGRFOnlineContentState;
    if (NativeOpenTTDClient->TryConsumeNewGRFContent(ContentState, ContentTotal, ContentOffset,
        DownloadTotalFiles, DownloadCompletedFiles, DownloadTotalBytes, DownloadedBytes,
        bContentTruncated, ContentPage))
    {
        NativeNewGRFOnlineContentState = ContentState;
        NativeNewGRFOnlineContentTotalCount = ContentTotal;
        NativeNewGRFContentDownloadTotalFiles = DownloadTotalFiles;
        NativeNewGRFContentDownloadCompletedFiles = DownloadCompletedFiles;
        NativeNewGRFContentDownloadTotalBytes = DownloadTotalBytes;
        NativeNewGRFContentDownloadedBytes = DownloadedBytes;
        const int32 EndIndex = static_cast<int32>(ContentOffset + ContentPage.Num());
        if (ContentOffset == 0 && !bContentTruncated && ContentTotal < static_cast<uint32>(NativeNewGRFOnlineContent.Num()))
            NativeNewGRFOnlineContent.SetNum(ContentTotal);
        if (ContentOffset == static_cast<uint32>(NativeNewGRFOnlineContent.Num()))
        {
            NativeNewGRFOnlineContent.Append(ContentPage);
        }
        else if (ContentOffset <= static_cast<uint32>(NativeNewGRFOnlineContent.Num()) && EndIndex <= NativeNewGRFOnlineContent.Num())
        {
            for (int32 Index = 0; Index < ContentPage.Num(); ++Index)
                NativeNewGRFOnlineContent[static_cast<int32>(ContentOffset) + Index] = ContentPage[Index];
        }
        if (ContentState == Ttd3dBridge::NewGRFContentDownloading)
            NativeNewGRFContentPollSeconds = 0.25f;
        else if (ContentState == Ttd3dBridge::NewGRFContentLoading)
            NativeNewGRFContentPollSeconds = 0.8f;
        else
            NativeNewGRFContentPollSeconds = -1.0f;
        if (bContentTruncated)
        {
            NativeNewGRFContentNextPollOffset = NativeNewGRFOnlineContent.Num();
            NativeNewGRFContentPollSeconds = 0.0f;
        }
        else
        {
            NativeNewGRFContentNextPollOffset = 0;
        }
        if (ContentState == Ttd3dBridge::NewGRFContentDownloadComplete &&
            PreviousContentState != Ttd3dBridge::NewGRFContentDownloadComplete)
        {
            SetToast(FString::Printf(TEXT("OpenTTD downloaded %u of %u content files."),
                DownloadCompletedFiles, DownloadTotalFiles));
            RequestNativeNewGRFCatalog(1);
        }
        else if (ContentState == Ttd3dBridge::NewGRFContentFailed &&
            PreviousContentState != Ttd3dBridge::NewGRFContentFailed)
        {
            SetNativeErrorToast(TEXT("OpenTTD could not load or download NewGRF content."));
        }
    }
    if (NativeNewGRFOnlineContentState != Ttd3dBridge::NewGRFContentIdle &&
        NativeNewGRFContentPollSeconds >= 0.0f && !NativeOpenTTDClient->HasOutstandingRequest())
    {
        NativeNewGRFContentPollSeconds -= DeltaTime;
        if (NativeNewGRFContentPollSeconds <= 0.0f)
        {
            if (NativeOpenTTDClient->RequestNewGRFContentCatalog(NativeNewGRFContentNextPollOffset))
                NativeNewGRFContentPollSeconds = 0.0f;
            else
                NativeNewGRFContentPollSeconds = 0.5f;
        }
    }

    if (!bNativeObjectSpecCatalogLoaded && !bNativeObjectSpecRequestPending)
    {
        bNativeObjectSpecRequestPending = NativeOpenTTDClient->RequestObjectSpecs(
            static_cast<uint32>(NativeObjectSpecCatalog.Num()));
    }

    uint32 DirectoryTotal = 0;
    uint32 DirectoryOffset = 0;
    TArray<Ttd3dBridge::NativeEntityRecord> DirectoryPage;
    if (NativeOpenTTDClient->TryConsumeEntityDirectory(DirectoryTotal, DirectoryOffset, DirectoryPage))
    {
        bNativeEntityDirectoryRequestPending = false;
        if (DirectoryOffset == 0) NativeEntityDirectory.Reset();
        if (NativeEntityDirectory.Num() == static_cast<int32>(DirectoryOffset)) NativeEntityDirectory.Append(DirectoryPage);
        NativeEntityDirectoryTotalCount = DirectoryTotal;
        bNativeEntityDirectoryLoaded = true;
        ++NativeEntityDirectoryRevision;
        if (!IsNativeEntityDirectoryComplete())
            bNativeEntityDirectoryRequestPending = NativeOpenTTDClient->RequestEntityDirectory(0, NativeEntityDirectory.Num(), Ttd3dBridge::MAX_REGION_ENTITIES);
        if (bNativeEntityDirectoryRequestPending) NativeEntityDirectoryPendingSeconds = 0.0f;
        else if (NativeTownAuthorityZoneTownId != UINT32_MAX && NativeOpenTTDSnapshot.Tiles.Num() > 0)
            RebuildNativeOpenTTDWorld();
    }

    bool bStationJoinPlacementValid = false;
    bool bStationJoinMapChanged = false;
    TArray<Ttd3dBridge::NativeEntityRecord> StationJoinCandidates;
    if (NativeOpenTTDClient->TryConsumeRailStationJoinCandidates(bStationJoinPlacementValid,
        bStationJoinMapChanged, StationJoinCandidates))
    {
        if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
            PC->ShowNativeRailStationJoinPicker(bStationJoinPlacementValid, StationJoinCandidates,
                bStationJoinMapChanged);
    }

    FTtdOpenTTDBridgeCandidates BridgeCandidateResponse;
    if (NativeOpenTTDClient->TryConsumeBridgeCandidates(BridgeCandidateResponse))
    {
        bNativeBridgeCandidatesInFlight = false;
        const bool bStillDesired = TtdNativeBridgeChooser::IsCurrent(NativeBridgeCandidatesSubmitted,
            NativeBridgeCandidatesDesired, NativeOpenTTDSnapshot.MapGeneration,
            NativeOpenTTDClient->GetConnectedServerEpoch());
        if (bStillDesired && BridgeCandidateResponse.Sequence != 0 &&
            BridgeCandidateResponse.ExpectedMapGeneration == NativeBridgeCandidatesSubmitted.MapGeneration)
        {
            if (!BridgeCandidateResponse.bTimedOut &&
                BridgeCandidateResponse.ResponseMapGeneration != NativeBridgeCandidatesSubmitted.MapGeneration)
            {
                BridgeCandidateResponse.bSucceeded = false;
                BridgeCandidateResponse.ErrorStringId = Ttd3dBridge::BRIDGE_MAP_CHANGED;
                BridgeCandidateResponse.ErrorMessage = TEXT("The map changed while checking bridge choices. Retry the drag.");
            }
            NativeBridgeCandidatesResult = MoveTemp(BridgeCandidateResponse);
            bNativeBridgeCandidatesResultReady = true;
        }
    }

    TArray<FTtdOpenTTDSavegame> UpdatedSavegames;
    uint8 UpdatedFileType = 0;
    uint32 UpdatedFileOffset = 0;
    uint32 UpdatedFileTotalCount = 0;
    FString UpdatedFileDirectory;
    if (NativeOpenTTDClient->TryConsumeSavegames(UpdatedSavegames, UpdatedFileType, UpdatedFileOffset, UpdatedFileTotalCount, UpdatedFileDirectory))
    {
        if (PendingNativeFileListType == UpdatedFileType) PendingNativeFileListType = -1;
        TArray<FTtdOpenTTDSavegame>* Destination = UpdatedFileType == 1 ? &NativeScenarios : UpdatedFileType == 2 ? &NativeHeightmaps : &NativeSavegames;
        for (FTtdOpenTTDSavegame& Entry : UpdatedSavegames) Entry.Directory = UpdatedFileDirectory;
        *Destination = MoveTemp(UpdatedSavegames);
        if (UpdatedFileType <= 2)
        {
            NativeFileOffsets[UpdatedFileType] = UpdatedFileOffset;
            NativeFileTotalCounts[UpdatedFileType] = UpdatedFileTotalCount;
            NativeFileDirectories[UpdatedFileType] = UpdatedFileDirectory;
        }
        const TCHAR* KindName = UpdatedFileType == 1 ? TEXT("scenarios") : UpdatedFileType == 2 ? TEXT("heightmaps") : TEXT("saves");
        SetToast(FString::Printf(TEXT("OpenTTD %s list refreshed (%u entries)"), KindName, UpdatedFileTotalCount));
    }

    FTtdOpenTTDLoadCheck UpdatedLoadCheck;
    if (NativeOpenTTDClient->TryConsumeFileLoadCheck(UpdatedLoadCheck))
    {
        if (NativeFileLoadCheckPolicy.ShouldDisplayResponse(UpdatedLoadCheck.Name, UpdatedLoadCheck.Directory, UpdatedLoadCheck.FileType))
            NativeFileLoadCheck = MoveTemp(UpdatedLoadCheck);
        else if (NativeFileLoadCheckPolicy.ShouldDisplayFailure())
        {
            NativeFileLoadCheck = {};
            NativeFileLoadCheck.Name = NativeFileLoadCheckPolicy.dispatched.name;
            NativeFileLoadCheck.Directory = NativeFileLoadCheckPolicy.dispatched.directory;
            NativeFileLoadCheck.FileType = NativeFileLoadCheckPolicy.dispatched.type;
            NativeFileLoadCheck.Error = TEXT("OpenTTD returned an invalid file check. Select the file again to retry.");
        }
        NativeFileLoadCheckPolicy.Finish();
    }
    else if (NativeFileLoadCheckPolicy.dispatched.valid && !NativeOpenTTDClient->HasOutstandingRequest())
    {
        if (NativeFileLoadCheckPolicy.ShouldDisplayFailure())
        {
            NativeFileLoadCheck = {};
            NativeFileLoadCheck.Name = NativeFileLoadCheckPolicy.dispatched.name;
            NativeFileLoadCheck.Directory = NativeFileLoadCheckPolicy.dispatched.directory;
            NativeFileLoadCheck.FileType = NativeFileLoadCheckPolicy.dispatched.type;
            NativeFileLoadCheck.Error = TEXT("OpenTTD did not return a file check. Select the file again to retry.");
        }
        NativeFileLoadCheckPolicy.Finish();
    }
    if (NativeFileLoadCheckPolicy.ShouldDispatch(!NativeOpenTTDClient->HasOutstandingRequest() && PendingNativeActions.IsEmpty()))
        DispatchDesiredFileLoadCheck();

    FTtdOpenTTDScenarioPreview UpdatedScenarioPreview;
    if (NativeOpenTTDClient->TryConsumeScenarioPreview(UpdatedScenarioPreview))
    {
        NativeScenarioPreview = MoveTemp(UpdatedScenarioPreview);
        bNativeScenarioPreviewPending = false;
    }

    uint32 MultiplayerServerState = 0;
    uint32 MultiplayerServerSource = 0;
    uint32 MultiplayerServerGeneration = 0;
    uint32 MultiplayerServerTotalCount = 0;
    uint32 MultiplayerServerOffset = 0;
    bool bMultiplayerServersTruncated = false;
    TArray<Ttd3dBridge::MultiplayerServerRecord> MultiplayerServers;
    if (NativeOpenTTDClient->TryConsumeMultiplayerServers(MultiplayerServerState, MultiplayerServerSource, MultiplayerServerGeneration,
        MultiplayerServerTotalCount, MultiplayerServerOffset, bMultiplayerServersTruncated, MultiplayerServers))
    {
        NativeOpenTTDSnapshot.MultiplayerServerSearchState = MultiplayerServerState;
        NativeOpenTTDSnapshot.MultiplayerServerSource = MultiplayerServerSource;
        NativeOpenTTDSnapshot.MultiplayerServerGeneration = MultiplayerServerGeneration;
        NativeOpenTTDSnapshot.MultiplayerServerTotalCount = MultiplayerServerTotalCount;
        NativeOpenTTDSnapshot.MultiplayerServerOffset = MultiplayerServerOffset;
        NativeOpenTTDSnapshot.bMultiplayerServersTruncated = bMultiplayerServersTruncated;
        NativeOpenTTDSnapshot.MultiplayerServers = MoveTemp(MultiplayerServers);
        NativeMultiplayerServerPollSeconds = MultiplayerServerState ==
            static_cast<uint32>(Ttd3dBridge::MultiplayerServerSearchState::Searching) ? 1.0f : -1.0f;
    }

    FTtdOpenTTDScriptCatalog ScriptCatalog;
    if (NativeOpenTTDClient->TryConsumeScriptCatalog(ScriptCatalog))
    {
        const bool bGameScript = ScriptCatalog.Kind == 1;
        const uint8 CompanySlot = ScriptCatalog.CompanySlot == 0 ? 1 : ScriptCatalog.CompanySlot;
        NativeScriptCatalogs[ScriptCatalog.Kind] = MoveTemp(ScriptCatalog);
        RequestNativeScriptSettings(bGameScript, CompanySlot);
    }
    FTtdOpenTTDScriptSettings ScriptSettings;
    if (NativeOpenTTDClient->TryConsumeScriptSettings(ScriptSettings)) NativeScriptSettings[ScriptSettings.Kind] = MoveTemp(ScriptSettings);

    FTtdOpenTTDCommandResult CommandResult;
    if (NativeOpenTTDClient->TryConsumeCommand(CommandResult))
    {
        if (NativeDockPreview.Sequence != 0 && CommandResult.Sequence == NativeDockPreview.Sequence &&
            CommandResult.Kind == Ttd3dBridge::RequestKind::BuildDock)
        {
            NativeDockPreview.Complete(CommandResult.Sequence, CommandResult.MapGeneration,
                GetNativeOpenTTDServerEpoch(), CommandResult.bSucceeded, CommandResult.DockQuoteFootprint,
                GetNativeOpenTTDMapWidth(), GetNativeOpenTTDMapHeight(), CommandResult.Cost);
            return;
        }
        // Command replies have no authoritative changed-tile bounds. Keep the
        // old geometry visible while refreshing the bounded neighborhood.
        if (ttd3d::presentation::NeedsTerrainRefresh(CommandResult.Kind, CommandResult.bSucceeded, CommandResult.bQuoteOnly))
        {
            for (const auto& Chunk : NativeChunkCache) NativeDirtyChunks.Add(Chunk.Key);
        }
        if (CommandResult.Kind == Ttd3dBridge::RequestKind::SetFastForward)
        {
            const uint32 ServerEpoch = NativeOpenTTDClient->GetConnectedServerEpoch();
            const bool bMatchingNormalCorrection = NativeFastForwardRequestState.IsSubmitted(
                CommandResult.Sequence, ServerEpoch, false);
            const bool bMatchedRequest = NativeFastForwardRequestState.Complete(
                CommandResult.Sequence, ServerEpoch, CommandResult.bSucceeded);
            if (bMatchedRequest && bMatchingNormalCorrection && CommandResult.bSucceeded)
                NativeFastForwardReleaseFence.AcknowledgeNormalSpeed();
        }
        if (CommandResult.Kind == Ttd3dBridge::RequestKind::InsertStationOrder)
        {
            if (!PendingStationOrderRequestIds.IsEmpty())
            {
                const uint64 CompletedReqId = PendingStationOrderRequestIds[0];
                PendingStationOrderRequestIds.RemoveAt(0);
                if (OnNativeStationOrderComplete)
                {
                    OnNativeStationOrderComplete(CompletedReqId, CommandResult.bSucceeded);
                }
            }
        }
        if (CommandResult.Kind == Ttd3dBridge::RequestKind::ChangeServiceInterval)
        {
            if (NativeVehicleService.CompleteChange(CommandResult.ServiceTarget, CommandResult.Sequence))
            {
                if (CommandResult.bSucceeded)
                {
                    SetToast(TEXT("OpenTTD updated the vehicle service interval."));
                }
                else
                {
                    SetNativeErrorToast(TtdNativeVehicleService::RejectionText(CommandResult.ErrorMessage, CommandResult.ExtraErrorMessage));
                }
            }
        }
        else if (CommandResult.Kind == Ttd3dBridge::RequestKind::ConfirmedQuit)
        {
            if (!CommandResult.bSucceeded)
            {
                bNativeQuitRequestPending = false;
                bNativeQuitRequestAccepted = false;
                NativeQuitRequestEpoch = 0;
                NativeQuitFailure = TEXT("OpenTTD could not complete its quit request.");
            }
            else
            {
                bNativeQuitRequestAccepted = true;
            }
        }
        else
        {
        if (CommandResult.bStringGameOption && CommandResult.StringGameOptionName == TEXT("network.client_name") &&
            CommandResult.Sequence == NativeClientNameFeedbackSequence)
        {
            bNativeClientNameFeedbackSucceeded = CommandResult.bSucceeded;
            if (CommandResult.bSucceeded)
            {
                NativeClientNameFeedback = CommandResult.bStringGameOptionResetToDefault
                    ? TEXT("Client name reset to the OpenTTD default.")
                    : TEXT("Client name updated by OpenTTD.");
            }
            else
            {
                NativeClientNameFeedback = TEXT("OpenTTD rejected the client name. Review the value and try again.");
            }
            NativeClientNameFeedbackSequence = 0;
            if (CommandResult.bSucceeded) SetToast(NativeClientNameFeedback);
            else SetNativeErrorToast(NativeClientNameFeedback);
        }
        if ((CommandResult.Kind == Ttd3dBridge::RequestKind::ReplaceVehicle ||
            CommandResult.Kind == Ttd3dBridge::RequestKind::ReplaceDepotVehicles) && CommandResult.bQuoteOnly)
        {
            NativeReplaceQuoteVehicleId = CommandResult.VehicleId;
            NativeReplaceQuoteCost = CommandResult.Cost;
            NativeReplaceQuoteIsDepotMass = CommandResult.Kind == Ttd3dBridge::RequestKind::ReplaceDepotVehicles;
            bNativeReplaceQuoteValid = CommandResult.bSucceeded;
        }
        else if (CommandResult.Kind == Ttd3dBridge::RequestKind::ReplaceVehicle ||
            CommandResult.Kind == Ttd3dBridge::RequestKind::ReplaceDepotVehicles)
        {
            bNativeReplaceQuoteValid = false;
            if (CommandResult.bSucceeded) NativeReplaceQuoteVehicleId = UINT32_MAX;
        }
        if (CommandResult.Kind == Ttd3dBridge::RequestKind::QueryRailWaypointCost)
        {
            bNativeWaypointPreviewPending = false;
            bNativeWaypointPreviewValid = CommandResult.bSucceeded;
            NativeWaypointPreviewCost = CommandResult.Cost;
        }
        else if (CommandResult.Kind == Ttd3dBridge::RequestKind::QueryConvertRailCost ||
            CommandResult.Kind == Ttd3dBridge::RequestKind::QueryConvertRoadCost)
        {
            bNativeConversionPreviewPending = false;
            bNativeConversionPreviewResolved = true;
            bNativeConversionPreviewValid = CommandResult.bSucceeded;
            NativeConversionPreviewCost = CommandResult.Cost;
        }
        else if ((CommandResult.Kind == Ttd3dBridge::RequestKind::ReplaceVehicle ||
            CommandResult.Kind == Ttd3dBridge::RequestKind::ReplaceDepotVehicles) && CommandResult.bQuoteOnly)
        {
            if (CommandResult.bSucceeded)
                SetToast(FString::Printf(TEXT("OpenTTD replacement quote: %lld"), CommandResult.Cost));
            else
                SetNativeErrorToast(CommandResult.ErrorMessage.IsEmpty() ? TEXT("OpenTTD could not quote this replacement.") : CommandResult.ErrorMessage);
        }
        else if (CommandResult.Kind == Ttd3dBridge::RequestKind::DoTownAction)
        {
            FString NativeError = CommandResult.ErrorMessage;
            if (!CommandResult.ExtraErrorMessage.IsEmpty())
                NativeError = NativeError.IsEmpty()
                    ? CommandResult.ExtraErrorMessage
                    : FString::Printf(TEXT("%s: %s"), *NativeError, *CommandResult.ExtraErrorMessage);
            if (CommandResult.ErrorStringId == Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED)
                NativeError = TEXT("Local Authority commands are disabled on dedicated servers.");
            else if (CommandResult.ErrorStringId == Ttd3dBridge::INVALID_REQUEST)
                NativeError = TEXT("Local Authority action requires an active company in a normal game.");
            if (CommandResult.bQuoteOnly)
            {
                NativeTownActionQuoteTownId = CommandResult.TargetEntityId;
                NativeTownActionQuoteAction = CommandResult.ActionIndex;
                NativeTownActionQuoteCost = CommandResult.Cost;
                bNativeTownActionQuoteValid = true;
                bNativeTownActionQuoteAllowed = CommandResult.bSucceeded;
                NativeTownActionQuoteError = CommandResult.bSucceeded
                    ? FString()
                    : (NativeError.IsEmpty() ? TEXT("OpenTTD reports this Local Authority action is currently unavailable.") : NativeError);
                if (CommandResult.bSucceeded)
                    SetToast(FString::Printf(TEXT("OpenTTD Local Authority quote: $%lld (not executed)"), CommandResult.Cost));
                else
                    SetNativeErrorToast(NativeTownActionQuoteError);
            }
            else
            {
                NativeTownActionFeedbackTownId = CommandResult.TargetEntityId;
                if (CommandResult.bSucceeded)
                {
                    NativeTownActionFeedback = FString::Printf(TEXT("OpenTTD completed Local Authority action (cost $%lld)."), CommandResult.Cost);
                    bNativeTownActionQuoteValid = false;
                    if (CommandResult.TargetEntityId != UINT32_MAX)
                    {
                        RequestNativeTownDetail(CommandResult.TargetEntityId, true);
                    }
                    RequestNativeEntityDirectory();
                }
                else
                {
                    NativeTownActionFeedback = NativeError.IsEmpty()
                        ? TEXT("OpenTTD Local Authority rejected this action.")
                        : NativeError;
                }
                if (CommandResult.bSucceeded) SetToast(NativeTownActionFeedback);
                else SetNativeErrorToast(NativeTownActionFeedback);
            }
        }
        else if (CommandResult.Kind == Ttd3dBridge::RequestKind::PlaceMapSign ||
            CommandResult.Kind == Ttd3dBridge::RequestKind::RenameMapSign)
        {
            CompleteNativeMapSignCommand(CommandResult);
        }
        else if (CommandResult.Kind == Ttd3dBridge::RequestKind::RenameTown)
        {
            if (CommandResult.bSucceeded)
            {
                NativeTownRenameAwaitingReadbackIds.Add(CommandResult.TargetEntityId);
                SetToast(TEXT("OpenTTD renamed the town."));
                if (CommandResult.TargetEntityId != UINT32_MAX)
                    RequestNativeTownDetail(CommandResult.TargetEntityId, true);
                RequestNativeEntityDirectory();
            }
            else
            {
                NativeTownRenamePendingNames.Remove(CommandResult.TargetEntityId);
                NativeTownRenameAwaitingReadbackIds.Remove(CommandResult.TargetEntityId);
                SetNativeErrorToast(CommandResult.ErrorMessage.IsEmpty()
                    ? TEXT("OpenTTD rejected the town name.") : CommandResult.ErrorMessage);
            }
        }
        else if (CommandResult.Kind == Ttd3dBridge::RequestKind::RenameWaypoint)
        {
            if (CommandResult.bSucceeded)
            {
                SetToast(TEXT("OpenTTD renamed the waypoint."));
                if (CommandResult.TargetEntityId != UINT32_MAX)
                    RequestNativeWaypointDetail(CommandResult.TargetEntityId, 0, 32);
                RequestNativeEntityDirectory();
            }
            else
            {
                SetNativeErrorToast(CommandResult.ErrorMessage.IsEmpty()
                    ? TEXT("OpenTTD rejected the waypoint name.") : CommandResult.ErrorMessage);
            }
        }
        else if (CommandResult.Kind == Ttd3dBridge::RequestKind::ExpandTown || CommandResult.Kind == Ttd3dBridge::RequestKind::DeleteTown)
        {
            if (CommandResult.bSucceeded)
            {
                if (CommandResult.Kind == Ttd3dBridge::RequestKind::DeleteTown)
                {
                    if (IsNativeTownCatchmentVisible(CommandResult.TargetEntityId))
                        SetNativeTownCatchment(CommandResult.TargetEntityId, false);
                    NativeTownRenamePendingNames.Remove(CommandResult.TargetEntityId);
                    NativeTownRenameAwaitingReadbackIds.Remove(CommandResult.TargetEntityId);
                    SetNativeTownAuthorityZone(CommandResult.TargetEntityId, false);
                    if (NativeTownDetailId == CommandResult.TargetEntityId)
                    {
                        NativeTownDetail = Ttd3dBridge::TownDetailRecord{};
                        NativeTownDetailId = UINT32_MAX;
                    }
                    if (bNativeTownDetailPending && NativeTownDetailRequestedId == CommandResult.TargetEntityId)
                    {
                        bNativeTownDetailPending = false;
                        NativeTownDetailRequestedId = UINT32_MAX;
                    }
                    if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
                    {
                        if (PC->OpenNativeTownId == static_cast<int32>(CommandResult.TargetEntityId)) PC->CloseNativeTownDetail();
                        if (PC->SelectedNativeEntityKind == static_cast<uint8>(Ttd3dBridge::EntityKind::Town) &&
                            PC->SelectedNativeEntityId == CommandResult.TargetEntityId)
                        {
                            PC->SelectedNativeEntityId = UINT32_MAX;
                            PC->SelectedNativeEntityKind = 0;
                        }
                    }
                }
                SetToast(CommandResult.Kind == Ttd3dBridge::RequestKind::ExpandTown
                    ? TEXT("OpenTTD expanded the town.") : TEXT("OpenTTD deleted the town."));
                if (CommandResult.Kind == Ttd3dBridge::RequestKind::ExpandTown && CommandResult.TargetEntityId != UINT32_MAX)
                    RequestNativeTownDetail(CommandResult.TargetEntityId, true);
                RequestNativeEntityDirectory();
            }
            else SetNativeErrorToast(CommandResult.ErrorMessage.IsEmpty() ? TEXT("OpenTTD rejected the town editor command.") : CommandResult.ErrorMessage);
        }
        else if (CommandResult.bSucceeded)
        {
            if (CommandResult.Kind == Ttd3dBridge::RequestKind::ModifyNewGRFs)
            {
                SetToast(TEXT("OpenTTD staged the NewGRF change for new games."));
                const int32 CompletedNewGRFOperation = PendingNativeNewGRFOperation;
                PendingNativeNewGRFOperation = INDEX_NONE;
                if ((CompletedNewGRFOperation == 6 || CompletedNewGRFOperation == 7 || CompletedNewGRFOperation == 8) &&
                    NativeNewGRFParameterGRFIndex != UINT32_MAX)
                    RequestNativeNewGRFParameters(NativeNewGRFParameterGRFIndex);
                else
                    RequestNativeNewGRFCatalog(0);
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::RefreshNewGRFContent)
            {
                NativeNewGRFOnlineContentState = Ttd3dBridge::NewGRFContentLoading;
                NativeNewGRFContentNextPollOffset = 0;
                NativeNewGRFContentPollSeconds = 0.0f;
                SetToast(TEXT("OpenTTD is loading NewGRF content from BaNaNaS."));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::SelectNewGRFContent)
            {
                NativeNewGRFContentNextPollOffset = 0;
                NativeNewGRFContentPollSeconds = 0.0f;
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::DownloadNewGRFContent)
            {
                NativeNewGRFOnlineContentState = Ttd3dBridge::NewGRFContentDownloading;
                NativeNewGRFContentPollSeconds = 0.0f;
                SetToast(TEXT("OpenTTD started downloading the selected NewGRFs and dependencies."));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::CancelNewGRFContentDownload)
            {
                NativeNewGRFOnlineContentState = Ttd3dBridge::NewGRFContentReadyState;
                NativeNewGRFContentPollSeconds = 0.0f;
                SetToast(TEXT("OpenTTD cancelled the NewGRF content download."));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::SelectScript)
            {
                SetToast(TEXT("OpenTTD saved the selected AI or GameScript for the next new game."));
                RequestNativeScriptCatalog(CommandResult.ScriptKind == 1, CommandResult.ScriptSlot == 0 ? 1 : CommandResult.ScriptSlot);
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::SetScriptSetting)
            {
                SetToast(TEXT("OpenTTD saved the script setting for the next new game."));
                const bool bGameScript = CommandResult.ScriptKind == 1;
                const auto& CurrentSettings = NativeScriptSettings[bGameScript ? 1 : 0];
                RequestNativeScriptSettings(bGameScript,
                    CommandResult.ScriptSlot == 0 ? 1 : CommandResult.ScriptSlot, CurrentSettings.Offset, 16);
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::QuickSave)
            {
                SetToast(TEXT("OpenTTD quick save completed (ttd3d_quick.sav)"));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::QuickLoad)
            {
                SetToast(TEXT("OpenTTD quick load accepted"));
                NativeChunkCache.Reset();
                NativeDirtyChunks.Reset();
                NativeEntityDirectory.Reset();
                NativeEntityDirectoryTotalCount = 0;
                bNativeEntityDirectoryLoaded = false;
                bNativeEntityDirectoryRequestPending = false;
                NativeEntityDirectoryPendingSeconds = 0.0f;
                ++NativeEntityDirectoryRevision;
                ResetNativeTownIndustryDetailCache();
                NativeTileHash = UINT32_MAX;
                bHasNativeFleetSnapshot = false;
                NativeRegionPacing.Reset();
                NativeOpenTTDSnapshot.Vehicles.Reset();
                NativeOpenTTDSnapshot.TrainFleetVehicles.Reset();
                NativeOpenTTDSnapshot.RoadFleetVehicles.Reset();
                NativeOpenTTDSnapshot.ShipFleetVehicles.Reset();
                NativeOpenTTDSnapshot.AircraftFleetVehicles.Reset();
                NativeOpenTTDSnapshot.VehicleDetails.Reset();
                NativeOpenTTDSnapshot.VehicleOrders.Reset();
                NativeOpenTTDSnapshot.MapOverview.Reset();
                NativeOpenTTDSnapshot.Engines.Reset();
                NativeOpenTTDSnapshot.TrainEngines.Reset();
                NativeOpenTTDSnapshot.RoadEngines.Reset();
                NativeOpenTTDSnapshot.ShipEngines.Reset();
                NativeOpenTTDSnapshot.AircraftEngines.Reset();
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::StartNewGame)
            {
                if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
                    PC->bShowNativeNewGRFManager = false;
                static const TCHAR* LandscapeNames[] = { TEXT("Temperate"), TEXT("Arctic"), TEXT("Tropic"), TEXT("Toyland") };
                const uint8 LandscapeIndex = FMath::Min<uint8>(PendingNewGameLandscape, 3);
                SetToast(FString::Printf(TEXT("OpenTTD is generating the selected %u x %u %s world."),
                    1u << PendingNewGameMapX, 1u << PendingNewGameMapY, LandscapeNames[LandscapeIndex]));
                bNativeGenerationToastPending = true;
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::SetPaused)
            {
                if (NativeSubmissionToast.Matches(CommandResult.Sequence, NativeOpenTTDClient->GetConnectedServerEpoch()))
                    SetToast(FString());
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::StartHostedNewGame)
            {
                if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
                    PC->bShowNativeNewGRFManager = false;
                SetToast(TEXT("OpenTTD is generating the hosted multiplayer world."));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::ReturnToMenu ||
                CommandResult.Kind == Ttd3dBridge::RequestKind::StopHostedGame)
            {
                ResetNativeMapSigns();
                ResetNativeTownIndustryDetailCache();
                NativeMapWidth = 0;
                NativeMapHeight = 0;
                NativeMapGeneration = 0;
                NativeChunkCache.Reset();
                NativeDirtyChunks.Reset();
                NativeOpenTTDSnapshot = FTtdOpenTTDRegionSnapshot{};
                bHasNativeFleetSnapshot = false;
                NativeRegionPacing.Reset();
                bNativeInitialOverviewRequested = false;
                bNativeOverviewReframePending = false;
                bNativeInitialOverviewAttemptLogged = false;
                if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
                {
                    PC->bShowGameMenu = false;
                    PC->bShowNativeNewGRFManager = false;
                }
                SetToast(TEXT("OpenTTD returned to its main menu."));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::StartScenarioEditor)
            {
                if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
                    PC->bShowNativeNewGRFManager = false;
                SetToast(TEXT("OpenTTD is entering Scenario Editor and creating a native editor world."));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::FoundTown)
            {
                SetToast(TEXT("OpenTTD created the town."));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildEditorIndustry)
            {
                SetToast(FString::Printf(TEXT("OpenTTD placed %s for $%lld."), TEXT("industry"), static_cast<long long>(CommandResult.Cost)));
                NativeTileHash = UINT32_MAX;
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildEditorObject)
            {
                SetToast(FString::Printf(TEXT("OpenTTD placed the selected map object for $%lld."), static_cast<long long>(CommandResult.Cost)));
                NativeTileHash = UINT32_MAX;
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::SaveNamed)
            {
                const uint8 SavedFileType = PendingNativeSavegameFileType;
                SetToast(SavedFileType == 2 ? TEXT("OpenTTD heightmap exported.") :
                    SavedFileType == 1 ? TEXT("OpenTTD scenario saved.") : TEXT("OpenTTD save completed."));
                PendingNativeSavegameName.Reset();
                PendingNativeSavegameDirectory.Reset();
                PendingOverwriteSavegameName.Reset();
                PendingOverwriteSavegameDirectory.Reset();
                PendingNativeSavegameFileType = 0;
                PendingOverwriteSavegameFileType = UINT8_MAX;
                if (SavedFileType <= 2) RequestNativeFileList(SavedFileType);
                else RequestNativeSavegameList();
                if (SavedFileType == 2)
                {
                    if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld()->GetFirstPlayerController()))
                        PC->bShowNativeSaveLoadWindow = false;
                }
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::MoveRailVehicle ||
                CommandResult.Kind == Ttd3dBridge::RequestKind::SellTrainVehicle)
            {
                if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld()->GetFirstPlayerController()))
                {
                    PC->SelectedNativeWagonId = -1;
                    PC->SelectedNativeDestinationVehicleId = -1;
                }
                SetToast(CommandResult.Kind == Ttd3dBridge::RequestKind::MoveRailVehicle
                    ? TEXT("Native train consist updated.") : TEXT("Native train part sold."));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::SellShip)
            {
                if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld()->GetFirstPlayerController()))
                    PC->OpenShipId = -1;
                SetToast(TEXT("Native ship sold."));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::SellAircraft)
            {
                if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld()->GetFirstPlayerController()))
                    PC->OpenAircraftId = -1;
                SetToast(TEXT("Native aircraft sold."));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::RefitVehicle)
            {
                NativeRefitOptionsRequestedVehicleId = UINT32_MAX;
                SetToast(TEXT("OpenTTD vehicle refit completed."));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::MoveVehicleOrder ||
                CommandResult.Kind == Ttd3dBridge::RequestKind::DeleteVehicleOrder)
            {
                if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld()->GetFirstPlayerController()))
                    PC->SelectedNativeOrderIndex = 0;
                SetToast(CommandResult.Kind == Ttd3dBridge::RequestKind::MoveVehicleOrder
                    ? TEXT("Native vehicle order list reordered.") : TEXT("Native vehicle order deleted."));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::SkipToVehicleOrder)
            {
                SetToast(TEXT("OpenTTD advanced the vehicle to the selected order."));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::LoadNamed)
            {
                SetToast(TEXT("OpenTTD load completed."));
                NativeChunkCache.Reset();
                NativeDirtyChunks.Reset();
                NativeEntityDirectory.Reset();
                NativeEntityDirectoryTotalCount = 0;
                bNativeEntityDirectoryLoaded = false;
                bNativeEntityDirectoryRequestPending = false;
                NativeEntityDirectoryPendingSeconds = 0.0f;
                ++NativeEntityDirectoryRevision;
                ResetNativeTownIndustryDetailCache();
                NativeTileHash = UINT32_MAX;
                bHasNativeFleetSnapshot = false;
                NativeRegionPacing.Reset();
                NativeOpenTTDSnapshot.Vehicles.Reset();
                NativeOpenTTDSnapshot.TrainFleetVehicles.Reset();
                NativeOpenTTDSnapshot.RoadFleetVehicles.Reset();
                NativeOpenTTDSnapshot.ShipFleetVehicles.Reset();
                NativeOpenTTDSnapshot.AircraftFleetVehicles.Reset();
                NativeOpenTTDSnapshot.VehicleDetails.Reset();
                NativeOpenTTDSnapshot.VehicleOrders.Reset();
                NativeOpenTTDSnapshot.MapOverview.Reset();
                NativeOpenTTDSnapshot.Engines.Reset();
                NativeOpenTTDSnapshot.TrainEngines.Reset();
                NativeOpenTTDSnapshot.RoadEngines.Reset();
                NativeOpenTTDSnapshot.ShipEngines.Reset();
                NativeOpenTTDSnapshot.AircraftEngines.Reset();
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildBridge && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Bridge construction estimate: %lld (no bridge built)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildBridge)
            {
                SetToast(FString::Printf(TEXT("OpenTTD built the bridge (cost %lld)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildTunnel && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Tunnel construction estimate: %lld (no tunnel built)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildRailWaypoint && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Rail waypoint estimate: %lld (no waypoint built)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildSingleRail && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Rail construction estimate: %lld (no rail built)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::RemoveSingleRail && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Rail removal estimate: %lld (no rail removed)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildRailLine && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Rail line estimate: %lld (no rail built)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::RemoveRailLine && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Rail line removal estimate: %lld (no rail removed)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildSingleRoad && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Road construction estimate: %lld (no road built)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::RemoveSingleRoad && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Road removal estimate: %lld (no road removed)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::RemoveRailStation && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Rail station removal estimate: %lld (no station removed)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::RemoveRailWaypoint && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Rail waypoint removal estimate: %lld (no waypoint removed)"), CommandResult.Cost));
            }
            else if ((CommandResult.Kind == Ttd3dBridge::RequestKind::BuildSignalLine ||
                CommandResult.Kind == Ttd3dBridge::RequestKind::RemoveSignalLine) && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Signal drag estimate: %lld (no signals changed)"), CommandResult.Cost));
            }
            else if ((CommandResult.Kind == Ttd3dBridge::RequestKind::BuildSignal ||
                CommandResult.Kind == Ttd3dBridge::RequestKind::RemoveSignal) && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Signal estimate: %lld (no signal changed)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildRailStation && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Rail station estimate: %lld (no station built)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildAirport && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Airport construction estimate: %lld (no airport built)"), CommandResult.Cost));
            }
            else if (CommandResult.bQuoteOnly && CommandResult.Kind == Ttd3dBridge::RequestKind::BuildRailDepot)
            {
                SetToast(FString::Printf(TEXT("Train depot estimate: %lld (no depot built)"), CommandResult.Cost));
            }
            else if (CommandResult.bQuoteOnly && CommandResult.Kind == Ttd3dBridge::RequestKind::BuildRoadDepot)
            {
                SetToast(FString::Printf(TEXT("Road depot estimate: %lld (no depot built)"), CommandResult.Cost));
            }
            else if (CommandResult.bQuoteOnly && CommandResult.Kind == Ttd3dBridge::RequestKind::BuildRoadStop)
            {
                SetToast(FString::Printf(TEXT("Road stop estimate: %lld (no stop built)"), CommandResult.Cost));
            }
            else if (CommandResult.bQuoteOnly && CommandResult.Kind == Ttd3dBridge::RequestKind::BuildDock)
            {
                SetToast(FString::Printf(TEXT("Dock estimate: %lld (no dock built)"), CommandResult.Cost));
            }
            else if (CommandResult.bQuoteOnly && CommandResult.Kind == Ttd3dBridge::RequestKind::BuildShipDepot)
            {
                SetToast(FString::Printf(TEXT("Ship depot estimate: %lld (no depot built)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::QueryBridgeSpec)
            {
                const FTtdOpenTTDBridgeSpec& BridgeSpec = CommandResult.BridgeSpec;
                const FString BridgeName = BridgeSpec.Name.IsEmpty() ? TEXT("Bridge") : BridgeSpec.Name;
                const int32 CurrentYear = NativeOpenTTDSnapshot.CalendarYear;
                const FString AvailabilityLabel = BridgeSpec.bAvailable
                    ? TEXT("available")
                    : (BridgeSpec.AvailabilityYear > static_cast<uint32>(FMath::Max(0, CurrentYear))
                        ? FString::Printf(TEXT("available from %u"), BridgeSpec.AvailabilityYear)
                        : TEXT("unavailable with current settings"));
                SetToast(FString::Printf(TEXT("%s — %u km/h, span %u–%u tiles, %s"),
                    *BridgeName, BridgeSpec.SpeedKmh, BridgeSpec.MinLength + 2,
                    BridgeSpec.MaxLength + 2, *AvailabilityLabel));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::EstimateLevelLand && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Land leveling estimate: %lld (no terrain changed)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuyLandArea && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Land purchase estimate: %lld (no land purchased)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::PlantTreeArea && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Tree planting estimate: %lld (no trees planted)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::PlantTreeArea)
            {
                SetToast(FString::Printf(TEXT("OpenTTD planted trees (cost %lld)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildCanalLine && CommandResult.bQuoteOnly)
            {
                const TCHAR* WaterName = CommandResult.NativeWaterClass == 1 ? TEXT("Canal") :
                    CommandResult.NativeWaterClass == 0 ? TEXT("Sea") : TEXT("River");
                SetToast(FString::Printf(TEXT("%s construction estimate: %lld (no water built)"), WaterName, CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildCanalLine)
            {
                const TCHAR* WaterName = CommandResult.NativeWaterClass == 1 ? TEXT("canal") :
                    CommandResult.NativeWaterClass == 0 ? TEXT("sea") : TEXT("river");
                SetToast(FString::Printf(TEXT("OpenTTD built %s (cost %lld)"), WaterName, CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildLock && CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Lock construction estimate: %lld (no lock built)"), CommandResult.Cost));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildLock)
            {
                SetToast(FString::Printf(TEXT("OpenTTD built lock (cost %lld)"), CommandResult.Cost));
            }
            else if (CommandResult.bQuoteOnly)
            {
                SetToast(FString::Printf(TEXT("Estimated cost: %lld (no changes made)"), CommandResult.Cost));
            }
            else
            {
                SetToast(FString::Printf(TEXT("OpenTTD completed the command (cost %lld)"), CommandResult.Cost));
            }
        }
        else if (CommandResult.ErrorStringId == Ttd3dBridge::NETWORK_COMMAND_NOT_SUPPORTED)
        {
            SetNativeErrorToast(TEXT("Direct bridge commands are disabled in network games; commands must use OpenTTD network authority."));
        }
        else if (CommandResult.ErrorStringId == Ttd3dBridge::RAIL_STATION_MAP_CHANGED &&
            (CommandResult.Kind == Ttd3dBridge::RequestKind::BuildRailStation ||
             CommandResult.Kind == Ttd3dBridge::RequestKind::RemoveRailStation))
        {
            SetNativeErrorToast(TEXT("The map changed while choosing a station. Retry the station build."));
        }
        else if (CommandResult.ErrorStringId == Ttd3dBridge::SAVE_OVERWRITE_CONFIRM_REQUIRED)
        {
            PendingOverwriteSavegameName = PendingNativeSavegameName;
            PendingOverwriteSavegameDirectory = PendingNativeSavegameDirectory;
            PendingOverwriteSavegameFileType = PendingNativeSavegameFileType;
            SetNativeErrorToast(FString::Printf(TEXT("%s already exists. Click Save as again to confirm overwrite."), *PendingNativeSavegameName));
        }
        else if (CommandResult.ErrorStringId == Ttd3dBridge::SAVE_LOAD_FAILED)
        {
            if (CommandResult.Kind == Ttd3dBridge::RequestKind::LoadNamed && !CommandResult.ErrorMessage.IsEmpty())
            {
                FString NativeError = CommandResult.ErrorMessage;
                if (!CommandResult.ExtraErrorMessage.IsEmpty())
                    NativeError = FString::Printf(TEXT("%s: %s"), *NativeError, *CommandResult.ExtraErrorMessage);
                SetNativeErrorToast(NativeError);
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::QuickLoad)
            {
                SetNativeErrorToast(TEXT("OpenTTD quick save could not be loaded."));
            }
            else if (CommandResult.Kind == Ttd3dBridge::RequestKind::SaveNamed && PendingNativeSavegameFileType == 2)
            {
                SetNativeErrorToast(TEXT("OpenTTD could not export the heightmap."));
            }
            else
            {
                SetNativeErrorToast(!NativeOpenTTDSnapshot.bCompanyValid
                    ? TEXT("OpenTTD could not save the scenario.")
                    : TEXT("OpenTTD could not save the game."));
            }
        }
        else
        {
            FString NativeError = CommandResult.ErrorMessage;
            if (!CommandResult.ExtraErrorMessage.IsEmpty())
                NativeError = NativeError.IsEmpty()
                    ? CommandResult.ExtraErrorMessage
                    : FString::Printf(TEXT("%s: %s"), *NativeError, *CommandResult.ExtraErrorMessage);
            SetNativeErrorToast(NativeError.IsEmpty()
                ? FString::Printf(TEXT("OpenTTD rejected the command (error string %u)"), CommandResult.ErrorStringId)
                : NativeError);
        }
        NativeRequestIntervalSeconds = 1.0f;
        }
    }

    if (NativeVehicleService.ChangeSequence != 0 && !NativeOpenTTDClient->HasOutstandingRequest())
    {
        NativeVehicleService.CompleteChange(NativeVehicleService.Selected.Target, NativeVehicleService.ChangeSequence);
        SetToast(TEXT("Vehicle service update could not be confirmed. Refreshing from OpenTTD."));
    }

    Ttd3dBridge::RequestKind TimedOutKind = Ttd3dBridge::RequestKind::None;
    int32 TimedOutSequence = 0;
    uint32 TimedOutServerEpoch = 0;
    if (NativeOpenTTDClient->TryConsumeTimedOutCommand(TimedOutKind, TimedOutSequence, TimedOutServerEpoch))
    {
        if (TimedOutKind == Ttd3dBridge::RequestKind::SetFastForward)
            NativeFastForwardRequestState.Timeout(TimedOutSequence, TimedOutServerEpoch);
        if (TimedOutKind == Ttd3dBridge::RequestKind::BuildDock && TimedOutSequence == NativeDockPreview.Sequence) {
            NativeDockPreview.Sequence = 0;
            NativeDockPreview.Invalidate();
        }
    }

    // TryConsumeCommand runs first, so an authoritative response clears the
    // feedback sequence above. If the client has since expired this exact
    // request without a matching response, report a timeout instead of
    // leaving the HUD at its pending message forever.
    if (NativeClientNameFeedbackSequence != 0 &&
        !NativeOpenTTDClient->HasOutstandingRequest())
    {
        NativeClientNameFeedbackSequence = 0;
        bNativeClientNameFeedbackSucceeded = false;
        NativeClientNameFeedback = TEXT("OpenTTD did not respond to the client name request. Review the value and retry.");
        SetNativeErrorToast(NativeClientNameFeedback);
    }

    if (NativeMapSignRequest.ExpireLostSubmission(NativeOpenTTDClient->GetOutstandingSequence()))
        SetNativeErrorToast(TEXT("OpenTTD did not complete the sign request."));

    FTtdOpenTTDRegionSnapshot NewSnapshot;
    if (NativeOpenTTDClient->TryConsume(NewSnapshot))
    {
        if (NewSnapshot.Tiles.Num() > 0 && NewSnapshot.TownCatchmentId != NativeTownCatchmentTownId)
        {
            // A town was toggled while this request was in flight. Do not let
            // the old highlight generation re-enter the chunk cache.
            NewSnapshot.Tiles.Reset();
            NewSnapshot.Entities.Reset();
            NativeRequestIntervalSeconds = 1.0f;
        }
        const uint32 PreviousMapWidth = NativeMapWidth;
        const uint32 PreviousMapHeight = NativeMapHeight;
        const uint32 PreviousMapGeneration = NativeMapGeneration;
        NativeMapWidth = NewSnapshot.MapWidth;
        NativeMapHeight = NewSnapshot.MapHeight;
        NativeMapGeneration = NewSnapshot.MapGeneration;
        const bool bMapReplaced = (PreviousMapWidth != 0 && PreviousMapWidth != NativeMapWidth) ||
            (PreviousMapHeight != 0 && PreviousMapHeight != NativeMapHeight) ||
            (PreviousMapGeneration != 0 && PreviousMapGeneration != NativeMapGeneration);
        if (bMapReplaced)
        {
            NativeBridgeCandidatesDesired = {};
            bNativeBridgeCandidatesNeedsDispatch = false;
            bNativeBridgeCandidatesResultReady = false;
            NativeBridgeCandidatesResult = {};
            ResetNativeMapSigns();
            NativeFastForwardRequestState.Invalidate();
            NativeFastForwardReleaseFence.Reset();
            CancelNativeFastForwardTabHold();
            NativeVehiclePresentations.Reset();
            NativeVehicleInterpolationElapsed = 0.0f;
            NativeObjectSpecCatalog.Reset();
            NativeObjectSpecCatalogTotalCount = 0;
            bNativeObjectSpecCatalogLoaded = false;
            NativeChunkCache.Reset();
            NativeDirtyChunks.Reset();
            NativeEntityDirectory.Reset();
            NativeEntityDirectoryTotalCount = 0;
            bNativeEntityDirectoryLoaded = false;
            bNativeEntityDirectoryRequestPending = false;
            NativeEntityDirectoryPendingSeconds = 0.0f;
            ++NativeEntityDirectoryRevision;
            ResetNativeTownIndustryDetailCache();
            NativeTileHash = UINT32_MAX;
            bHasNativeFleetSnapshot = false;
            NativeRegionPacing.Reset();
            NativeOpenTTDSnapshot = FTtdOpenTTDRegionSnapshot{};
            SyncNativeOpenTTDVehicles();
            bPendingNativeMapReframe = true;
            bNativeInitialOverviewRequested = false;
            bNativeOverviewReframePending = false;
            bNativeInitialOverviewAttemptLogged = false;
        }
        TtdNativeSnapshotPublication::ApplyAuthoritativeMapGeneration(NativeOpenTTDSnapshot, NativeMapGeneration);
        LatestNativeMapSignRevision = NewSnapshot.MapSignRevision;
        NativeOpenTTDSnapshot.GameOptions = MoveTemp(NewSnapshot.GameOptions);
        NativeOpenTTDSnapshot.GameOptionsTotalCount = NewSnapshot.GameOptionsTotalCount;
        NativeOpenTTDSnapshot.bGameOptionsTruncated = NewSnapshot.bGameOptionsTruncated;
        NativeOpenTTDSnapshot.Subsidies = MoveTemp(NewSnapshot.Subsidies);
        NativeOpenTTDSnapshot.SubsidiesTotalCount = NewSnapshot.SubsidiesTotalCount;
        NativeOpenTTDSnapshot.bSubsidiesTruncated = NewSnapshot.bSubsidiesTruncated;
        if (NewSnapshot.Status == Ttd3dBridge::Status::RuntimeStateReady)
        {
            const bool bFirstRuntimeStateForSession = !bNativeRuntimeStateSeen;
            const bool bLogRuntimeState = !bNativeRuntimeStateSeen ||
                NativeOpenTTDSnapshot.NativeGameMode != NewSnapshot.NativeGameMode ||
                NativeOpenTTDSnapshot.MapWidth != NewSnapshot.MapWidth ||
                NativeOpenTTDSnapshot.MapHeight != NewSnapshot.MapHeight;
            NativeOpenTTDSnapshot.NativeGameMode = NewSnapshot.NativeGameMode;
            NativeOpenTTDSnapshot.VehicleBreakdowns = NewSnapshot.VehicleBreakdowns;
            NativeOpenTTDSnapshot.bEconomyInflation = NewSnapshot.bEconomyInflation;
            NativeOpenTTDSnapshot.bDisastersEnabled = NewSnapshot.bDisastersEnabled;
            NativeOpenTTDSnapshot.MapWidth = NewSnapshot.MapWidth;
            NativeOpenTTDSnapshot.MapHeight = NewSnapshot.MapHeight;
            NativeOpenTTDSnapshot.LocalCompany = NewSnapshot.LocalCompany;
            NativeOpenTTDSnapshot.bCompanyValid = NewSnapshot.bCompanyValid;
            NativeOpenTTDSnapshot.bPaused = NewSnapshot.bPaused;
            NativeOpenTTDSnapshot.GenerationSeed = NewSnapshot.GenerationSeed;
            if (bLogRuntimeState)
            {
                UE_LOG(LogTemp, Display,
                    TEXT("TTD3D received OpenTTD runtime state: protocol=%u epoch=%u mode=%u map=%ux%u company_valid=%d."),
                    Ttd3dBridge::VERSION, NativeSessionEpoch, NewSnapshot.NativeGameMode,
                    NewSnapshot.MapWidth, NewSnapshot.MapHeight, NewSnapshot.bCompanyValid);
            }
            if (bNativeGenerationToastPending && NativeSessionEpoch == PendingNewGameSessionEpoch &&
                NewSnapshot.NativeGameMode == 1 && NewSnapshot.MapGeneration != 0 &&
                NewSnapshot.MapGeneration != PendingNewGamePreviousMapGeneration &&
                NewSnapshot.MapWidth == (1u << PendingNewGameMapX) && NewSnapshot.MapHeight == (1u << PendingNewGameMapY))
            {
                SetToast(TEXT("OpenTTD finished generating the world."));
            }
            bNativeRuntimeStateSeen = true;
            if (bFirstRuntimeStateForSession && bLastToastIsNativeConnectionStatus)
                SetToast(TEXT("Connected to OpenTTD."));
            if (!bNativeOpenTTDViewActive) SetNativeOpenTTDViewActive();
            RefreshNativeTransparencyMode();
            if (NewSnapshot.NativeGameMode == 0)
            {
                if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
                    PC->bShowGameMenu = false;
            }
        }
        else if (NewSnapshot.Status == Ttd3dBridge::Status::MapOverviewReady)
        {
            const bool bOverviewMatchesSelection = bNativeMapOverviewRequestTracked &&
                NativeMapOverviewRequestedTownId == NativeTownAuthorityZoneTownId &&
                (NativeMapOverviewRequestedGeneration == 0 ||
                    NativeMapOverviewRequestedGeneration == NewSnapshot.MapGeneration) &&
                (NativeMapOverviewRequestedWidth == 0 || NativeMapOverviewRequestedWidth == NewSnapshot.MapWidth) &&
                (NativeMapOverviewRequestedHeight == 0 || NativeMapOverviewRequestedHeight == NewSnapshot.MapHeight);
            bNativeMapOverviewRequestTracked = false;
            NativeMapOverviewRequestedTownId = UINT32_MAX;
            NativeMapOverviewRequestedGeneration = 0;
            NativeMapOverviewRequestedWidth = 0;
            NativeMapOverviewRequestedHeight = 0;
            if (bOverviewMatchesSelection && NewSnapshot.MapOverview.Num() == Ttd3dBridge::MAP_OVERVIEW_CELLS)
            {
                NativeOpenTTDSnapshot.MapOverview = MoveTemp(NewSnapshot.MapOverview);
                NativeMapOverviewAuthorityTownId = NativeTownAuthorityZoneTownId;
                bNativeAuthorityOverviewRefreshPending = false;
                UE_LOG(LogTemp, Display, TEXT("TTD3D received native map overview (%d cells)."),
                    NativeOpenTTDSnapshot.MapOverview.Num());
                RebuildNativeOverviewTerrain();
                if (bNativeOverviewReframePending)
                {
                    bNativeOverviewReframePending = false;
                    if (bNativeOpenTTDViewActive && !NativeOpenTTDSnapshot.Tiles.IsEmpty())
                    {
                        // The overview is a separate bridge response from the
                        // tile snapshot, so apply its one-shot startup focus
                        // here instead of waiting for another tile update.
                        ReframeNativeOpenTTDCamera();
                        bPendingNativeMapReframe = false;
                    }
                    else
                    {
                        bPendingNativeMapReframe = true;
                    }
                }
            }
            else
            {
                bNativeAuthorityOverviewRefreshPending = true;
                RebuildNativeOverviewTerrain();
            }
        }
        else if (NewSnapshot.Status == Ttd3dBridge::Status::FleetReady)
        {
            NativeOpenTTDSnapshot.CalendarYear = NewSnapshot.CalendarYear;
            NativeOpenTTDSnapshot.CalendarMonth = NewSnapshot.CalendarMonth;
            NativeOpenTTDSnapshot.CalendarDay = NewSnapshot.CalendarDay;
            NativeOpenTTDSnapshot.LocalCompany = NewSnapshot.LocalCompany;
            NativeOpenTTDSnapshot.bCompanyValid = NewSnapshot.bCompanyValid;
            NativeOpenTTDSnapshot.CompanyMoney = NewSnapshot.CompanyMoney;
            NativeOpenTTDSnapshot.CompanyLoan = NewSnapshot.CompanyLoan;
            NativeOpenTTDSnapshot.NativeCompanyName = NewSnapshot.NativeCompanyName;
            NativeOpenTTDSnapshot.NativePresidentName = NewSnapshot.NativePresidentName;
            NativeOpenTTDSnapshot.FinanceYears = MoveTemp(NewSnapshot.FinanceYears);
            NativeOpenTTDSnapshot.bPaused = NewSnapshot.bPaused;
            NativeOpenTTDSnapshot.bFastForward = NewSnapshot.bFastForward;
            NativeOpenTTDSnapshot.NativeGameMode = NewSnapshot.NativeGameMode;
            NativeOpenTTDSnapshot.VehicleBreakdowns = NewSnapshot.VehicleBreakdowns;
            NativeOpenTTDSnapshot.bEconomyInflation = NewSnapshot.bEconomyInflation;
            NativeOpenTTDSnapshot.bDisastersEnabled = NewSnapshot.bDisastersEnabled;
            NativeOpenTTDSnapshot.Vehicles = MoveTemp(NewSnapshot.Vehicles);
            NativeOpenTTDSnapshot.VehicleDetails = MoveTemp(NewSnapshot.VehicleDetails);
            NativeOpenTTDSnapshot.Groups = MoveTemp(NewSnapshot.Groups);
            NativeOpenTTDSnapshot.bGroupsTruncated = NewSnapshot.bGroupsTruncated;
            NativeOpenTTDSnapshot.VehicleOrders = MoveTemp(NewSnapshot.VehicleOrders);
            NativeOpenTTDSnapshot.Engines = MoveTemp(NewSnapshot.Engines);
            NativeOpenTTDSnapshot.TrainEngines.Reset();
            NativeOpenTTDSnapshot.RoadEngines.Reset();
                NativeOpenTTDSnapshot.ShipEngines.Reset();
                NativeOpenTTDSnapshot.AircraftEngines.Reset();
            for (const Ttd3dBridge::EngineRecord& EngineEntry : NativeOpenTTDSnapshot.Engines)
            {
                if (EngineEntry.vehicle_type == 0) NativeOpenTTDSnapshot.TrainEngines.Add(EngineEntry);
                else if (EngineEntry.vehicle_type == 1) NativeOpenTTDSnapshot.RoadEngines.Add(EngineEntry);
                else if (EngineEntry.vehicle_type == 2) NativeOpenTTDSnapshot.ShipEngines.Add(EngineEntry);
                else if (EngineEntry.vehicle_type == 3) NativeOpenTTDSnapshot.AircraftEngines.Add(EngineEntry);
            }
            NativeOpenTTDSnapshot.TrainFleetVehicles.Reset();
            NativeOpenTTDSnapshot.RoadFleetVehicles.Reset();
            NativeOpenTTDSnapshot.ShipFleetVehicles.Reset();
                NativeOpenTTDSnapshot.AircraftFleetVehicles.Reset();
            for (const Ttd3dBridge::VehicleRecord& Vehicle : NativeOpenTTDSnapshot.Vehicles)
            {
                if ((Vehicle.role_flags & 0x02) != 0 || !NativeOpenTTDSnapshot.bCompanyValid ||
                    Vehicle.owner != NativeOpenTTDSnapshot.LocalCompany) continue;
                if (Vehicle.vehicle_type == 0) NativeOpenTTDSnapshot.TrainFleetVehicles.Add(Vehicle);
                else if (Vehicle.vehicle_type == 1) NativeOpenTTDSnapshot.RoadFleetVehicles.Add(Vehicle);
                else if (Vehicle.vehicle_type == 2) NativeOpenTTDSnapshot.ShipFleetVehicles.Add(Vehicle);
                else if (Vehicle.vehicle_type == 3) NativeOpenTTDSnapshot.AircraftFleetVehicles.Add(Vehicle);
            }
            NativeOpenTTDSnapshot.bVehiclesTruncated = NewSnapshot.bVehiclesTruncated;
            NativeOpenTTDSnapshot.bVehicleDetailsTruncated = NewSnapshot.bVehicleDetailsTruncated;
            NativeOpenTTDSnapshot.bVehicleOrdersTruncated = NewSnapshot.bVehicleOrdersTruncated;
            NativeOpenTTDSnapshot.bEnginesTruncated = NewSnapshot.bEnginesTruncated;
            bHasNativeFleetSnapshot = true;
            ++NativeFleetSnapshotSerial;
            if (NativeFleetSnapshotSerial == 0) ++NativeFleetSnapshotSerial;
            if (bNativeOpenTTDViewActive) SyncNativeOpenTTDVehicles();
        }
        else if (NewSnapshot.Status == Ttd3dBridge::Status::Ready)
        {
            if (!NewSnapshot.Tiles.IsEmpty())
            {
                const bool bFleetVehiclesWereTruncated = bHasNativeFleetSnapshot && NativeOpenTTDSnapshot.bVehiclesTruncated;
                const bool bFleetDetailsWereTruncated = bHasNativeFleetSnapshot && NativeOpenTTDSnapshot.bVehicleDetailsTruncated;
                const bool bFleetOrdersWereTruncated = bHasNativeFleetSnapshot && NativeOpenTTDSnapshot.bVehicleOrdersTruncated;
                const bool bFleetEnginesWereTruncated = bHasNativeFleetSnapshot && NativeOpenTTDSnapshot.bEnginesTruncated;
                const bool bFleetGroupsWereTruncated = bHasNativeFleetSnapshot && NativeOpenTTDSnapshot.bGroupsTruncated;
                const bool bFleetAutoReplaceRulesWereTruncated = bHasNativeFleetSnapshot && NativeOpenTTDSnapshot.bAutoReplaceRulesTruncated;
                TArray<Ttd3dBridge::VehicleRecord> FleetVehicles;
                TArray<Ttd3dBridge::VehicleRecord> TrainFleetVehicles;
                TArray<Ttd3dBridge::VehicleRecord> RoadFleetVehicles;
                TArray<Ttd3dBridge::VehicleRecord> ShipFleetVehicles;
                TArray<Ttd3dBridge::VehicleRecord> AircraftFleetVehicles;
                TArray<Ttd3dBridge::VehicleDetailRecord> FleetDetails;
                TArray<Ttd3dBridge::GroupRecord> FleetGroups;
                TArray<Ttd3dBridge::AutoReplaceRuleRecord> FleetAutoReplaceRules;
                TArray<Ttd3dBridge::VehicleOrderRecord> FleetOrders;
                TArray<Ttd3dBridge::EngineRecord> FleetEngines;
                TArray<Ttd3dBridge::EngineRecord> FleetTrainEngines;
                TArray<Ttd3dBridge::EngineRecord> FleetRoadEngines;
                TArray<Ttd3dBridge::EngineRecord> FleetShipEngines;
                TArray<Ttd3dBridge::EngineRecord> FleetAircraftEngines;
                if (bHasNativeFleetSnapshot)
                {
                    FleetVehicles = MoveTemp(NativeOpenTTDSnapshot.Vehicles);
                    TrainFleetVehicles = MoveTemp(NativeOpenTTDSnapshot.TrainFleetVehicles);
                    RoadFleetVehicles = MoveTemp(NativeOpenTTDSnapshot.RoadFleetVehicles);
                    ShipFleetVehicles = MoveTemp(NativeOpenTTDSnapshot.ShipFleetVehicles);
                    AircraftFleetVehicles = MoveTemp(NativeOpenTTDSnapshot.AircraftFleetVehicles);
                    FleetDetails = MoveTemp(NativeOpenTTDSnapshot.VehicleDetails);
                    FleetGroups = MoveTemp(NativeOpenTTDSnapshot.Groups);
                    FleetAutoReplaceRules = MoveTemp(NativeOpenTTDSnapshot.AutoReplaceRules);
                    FleetOrders = MoveTemp(NativeOpenTTDSnapshot.VehicleOrders);
                    FleetEngines = MoveTemp(NativeOpenTTDSnapshot.Engines);
                    FleetTrainEngines = MoveTemp(NativeOpenTTDSnapshot.TrainEngines);
                    FleetRoadEngines = MoveTemp(NativeOpenTTDSnapshot.RoadEngines);
                    FleetShipEngines = MoveTemp(NativeOpenTTDSnapshot.ShipEngines);
                    FleetAircraftEngines = MoveTemp(NativeOpenTTDSnapshot.AircraftEngines);
                }
                const FIntPoint ChunkKey(
                    NewSnapshot.Tiles[0].x / static_cast<int32>(Ttd3dBridge::MAX_REGION_SIDE),
                    NewSnapshot.Tiles[0].y / static_cast<int32>(Ttd3dBridge::MAX_REGION_SIDE));
                NativeChunkCache.Add(ChunkKey, MoveTemp(NewSnapshot));
                NativeDirtyChunks.Remove(ChunkKey);
                if (++NativeRegionSnapshotSerial == 0) ++NativeRegionSnapshotSerial;

                const FIntPoint FocusChunk(
                    NativeFocusChunkX,
                    NativeFocusChunkY);
                for (auto It = NativeChunkCache.CreateIterator(); It; ++It)
                {
                    if (FMath::Abs(It.Key().X - FocusChunk.X) > 1 || FMath::Abs(It.Key().Y - FocusChunk.Y) > 1)
                    {
                        NativeDirtyChunks.Remove(It.Key());
                    It.RemoveCurrent();
                    }
                }

                // Chunk aggregation rebuilds the region snapshot, but the
                // map-wide overview is independent of viewport chunks.
                TArray<Ttd3dBridge::MapOverviewRecord> RetainedOverview =
                    MoveTemp(NativeOpenTTDSnapshot.MapOverview);
                TArray<Ttd3dBridge::SubsidyRecord> RetainedSubsidies =
                    MoveTemp(NativeOpenTTDSnapshot.Subsidies);
                const uint32 RetainedSubsidiesTotalCount = NativeOpenTTDSnapshot.SubsidiesTotalCount;
                const bool bRetainedSubsidiesTruncated = NativeOpenTTDSnapshot.bSubsidiesTruncated;
                NativeOpenTTDSnapshot = FTtdOpenTTDRegionSnapshot{};
                NativeOpenTTDSnapshot.MapOverview = MoveTemp(RetainedOverview);
                NativeOpenTTDSnapshot.Subsidies = MoveTemp(RetainedSubsidies);
                NativeOpenTTDSnapshot.SubsidiesTotalCount = RetainedSubsidiesTotalCount;
                NativeOpenTTDSnapshot.bSubsidiesTruncated = bRetainedSubsidiesTruncated;
                NativeOpenTTDSnapshot.Status = Ttd3dBridge::Status::Ready;
                NativeOpenTTDSnapshot.MapWidth = NativeMapWidth;
                NativeOpenTTDSnapshot.MapHeight = NativeMapHeight;
                TtdNativeSnapshotPublication::ApplyAuthoritativeMapGeneration(
                    NativeOpenTTDSnapshot, NativeMapGeneration);
                if (const FTtdOpenTTDRegionSnapshot* Latest = NativeChunkCache.Find(ChunkKey))
                {
                    NativeOpenTTDSnapshot.CalendarYear = Latest->CalendarYear;
                    NativeOpenTTDSnapshot.CalendarMonth = Latest->CalendarMonth;
                    NativeOpenTTDSnapshot.CalendarDay = Latest->CalendarDay;
                    NativeOpenTTDSnapshot.bNativeNetworking = Latest->bNativeNetworking;
                    NativeOpenTTDSnapshot.bNativeNetworkServer = Latest->bNativeNetworkServer;
                    NativeOpenTTDSnapshot.NativeHostState = Latest->NativeHostState;
                    NativeOpenTTDSnapshot.NativeHostInviteCodeState = Latest->NativeHostInviteCodeState;
                    NativeOpenTTDSnapshot.NativeHostVisibility = Latest->NativeHostVisibility;
                    NativeOpenTTDSnapshot.NativeHostInviteCode = Latest->NativeHostInviteCode;
                    NativeOpenTTDSnapshot.NativeHostError = Latest->NativeHostError;
                    NativeOpenTTDSnapshot.Multiplayer = Latest->Multiplayer;
                    NativeOpenTTDSnapshot.MultiplayerLocalClientId = Latest->MultiplayerLocalClientId;
                    NativeOpenTTDSnapshot.bMultiplayerCanCreateCompany = Latest->bMultiplayerCanCreateCompany;
                    NativeOpenTTDSnapshot.MultiplayerCompanies = Latest->MultiplayerCompanies;
                    NativeOpenTTDSnapshot.MultiplayerClients = Latest->MultiplayerClients;
                    NativeOpenTTDSnapshot.MultiplayerChat = Latest->MultiplayerChat;
                    NativeOpenTTDSnapshot.MultiplayerChatNextSequence = Latest->MultiplayerChatNextSequence;
                    NativeOpenTTDSnapshot.MultiplayerServerSearchState = Latest->MultiplayerServerSearchState;
                    NativeOpenTTDSnapshot.MultiplayerServerSource = Latest->MultiplayerServerSource;
                    NativeOpenTTDSnapshot.MultiplayerServerTotalCount = Latest->MultiplayerServerTotalCount;
                    NativeOpenTTDSnapshot.MultiplayerServerOffset = Latest->MultiplayerServerOffset;
                    NativeOpenTTDSnapshot.bMultiplayerServersTruncated = Latest->bMultiplayerServersTruncated;
                    NativeOpenTTDSnapshot.MultiplayerServers = Latest->MultiplayerServers;
                    NativeOpenTTDSnapshot.TimetableMode = Latest->TimetableMode;
                    NativeOpenTTDSnapshot.LocalCompany = Latest->LocalCompany;
                    NativeOpenTTDSnapshot.bCompanyValid = Latest->bCompanyValid;
                    NativeOpenTTDSnapshot.CompanyMoney = Latest->CompanyMoney;
                    NativeOpenTTDSnapshot.CompanyLoan = Latest->CompanyLoan;
                    NativeOpenTTDSnapshot.NativeCompanyName = Latest->NativeCompanyName;
                    NativeOpenTTDSnapshot.NativePresidentName = Latest->NativePresidentName;
                    NativeOpenTTDSnapshot.FinanceYears = Latest->FinanceYears;
                    NativeOpenTTDSnapshot.bPaused = Latest->bPaused;
                    NativeOpenTTDSnapshot.bFastForward = Latest->bFastForward;
                    NativeOpenTTDSnapshot.NativeGameMode = Latest->NativeGameMode;
                    NativeOpenTTDSnapshot.VehicleBreakdowns = Latest->VehicleBreakdowns;
                    NativeOpenTTDSnapshot.bEconomyInflation = Latest->bEconomyInflation;
                    NativeOpenTTDSnapshot.bDisastersEnabled = Latest->bDisastersEnabled;
                    NativeOpenTTDSnapshot.GameOptions = Latest->GameOptions;
                    NativeOpenTTDSnapshot.GameOptionsTotalCount = Latest->GameOptionsTotalCount;
                    NativeOpenTTDSnapshot.bGameOptionsTruncated = Latest->bGameOptionsTruncated;
                    NativeOpenTTDSnapshot.Subsidies = Latest->Subsidies;
                    NativeOpenTTDSnapshot.SubsidiesTotalCount = Latest->SubsidiesTotalCount;
                    NativeOpenTTDSnapshot.bSubsidiesTruncated = Latest->bSubsidiesTruncated;
                    NativeOpenTTDSnapshot.Airports = Latest->Airports;
                    NativeOpenTTDSnapshot.bAirportsTruncated = Latest->bAirportsTruncated;
                    NativeOpenTTDSnapshot.RailTypes = Latest->RailTypes;
                    NativeOpenTTDSnapshot.bRailTypesTruncated = Latest->bRailTypesTruncated;
                    NativeOpenTTDSnapshot.RoadTypes = Latest->RoadTypes;
                    NativeOpenTTDSnapshot.bRoadTypesTruncated = Latest->bRoadTypesTruncated;
                    NativeOpenTTDSnapshot.Cargos = Latest->Cargos;
                    NativeOpenTTDSnapshot.IndustryTypes = Latest->IndustryTypes;
                    NativeOpenTTDSnapshot.ObjectSpecs = Latest->ObjectSpecs;
                    NativeOpenTTDSnapshot.ObjectSpecsTotalCount = Latest->ObjectSpecsTotalCount;
                    NativeOpenTTDSnapshot.ObjectSpecsAvailableCount = Latest->ObjectSpecsAvailableCount;
                    NativeOpenTTDSnapshot.ObjectSpecsOffset = Latest->ObjectSpecsOffset;
                    NativeOpenTTDSnapshot.bObjectSpecsTruncated = Latest->bObjectSpecsTruncated;
                    NativeOpenTTDSnapshot.HighScores = Latest->HighScores;
                    NativeOpenTTDSnapshot.News = Latest->News;
                    TtdNativeSnapshotPublication::ApplyNativeSignPresentation(NativeOpenTTDSnapshot, *Latest);
                }
                TArray<FIntPoint> ChunkKeys;
                NativeChunkCache.GetKeys(ChunkKeys);
                ChunkKeys.Sort([](const FIntPoint& A, const FIntPoint& B)
                {
                    return A.Y == B.Y ? A.X < B.X : A.Y < B.Y;
                });
                for (const FIntPoint& Key : ChunkKeys)
                {
                    if (const FTtdOpenTTDRegionSnapshot* Chunk = NativeChunkCache.Find(Key))
                    {
                        NativeOpenTTDSnapshot.Tiles.Append(Chunk->Tiles);
                        NativeOpenTTDSnapshot.Vehicles.Append(Chunk->Vehicles);
                        NativeOpenTTDSnapshot.bVehiclesTruncated |= Chunk->bVehiclesTruncated;
                        NativeOpenTTDSnapshot.bStationCargoTruncated |= Chunk->bStationCargoTruncated;
                        NativeOpenTTDSnapshot.bVehicleDetailsTruncated |= Chunk->bVehicleDetailsTruncated;
                        NativeOpenTTDSnapshot.bVehicleOrdersTruncated |= Chunk->bVehicleOrdersTruncated;
                    }
                }
                // Process the freshly updated ChunkKey (and FocusChunk) FIRST when merging Entities and StationCargo,
                // so multi-tile Rail Stations, Airports, Docks, and spread Bus/Truck stations straddling chunk boundaries
                // always expose the freshest live cargo waiting & rating instead of stale neighbor-chunk copies.
                TArray<FIntPoint> FreshFirstChunkKeys = ChunkKeys;
                FreshFirstChunkKeys.Sort([&ChunkKey, &FocusChunk](const FIntPoint& A, const FIntPoint& B)
                {
                    const int32 RankA = (A == ChunkKey) ? 0 : ((A == FocusChunk) ? 1 : 2);
                    const int32 RankB = (B == ChunkKey) ? 0 : ((B == FocusChunk) ? 1 : 2);
                    if (RankA != RankB) return RankA < RankB;
                    return A.Y == B.Y ? A.X < B.X : A.Y < B.Y;
                });
                TSet<uint64> SeenEntities;
                TSet<uint64> SeenStationCargo;
                TSet<uint32> SeenVehicleDetails;
                TSet<uint64> SeenVehicleOrders;
                for (const FIntPoint& Key : FreshFirstChunkKeys)
                {
                    if (const FTtdOpenTTDRegionSnapshot* Chunk = NativeChunkCache.Find(Key))
                    {
                        for (const Ttd3dBridge::NativeEntityRecord& Ent : Chunk->Entities)
                        {
                            const uint64 EntKey = (static_cast<uint64>(Ent.kind) << 32) | Ent.id;
                            if (!SeenEntities.Contains(EntKey))
                            {
                                SeenEntities.Add(EntKey);
                                NativeOpenTTDSnapshot.Entities.Add(Ent);
                            }
                        }
                        for (const Ttd3dBridge::StationCargoRecord& Cargo : Chunk->StationCargo)
                        {
                            const uint64 CargoKey = (static_cast<uint64>(Cargo.station_id) << 8) | Cargo.cargo_type;
                            if (!SeenStationCargo.Contains(CargoKey))
                            {
                                SeenStationCargo.Add(CargoKey);
                                NativeOpenTTDSnapshot.StationCargo.Add(Cargo);
                            }
                        }
                        for (const Ttd3dBridge::VehicleDetailRecord& Detail : Chunk->VehicleDetails)
                        {
                            if (!SeenVehicleDetails.Contains(Detail.id))
                            {
                                SeenVehicleDetails.Add(Detail.id);
                                NativeOpenTTDSnapshot.VehicleDetails.Add(Detail);
                            }
                        }
                        for (const Ttd3dBridge::VehicleOrderRecord& Order : Chunk->VehicleOrders)
                        {
                            const uint64 OrderKey = (static_cast<uint64>(Order.vehicle_id) << 8) | Order.order_index;
                            if (!SeenVehicleOrders.Contains(OrderKey))
                            {
                                SeenVehicleOrders.Add(OrderKey);
                                NativeOpenTTDSnapshot.VehicleOrders.Add(Order);
                            }
                        }
                    }
                }
                if (bHasNativeFleetSnapshot)
                {
                    NativeOpenTTDSnapshot.Vehicles = MoveTemp(FleetVehicles);
                    NativeOpenTTDSnapshot.TrainFleetVehicles = MoveTemp(TrainFleetVehicles);
                    NativeOpenTTDSnapshot.RoadFleetVehicles = MoveTemp(RoadFleetVehicles);
                    NativeOpenTTDSnapshot.ShipFleetVehicles = MoveTemp(ShipFleetVehicles);
                    NativeOpenTTDSnapshot.AircraftFleetVehicles = MoveTemp(AircraftFleetVehicles);
                    NativeOpenTTDSnapshot.VehicleDetails = MoveTemp(FleetDetails);
                    NativeOpenTTDSnapshot.Groups = MoveTemp(FleetGroups);
                    NativeOpenTTDSnapshot.AutoReplaceRules = MoveTemp(FleetAutoReplaceRules);
                    NativeOpenTTDSnapshot.VehicleOrders = MoveTemp(FleetOrders);
                    NativeOpenTTDSnapshot.Engines = MoveTemp(FleetEngines);
                    NativeOpenTTDSnapshot.TrainEngines = MoveTemp(FleetTrainEngines);
                    NativeOpenTTDSnapshot.RoadEngines = MoveTemp(FleetRoadEngines);
                    NativeOpenTTDSnapshot.ShipEngines = MoveTemp(FleetShipEngines);
                    NativeOpenTTDSnapshot.AircraftEngines = MoveTemp(FleetAircraftEngines);
                    NativeOpenTTDSnapshot.bVehiclesTruncated = bFleetVehiclesWereTruncated;
                    NativeOpenTTDSnapshot.bVehicleDetailsTruncated = bFleetDetailsWereTruncated;
                    NativeOpenTTDSnapshot.bVehicleOrdersTruncated = bFleetOrdersWereTruncated;
                    NativeOpenTTDSnapshot.bEnginesTruncated = bFleetEnginesWereTruncated;
                    NativeOpenTTDSnapshot.bGroupsTruncated = bFleetGroupsWereTruncated;
                    NativeOpenTTDSnapshot.bAutoReplaceRulesTruncated = bFleetAutoReplaceRulesWereTruncated;
                }
            }
            if (bPendingNativeMapReframe && bNativeOpenTTDViewActive && !NativeOpenTTDSnapshot.Tiles.IsEmpty())
            {
                ReframeNativeOpenTTDCamera();
                bPendingNativeMapReframe = false;
            }
            TArray<Ttd3dBridge::TileRecord> StaticTileHashData = NativeOpenTTDSnapshot.Tiles;
            uint32 NewReservationHash = 0;
            for (int32 TileIndex = 0; TileIndex < StaticTileHashData.Num(); ++TileIndex)
            {
                StaticTileHashData[TileIndex].signal_reserved &= 0x00FF;
                const Ttd3dBridge::TileRecord& Tile = NativeOpenTTDSnapshot.Tiles[TileIndex];
                NewReservationHash = FCrc::MemCrc32(&Tile.x, sizeof(Tile.x), NewReservationHash);
                NewReservationHash = FCrc::MemCrc32(&Tile.y, sizeof(Tile.y), NewReservationHash);
                const uint8 ReservedTrackBits = static_cast<uint8>(Tile.signal_reserved >> 8);
                NewReservationHash = FCrc::MemCrc32(&ReservedTrackBits, sizeof(ReservedTrackBits), NewReservationHash);
            }
            const uint32 NewHash = StaticTileHashData.IsEmpty()
                ? 0u
                : FCrc::MemCrc32(StaticTileHashData.GetData(), StaticTileHashData.Num() * sizeof(Ttd3dBridge::TileRecord));
            if (!bNativeOpenTTDViewActive)
            {
                SetNativeOpenTTDViewActive();
                NativeTileHash = UINT32_MAX;
            }
            if (NativeOpenTTDSnapshot.NativeGameMode == 0)
            {
                if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
                    PC->bShowGameMenu = true;
            }
            RefreshNativeTransparencyMode();
            if (NewHash != NativeTileHash)
            {
                RebuildNativeOpenTTDWorld();
                NativeTileHash = NewHash;
            }
            else
            {
                if (NewReservationHash != NativeReservationHash)
                {
                    RebuildNativeReservationMesh();
                }
                // Tile topology is unchanged, but native vehicles move every game tick.
                SyncNativeOpenTTDVehicles();
            }
            if (!bLoggedNativeOpenTTDSnapshot && !NativeOpenTTDSnapshot.Tiles.IsEmpty())
            {
                UE_LOG(LogTemp, Display,
                    TEXT("TTD3D native OpenTTD snapshot rendered: protocol=%u map=%ux%u generation=%u tiles=%d vehicles=%d entities=%d"),
                    Ttd3dBridge::VERSION, NativeMapWidth, NativeMapHeight, NativeMapGeneration,
                    NativeOpenTTDSnapshot.Tiles.Num(), NativeOpenTTDSnapshot.Vehicles.Num(), NativeOpenTTDSnapshot.Entities.Num());
                bLoggedNativeOpenTTDSnapshot = true;
            }
        }
        else if (NewSnapshot.Status == Ttd3dBridge::Status::MapUnavailable)
        {
            NativeMapWidth = NewSnapshot.MapWidth;
            NativeMapHeight = NewSnapshot.MapHeight;
        }
        NativeRequestIntervalSeconds = 0.0f;
    }
    else if (bNativeMapOverviewRequestTracked && !NativeOpenTTDClient->HasOutstandingRequest())
    {
        // TryConsume clears timed-out and invalid responses without a snapshot.
        // Keep the requested-town marker until here so failed overview reads retry.
        bNativeMapOverviewRequestTracked = false;
        NativeMapOverviewRequestedTownId = UINT32_MAX;
        NativeMapOverviewRequestedGeneration = 0;
        NativeMapOverviewRequestedWidth = 0;
        NativeMapOverviewRequestedHeight = 0;
        bNativeAuthorityOverviewRefreshPending = true;
    }

    // A fleet deletion, new map or company change can arrive in the snapshot above.
    // Recheck before a queued write is allowed to acquire the native slot.
    UpdateNativeVehicleServiceSelection();

    if (bNativeBridgeCandidatesNeedsDispatch && !bNativeBridgeCandidatesInFlight &&
        PendingNativeActions.IsEmpty() && !NativeOpenTTDClient->HasOutstandingRequest())
    {
        if (FPlatformTime::Seconds() - NativeBridgeCandidatesStartedSeconds > 8.0)
        {
            NativeBridgeCandidatesResult = {};
            NativeBridgeCandidatesResult.bTimedOut = true;
            NativeBridgeCandidatesResult.ExpectedMapGeneration = NativeBridgeCandidatesDesired.MapGeneration;
            NativeBridgeCandidatesResult.ErrorMessage = TEXT("OpenTTD stayed busy before bridge choices could be checked. Retry the drag.");
            NativeBridgeCandidatesSubmitted = NativeBridgeCandidatesDesired;
            bNativeBridgeCandidatesNeedsDispatch = false;
            bNativeBridgeCandidatesResultReady = true;
        }
        else if (NativeOpenTTDClient->RequestBridgeCandidates(NativeBridgeCandidatesDesired.StartX,
            NativeBridgeCandidatesDesired.StartY, NativeBridgeCandidatesDesired.EndX,
            NativeBridgeCandidatesDesired.EndY, NativeBridgeCandidatesDesired.bRoad,
            NativeBridgeCandidatesDesired.TransportType, NativeBridgeCandidatesDesired.MapGeneration))
        {
            NativeBridgeCandidatesSubmitted = NativeBridgeCandidatesDesired;
            bNativeBridgeCandidatesNeedsDispatch = false;
            bNativeBridgeCandidatesInFlight = true;
        }
    }
    if (DispatchPendingNativeAction(DeltaTime)) return;

    const auto& SelectedService = NativeVehicleService.Selected.Target;
    if (SelectedService.IsValid() && !NativeVehicleService.Busy() &&
        !NativeOpenTTDClient->HasOutstandingRequest() && FPlatformTime::Seconds() >= NativeVehicleService.RefreshAt &&
        VehicleServiceTarget(SelectedService.VehicleId) == SelectedService &&
        NativeOpenTTDClient->RequestVehicleService(SelectedService))
    {
        NativeVehicleService.QuerySequence = NativeOpenTTDClient->GetOutstandingSequence();
        return;
    }

    NativeRequestIntervalSeconds += DeltaTime;

    if (bNativeOpenTTDViewActive && !IsNativeMainMenu() && NativeMapGeneration != 0 &&
        LatestNativeMapSignRevision != 0 && LatestNativeMapSignRevision != NativeMapSignRevision &&
        NativeOpenTTDClient->RequestMapSignPage(NativeMapSignCursor, NativeMapSignReadRevision, NativeMapGeneration))
    {
        return;
    }

    if (bNativeAuthorityOverviewRefreshPending && bNativeOpenTTDViewActive && NativeMapWidth > 0 && NativeMapHeight > 0 &&
        NativeRequestIntervalSeconds >= 0.1f && !NativeOpenTTDClient->HasOutstandingRequest())
    {
        if (RequestNativeMapOverview())
        {
            NativeRequestIntervalSeconds = 0.0f;
            return;
        }
    }

    bool bVisibleServerPageRefreshing = false;
    for (const auto& Server : NativeOpenTTDSnapshot.MultiplayerServers)
        if ((Server.flags & Ttd3dBridge::MULTIPLAYER_SERVER_FLAG_REFRESHING) != 0)
        {
            bVisibleServerPageRefreshing = true;
            break;
        }
    if (NativeOpenTTDSnapshot.MultiplayerServerSearchState ==
        static_cast<uint32>(Ttd3dBridge::MultiplayerServerSearchState::Searching) || bVisibleServerPageRefreshing)
    {
        if (NativeMultiplayerServerPollSeconds < 0.0f) NativeMultiplayerServerPollSeconds = 0.5f;
        NativeMultiplayerServerPollSeconds -= DeltaTime;
        if (NativeMultiplayerServerPollSeconds <= 0.0f && !NativeOpenTTDClient->HasOutstandingRequest())
        {
            if (RequestNativeMultiplayerServerPage(NativeOpenTTDSnapshot.MultiplayerServerOffset))
            {
                NativeMultiplayerServerPollSeconds = 1.0f;
                NativeRequestIntervalSeconds = 0.0f;
                return;
            }
            NativeMultiplayerServerPollSeconds = 0.25f;
        }
    }

    const bool bFastFleetMotion = bNativeOpenTTDViewActive && !IsNativeMainMenu() &&
        !NativeOpenTTDSnapshot.bPaused && bHasNativeFleetSnapshot && !NativeOpenTTDSnapshot.Vehicles.IsEmpty();
    const float MinPollFloor = bFastFleetMotion ? 0.05f : 0.10f;
    if (NativeOpenTTDClient->HasOutstandingRequest() || NativeRequestIntervalSeconds < MinPollFloor) return;

    int32 CameraTileX = 0;
    int32 CameraTileY = 0;
    if (const ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
    {
        if (const APawn* Pawn = PC->GetPawn())
        {
            const float TileSize = TrainController.Config().tile_size_cm;
            CameraTileX = FMath::Max(0, FMath::FloorToInt(Pawn->GetActorLocation().X / TileSize));
            CameraTileY = FMath::Max(0, FMath::FloorToInt(Pawn->GetActorLocation().Y / TileSize));
        }
    }

    const uint32 Width = FMath::Min(Ttd3dBridge::MAX_REGION_SIDE, NativeMapWidth);
    const uint32 Height = FMath::Min(Ttd3dBridge::MAX_REGION_SIDE, NativeMapHeight);
    int32 RegionX = (CameraTileX / static_cast<int32>(Ttd3dBridge::MAX_REGION_SIDE)) * Ttd3dBridge::MAX_REGION_SIDE;
    int32 RegionY = (CameraTileY / static_cast<int32>(Ttd3dBridge::MAX_REGION_SIDE)) * Ttd3dBridge::MAX_REGION_SIDE;
    RegionX = FMath::Clamp(RegionX, 0, static_cast<int32>(NativeMapWidth - Width));
    RegionY = FMath::Clamp(RegionY, 0, static_cast<int32>(NativeMapHeight - Height));
    const int32 FocusX = RegionX / static_cast<int32>(Ttd3dBridge::MAX_REGION_SIDE);
    const int32 FocusY = RegionY / static_cast<int32>(Ttd3dBridge::MAX_REGION_SIDE);

    const int32 Side = static_cast<int32>(Ttd3dBridge::MAX_REGION_SIDE);
    const auto Next = NativeRegionPacing.Next(FocusX, FocusY,
        FMath::DivideAndRoundUp(static_cast<int32>(NativeMapWidth), Side),
        FMath::DivideAndRoundUp(static_cast<int32>(NativeMapHeight), Side),
        [this](int32 X, int32 Y)
        {
            const FIntPoint Key(X, Y);
            return NativeChunkCache.Contains(Key) && !NativeDirtyChunks.Contains(Key);
        });
    // When vehicles are moving in an active unpaused world, poll FleetSnapshot steadily at 20 Hz (0.05s)
    // and only run a background RegionSnapshot every 50th cycle (~2.5s) unless chunks are actually dirty.
    // This eliminates the periodic 0.6s freeze/lurch across ALL 5 vehicle types (trains, road, trams, ships, aircraft).
    const bool bFastFleetCycle = bFastFleetMotion && !Next.refill && NativeDirtyChunks.IsEmpty();
    const bool bFastFleetCandidate = bFastFleetCycle && ((NativeFastFleetPollCounter % 50) != 49);
    const float PollInterval = bFastFleetCycle
        ? 0.05f
        : NativeRegionPacing.IntervalSeconds(
            bNativeOpenTTDViewActive && !IsNativeMainMenu(),
            NativeOpenTTDSnapshot.MapOverview.Num() == Ttd3dBridge::MAP_OVERVIEW_CELLS,
            bHasNativeFleetSnapshot, Next.refill);
    if (NativeRequestIntervalSeconds < PollInterval) return;

    if (PendingNativeFileListType >= 0)
    {
        if (NativeOpenTTDClient->RequestSavegameList(static_cast<uint8>(PendingNativeFileListType), PendingNativeFileListOffset))
            PendingNativeFileListType = -1;
        else
            SetToast(TEXT("Waiting for OpenTTD to finish the current request before refreshing files."));
        NativeRequestIntervalSeconds = 0.0f;
        return;
    }

    if (const ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr);
        PC && (PC->bShowNativeEntityDirectory || PC->OpenStationId >= 0) &&
        !IsNativeEntityDirectoryComplete() && !bNativeEntityDirectoryRequestPending)
    {
        if (NativeEntityDirectory.IsEmpty()) NativeEntityDirectoryTotalCount = 0;
        bNativeEntityDirectoryRequestPending = NativeOpenTTDClient->RequestEntityDirectory(0,
            static_cast<uint32>(NativeEntityDirectory.Num()), Ttd3dBridge::MAX_REGION_ENTITIES);
        NativeRequestIntervalSeconds = 0.0f;
        return;
    }

    if (const ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
    {
        const int32 ActiveVehicleId = PC->OpenTrainId >= 0 ? PC->OpenTrainId :
            (PC->OpenRoadVehId >= 0 ? PC->OpenRoadVehId : (PC->OpenShipId >= 0 ? PC->OpenShipId : PC->OpenAircraftId));
        if (ActiveVehicleId >= 0 && static_cast<uint32>(ActiveVehicleId) != NativeRefitOptionsRequestedVehicleId)
        {
            NativeRefitOptions.Reset();
            NativeRefitOptionsVehicleId = UINT32_MAX;
            if (NativeOpenTTDClient->RequestRefitOptions(static_cast<uint32>(ActiveVehicleId)))
            {
                NativeRefitOptionsRequestedVehicleId = static_cast<uint32>(ActiveVehicleId);
                NativeRequestIntervalSeconds = 0.0f;
                return;
            }
        }
        if (ActiveVehicleId < 0) NativeRefitOptionsRequestedVehicleId = UINT32_MAX;
    }

    if (const ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr);
        PC && PC->bShowNativeMapWindow && NativeOpenTTDSnapshot.MapOverview.IsEmpty())
    {
        if (RequestNativeMapOverview())
        {
            NativeRequestIntervalSeconds = 0.0f;
            return;
        }
    }

    if (NativeMapWidth == 0 || NativeMapHeight == 0)
    {
        NativeOpenTTDClient->RequestRuntimeState();
        NativeRequestIntervalSeconds = 0.0f;
        return;
    }

    if (!bNativeInitialOverviewRequested && NativeOpenTTDSnapshot.MapOverview.IsEmpty())
    {
        const bool bOverviewRequestSubmitted = RequestNativeMapOverview();
        if (!bNativeInitialOverviewAttemptLogged)
        {
            UE_LOG(LogTemp, Display,
                TEXT("TTD3D startup overview request: submitted=%d connected=%d dimensions=%ux%u outstanding=%d"),
                bOverviewRequestSubmitted, NativeOpenTTDClient->IsConnected(), NativeMapWidth, NativeMapHeight,
                NativeOpenTTDClient->HasOutstandingRequest());
            bNativeInitialOverviewAttemptLogged = true;
        }
        if (bOverviewRequestSubmitted)
        {
            bNativeInitialOverviewRequested = true;
            bNativeOverviewReframePending = true;
            NativeRequestIntervalSeconds = 0.0f;
            UE_LOG(LogTemp, Display, TEXT("TTD3D requested native map overview for startup framing."));
            return;
        }
    }

    NativeFocusChunkX = FocusX;
    NativeFocusChunkY = FocusY;
    if (bFastFleetCandidate || Next.fleet)
    {
        if (NativeOpenTTDClient->RequestFleetSnapshot())
        {
            if (bFastFleetCandidate) ++NativeFastFleetPollCounter;
            else NativeRegionPacing.FleetSubmitted();
            NativeRequestIntervalSeconds = 0.0f;
        }
        return;
    }
    if (bFastFleetCycle)
    {
        ++NativeFastFleetPollCounter;
    }

    const int32 OriginX = Next.x * Side;
    const int32 OriginY = Next.y * Side;
    RequestNativeOpenTTDRegion(OriginX, OriginY,
        FMath::Min(Width, NativeMapWidth - static_cast<uint32>(OriginX)),
        FMath::Min(Height, NativeMapHeight - static_cast<uint32>(OriginY)));
}

bool ATtdGameWorldActor::TryLaunchNativeOpenTTD()
{
    FString Executable = NativeOpenTTDExecutablePath.TrimStartAndEnd();
    bool bExplicitExecutable = !Executable.IsEmpty();
    if (Executable.IsEmpty()) Executable = FPlatformMisc::GetEnvironmentVariable(TEXT("TTD3D_OPENTTD_EXE"));
    bExplicitExecutable |= !Executable.IsEmpty();
    if (Executable.IsEmpty())
    {
        // Packaged builds carry their matching native simulation beside the
        // Unreal project directory. Keep this first so a developer's stale
        // source-tree build cannot override the runtime shipped with the app.
        const FString PackagedOpenTTD = FPaths::ConvertRelativePathToFull(FPaths::Combine(
            FPaths::ProjectDir(), TEXT("../OpenTTD/openttd.exe")));
        const FString SideBySideBuild = FPaths::ConvertRelativePathToFull(FPaths::Combine(
            FPaths::ProjectDir(), TEXT("../build/openttd-runtime/Release/openttd.exe")));
        const FString OriginalBuild = FPaths::ConvertRelativePathToFull(FPaths::Combine(
            FPaths::ProjectDir(), TEXT("../build/openttd-windowed/Release/openttd.exe")));
        // Prefer only a build with the ABI marker expected by this client. The
        // original executable may still be held open at an older bridge version.
        if (HasExpectedOpenTTDBridgeMarker(PackagedOpenTTD)) Executable = PackagedOpenTTD;
        else if (HasExpectedOpenTTDBridgeMarker(SideBySideBuild)) Executable = SideBySideBuild;
        else if (HasExpectedOpenTTDBridgeMarker(OriginalBuild)) Executable = OriginalBuild;
        else
        {
            UE_LOG(LogTemp, Error, TEXT("No OpenTTD executable with bridge protocol %u was found beside the package or in workspace builds."),
                Ttd3dBridge::VERSION);
            SetNativeConnectionToast(FString::Printf(TEXT("No OpenTTD build matching bridge protocol %u was found."), Ttd3dBridge::VERSION));
            return false;
        }
    }
    FPaths::NormalizeFilename(Executable);
    if (!FPaths::FileExists(Executable))
    {
        SetNativeConnectionToast(FString::Printf(
            TEXT("Bridge-enabled OpenTTD was not found. Set the OpenTTD executable in the actor or TTD3D_OPENTTD_EXE (%s)."),
            *Executable));
        return false;
    }
    if (!HasExpectedOpenTTDBridgeMarker(Executable))
    {
        UE_LOG(LogTemp, Error, TEXT("OpenTTD bridge executable mismatch: expected protocol marker '%s' in %s."),
            UTF8_TO_TCHAR(Ttd3dBridge::SHARED_MEMORY_NAME), *Executable);
        SetNativeConnectionToast(TEXT("The selected OpenTTD executable uses a different bridge version. Choose a matching build."));
        return false;
    }

    const FString WorkingDirectory = FPaths::GetPath(Executable);
    NativeOpenTTDProcessHandle = FPlatformProcess::CreateProc(
        *Executable, TEXT("-x"), true, true, true, &NativeOpenTTDProcessId, 0, *WorkingDirectory, nullptr);
    if (!NativeOpenTTDProcessHandle.IsValid())
    {
        SetNativeConnectionToast(FString::Printf(TEXT("Could not start bridge-enabled OpenTTD at %s."), *Executable));
        return false;
    }
    SetNativeConnectionToast(TEXT("Starting a native OpenTTD game for the 3D view…"));
    return true;
}

bool ATtdGameWorldActor::RequestNativeOpenTTDRegion(int32 X, int32 Y, uint32 Width, uint32 Height)
{
    if (!NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected()) return false;
    if (!NativeOpenTTDClient->RequestRegion(X, Y, Width, Height, NativeTownCatchmentTownId)) return false;
    NativeRegionPacing.RegionSubmitted();
    NativeRegionX = X;
    NativeRegionY = Y;
    NativeRegionWidth = Width;
    NativeRegionHeight = Height;
    NativeRequestIntervalSeconds = 0.0f;
    return true;
}

bool ATtdGameWorldActor::RequestNativeMapOverview()
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected()) return false;
    if (!NativeOpenTTDClient->RequestMapOverview(NativeTownAuthorityZoneTownId)) return false;
    bNativeMapOverviewRequestTracked = true;
    NativeMapOverviewRequestedTownId = NativeTownAuthorityZoneTownId;
    NativeMapOverviewRequestedGeneration = NativeMapGeneration;
    NativeMapOverviewRequestedWidth = NativeMapWidth;
    NativeMapOverviewRequestedHeight = NativeMapHeight;
    return true;
}

bool ATtdGameWorldActor::RequestNativeEntityDirectory()
{
    if (!NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() || bNativeEntityDirectoryRequestPending) return false;
    if (!NativeOpenTTDClient->RequestEntityDirectory(0, 0, Ttd3dBridge::MAX_REGION_ENTITIES)) return false;
    NativeEntityDirectory.Reset();
    NativeEntityDirectoryTotalCount = 0;
    bNativeEntityDirectoryLoaded = false;
    ++NativeEntityDirectoryRevision;
    bNativeEntityDirectoryRequestPending = true;
    NativeEntityDirectoryPendingSeconds = 0.0f;
    return true;
}

void ATtdGameWorldActor::SetNativeOpenTTDViewActive()
{
    bNativeOpenTTDViewActive = true;
    bShowFloatingSigns = false;
    if (NativeMapWidth > 0 && NativeMapHeight > 0) ReframeNativeOpenTTDCamera();
    if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
    {
        PC->SetNativeOpenTTDViewportMode(true);
    }
    SetToast(TEXT("Connected to native OpenTTD: rail pieces 1-6; B builds road and V changes its axis."));
}

void ATtdGameWorldActor::ReframeNativeOpenTTDCamera()
{
    const float TileSize = TrainController.Config().tile_size_cm;
    if (ATtdCameraPawn* Cam = Cast<ATtdCameraPawn>(GetWorld() && GetWorld()->GetFirstPlayerController()
        ? GetWorld()->GetFirstPlayerController()->GetPawn() : nullptr))
    {
        Cam->SetMapBounds(NativeMapWidth * TileSize, NativeMapHeight * TileSize);
        const std::span<const Ttd3dBridge::NativeEntityRecord> Entities(
            NativeOpenTTDSnapshot.Entities.GetData(), static_cast<size_t>(NativeOpenTTDSnapshot.Entities.Num()));
        const std::span<const Ttd3dBridge::TileRecord> Tiles(
            NativeOpenTTDSnapshot.Tiles.GetData(), static_cast<size_t>(NativeOpenTTDSnapshot.Tiles.Num()));
        const ttd3d::presentation::NativeStartupFrame StartupFrame =
            ttd3d::presentation::SelectNativeStartupFrame(Entities, Tiles, NativeMapWidth, NativeMapHeight);
        if (StartupFrame.valid)
        {
            const float HeightStep = TrainController.Config().height_step_cm;
            float OverviewZ = 0.0f;
            if (NativeOpenTTDSnapshot.MapOverview.Num() == Ttd3dBridge::MAP_OVERVIEW_CELLS)
            {
                const int32 OverviewX = FMath::Clamp(FMath::FloorToInt(StartupFrame.focus_x * Ttd3dBridge::MAP_OVERVIEW_SIDE / NativeMapWidth),
                    0, static_cast<int32>(Ttd3dBridge::MAP_OVERVIEW_SIDE - 1));
                const int32 OverviewY = FMath::Clamp(FMath::FloorToInt(StartupFrame.focus_y * Ttd3dBridge::MAP_OVERVIEW_SIDE / NativeMapHeight),
                    0, static_cast<int32>(Ttd3dBridge::MAP_OVERVIEW_SIDE - 1));
                const auto& Overview = NativeOpenTTDSnapshot.MapOverview[
                    OverviewY * static_cast<int32>(Ttd3dBridge::MAP_OVERVIEW_SIDE) + OverviewX];
                OverviewZ = Overview.elevation_quarters * 0.25f * HeightStep;
            }
            const double MinZ = StartupFrame.bounds.has_elevation
                ? StartupFrame.bounds.min_z_quarters * 0.25 * HeightStep : OverviewZ;
            const double MaxTerrainZ = StartupFrame.bounds.has_elevation
                ? StartupFrame.bounds.max_z_quarters * 0.25 * HeightStep : OverviewZ;
            const double MinWorldZ = FMath::Min(MinZ, static_cast<double>(OverviewZ));
            const double MaxWorldZ = FMath::Max(MaxTerrainZ, static_cast<double>(OverviewZ)) + 1200.0;
            const FVector MinBounds(StartupFrame.bounds.min_x * TileSize,
                StartupFrame.bounds.min_y * TileSize, MinWorldZ);
            const FVector MaxBounds(StartupFrame.bounds.max_x * TileSize,
                StartupFrame.bounds.max_y * TileSize, MaxWorldZ);
            UE_LOG(LogTemp, Display,
                TEXT("TTD3D native startup frame: town=%u score=%llu tile=(%.1f,%.1f) tiles=(%.1f,%.1f)-(%.1f,%.1f)"),
                StartupFrame.town_id, StartupFrame.town_score, StartupFrame.focus_x, StartupFrame.focus_y,
                StartupFrame.bounds.min_x, StartupFrame.bounds.min_y,
                StartupFrame.bounds.max_x, StartupFrame.bounds.max_y);
            Cam->FrameNativeWorldBounds(MinBounds, MaxBounds);
            return;
        }
        if (NativeOpenTTDSnapshot.MapOverview.Num() == Ttd3dBridge::MAP_OVERVIEW_CELLS)
        {
            constexpr uint16 HouseFlag = 1u << 3;
            constexpr uint16 IndustryFlag = 1u << 8;
            constexpr uint16 StationFlag = 1u << 5;
            constexpr uint16 RailFlag = 1u << 1;
            constexpr uint16 RoadFlag = 1u << 2;
            int32 BestCell = INDEX_NONE;
            int32 BestScore = TNumericLimits<int32>::Lowest();
            double BestCenterDistance = TNumericLimits<double>::Max();
            for (int32 Cell = 0; Cell < NativeOpenTTDSnapshot.MapOverview.Num(); ++Cell)
            {
                const uint16 Features = NativeOpenTTDSnapshot.MapOverview[Cell].feature_flags;
                int32 Score = 0;
                if (Features & HouseFlag) Score += 1000;
                if (Features & IndustryFlag) Score += 180;
                if (Features & StationFlag) Score += 100;
                if (Features & RailFlag) Score += 45;
                if (Features & RoadFlag) Score += 25;
                if (Score == 0) continue;

                const int32 CellX = Cell % static_cast<int32>(Ttd3dBridge::MAP_OVERVIEW_SIDE);
                const int32 CellY = Cell / static_cast<int32>(Ttd3dBridge::MAP_OVERVIEW_SIDE);
                const double CenterX = (static_cast<double>(CellX) + 0.5) * NativeMapWidth /
                    Ttd3dBridge::MAP_OVERVIEW_SIDE;
                const double CenterY = (static_cast<double>(CellY) + 0.5) * NativeMapHeight /
                    Ttd3dBridge::MAP_OVERVIEW_SIDE;
                const double CenterDistance = FMath::Square(CenterX - NativeMapWidth * 0.5) +
                    FMath::Square(CenterY - NativeMapHeight * 0.5);
                if (Score > BestScore || (Score == BestScore && CenterDistance < BestCenterDistance))
                {
                    BestCell = Cell;
                    BestScore = Score;
                    BestCenterDistance = CenterDistance;
                }
            }

            if (BestCell != INDEX_NONE)
            {
                const int32 CellX = BestCell % static_cast<int32>(Ttd3dBridge::MAP_OVERVIEW_SIDE);
                const int32 CellY = BestCell / static_cast<int32>(Ttd3dBridge::MAP_OVERVIEW_SIDE);
                const auto& Overview = NativeOpenTTDSnapshot.MapOverview[BestCell];
                const float TargetX = (static_cast<float>(CellX) + 0.5f) * NativeMapWidth /
                    Ttd3dBridge::MAP_OVERVIEW_SIDE;
                const float TargetY = (static_cast<float>(CellY) + 0.5f) * NativeMapHeight /
                    Ttd3dBridge::MAP_OVERVIEW_SIDE;
                const float TargetZ = Overview.elevation_quarters * 0.25f * TrainController.Config().height_step_cm;
                const float CellWidth = static_cast<float>(NativeMapWidth) / Ttd3dBridge::MAP_OVERVIEW_SIDE;
                const float CellHeight = static_cast<float>(NativeMapHeight) / Ttd3dBridge::MAP_OVERVIEW_SIDE;
                const FVector MinBounds(
                    FMath::Max(0.0f, (CellX * CellWidth - CellWidth * 0.5f) * TileSize),
                    FMath::Max(0.0f, (CellY * CellHeight - CellHeight * 0.5f) * TileSize), TargetZ - 100.0f);
                const FVector MaxBounds(
                    FMath::Min(static_cast<float>(NativeMapWidth), (CellX + 1.5f) * CellWidth) * TileSize,
                    FMath::Min(static_cast<float>(NativeMapHeight), (CellY + 1.5f) * CellHeight) * TileSize, TargetZ + 1200.0f);
                UE_LOG(LogTemp, Display,
                    TEXT("TTD3D native overview start focus: cell=(%d,%d) features=0x%04x tile=(%.1f,%.1f) score=%d"),
                    CellX, CellY, Overview.feature_flags, TargetX, TargetY, BestScore);
                Cam->FrameNativeWorldBounds(MinBounds, MaxBounds);
                return;
            }

            // Keep the startup view deterministic even when this bridge/client
            // combination reports no overview feature bits (for example, an
            // otherwise empty generated map). The center is always in-bounds.
            const int32 CenterCell = static_cast<int32>(Ttd3dBridge::MAP_OVERVIEW_SIDE / 2) *
                static_cast<int32>(Ttd3dBridge::MAP_OVERVIEW_SIDE) +
                static_cast<int32>(Ttd3dBridge::MAP_OVERVIEW_SIDE / 2);
            const auto& Overview = NativeOpenTTDSnapshot.MapOverview[CenterCell];
            const float TargetX = (static_cast<float>(Ttd3dBridge::MAP_OVERVIEW_SIDE / 2) + 0.5f) * NativeMapWidth /
                Ttd3dBridge::MAP_OVERVIEW_SIDE;
            const float TargetY = (static_cast<float>(Ttd3dBridge::MAP_OVERVIEW_SIDE / 2) + 0.5f) * NativeMapHeight /
                Ttd3dBridge::MAP_OVERVIEW_SIDE;
            const float TargetZ = Overview.elevation_quarters * 0.25f * TrainController.Config().height_step_cm;
            const float CellWidth = static_cast<float>(NativeMapWidth) / Ttd3dBridge::MAP_OVERVIEW_SIDE;
            const float CellHeight = static_cast<float>(NativeMapHeight) / Ttd3dBridge::MAP_OVERVIEW_SIDE;
            const FVector MinBounds(
                FMath::Max(0.0f, (Ttd3dBridge::MAP_OVERVIEW_SIDE / 2.0f - 0.5f) * CellWidth * TileSize),
                FMath::Max(0.0f, (Ttd3dBridge::MAP_OVERVIEW_SIDE / 2.0f - 0.5f) * CellHeight * TileSize), TargetZ - 100.0f);
            const FVector MaxBounds(
                FMath::Min(static_cast<float>(NativeMapWidth), (Ttd3dBridge::MAP_OVERVIEW_SIDE / 2.0f + 1.5f) * CellWidth) * TileSize,
                FMath::Min(static_cast<float>(NativeMapHeight), (Ttd3dBridge::MAP_OVERVIEW_SIDE / 2.0f + 1.5f) * CellHeight) * TileSize,
                TargetZ + 1200.0f);
            UE_LOG(LogTemp, Warning,
                TEXT("TTD3D native overview contains no scored features; framing center cell (%d,%d)."),
                Ttd3dBridge::MAP_OVERVIEW_SIDE / 2, Ttd3dBridge::MAP_OVERVIEW_SIDE / 2);
            Cam->FrameNativeWorldBounds(MinBounds, MaxBounds);
            return;
        }

        const float RegionCenterX = NativeRegionWidth > 0
            ? static_cast<float>(NativeRegionX) + NativeRegionWidth * 0.5f : NativeMapWidth * 0.5f;
        const float RegionCenterY = NativeRegionHeight > 0
            ? static_cast<float>(NativeRegionY) + NativeRegionHeight * 0.5f : NativeMapHeight * 0.5f;
        double MinX = FMath::Max(0.0f, RegionCenterX - 24.0f);
        double MinY = FMath::Max(0.0f, RegionCenterY - 24.0f);
        double MaxX = FMath::Min(static_cast<double>(NativeMapWidth), RegionCenterX + 24.0f);
        double MaxY = FMath::Min(static_cast<double>(NativeMapHeight), RegionCenterY + 24.0f);
        double MinZ = TNumericLimits<double>::Max();
        double MaxZ = TNumericLimits<double>::Lowest();
        bool bHasTerrain = false;
        for (const Ttd3dBridge::TileRecord& Tile : NativeOpenTTDSnapshot.Tiles)
        {
            if (Tile.x >= NativeMapWidth || Tile.y >= NativeMapHeight) continue;
            MinX = FMath::Min(MinX, static_cast<double>(Tile.x));
            MinY = FMath::Min(MinY, static_cast<double>(Tile.y));
            MaxX = FMath::Max(MaxX, static_cast<double>(Tile.x) + 1.0);
            MaxY = FMath::Max(MaxY, static_cast<double>(Tile.y) + 1.0);
            MinZ = FMath::Min(MinZ, static_cast<double>(FMath::Min(FMath::Min(Tile.corner_north_height,
                Tile.corner_east_height), FMath::Min(Tile.corner_south_height, Tile.corner_west_height))) *
                TrainController.Config().height_step_cm);
            MaxZ = FMath::Max(MaxZ, static_cast<double>(FMath::Max(FMath::Max(Tile.corner_north_height,
                Tile.corner_east_height), FMath::Max(Tile.corner_south_height, Tile.corner_west_height))) *
                TrainController.Config().height_step_cm);
            bHasTerrain = true;
        }
        if (!bHasTerrain)
        {
            MinZ = 0.0;
            MaxZ = 0.0;
        }
        Cam->FrameNativeWorldBounds(FVector(MinX * TileSize, MinY * TileSize, MinZ),
            FVector(MaxX * TileSize, MaxY * TileSize, MaxZ + 1200.0));
    }
}

uint8 ATtdGameWorldActor::GetNativeRailTypeForBuild(uint8 PreferredType) const
{
    const auto& RailTypes = NativeOpenTTDSnapshot.RailTypes;
    if (const auto* Preferred = RailTypes.FindByPredicate([PreferredType](const auto& Entry)
        { return Entry.type == PreferredType && (Entry.flags & 0x02) != 0; }))
        return Preferred->type;
    if (const auto* Available = RailTypes.FindByPredicate([](const auto& Entry) { return (Entry.flags & 0x02) != 0; }))
        return Available->type;
    return PreferredType;
}

uint8 ATtdGameWorldActor::GetNativeRoadTypeForBuild(uint8 PreferredType) const
{
    const auto& Types = NativeOpenTTDSnapshot.RoadTypes;
    if (const auto* Preferred = Types.FindByPredicate([PreferredType](const auto& Entry)
        { return Entry.type == PreferredType && (Entry.flags & 0x02) != 0; })) return Preferred->type;
    if (const auto* Available = Types.FindByPredicate([](const auto& Entry) { return (Entry.flags & 0x02) != 0; })) return Available->type;
    return 0;
}

bool ATtdGameWorldActor::RequestNativeRail(ttd3d::sim::TileCoord Tile, uint8 Track, bool bRemoveMode, uint8 RailType, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient)
    {
        return false;
    }
    RailType = GetNativeRailTypeForBuild(RailType);
    const bool bSubmitted = PendingNativeActions.IsEmpty() && (bRemoveMode
        ? NativeOpenTTDClient->RequestRemoveSingleRail(Tile.x, Tile.y, Track, bQuoteOnly)
        : NativeOpenTTDClient->RequestBuildSingleRail(Tile.x, Tile.y, Track, RailType, bQuoteOnly));
    if (!bSubmitted)
    {
        if (QueueNativeAction(
                [this, Tile, Track, bRemoveMode, RailType, bQuoteOnly]()
                {
                    return NativeOpenTTDClient && (bRemoveMode
                        ? NativeOpenTTDClient->RequestRemoveSingleRail(Tile.x, Tile.y, Track, bQuoteOnly)
                        : NativeOpenTTDClient->RequestBuildSingleRail(Tile.x, Tile.y, Track, RailType, bQuoteOnly));
                },
                bQuoteOnly ? TEXT("Sent native rail quote request.") : bRemoveMode ? TEXT("Sent native rail removal request.") : TEXT("Sent native rail construction request."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try the rail action again shortly."));
    }
    else
    {
        SetToast(bQuoteOnly ? TEXT("Sent native rail quote request…") : bRemoveMode ? TEXT("Sent native rail removal request…") : TEXT("Sent native rail construction request…"));
    }
    return bSubmitted;
}

bool ATtdGameWorldActor::RequestNativeTown(ttd3d::sim::TileCoord Tile)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || NativeOpenTTDSnapshot.bCompanyValid ||
        Tile.x < 0 || Tile.y < 0 || static_cast<uint32>(Tile.x) >= NativeOpenTTDSnapshot.MapWidth ||
        static_cast<uint32>(Tile.y) >= NativeOpenTTDSnapshot.MapHeight)
        return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestFoundTown(Tile.x, Tile.y))
    {
        if (QueueNativeAction([this, Tile]()
            {
                return NativeOpenTTDClient && !NativeOpenTTDSnapshot.bCompanyValid &&
                    NativeOpenTTDClient->RequestFoundTown(Tile.x, Tile.y);
            }, TEXT("Queued native town placement."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try the town action again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native town placement request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeEditorIndustry(ttd3d::sim::TileCoord Tile, uint8 IndustryType, uint8 Layout)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || NativeOpenTTDSnapshot.bCompanyValid ||
        NativeOpenTTDSnapshot.NativeGameMode != 2 || Tile.x < 0 || Tile.y < 0 ||
        static_cast<uint32>(Tile.x) >= NativeOpenTTDSnapshot.MapWidth || static_cast<uint32>(Tile.y) >= NativeOpenTTDSnapshot.MapHeight)
        return false;
    const auto CanSubmit = [this, Tile, IndustryType, Layout]()
    {
        return NativeOpenTTDClient && NativeOpenTTDSnapshot.NativeGameMode == 2 &&
            NativeOpenTTDClient->RequestBuildEditorIndustry(Tile.x, Tile.y, IndustryType, Layout);
    };
    if (!PendingNativeActions.IsEmpty() || !CanSubmit())
    {
        if (QueueNativeAction(CanSubmit, TEXT("Queued native industry placement."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try industry placement again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native industry placement request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeEditorObject(ttd3d::sim::TileCoord Tile, uint16 ObjectType, uint8 View)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || NativeOpenTTDSnapshot.NativeGameMode != 2 ||
        Tile.x < 0 || Tile.y < 0 || static_cast<uint32>(Tile.x) >= NativeOpenTTDSnapshot.MapWidth ||
        static_cast<uint32>(Tile.y) >= NativeOpenTTDSnapshot.MapHeight)
        return false;
    const auto CanSubmit = [this, Tile, ObjectType, View]()
    {
        return NativeOpenTTDClient && NativeOpenTTDSnapshot.NativeGameMode == 2 &&
            NativeOpenTTDClient->RequestBuildEditorObject(Tile.x, Tile.y, ObjectType, View);
    };
    if (!PendingNativeActions.IsEmpty() || !CanSubmit())
    {
        if (QueueNativeAction(CanSubmit, TEXT("Queued native object placement."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try object placement again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native Scenario Editor object placement request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeRailDepot(ttd3d::sim::TileCoord Tile, uint8 Direction, uint8 RailType, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    RailType = GetNativeRailTypeForBuild(RailType);
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestBuildRailDepot(Tile.x, Tile.y, Direction, RailType, bQuoteOnly))
    {
        if (Direction < 4 && QueueNativeAction(
                [this, Tile, Direction, RailType, bQuoteOnly]()
                {
                    return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuildRailDepot(Tile.x, Tile.y, Direction, RailType, bQuoteOnly);
                },
                bQuoteOnly ? TEXT("Sent native train depot cost quote.") : TEXT("Sent native train depot construction request.")))
        {
            return true;
        }
        SetToast(TEXT("OpenTTD is processing another request; try the depot action again shortly."));
        return false;
    }
    SetToast(bQuoteOnly ? TEXT("Sent native train depot cost quote.") : TEXT("Sent native train depot construction request."));
    return true;
}

bool ATtdGameWorldActor::QueueNativeAction(TFunction<bool()>&& Submit, [[maybe_unused]] const FString& SuccessMessage,
    const FString& FailureMessage, uint32 TownRenameId, TFunction<void()> OnDiscard, bool bFastForwardState,
    bool bFastForwardRequestedState)
{
    // Never carry commands across a bridge outage. A pending action belongs to
    // the session in which it was requested and must not execute after recovery.
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() ||
        (!NativeOpenTTDClient->HasOutstandingRequest() && PendingNativeActions.IsEmpty()) ||
        PendingNativeActions.Num() >= 32)
    {
        return false;
    }
    // SuccessMessage describes submission progress only. The authoritative
    // completion/rejection toast comes from TryConsumeCommand after OpenTTD
    // has actually executed the request, so never surface it as a result here.
    PendingNativeActions.Add({MoveTemp(Submit), FailureMessage, 0.0f, TownRenameId, MoveTemp(OnDiscard),
        bFastForwardState, bFastForwardRequestedState});
    SetToast(FString::Printf(TEXT("Queued action. Waiting for OpenTTD to finish its current request (%d queued)."),
        PendingNativeActions.Num()));
    return true;
}

bool ATtdGameWorldActor::SubmitOrQueueNativeAction(TFunction<bool()>&& Submit,
    [[maybe_unused]] const FString& SuccessMessage, const FString& FailureMessage, uint32 TownRenameId,
    TFunction<void()> OnDiscard, bool bFastForwardState, bool bFastForwardRequestedState)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected()) return false;
    if (!PendingNativeActions.IsEmpty() || NativeOpenTTDClient->HasOutstandingRequest())
        return QueueNativeAction(MoveTemp(Submit), SuccessMessage, FailureMessage, TownRenameId, MoveTemp(OnDiscard),
            bFastForwardState, bFastForwardRequestedState);
    if (Submit())
    {
        if (bFastForwardState && NativeOpenTTDClient->HasOutstandingRequest())
        {
            NativeFastForwardRequestState.TrackSubmitted(NativeOpenTTDClient->GetOutstandingSequence(),
                NativeOpenTTDClient->GetConnectedServerEpoch(), bFastForwardRequestedState);
        }
        SetToast(TEXT("Request submitted to OpenTTD; waiting for its authoritative result."));
        NativeSubmissionToast = {NativeOpenTTDClient->GetOutstandingSequence(), NativeOpenTTDClient->GetConnectedServerEpoch()};
        return true;
    }
    if (NativeOpenTTDClient->HasOutstandingRequest())
        return QueueNativeAction(MoveTemp(Submit), SuccessMessage, FailureMessage, TownRenameId, MoveTemp(OnDiscard),
            bFastForwardState, bFastForwardRequestedState);
    SetToast(FailureMessage);
    return false;
}

bool ATtdGameWorldActor::DispatchPendingNativeAction(float DeltaTime)
{
    if (PendingNativeActions.IsEmpty() || !NativeOpenTTDClient) return false;

    FPendingNativeAction& Action = PendingNativeActions[0];
    const auto Discard = [this, &Action]()
    {
        const uint32 TownRenameId = Action.TownRenameId;
        TFunction<void()> OnDiscard = MoveTemp(Action.OnDiscard);
        PendingNativeActions.RemoveAt(0, 1, EAllowShrinking::No);
        if (TownRenameId != UINT32_MAX)
        {
            NativeTownRenamePendingNames.Remove(TownRenameId);
            NativeTownRenameAwaitingReadbackIds.Remove(TownRenameId);
        }
        if (OnDiscard) OnDiscard();
    };
    if (NativeOpenTTDClient->HasOutstandingRequest())
    {
        Action.WaitedSeconds += DeltaTime;
        if (Action.WaitedSeconds > 10.0f)
        {
            if (Action.bFastForwardState) NativeFastForwardRequestState.Invalidate();
            Discard();
            SetToast(TEXT("OpenTTD did not finish its current request; queued action expired."));
        }
        return true;
    }

    if (Action.Submit && Action.Submit())
    {
        const bool bFastForwardState = Action.bFastForwardState;
        const bool bFastForwardRequestedState = Action.bFastForwardRequestedState;
        if (bFastForwardState && NativeOpenTTDClient->HasOutstandingRequest())
        {
            NativeFastForwardRequestState.TrackSubmitted(NativeOpenTTDClient->GetOutstandingSequence(),
                NativeOpenTTDClient->GetConnectedServerEpoch(), bFastForwardRequestedState);
        }
        PendingNativeActions.RemoveAt(0, 1, EAllowShrinking::No);
        NativeRequestIntervalSeconds = 0.0f;
        SetToast(TEXT("Queued request submitted to OpenTTD; waiting for its authoritative result."));
        NativeSubmissionToast = {NativeOpenTTDClient->GetOutstandingSequence(), NativeOpenTTDClient->GetConnectedServerEpoch()};
        return true;
    }
    if (NativeOpenTTDClient->HasOutstandingRequest()) return true;

    const FString FailureMessage = Action.FailureMessage;
    if (Action.bFastForwardState) NativeFastForwardRequestState.Invalidate();
    Discard();
    SetToast(FailureMessage);
    return true;
}

void ATtdGameWorldActor::InvalidateNativeOpenTTDSession(const FString& Reason)
{
    ResetNativeMapSigns();
    bool bQuitRequestCancelled = false;
    if (bNativeQuitRequestPending && !bNativeQuitRequestAccepted)
    {
        bNativeQuitRequestPending = false;
        bNativeQuitRequestAccepted = false;
        NativeQuitRequestEpoch = 0;
        NativeQuitFailure = TEXT("The OpenTTD connection ended before confirming the quit request.");
        bQuitRequestCancelled = true;
    }
    bNativeRuntimeStateSeen = false;
    bNativeGenerationToastPending = false;
    PendingNewGameSessionEpoch = 0;
    NativeFastForwardTabHold.Cancel();
    TArray<FPendingNativeAction> Cancelled = MoveTemp(PendingNativeActions);
    const int32 CancelledActions = Cancelled.Num();
    for (FPendingNativeAction& Action : Cancelled)
        if (Action.OnDiscard) Action.OnDiscard();
    NativeFastForwardRequestState.Invalidate();
    NativeFastForwardReleaseFence.Reset();
    NativeTownRenamePendingNames.Reset();
    NativeTownRenameAwaitingReadbackIds.Reset();
    NativeVehicleService = {};
    NativeScenarioPreview = {};
    NativeScenarioPreviewPath.Reset();
    bNativeScenarioPreviewPending = false;
    NativeBridgeCandidatesDesired = {};
    NativeBridgeCandidatesSubmitted = {};
    bNativeBridgeCandidatesInFlight = false;
    bNativeBridgeCandidatesNeedsDispatch = false;
    bNativeBridgeCandidatesResultReady = false;
    NativeBridgeCandidatesResult = {};
    NativeClientNameFeedback.Reset();
    bNativeClientNameFeedbackSucceeded = false;
    NativeClientNameFeedbackSequence = 0;
    PendingNativeSavegameName.Reset();
    PendingNativeSavegameDirectory.Reset();
    PendingOverwriteSavegameName.Reset();
    PendingOverwriteSavegameDirectory.Reset();
    PendingNativeSavegameFileType = UINT8_MAX;
    PendingOverwriteSavegameFileType = UINT8_MAX;
    PendingNativeFileListType = -1;
    PendingNativeFileListOffset = 0;
    NativeSavegames.Reset();
    NativeScenarios.Reset();
    NativeHeightmaps.Reset();
    for (uint32& Offset : NativeFileOffsets) Offset = 0;
    for (uint32& Count : NativeFileTotalCounts) Count = 0;
    for (FString& Directory : NativeFileDirectories) Directory.Reset();
    NativeRefitOptions.Reset();
    NativeRefitOptionsVehicleId = UINT32_MAX;
    NativeRefitOptionsRequestedVehicleId = UINT32_MAX;
    NativeAutoReplaceCandidates.Reset();
    NativeAutoReplaceCandidatesSourceName.Reset();
    NativeAutoReplaceCandidatesFromEngine = UINT16_MAX;
    NativeAutoReplaceCandidatesRequestedFromEngine = UINT16_MAX;
    bNativeAutoReplaceCandidatesPending = false;
    bNativeAutoReplaceCandidatesTruncated = false;
    NativeObjectSpecCatalog.Reset();
    NativeObjectSpecCatalogTotalCount = 0;
    bNativeObjectSpecRequestPending = false;
    bNativeObjectSpecCatalogLoaded = false;
    NativeChunkCache.Reset();
    NativeDirtyChunks.Reset();
    NativeEntityDirectory.Reset();
    NativeEntityDirectoryTotalCount = 0;
    bNativeEntityDirectoryRequestPending = false;
    bNativeEntityDirectoryLoaded = false;
    NativeEntityDirectoryPendingSeconds = 0.0f;
    ++NativeEntityDirectoryRevision;
    ResetNativeTownIndustryDetailCache();
    NativeOpenTTDSnapshot = FTtdOpenTTDRegionSnapshot{};
    bLoggedNativeOpenTTDSnapshot = false;
    NativeVehiclePresentations.Reset();
    SyncNativeOpenTTDVehicles();
    NativeMapWidth = 0;
    NativeMapHeight = 0;
    NativeMapGeneration = 0;
    NativeRegionX = -1;
    NativeRegionY = -1;
    NativeRegionWidth = 0;
    NativeRegionHeight = 0;
    NativeFocusChunkX = 0;
    NativeFocusChunkY = 0;
    NativeTileHash = UINT32_MAX;
    bHasNativeFleetSnapshot = false;
    NativeRegionPacing.Reset();
    // Native mode remains selected even while its bridge is reconnecting. This
    // keeps input routed away from the frozen custom simulator and presents an
    // empty/recovering native world until a fresh authoritative snapshot arrives.
    bNativeOpenTTDViewActive = true;
    bPendingNativeMapReframe = false;
    bNativeInitialOverviewRequested = false;
    bNativeOverviewReframePending = false;
    bNativeInitialOverviewAttemptLogged = false;
    NativeMapRetrySeconds = 0.0f;
    NativeRequestIntervalSeconds = 0.0f;
    RebuildNativeOpenTTDWorld();
    if (ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
    {
        PC->SetNativeOpenTTDViewportMode(true);
        PC->bShowGameMenu = false;
    }
    if (CancelledActions > 0)
    {
        SetToast(FString::Printf(TEXT("%s %d queued action(s) cancelled to prevent replay in a new session."), *Reason, CancelledActions));
    }
    else if (bQuitRequestCancelled)
    {
        SetToast(NativeQuitFailure);
    }
    else
    {
        SetNativeConnectionToast(Reason);
    }
}

bool ATtdGameWorldActor::RequestNativeTunnel(ttd3d::sim::TileCoord Tile, bool bRoad, uint8 RailType, uint8 RoadType, bool bQuoteOnly)
{
    const uint8 TransportTypeId = bRoad ? GetNativeRoadTypeForBuild(RoadType) : GetNativeRailTypeForBuild(RailType);
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient ||
        !PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestBuildTunnel(Tile.x, Tile.y, bRoad, TransportTypeId, bQuoteOnly))
    {
        if (bNativeOpenTTDViewActive && QueueNativeAction(
                [this, Tile, bRoad, TransportTypeId, bQuoteOnly]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuildTunnel(Tile.x, Tile.y, bRoad, TransportTypeId, bQuoteOnly); },
                bQuoteOnly ? TEXT("OpenTTD is pricing this tunnel entrance.") : bRoad ? TEXT("OpenTTD is validating the road tunnel entrance.") : TEXT("OpenTTD is validating the rail tunnel entrance."))) return true;
        SetToast(TEXT("OpenTTD is busy or the tunnel request could not be queued."));
        return false;
    }
    SetToast(bQuoteOnly ? TEXT("OpenTTD is pricing this tunnel entrance.") : bRoad ? TEXT("OpenTTD is validating the road tunnel entrance.") : TEXT("OpenTTD is validating the rail tunnel entrance."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeBridge(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, bool bRoad, uint8 BridgeType, uint8 RailType, uint8 RoadType, bool bQuoteOnly, uint32 ExpectedMapGeneration, bool bRequireExactTransportType)
{
    const uint8 RequestedTransportTypeId = bRoad ? RoadType : RailType;
    const bool bRequestedTransportTypeAvailable = bRoad
        ? TtdNativeBridgeChooser::HasAvailableTransportType(NativeOpenTTDSnapshot.RoadTypes, RequestedTransportTypeId)
        : TtdNativeBridgeChooser::HasAvailableTransportType(NativeOpenTTDSnapshot.RailTypes, RequestedTransportTypeId);
    if (bRequireExactTransportType && !bRequestedTransportTypeAvailable)
    {
        SetToast(TEXT("The selected road or rail type is no longer available. Retry the bridge drag."));
        return false;
    }
    const uint8 TransportTypeId = bRequireExactTransportType ? RequestedTransportTypeId :
        (bRoad ? GetNativeRoadTypeForBuild(RoadType) : GetNativeRailTypeForBuild(RailType));
    if (ExpectedMapGeneration == 0) ExpectedMapGeneration = NativeOpenTTDSnapshot.MapGeneration;
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (ExpectedMapGeneration == 0 || ExpectedMapGeneration != NativeOpenTTDSnapshot.MapGeneration)
    {
        SetToast(TEXT("The map changed before the bridge request was submitted. Retry the drag."));
        return false;
    }
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestBuildBridge(Start.x, Start.y, End.x, End.y, bRoad, BridgeType, TransportTypeId, bQuoteOnly, ExpectedMapGeneration))
    {
        if (bNativeOpenTTDViewActive && QueueNativeAction(
                [this, Start, End, bRoad, BridgeType, TransportTypeId, bQuoteOnly, ExpectedMapGeneration, bRequireExactTransportType]()
                {
                    if (!NativeOpenTTDClient) return false;
                    if (bRequireExactTransportType)
                    {
                        const bool bStillAvailable = bRoad
                            ? TtdNativeBridgeChooser::HasAvailableTransportType(NativeOpenTTDSnapshot.RoadTypes, TransportTypeId)
                            : TtdNativeBridgeChooser::HasAvailableTransportType(NativeOpenTTDSnapshot.RailTypes, TransportTypeId);
                        if (!bStillAvailable)
                        {
                            SetToast(TEXT("The selected road or rail type became unavailable before submission. Retry the bridge drag."));
                            return false;
                        }
                    }
                    return NativeOpenTTDClient->RequestBuildBridge(Start.x, Start.y, End.x, End.y, bRoad, BridgeType,
                        TransportTypeId, bQuoteOnly, ExpectedMapGeneration);
                },
                bQuoteOnly ? TEXT("OpenTTD is pricing this bridge span.") : bRoad ? TEXT("OpenTTD is validating the road bridge span and type.") : TEXT("OpenTTD is validating the rail bridge span and type."),
                bRequireExactTransportType
                    ? TEXT("The selected transport type is no longer available, or the bridge request could not be queued. Retry the drag.")
                    : TEXT("OpenTTD is busy or the bridge request could not be queued."),
                UINT32_MAX, {}, false, false)) return true;
        SetToast(TEXT("OpenTTD is busy or the bridge request could not be queued."));
        return false;
    }
    SetToast(bQuoteOnly ? TEXT("OpenTTD is pricing this bridge span.") : bRoad ? TEXT("OpenTTD is validating the road bridge span and type.") : TEXT("OpenTTD is validating the rail bridge span and type."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeBridgeCandidates(const TtdNativeBridgeChooser::FToken& Token)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || Token.MapGeneration == 0 || Token.ServerEpoch == 0 || Token.RequestId == 0 ||
        Token.MapGeneration != NativeOpenTTDSnapshot.MapGeneration ||
        Token.ServerEpoch != NativeOpenTTDClient->GetConnectedServerEpoch() ||
        Token.StartX < 0 || Token.StartY < 0 || Token.EndX < 0 || Token.EndY < 0) return false;
    NativeBridgeCandidatesDesired = Token;
    bNativeBridgeCandidatesNeedsDispatch = true;
    NativeBridgeCandidatesStartedSeconds = FPlatformTime::Seconds();
    bNativeBridgeCandidatesResultReady = false;
    NativeBridgeCandidatesResult = {};
    return true;
}

void ATtdGameWorldActor::CancelNativeBridgeCandidates(const TtdNativeBridgeChooser::FToken& Token)
{
    if (NativeBridgeCandidatesDesired.MapGeneration == Token.MapGeneration &&
        NativeBridgeCandidatesDesired.ServerEpoch == Token.ServerEpoch &&
        NativeBridgeCandidatesDesired.StartX == Token.StartX && NativeBridgeCandidatesDesired.StartY == Token.StartY &&
        NativeBridgeCandidatesDesired.EndX == Token.EndX && NativeBridgeCandidatesDesired.EndY == Token.EndY &&
        NativeBridgeCandidatesDesired.bRoad == Token.bRoad && NativeBridgeCandidatesDesired.TransportType == Token.TransportType &&
        NativeBridgeCandidatesDesired.RequestId == Token.RequestId)
    {
        NativeBridgeCandidatesDesired = {};
        bNativeBridgeCandidatesNeedsDispatch = false;
        bNativeBridgeCandidatesResultReady = false;
        NativeBridgeCandidatesResult = {};
    }
}

bool ATtdGameWorldActor::ConsumeNativeBridgeCandidates(TtdNativeBridgeChooser::FToken& OutToken,
    FTtdOpenTTDBridgeCandidates& OutResponse)
{
    if (!bNativeBridgeCandidatesResultReady) return false;
    OutToken = NativeBridgeCandidatesSubmitted;
    OutResponse = MoveTemp(NativeBridgeCandidatesResult);
    NativeBridgeCandidatesResult = {};
    bNativeBridgeCandidatesResultReady = false;
    return true;
}

bool ATtdGameWorldActor::RequestNativeBridgeSpec(uint8 BridgeType, bool bRoad)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient ||
        !PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestBridgeSpec(BridgeType, bRoad))
    {
        if (bNativeOpenTTDViewActive && QueueNativeAction(
                [this, BridgeType, bRoad]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestBridgeSpec(BridgeType, bRoad); },
                TEXT("Reading bridge details from OpenTTD…"))) return true;
        SetToast(TEXT("OpenTTD is busy; bridge details could not be queried."));
        return false;
    }
    SetToast(TEXT("Reading bridge details from OpenTTD…"));
    return true;
}

bool ATtdGameWorldActor::RequestNativeBuyTrain(ttd3d::sim::TileCoord DepotTile, uint32 EngineId)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestBuyTrain(DepotTile.x, DepotTile.y, EngineId))
    {
        if (QueueNativeAction(
                [this, DepotTile, EngineId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuyTrain(DepotTile.x, DepotTile.y, EngineId); },
                EngineId == UINT32_MAX ? TEXT("Sent request to buy the first available native train at this depot.") : FString::Printf(TEXT("Sent request to buy native train engine #%u at this depot."), EngineId))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try the train purchase again shortly."));
        return false;
    }
    SetToast(EngineId == UINT32_MAX ? TEXT("Sent request to buy the first available native train at this depot.")
        : FString::Printf(TEXT("Sent request to buy native train engine #%u at this depot."), EngineId));
    return true;
}

bool ATtdGameWorldActor::RequestNativeAttachWagon(uint32 WagonId, uint32 TrainId)
{
    return RequestNativeMoveTrainPart(WagonId, TrainId);
}

bool ATtdGameWorldActor::RequestNativeMoveTrainPart(uint32 VehicleId, uint32 DestinationVehicleId)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestMoveRailVehicle(VehicleId, DestinationVehicleId))
    {
        if (QueueNativeAction([this, VehicleId, DestinationVehicleId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestMoveRailVehicle(VehicleId, DestinationVehicleId); },
                TEXT("Sent native train consist move request. Both parts must be in the same depot."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try moving the train part again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native train consist move request. Both parts must be in the same depot."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeDetachTrainPart(uint32 VehicleId)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestMoveRailVehicle(VehicleId, 0, false, true))
    {
        if (QueueNativeAction([this, VehicleId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestMoveRailVehicle(VehicleId, 0, false, true); },
                TEXT("Sent native train part detach request. The consist must be stopped in a depot."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try detaching the train part again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native train part detach request. The consist must be stopped in a depot."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeSellTrainPart(uint32 VehicleId)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestSellTrainVehicle(VehicleId))
    {
        if (QueueNativeAction([this, VehicleId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSellTrainVehicle(VehicleId); },
                TEXT("Sent native train part sale request. The consist must be stopped in a depot."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try selling the train part again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native train part sale request. The consist must be stopped in a depot."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeSellTrainChain(uint32 VehicleId)
{
    return SubmitOrQueueNativeAction(
        [this, VehicleId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSellTrainVehicle(VehicleId, true); },
        TEXT("Sent native train chain sale request."),
        TEXT("OpenTTD is busy or the train chain sale request is invalid."));
}

bool ATtdGameWorldActor::RequestNativeRoadDepot(ttd3d::sim::TileCoord Tile, uint8 Direction, uint8 RoadType, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestBuildRoadDepot(Tile.x, Tile.y, Direction, GetNativeRoadTypeForBuild(RoadType), bQuoteOnly))
    {
        if (Direction < 4 && QueueNativeAction([this, Tile, Direction, RoadType, bQuoteOnly]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuildRoadDepot(Tile.x, Tile.y, Direction, GetNativeRoadTypeForBuild(RoadType), bQuoteOnly); },
                bQuoteOnly ? TEXT("Sent native road depot cost quote.") : TEXT("Sent native road depot construction request."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try the road depot again shortly."));
        return false;
    }
    SetToast(bQuoteOnly ? TEXT("Sent native road depot cost quote.") : TEXT("Sent native road depot construction request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeBuyRoadVehicle(ttd3d::sim::TileCoord DepotTile, uint32 EngineId)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestBuyRoadVehicle(DepotTile.x, DepotTile.y, EngineId))
    {
        if (QueueNativeAction([this, DepotTile, EngineId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuyRoadVehicle(DepotTile.x, DepotTile.y, EngineId); },
                EngineId == UINT32_MAX ? TEXT("Sent request to buy the first available road vehicle at this depot.") : FString::Printf(TEXT("Sent request to buy native road engine #%u at this depot."), EngineId))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try the road vehicle purchase again shortly."));
        return false;
    }
    SetToast(EngineId == UINT32_MAX ? TEXT("Sent request to buy the first available road vehicle at this depot.")
        : FString::Printf(TEXT("Sent request to buy native road engine #%u at this depot."), EngineId));
    return true;
}

bool ATtdGameWorldActor::RequestNativeRoadStop(ttd3d::sim::TileCoord Tile, bool bTruckStop, uint8 Direction, uint8 RoadType, bool bQuoteOnly, bool bDriveThrough)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestBuildRoadStop(Tile.x, Tile.y, bTruckStop, Direction, GetNativeRoadTypeForBuild(RoadType), bQuoteOnly, bDriveThrough))
    {
        if (Direction < 4 && QueueNativeAction([this, Tile, bTruckStop, Direction, RoadType, bQuoteOnly, bDriveThrough]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuildRoadStop(Tile.x, Tile.y, bTruckStop, Direction, GetNativeRoadTypeForBuild(RoadType), bQuoteOnly, bDriveThrough); },
                bQuoteOnly ? TEXT("Sent native road stop cost quote.") : bTruckStop ? TEXT("Sent native truck stop construction request.") : TEXT("Sent native bus stop construction request."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try the road stop again shortly."));
        return false;
    }
    SetToast(bQuoteOnly ? TEXT("Sent native road stop cost quote.") : bTruckStop ? TEXT("Sent native truck stop construction request.") : TEXT("Sent native bus stop construction request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeDock(ttd3d::sim::TileCoord Tile, bool bQuoteOnly)
{
    return SubmitOrQueueNativeAction([this, Tile, bQuoteOnly]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuildDock(Tile.x, Tile.y, bQuoteOnly); },
        bQuoteOnly ? TEXT("Sent native dock cost quote.") : TEXT("Sent native dock construction request."), TEXT("OpenTTD is busy or the dock request is invalid."));
}

bool ATtdGameWorldActor::RequestNativeShipDepot(ttd3d::sim::TileCoord Tile, uint8 Axis, bool bQuoteOnly)
{
    if (Axis >= 2) return false;
    return SubmitOrQueueNativeAction([this, Tile, Axis, bQuoteOnly]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuildShipDepot(Tile.x, Tile.y, Axis, bQuoteOnly); },
        bQuoteOnly ? TEXT("Sent native ship depot cost quote.") : TEXT("Sent native ship depot construction request."), TEXT("OpenTTD is busy or the ship depot request is invalid."));
}

bool ATtdGameWorldActor::RequestNativeBuyShip(ttd3d::sim::TileCoord Tile, uint32 EngineId)
{
    return SubmitOrQueueNativeAction([this, Tile, EngineId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuyShip(Tile.x, Tile.y, EngineId); },
        TEXT("Sent native ship purchase request."), TEXT("OpenTTD is busy or the ship purchase request is invalid."));
}

bool ATtdGameWorldActor::RequestNativeAirport(ttd3d::sim::TileCoord Tile, uint8 AirportType, uint8 Layout, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    const auto* Airport = NativeOpenTTDSnapshot.Airports.FindByPredicate(
        [AirportType](const auto& Entry) { return Entry.type == AirportType; });
    if (!Airport)
    {
        SetToast(TEXT("OpenTTD airport list is still loading."));
        return false;
    }
    if ((Airport->flags & 0x02) == 0)
    {
        SetToast(TEXT("This airport type is not currently available in OpenTTD."));
        return false;
    }
    if (Layout >= Airport->layout_count)
    {
        SetToast(TEXT("The selected OpenTTD airport layout is unavailable."));
        return false;
    }
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestBuildAirport(Tile.x, Tile.y, AirportType, Layout, bQuoteOnly))
    {
        if (QueueNativeAction([this, Tile, AirportType, Layout, bQuoteOnly]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuildAirport(Tile.x, Tile.y, AirportType, Layout, bQuoteOnly); },
                bQuoteOnly ? TEXT("OpenTTD is pricing this airport layout.") : TEXT("OpenTTD accepted the airport placement request."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try placing the airport again shortly."));
        return false;
    }
    return true;
}

bool ATtdGameWorldActor::RequestNativeBuyAircraft(ttd3d::sim::TileCoord Tile, uint32 EngineId)
{
    return SubmitOrQueueNativeAction([this, Tile, EngineId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuyAircraft(Tile.x, Tile.y, EngineId); },
        TEXT("Sent native aircraft purchase request."), TEXT("OpenTTD is busy or the aircraft purchase request is invalid."));
}

bool ATtdGameWorldActor::RequestNativeSellAircraft(uint32 VehicleId)
{
    return SubmitOrQueueNativeAction([this, VehicleId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSellAircraft(VehicleId); },
        TEXT("Sent native aircraft sale request."), TEXT("OpenTTD is busy or the aircraft sale request is invalid."));
}

bool ATtdGameWorldActor::RequestNativeSellRoadVehicle(uint32 VehicleId)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestSellRoadVehicle(VehicleId))
    {
        if (QueueNativeAction([this, VehicleId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSellRoadVehicle(VehicleId); },
                TEXT("Sent native road vehicle sale request. The vehicle must be stopped inside a depot."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try selling the road vehicle again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native road vehicle sale request. The vehicle must be stopped inside a depot."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeSellShip(uint32 VehicleId)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestSellShip(VehicleId))
    {
        if (QueueNativeAction([this, VehicleId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSellShip(VehicleId); },
                TEXT("Sent native ship sale request."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try selling the ship again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native ship sale request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeRefitVehicle(uint32 VehicleId, uint8 CargoType, uint8 Subtype)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestRefitVehicle(VehicleId, CargoType, Subtype))
    {
        if (QueueNativeAction([this, VehicleId, CargoType, Subtype]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestRefitVehicle(VehicleId, CargoType, Subtype); },
                TEXT("Sent native vehicle refit request. The vehicle must be in a depot."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try refitting again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native vehicle refit request. The vehicle must be in a depot."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeStationOrder(uint32 VehicleId, uint32 StationId, uint8 OrderIndex, uint64 CorrelationRequestId)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestInsertStationOrder(VehicleId, StationId, OrderIndex))
    {
        if (QueueNativeAction([this, VehicleId, StationId, OrderIndex]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestInsertStationOrder(VehicleId, StationId, OrderIndex); },
                TEXT("Sent native station order request.")))
        {
            PendingStationOrderRequestIds.Add(CorrelationRequestId);
            return true;
        }
        SetToast(TEXT("OpenTTD is processing another request; try the station order again shortly."));
        return false;
    }
    PendingStationOrderRequestIds.Add(CorrelationRequestId);
    SetToast(TEXT("Sent native station order request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeConditionalOrder(uint32 VehicleId, uint8 OrderIndex)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestInsertConditionalOrder(VehicleId, OrderIndex))
    {
        if (QueueNativeAction([this, VehicleId, OrderIndex]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestInsertConditionalOrder(VehicleId, OrderIndex); },
                TEXT("Sent native conditional order request."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try adding the conditional order again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native conditional order request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeNearestDepotOrder(uint32 VehicleId, uint8 OrderIndex)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestInsertNearestDepotOrder(VehicleId, OrderIndex))
    {
        if (QueueNativeAction([this, VehicleId, OrderIndex]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestInsertNearestDepotOrder(VehicleId, OrderIndex); },
                TEXT("Sent native nearest-depot order request."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try adding the depot order again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native nearest-depot order request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeVehicleStartStop(uint32 VehicleId)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestStartStopVehicle(VehicleId))
    {
        if (QueueNativeAction([this, VehicleId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestStartStopVehicle(VehicleId); },
                TEXT("Sent native vehicle start/stop request."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try the start/stop action again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native vehicle start/stop request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeCloneVehicle(uint32 VehicleId, bool bShareOrders)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestCloneVehicle(VehicleId, bShareOrders))
    {
        if (QueueNativeAction([this, VehicleId, bShareOrders]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestCloneVehicle(VehicleId, bShareOrders); },
                bShareOrders ? TEXT("Queued native vehicle clone with shared orders.") : TEXT("Queued native vehicle clone with copied orders."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try cloning the vehicle again shortly."));
        return false;
    }
    SetToast(bShareOrders ? TEXT("Sent native vehicle clone request (share orders).") : TEXT("Sent native vehicle clone request (copy orders)."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeCloneVehicleToDepot(uint32 VehicleId, ttd3d::sim::TileCoord DepotTile, bool bShareOrders)
{
    return SubmitOrQueueNativeAction(
        [this, VehicleId, DepotTile, bShareOrders]()
        {
            return NativeOpenTTDClient && NativeOpenTTDClient->RequestCloneVehicleToDepot(VehicleId, DepotTile.x, DepotTile.y, bShareOrders);
        },
        bShareOrders ? TEXT("Sent native clone-to-depot request (share orders).") : TEXT("Sent native clone-to-depot request (copy orders)."),
        TEXT("OpenTTD is busy or the clone-to-depot request is invalid."));
}

bool ATtdGameWorldActor::RequestNativeTrainReverse(uint32 VehicleId)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestReverseTrain(VehicleId))
    {
        if (QueueNativeAction([this, VehicleId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestReverseTrain(VehicleId); },
                TEXT("Sent native train reverse request."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try the reverse action again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native train reverse request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeSendTrainToDepot(uint32 VehicleId, bool bService)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestSendTrainToDepot(VehicleId, bService))
    {
        if (QueueNativeAction([this, VehicleId, bService]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSendTrainToDepot(VehicleId, bService); },
                bService ? TEXT("Sent native vehicle service request.") : TEXT("Sent native vehicle to depot request."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try the depot order again shortly."));
        return false;
    }
        SetToast(bService ? TEXT("Sent native vehicle service request.") : TEXT("Sent native vehicle to depot request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeMassSendToDepot(uint8 VehicleType, bool bService)
{
    return SubmitOrQueueNativeAction(
        [this, VehicleType, bService]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestMassSendToDepot(VehicleType, bService); },
        bService ? TEXT("Sent all vehicles of this type for service.") : TEXT("Sent all vehicles of this type to depot."),
        TEXT("OpenTTD is busy or the mass send-to-depot request is invalid."));
}

bool ATtdGameWorldActor::RequestNativeRenameVehicle(uint32 VehicleId, const FString& Name)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestRenameVehicle(VehicleId, Name))
    {
        if (QueueNativeAction([this, VehicleId, Name]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestRenameVehicle(VehicleId, Name); },
                Name.IsEmpty() ? TEXT("Reset native vehicle name.") : TEXT("Sent native vehicle rename request."))) return true;
        SetToast(TEXT("OpenTTD could not accept the vehicle name; check its length or try again shortly."));
        return false;
    }
    SetToast(Name.IsEmpty() ? TEXT("Reset native vehicle name.") : TEXT("Sent native vehicle rename request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeCreateVehicleGroup(uint8 VehicleType, uint16 ParentGroup)
{
    return SubmitOrQueueNativeAction([this, VehicleType, ParentGroup]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestCreateVehicleGroup(VehicleType, ParentGroup); },
        TEXT("Sent native vehicle group creation request."), TEXT("OpenTTD is busy or rejected the vehicle group request."));
}

bool ATtdGameWorldActor::RequestNativeRenameVehicleGroup(uint16 GroupId, const FString& Name)
{
    return SubmitOrQueueNativeAction([this, GroupId, Name]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestRenameVehicleGroup(GroupId, Name); },
        TEXT("Sent native vehicle group rename request."), TEXT("OpenTTD is busy or rejected the group name."));
}

bool ATtdGameWorldActor::RequestNativeRenameCompany(const FString& Name)
{
    return SubmitOrQueueNativeAction([this, Name]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestRenameCompany(Name); },
        Name.IsEmpty() ? TEXT("Sent native company name reset request.") : TEXT("Sent native company rename request."),
        TEXT("OpenTTD is busy or rejected the company name."));
}

bool ATtdGameWorldActor::RequestNativeRenamePresident(const FString& Name)
{
    return SubmitOrQueueNativeAction([this, Name]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestRenamePresident(Name); },
        Name.IsEmpty() ? TEXT("Sent native president name reset request.") : TEXT("Sent native president rename request."),
        TEXT("OpenTTD is busy or rejected the president name."));
}

bool ATtdGameWorldActor::RequestNativeDeleteVehicleGroup(uint16 GroupId)
{
    return SubmitOrQueueNativeAction([this, GroupId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestDeleteVehicleGroup(GroupId); },
        TEXT("Sent native vehicle group deletion request."), TEXT("OpenTTD is busy or rejected deleting the group."));
}

bool ATtdGameWorldActor::RequestNativeAssignVehicleGroup(uint32 VehicleId, uint16 GroupId, bool bAddSharedVehicles)
{
    return SubmitOrQueueNativeAction([this, VehicleId, GroupId, bAddSharedVehicles]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestAssignVehicleGroup(VehicleId, GroupId, bAddSharedVehicles); },
        TEXT("Sent native vehicle group assignment request."), TEXT("OpenTTD is busy or rejected the group assignment."));
}

bool ATtdGameWorldActor::RequestNativeReplaceVehicle(uint32 VehicleId, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (bQuoteOnly)
    {
        bNativeReplaceQuoteValid = false;
    }
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestReplaceVehicle(VehicleId, bQuoteOnly))
    {
        if (QueueNativeAction(
                [this, VehicleId, bQuoteOnly]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestReplaceVehicle(VehicleId, bQuoteOnly); },
                bQuoteOnly ? TEXT("Queued native replacement cost quote.") : TEXT("Queued native vehicle replacement."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try the replacement again shortly."));
        return false;
    }
    SetToast(bQuoteOnly ? TEXT("Sent native replacement cost quote.") : TEXT("Sent native vehicle replacement request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeReplaceDepotVehicles(uint32 VehicleId, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (bQuoteOnly) bNativeReplaceQuoteValid = false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestReplaceDepotVehicles(VehicleId, bQuoteOnly))
    {
        if (QueueNativeAction(
                [this, VehicleId, bQuoteOnly]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestReplaceDepotVehicles(VehicleId, bQuoteOnly); },
                bQuoteOnly ? TEXT("Queued native depot replacement quote.") : TEXT("Queued replacement of eligible vehicles in this depot."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try the depot replacement again shortly."));
        return false;
    }
    SetToast(bQuoteOnly ? TEXT("Sent native depot replacement cost quote.") : TEXT("Sent native depot replacement request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeSetAutoReplace(uint16 GroupId, uint16 FromEngine, uint16 ToEngine, bool bWhenOld)
{
    return SubmitOrQueueNativeAction([this, GroupId, FromEngine, ToEngine, bWhenOld]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSetAutoReplace(GroupId, FromEngine, ToEngine, bWhenOld); },
        TEXT("Sent native autoreplace rule request."), TEXT("OpenTTD rejected the autoreplace rule or is busy."));
}

bool ATtdGameWorldActor::RequestNativeAutoReplaceCandidates(uint16 FromEngineId)
{
    if (!NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected()) return false;
    if ((bNativeAutoReplaceCandidatesPending && NativeAutoReplaceCandidatesRequestedFromEngine == FromEngineId) ||
        (NativeAutoReplaceCandidatesFromEngine == FromEngineId && !bNativeAutoReplaceCandidatesPending)) return true;
    NativeAutoReplaceCandidatesRequestedFromEngine = FromEngineId;
    NativeAutoReplaceCandidatesFromEngine = UINT16_MAX;
    NativeAutoReplaceCandidates.Reset();
    NativeAutoReplaceCandidatesSourceName.Reset();
    bNativeAutoReplaceCandidatesTruncated = false;
    if (!NativeOpenTTDClient->HasOutstandingRequest())
        bNativeAutoReplaceCandidatesPending = NativeOpenTTDClient->RequestAutoReplaceCandidates(FromEngineId);
    return true;
}

void ATtdGameWorldActor::ResetNativeTownIndustryDetailCache()
{
    NativeVehicleService.Select({});
    NativeTownAuthorityZoneTownId = UINT32_MAX;
    NativeTownCatchmentTownId = UINT32_MAX;
    NativeMapOverviewAuthorityTownId = UINT32_MAX;
    bNativeAuthorityOverviewRefreshPending = false;
    bNativeMapOverviewRequestTracked = false;
    NativeMapOverviewRequestedTownId = UINT32_MAX;
    NativeMapOverviewRequestedGeneration = 0;
    NativeMapOverviewRequestedWidth = 0;
    NativeMapOverviewRequestedHeight = 0;
    NativeTownDetail = Ttd3dBridge::TownDetailRecord{};
    NativeTownDetailId = UINT32_MAX;
    NativeTownDetailRequestedId = UINT32_MAX;
    bNativeTownDetailPending = false;
    NativeIndustryDetail = Ttd3dBridge::IndustryDetailRecord{};
    NativeIndustryDetailId = UINT32_MAX;
    NativeIndustryDetailRequestedId = UINT32_MAX;
    bNativeIndustryDetailPending = false;
    NativeWaypointCatchmentId = UINT32_MAX;
    NativeWaypointDetail = Ttd3dBridge::WaypointDetailRecord{};
    NativeWaypointDetailId = UINT32_MAX;
    NativeWaypointDetailRequestedId = UINT32_MAX;
    NativeWaypointDetailRequestedOffset = 0;
    NativeWaypointDetailRequestedPageSize = 0;
    NativeWaypointDetailRequestedVehicleRevision = 0;
    NativeWaypointDetailExpectedMapGeneration = 0;
    NativeWaypointDetailExpectedServerEpoch = 0;
    bNativeWaypointDetailPending = false;
    NativeWaypointVehicles.Reset();
    NativeWaypointVehicleTotalCount = NativeWaypointVehicleOffset = NativeWaypointVehicleRevision = 0;
    NativeTownActionQuoteTownId = UINT32_MAX;
    NativeTownActionQuoteAction = UINT8_MAX;
    NativeTownActionQuoteCost = 0;
    bNativeTownActionQuoteValid = false;
    bNativeTownActionQuoteAllowed = false;
    NativeTownActionQuoteError.Reset();
    NativeTownActionFeedbackTownId = UINT32_MAX;
    NativeTownActionFeedback.Reset();
}

bool ATtdGameWorldActor::RequestNativeWaypointDetail(uint32 WaypointId, uint32 VehicleOffset, uint32 VehiclePageSize)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || WaypointId > UINT16_MAX ||
        NativeOpenTTDSnapshot.MapGeneration == 0 || VehiclePageSize == 0 ||
        VehiclePageSize > Ttd3dBridge::MAX_WAYPOINT_VEHICLE_PAGE) return false;
    if (VehicleOffset > 0 && (NativeWaypointDetailId != WaypointId || NativeWaypointVehicleRevision == 0 ||
        VehicleOffset > NativeWaypointVehicleTotalCount)) return false;
    if (bNativeWaypointDetailPending && NativeWaypointDetailRequestedId == WaypointId &&
        NativeWaypointDetailRequestedOffset == VehicleOffset &&
        NativeWaypointDetailExpectedMapGeneration == NativeOpenTTDSnapshot.MapGeneration) return true;
    NativeWaypointDetailRequestedId = WaypointId;
    NativeWaypointDetailRequestedOffset = VehicleOffset;
    NativeWaypointDetailRequestedPageSize = VehiclePageSize;
    NativeWaypointDetailRequestedVehicleRevision = VehicleOffset == 0 ? 0 : NativeWaypointVehicleRevision;
    NativeWaypointDetailExpectedMapGeneration = NativeOpenTTDSnapshot.MapGeneration;
    NativeWaypointDetailExpectedServerEpoch = GetNativeOpenTTDServerEpoch();
    bNativeWaypointDetailPending = true;
    if (VehicleOffset == 0 || NativeWaypointDetailId != WaypointId)
    {
        NativeWaypointDetail = Ttd3dBridge::WaypointDetailRecord{};
        NativeWaypointDetailId = UINT32_MAX;
        NativeWaypointVehicles.Reset();
        NativeWaypointVehicleTotalCount = NativeWaypointVehicleOffset = NativeWaypointVehicleRevision = 0;
    }
    return true;
}

void ATtdGameWorldActor::ClearNativeWaypointDetailRequest(uint32 WaypointId)
{
    if (NativeWaypointDetailRequestedId != WaypointId) return;
    NativeWaypointDetailRequestedId = UINT32_MAX;
    NativeWaypointDetailRequestedOffset = 0;
    NativeWaypointDetailRequestedPageSize = 0;
    NativeWaypointDetailRequestedVehicleRevision = 0;
    bNativeWaypointDetailPending = false;
}

const Ttd3dBridge::WaypointDetailRecord* ATtdGameWorldActor::GetNativeWaypointDetail(uint32 WaypointId) const
{
    return NativeWaypointDetailId == WaypointId &&
        (NativeWaypointDetail.flags & Ttd3dBridge::WAYPOINT_DETAIL_VALID) != 0 ? &NativeWaypointDetail : nullptr;
}

bool ATtdGameWorldActor::RequestNativeWaypointRename(uint32 WaypointId, const FString& Name)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || !GetNativeWaypointDetail(WaypointId) ||
        (NativeWaypointDetail.flags & Ttd3dBridge::WAYPOINT_DETAIL_CAN_RENAME) == 0 ||
        NativeOpenTTDSnapshot.MapGeneration == 0) return false;
    const uint32 ExpectedMapGeneration = NativeWaypointDetailExpectedMapGeneration;
    if (ExpectedMapGeneration == 0 || ExpectedMapGeneration != NativeOpenTTDSnapshot.MapGeneration) return false;
    return SubmitOrQueueNativeAction(
        [this, WaypointId, Name, ExpectedMapGeneration]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestRenameWaypoint(
            WaypointId, Name, ExpectedMapGeneration); },
        TEXT("Submitted OpenTTD waypoint rename."), TEXT("OpenTTD rejected the waypoint rename or is busy."), WaypointId);
}

bool ATtdGameWorldActor::SetNativeSignPresentation(uint8 DisplayOptions, uint8 FacilityOptions)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || NativeOpenTTDSnapshot.MapGeneration == 0) return false;
    const uint32 ExpectedMapGeneration = NativeOpenTTDSnapshot.MapGeneration;
    return SubmitOrQueueNativeAction([this, DisplayOptions, FacilityOptions, ExpectedMapGeneration]()
        { return NativeOpenTTDClient && NativeOpenTTDClient->RequestNativeSignPresentation(
            DisplayOptions, FacilityOptions, ExpectedMapGeneration); },
        TEXT("Updated OpenTTD sign display options."), TEXT("OpenTTD could not update sign display options."));
}

TtdNativeVehicleService::FTarget ATtdGameWorldActor::VehicleServiceTarget(uint32 VehicleId) const
{
    if (VehicleId == UINT32_MAX || !IsNativeOpenTTDViewActive() || NativeOpenTTDSnapshot.NativeGameMode != 1 ||
        !NativeOpenTTDSnapshot.MapGeneration || !NativeSessionEpoch || NativeSessionEpoch != GetNativeOpenTTDServerEpoch())
        return {};
    return {VehicleId, NativeOpenTTDSnapshot.MapGeneration, NativeSessionEpoch, NativeOpenTTDSnapshot.LocalCompany};
}

void ATtdGameWorldActor::UpdateNativeVehicleServiceSelection()
{
    auto* PC = Cast<ATtdPlayerController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr);
    if (!PC || !IsNativeOpenTTDViewActive())
    {
        NativeVehicleService.Select({});
        return;
    }
    const auto& Snapshot = NativeOpenTTDSnapshot;
    const uint32 Epoch = GetNativeOpenTTDServerEpoch();
    const uint32 Serial = GetNativeFleetSnapshotSerial();
    const bool bReset = (ServiceMapGeneration && ServiceMapGeneration != Snapshot.MapGeneration) ||
        (ServiceServerEpoch && ServiceServerEpoch != Epoch);
    const bool bCompleteFleet = bHasNativeFleetSnapshot && Serial && Serial != ServiceFleetSerial &&
        !Snapshot.bVehicleDetailsTruncated && !Snapshot.bVehiclesTruncated;
    ServiceMapGeneration = Snapshot.MapGeneration;
    ServiceServerEpoch = Epoch;
    ServiceFleetSerial = Serial;
    // Region snapshots may omit a distant vehicle. Only a complete fleet can prove it is gone.
    if (bReset || bCompleteFleet || NativeVehicleService.bMissing)
    {
        for (int32* Id : {&PC->OpenTrainId, &PC->OpenRoadVehId, &PC->OpenShipId,
            &PC->OpenAircraftId, &PC->InspectedForeignServiceId})
        {
            if (*Id < 0) continue;
            const uint32 VehicleId = static_cast<uint32>(*Id);
            if (bReset || (NativeVehicleService.bMissing && NativeVehicleService.Selected.Target.VehicleId == VehicleId))
            {
                *Id = -1;
                continue;
            }
            if (!bCompleteFleet) continue;
            const auto* Vehicle = Snapshot.Vehicles.FindByPredicate([VehicleId](const auto& V) { return V.id == VehicleId; });
            const bool bOwned = Vehicle && Snapshot.bCompanyValid && Vehicle->owner == Snapshot.LocalCompany;
            const bool bExpectOwned = Id != &PC->InspectedForeignServiceId;
            if (!Vehicle || bOwned != bExpectOwned ||
                !Snapshot.VehicleDetails.ContainsByPredicate([VehicleId](const auto& D) { return D.id == VehicleId; }))
                *Id = -1;
        }
    }

    int32 Selected = -1;
    if (PC->IsNativeOpenTTDViewportMode() && Snapshot.NativeGameMode == 1)
    {
        if (Snapshot.bCompanyValid)
        {
            // The ship and train panels share the train fleet visibility switch.
            if (PC->bShowTrainListWindow) Selected = PC->OpenTrainId >= 0 ? PC->OpenTrainId : PC->OpenShipId;
            if (PC->bShowRoadVehListWindow && PC->OpenRoadVehId >= 0) Selected = PC->OpenRoadVehId;
            if (PC->bShowAircraftListWindow && PC->OpenAircraftId >= 0) Selected = PC->OpenAircraftId;
        }
        if (Selected >= 0) PC->InspectedForeignServiceId = -1;
        else Selected = PC->InspectedForeignServiceId;
    }
    NativeVehicleService.Select(VehicleServiceTarget(Selected < 0 ? UINT32_MAX : static_cast<uint32>(Selected)));
}

const TtdNativeVehicleService::FState* ATtdGameWorldActor::GetNativeVehicleService(uint32 VehicleId) const
{
    const auto Target = VehicleServiceTarget(VehicleId);
    return Target.IsValid() && Target == NativeVehicleService.Selected.Target ? &NativeVehicleService : nullptr;
}

bool ATtdGameWorldActor::RequestNativeVehicleServiceChange(const TtdNativeVehicleService::FSelection& Selection,
    TtdNativeVehicleService::EAction Action, bool bControl)
{
    const auto* State = GetNativeVehicleService(Selection.Target.VehicleId);
    TtdNativeVehicleService::FChange Change;
    if (!State || State->Selected != Selection || State->Busy() ||
        !TtdNativeVehicleService::MakeChange(State->Record, Action, bControl, Change)) return false;

    // Capture the selection by value. A later selection (even A -> B -> A) must
    // never inherit an edit queued behind another native request.
    auto Submit = [this, Selection, Change]()
    {
        const auto* Current = GetNativeVehicleService(Selection.Target.VehicleId);
        if (!Current || Current->Selected != Selection || !NativeOpenTTDClient ||
            !NativeOpenTTDClient->RequestVehicleService(Selection.Target, &Change)) return false;
        NativeVehicleService.bChangeQueued = false;
        NativeVehicleService.ChangeSequence = NativeOpenTTDClient->GetOutstandingSequence();
        return true;
    };
    auto Cancel = [this, Selection]()
    {
        if (NativeVehicleService.Selected == Selection) NativeVehicleService.bChangeQueued = false;
    };
    NativeVehicleService.bChangeQueued = true;
    const bool bAccepted = SubmitOrQueueNativeAction(MoveTemp(Submit), TEXT("Updating service interval."),
        TEXT("OpenTTD could not accept this vehicle service change."), UINT32_MAX, Cancel);
    if (!bAccepted) Cancel();
    return bAccepted;
}

void ATtdGameWorldActor::SetNativeWaypointCatchment(uint32 WaypointId, bool bVisible)
{
    if (bVisible) NativeWaypointCatchmentId = WaypointId;
    else if (NativeWaypointCatchmentId == WaypointId) NativeWaypointCatchmentId = UINT32_MAX;
    RebuildNativeOpenTTDWorld();
}

void ATtdGameWorldActor::SetNativeTownAuthorityZone(uint32 TownId, bool bVisible)
{
    if (TownId >= UINT16_MAX) return;

    if (bVisible)
    {
        if (NativeTownAuthorityZoneTownId == TownId) return;
        NativeTownAuthorityZoneTownId = TownId;
        RequestNativeEntityDirectory();
        RequestNativeTownDetail(TownId, false);
    }
    else if (NativeTownAuthorityZoneTownId == TownId)
    {
        NativeTownAuthorityZoneTownId = UINT32_MAX;
    }
    else
    {
        return;
    }
    bNativeAuthorityOverviewRefreshPending = true;
    RequestNativeMapOverview();
    if (NativeOpenTTDSnapshot.Tiles.Num() > 0) RebuildNativeOpenTTDWorld();
}

void ATtdGameWorldActor::SetNativeTownCatchment(uint32 TownId, bool bVisible)
{
    if (TownId >= UINT16_MAX) return;
    if (bVisible)
    {
        if (NativeTownCatchmentTownId == TownId) return;
        NativeTownCatchmentTownId = TownId;
    }
    else if (NativeTownCatchmentTownId == TownId)
    {
        NativeTownCatchmentTownId = UINT32_MAX;
    }
    else
    {
        return;
    }

    // The selected town is part of each region request. Discard old chunks so
    // the next neighbourhood stream recomputes per-tile service status.
    NativeChunkCache.Reset();
    NativeDirtyChunks.Reset();
    for (Ttd3dBridge::TileRecord& Tile : NativeOpenTTDSnapshot.Tiles)
        Tile.town_catchment = static_cast<uint8>(Ttd3dBridge::TownCatchmentHighlight::None);
    NativeTileHash = UINT32_MAX;
    NativeRequestIntervalSeconds = 1.0f;
    RebuildNativeOpenTTDWorld();
}

bool ATtdGameWorldActor::RequestNativeTownDetail(uint32 TownId, bool bForceRefresh)
{
    if (!NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() || TownId > UINT16_MAX) return false;
    if (!bForceRefresh && ((bNativeTownDetailPending && NativeTownDetailRequestedId == TownId) ||
        (NativeTownDetailId == TownId && NativeTownDetail.valid != 0 && NativeTownDetailRequestedId == UINT32_MAX)))
        return true;
    NativeTownDetailRequestedId = TownId;
    if (bForceRefresh && NativeTownDetailId != TownId)
    {
        NativeTownDetail = Ttd3dBridge::TownDetailRecord{};
        NativeTownDetailId = UINT32_MAX;
    }
    if (!NativeOpenTTDClient->HasOutstandingRequest())
        bNativeTownDetailPending = NativeOpenTTDClient->RequestTownDetail(TownId);
    return true;
}

bool ATtdGameWorldActor::RequestNativeIndustryDetail(uint32 IndustryId, bool bForceRefresh)
{
    if (!NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() || IndustryId > UINT16_MAX) return false;
    if (!bForceRefresh && ((bNativeIndustryDetailPending && NativeIndustryDetailRequestedId == IndustryId) ||
        (NativeIndustryDetailId == IndustryId && NativeIndustryDetail.valid != 0 && NativeIndustryDetailRequestedId == UINT32_MAX)))
        return true;
    NativeIndustryDetailRequestedId = IndustryId;
    if (bForceRefresh && NativeIndustryDetailId != IndustryId)
    {
        NativeIndustryDetail = Ttd3dBridge::IndustryDetailRecord{};
        NativeIndustryDetailId = UINT32_MAX;
    }
    if (!NativeOpenTTDClient->HasOutstandingRequest())
        bNativeIndustryDetailPending = NativeOpenTTDClient->RequestIndustryDetail(IndustryId);
    return true;
}

bool ATtdGameWorldActor::RequestNativeTownAction(uint32 TownId, uint8 Action, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || TownId > UINT16_MAX || Action >= Ttd3dBridge::MAX_TOWN_ACTIONS) return false;
    if (bQuoteOnly) bNativeTownActionQuoteValid = false;
    return SubmitOrQueueNativeAction(
        [this, TownId, Action, bQuoteOnly]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestDoTownAction(TownId, Action, bQuoteOnly); },
        bQuoteOnly ? TEXT("Sent OpenTTD Local Authority cost quote.") : TEXT("Sent OpenTTD Local Authority action."),
        TEXT("OpenTTD is busy or rejected the Local Authority request."));
}

bool ATtdGameWorldActor::RequestNativeTownRename(uint32 TownId, const FString& Name)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || TownId > UINT16_MAX ||
        NativeOpenTTDSnapshot.NativeGameMode != 2 || NativeTownRenamePendingNames.Contains(TownId)) return false;
    NativeTownRenamePendingNames.Add(TownId, Name);
    if (SubmitOrQueueNativeAction(
        [this, TownId, Name]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestRenameTown(TownId, Name); },
        TEXT("Submitted Scenario Editor town rename."),
        TEXT("OpenTTD could not submit the Scenario Editor town rename."), TownId))
    {
        return true;
    }
    NativeTownRenamePendingNames.Remove(TownId);
    NativeTownRenameAwaitingReadbackIds.Remove(TownId);
    return false;
}

bool ATtdGameWorldActor::RequestNativeTownExpansion(uint32 TownId, uint8 Mode)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || TownId > UINT16_MAX || Mode > 2 || NativeOpenTTDSnapshot.NativeGameMode != 2) return false;
    return SubmitOrQueueNativeAction(
        [this, TownId, Mode]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestExpandTown(TownId, Mode); },
        TEXT("Submitted Scenario Editor town expansion."), TEXT("OpenTTD could not submit town expansion."), TownId);
}

bool ATtdGameWorldActor::RequestNativeTownDeletion(uint32 TownId)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || TownId > UINT16_MAX || NativeOpenTTDSnapshot.NativeGameMode != 2) return false;
    return SubmitOrQueueNativeAction(
        [this, TownId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestDeleteTown(TownId); },
        TEXT("Submitted Scenario Editor town deletion."), TEXT("OpenTTD could not submit town deletion."), TownId);
}

FString ATtdGameWorldActor::GetNativeTownRenameDisplayName(uint32 TownId) const
{
    if (const FString* PendingName = NativeTownRenamePendingNames.Find(TownId)) return *PendingName;
    if (const auto* Detail = GetNativeTownDetail(TownId)) return UTF8_TO_TCHAR(Detail->name);
    return FString();
}

bool ATtdGameWorldActor::IsNativeTownRenamePending(uint32 TownId) const
{
    return NativeTownRenamePendingNames.Contains(TownId);
}

const Ttd3dBridge::TownDetailRecord* ATtdGameWorldActor::GetNativeTownDetail(uint32 TownId) const
{
    return (NativeTownDetailId == TownId && NativeTownDetail.valid != 0) ? &NativeTownDetail : nullptr;
}

bool ATtdGameWorldActor::IsNativeTownDetailLoading(uint32 TownId) const
{
    return NativeTownDetailRequestedId == TownId || (bNativeTownDetailPending && NativeTownDetailId != TownId);
}

const Ttd3dBridge::IndustryDetailRecord* ATtdGameWorldActor::GetNativeIndustryDetail(uint32 IndustryId) const
{
    return (NativeIndustryDetailId == IndustryId && NativeIndustryDetail.valid != 0) ? &NativeIndustryDetail : nullptr;
}

bool ATtdGameWorldActor::IsNativeIndustryDetailLoading(uint32 IndustryId) const
{
    return NativeIndustryDetailRequestedId == IndustryId || (bNativeIndustryDetailPending && NativeIndustryDetailId != IndustryId);
}

bool ATtdGameWorldActor::HasNativeTownActionQuote(uint32 TownId, uint8 Action, int64& OutCost, bool& bOutAllowed, FString& OutError) const
{
    if (!bNativeTownActionQuoteValid || NativeTownActionQuoteTownId != TownId || NativeTownActionQuoteAction != Action) return false;
    OutCost = NativeTownActionQuoteCost;
    bOutAllowed = bNativeTownActionQuoteAllowed;
    OutError = NativeTownActionQuoteError;
    return true;
}

FString ATtdGameWorldActor::GetLastNativeTownActionFeedback(uint32 TownId) const
{
    return NativeTownActionFeedbackTownId == TownId ? NativeTownActionFeedback : FString();
}

bool ATtdGameWorldActor::RequestNativeSetVehicleGroupFlag(uint16 GroupId, uint8 Flag, bool bValue, bool bRecursive)
{
    return SubmitOrQueueNativeAction([this, GroupId, Flag, bValue, bRecursive]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSetVehicleGroupFlag(GroupId, Flag, bValue, bRecursive); },
        TEXT("Sent native vehicle group setting request."), TEXT("OpenTTD rejected the group setting or is busy."));
}

bool ATtdGameWorldActor::RequestNativeSetVehicleGroupParent(uint16 GroupId, uint16 ParentGroupId)
{
    return SubmitOrQueueNativeAction([this, GroupId, ParentGroupId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSetVehicleGroupParent(GroupId, ParentGroupId); },
        TEXT("Sent native group hierarchy request."), TEXT("OpenTTD rejected the group parent or is busy."));
}

bool ATtdGameWorldActor::RequestNativeVehicleClearOrders(uint32 VehicleId)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestClearVehicleOrders(VehicleId))
    {
        if (QueueNativeAction([this, VehicleId]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestClearVehicleOrders(VehicleId); },
                TEXT("Sent native request to clear vehicle orders."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try clearing vehicle orders again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native request to clear vehicle orders."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeMoveVehicleOrder(uint32 VehicleId, uint16 FromIndex, uint16 ToIndex)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestMoveVehicleOrder(VehicleId, FromIndex, ToIndex))
    {
        if (QueueNativeAction([this, VehicleId, FromIndex, ToIndex]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestMoveVehicleOrder(VehicleId, FromIndex, ToIndex); },
                TEXT("Sent native vehicle order reordering request."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try reordering the vehicle's orders again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native vehicle order reordering request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeDeleteVehicleOrder(uint32 VehicleId, uint16 OrderIndex)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestDeleteVehicleOrder(VehicleId, OrderIndex))
    {
        if (QueueNativeAction([this, VehicleId, OrderIndex]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestDeleteVehicleOrder(VehicleId, OrderIndex); },
                TEXT("Sent native vehicle order deletion request."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try deleting the vehicle order again shortly."));
        return false;
    }
    SetToast(TEXT("Sent native vehicle order deletion request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeSkipToVehicleOrder(uint32 VehicleId, uint16 OrderIndex)
{
    return SubmitOrQueueNativeAction([this, VehicleId, OrderIndex]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSkipToVehicleOrder(VehicleId, OrderIndex); },
        TEXT("Sent native skip-to-order request."), TEXT("OpenTTD is busy or rejected the skip-to-order request."));
}

bool ATtdGameWorldActor::RequestNativeModifyVehicleOrder(uint32 VehicleId, uint16 OrderIndex, uint8 ModifyFlag, uint16 Data)
{
    return SubmitOrQueueNativeAction([this, VehicleId, OrderIndex, ModifyFlag, Data]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestModifyVehicleOrder(VehicleId, OrderIndex, ModifyFlag, Data); },
        TEXT("Sent native order modification request."), TEXT("OpenTTD is busy or rejected the order modification request."));
}

bool ATtdGameWorldActor::RequestNativeChangeVehicleTimetable(uint32 VehicleId, uint16 OrderIndex, uint8 TimetableFlag, uint16 Data)
{
    return SubmitOrQueueNativeAction([this, VehicleId, OrderIndex, TimetableFlag, Data]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestChangeVehicleTimetable(VehicleId, OrderIndex, TimetableFlag, Data); },
        TEXT("Sent native timetable change request."), TEXT("OpenTTD is busy or rejected the timetable request."));
}

bool ATtdGameWorldActor::RequestNativeBulkChangeVehicleTimetable(uint32 VehicleId, uint8 TimetableFlag, uint16 Data)
{
    return SubmitOrQueueNativeAction([this, VehicleId, TimetableFlag, Data]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestBulkChangeVehicleTimetable(VehicleId, TimetableFlag, Data); },
        TEXT("Queued native bulk timetable update."), TEXT("Could not queue native bulk timetable update."));
}

bool ATtdGameWorldActor::RequestNativeSetVehicleTimetableAutofill(uint32 VehicleId, bool bEnable, bool bPreserveWaitTime)
{
    return SubmitOrQueueNativeAction([this, VehicleId, bEnable, bPreserveWaitTime]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSetVehicleTimetableAutofill(VehicleId, bEnable, bPreserveWaitTime); },
        TEXT("Queued native timetable autofill change."), TEXT("Could not queue native timetable autofill change."));
}

bool ATtdGameWorldActor::RequestNativeSetVehicleOnTime(uint32 VehicleId, bool bApplyToSharedVehicles)
{
    return SubmitOrQueueNativeAction([this, VehicleId, bApplyToSharedVehicles]()
        { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSetVehicleOnTime(VehicleId, bApplyToSharedVehicles); },
        TEXT("Queued native timetable reset."), TEXT("Could not queue native timetable reset."));
}

bool ATtdGameWorldActor::RequestNativeSetTimetableStart(uint32 VehicleId, int32 Year, uint8 Month, uint8 Day, bool bApplyToSharedVehicles)
{
    return SubmitOrQueueNativeAction([this, VehicleId, Year, Month, Day, bApplyToSharedVehicles]()
        { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSetTimetableStart(VehicleId, Year, Month, Day, bApplyToSharedVehicles); },
        TEXT("Queued native timetable start date."), TEXT("Could not queue native timetable start date."));
}

bool ATtdGameWorldActor::RequestNativeSetVehicleOrderRefit(uint32 VehicleId, uint16 OrderIndex, uint8 CargoType)
{
    return SubmitOrQueueNativeAction([this, VehicleId, OrderIndex, CargoType]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSetVehicleOrderRefit(VehicleId, OrderIndex, CargoType); },
        TEXT("Sent native order refit request."), TEXT("OpenTTD is busy or rejected the order refit request."));
}

bool ATtdGameWorldActor::RequestNativeRailLine(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint8 Track, bool bRemoveMode, uint8 RailType, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    RailType = GetNativeRailTypeForBuild(RailType);
    const TCHAR* ToastText = bQuoteOnly
        ? (bRemoveMode ? TEXT("Sent native rail removal quote request.") : TEXT("Sent native rail construction quote request."))
        : (bRemoveMode ? TEXT("Sent native rail removal drag request.") : TEXT("Sent native rail construction drag request."));
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestRailLine(Start.x, Start.y, End.x, End.y, Track, bRemoveMode, RailType, bQuoteOnly))
    {
        if (QueueNativeAction([this, Start, End, Track, bRemoveMode, RailType, bQuoteOnly]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestRailLine(Start.x, Start.y, End.x, End.y, Track, bRemoveMode, RailType, bQuoteOnly); },
                ToastText)) return true;
        SetToast(TEXT("OpenTTD is processing another request; try the rail drag again shortly."));
        return false;
    }
    SetToast(ToastText);
    return true;
}

bool ATtdGameWorldActor::RequestNativeSignal(ttd3d::sim::TileCoord Tile, uint8 SignalType, uint8 SignalVariant, bool bRemoveMode, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    const Ttd3dBridge::TileRecord* NativeTile = NativeOpenTTDSnapshot.Tiles.FindByPredicate(
        [Tile](const Ttd3dBridge::TileRecord& Record) { return Record.x == Tile.x && Record.y == Tile.y; });
    if (!NativeTile || NativeTile->rail_track_bits == 0)
    {
        SetToast(TEXT("A native rail track is required on this tile before placing a signal."));
        return false;
    }
    uint8 Track = 0;
    while (Track < 6 && (NativeTile->rail_track_bits & (1u << Track)) == 0) ++Track;
	if (Track >= 6 || !PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestSignal(Tile.x, Tile.y, Track, SignalType, SignalVariant, bRemoveMode, bQuoteOnly))
    {
		if (Track < 6 && QueueNativeAction([this, Tile, Track, SignalType, SignalVariant, bRemoveMode, bQuoteOnly]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSignal(Tile.x, Tile.y, Track, SignalType, SignalVariant, bRemoveMode, bQuoteOnly); },
				bRemoveMode ? TEXT("Sent native signal removal request.") : TEXT("Sent native signal construction request."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try the signal action again shortly."));
        return false;
    }
    SetToast(bRemoveMode ? TEXT("Sent native signal removal request.") : TEXT("Sent native signal construction request."));
    return true;
}

bool ATtdGameWorldActor::RequestNativeSignalLine(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End,
    uint8 Track, uint8 SignalType, uint8 SignalVariant, bool bAutofill, bool bRemoveMode, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || Track >= 6 || SignalType >= 6 || SignalVariant >= 2)
        return false;
    auto Submit = [this, Start, End, Track, SignalType, SignalVariant, bAutofill, bRemoveMode, bQuoteOnly]()
    {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestSignalLine(
            Start.x, Start.y, End.x, End.y, Track, SignalType, SignalVariant,
            bAutofill, bRemoveMode, bQuoteOnly);
    };
    const FString Action = bRemoveMode ? TEXT("signal removal drag") : TEXT("signal construction drag");
    if (SubmitOrQueueNativeAction(MoveTemp(Submit), FString::Printf(TEXT("Sent native %s."), *Action),
            TEXT("OpenTTD could not accept the signal drag.")))
    {
        return true;
    }
    return false;
}

bool ATtdGameWorldActor::RequestNativePause(bool bPause)
{
    return SubmitOrQueueNativeAction([this, bPause]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestPause(bPause); },
        bPause ? TEXT("Pausing OpenTTD...") : TEXT("Resuming OpenTTD..."), TEXT("OpenTTD is busy; try changing pause again."));
}

bool ATtdGameWorldActor::RequestNativeFastForward(bool bEnable)
{
    if (NativeFastForwardRequestState.IsRequested(bEnable)) return true;
    const bool bWasRequestOutstanding = NativeOpenTTDClient && NativeOpenTTDClient->HasOutstandingRequest();
    const bool bWasActionQueued = !PendingNativeActions.IsEmpty();
    if (!SubmitOrQueueNativeAction(
            [this, bEnable]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestFastForward(bEnable); },
            bEnable ? TEXT("Enabling OpenTTD fast forward...") : TEXT("Restoring OpenTTD normal speed..."),
            TEXT("OpenTTD is busy; try changing game speed again."), UINT32_MAX, {}, true, bEnable))
    {
        return false;
    }
    if (!bWasRequestOutstanding && !bWasActionQueued && NativeOpenTTDClient->HasOutstandingRequest())
        NativeFastForwardRequestState.TrackSubmitted(NativeOpenTTDClient->GetOutstandingSequence(),
            NativeOpenTTDClient->GetConnectedServerEpoch(), bEnable);
    else
        NativeFastForwardRequestState.SetRequested(bEnable);
    return true;
}

bool ATtdGameWorldActor::RequestNativeFastForwardTab(bool bHeld)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected()) return false;

    if (bHeld)
    {
        NativeFastForwardTabHold.BeginHold();
        NativeFastForwardReleaseFence.BeginHold();
    }
    else
    {
        NativeFastForwardTabHold.BeginRelease();
    }

    bool bFastForwardActionQueued = false;
    for (const FPendingNativeAction& Action : PendingNativeActions)
        bFastForwardActionQueued |= Action.bFastForwardState;

    if (!bHeld && NativeFastForwardTabHold.CompleteReleaseIfConverged(!NativeOpenTTDSnapshot.bFastForward,
        NativeOpenTTDClient->HasOutstandingRequest(), bFastForwardActionQueued,
        NativeFastForwardReleaseFence.RequiresAcknowledgedNormalSpeed()))
    {
        NativeFastForwardRequestState.SetRequested(false);
        return true;
    }

    if (!bHeld && (NativeOpenTTDClient->HasOutstandingRequest() || bFastForwardActionQueued)) return false;

    if (NativeFastForwardRequestState.IsRequested(bHeld) &&
        !(!bHeld && NativeFastForwardReleaseFence.RequiresAcknowledgedNormalSpeed()))
    {
        return true;
    }

    if (!NativeFastForwardRequestState.HasRequestedState() &&
        !NativeFastForwardReleaseFence.RequiresAcknowledgedNormalSpeed() &&
        !NativeOpenTTDClient->HasOutstandingRequest() &&
        NativeOpenTTDSnapshot.bFastForward == bHeld)
    {
        if (bHeld)
        {
            NativeFastForwardRequestState.SetRequested(true);
            return true;
        }
        NativeFastForwardRequestState.SetRequested(false);
        return true;
    }

    const bool bWasRequestOutstanding = NativeOpenTTDClient->HasOutstandingRequest();
    const bool bWasActionQueued = !PendingNativeActions.IsEmpty();
    if (!SubmitOrQueueNativeAction(
            [this, bHeld]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestFastForward(bHeld); },
            bHeld ? TEXT("Enabling OpenTTD fast forward...") : TEXT("Restoring OpenTTD normal speed..."),
            TEXT("OpenTTD is busy; try changing game speed again."), UINT32_MAX, {}, true, bHeld))
    {
        return false;
    }
    if (!bWasRequestOutstanding && !bWasActionQueued && NativeOpenTTDClient->HasOutstandingRequest())
        NativeFastForwardRequestState.TrackSubmitted(NativeOpenTTDClient->GetOutstandingSequence(),
            NativeOpenTTDClient->GetConnectedServerEpoch(), bHeld);
    else
        NativeFastForwardRequestState.SetRequested(bHeld);
    return true;
}

void ATtdGameWorldActor::CancelNativeFastForwardTabHold()
{
    NativeFastForwardTabHold.Cancel();
    NativeFastForwardRequestState.Invalidate();
    NativeFastForwardReleaseFence.Reset();

    for (int32 Index = PendingNativeActions.Num() - 1; Index >= 0; --Index)
    {
        if (!PendingNativeActions[Index].bFastForwardState) continue;
        TFunction<void()> OnDiscard = MoveTemp(PendingNativeActions[Index].OnDiscard);
        PendingNativeActions.RemoveAt(Index, 1, EAllowShrinking::No);
        if (OnDiscard) OnDiscard();
    }
}
bool ATtdGameWorldActor::RequestNativeRailStation(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint8 Axis, uint8 TrackCount, bool bRemoveMode, uint8 RailType, bool bQuoteOnly, uint32 JoinStationId, bool bAdjacent, bool bQueueWhenBusy, bool bUseExactRailType, uint32 ExpectedMapGeneration)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    if (!bUseExactRailType) RailType = GetNativeRailTypeForBuild(RailType);
    const int32 Length = Axis == 0 ? FMath::Abs(End.x - Start.x) + 1 : FMath::Abs(End.y - Start.y) + 1;
    const int32 Width = Axis == 0 ? FMath::Abs(End.y - Start.y) + 1 : FMath::Abs(End.x - Start.x) + 1;
    if (Axis >= 2 || TrackCount < 1 || TrackCount > 64 || Width != TrackCount || Length < 1 || Length > 64)
    {
        SetToast(TEXT("Rail station rectangle must be up to 64 tiles long and wide."));
        return false;
    }
    if (!PendingNativeActions.IsEmpty() || !NativeOpenTTDClient->RequestRailStation(Start.x, Start.y, End.x, End.y, Axis, TrackCount, bRemoveMode, RailType, bQuoteOnly, JoinStationId, bAdjacent, ExpectedMapGeneration))
    {
        if (!bQueueWhenBusy)
        {
            SetToast(TEXT("OpenTTD is busy; the selected station join was cancelled. Try again."));
            return false;
        }
        const FString SuccessMessage = FString::Printf(TEXT("Sent native %s request (%u platform%s, %d tiles)."),
            bQuoteOnly ? TEXT("rail station cost quote") : bRemoveMode ? TEXT("rail station removal") : TEXT("rail station construction"), TrackCount,
            TrackCount == 1 ? TEXT("") : TEXT("s"), Length);
        if (QueueNativeAction([this, Start, End, Axis, TrackCount, bRemoveMode, RailType, bQuoteOnly, JoinStationId, bAdjacent, ExpectedMapGeneration]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestRailStation(Start.x, Start.y, End.x, End.y, Axis, TrackCount, bRemoveMode, RailType, bQuoteOnly, JoinStationId, bAdjacent, ExpectedMapGeneration); },
                SuccessMessage)) return true;
        SetToast(TEXT("OpenTTD is processing another request; try the station action again shortly."));
        return false;
    }
    SetToast(FString::Printf(TEXT("Sent native %s request (%u platform%s, %d tiles)."),
        bQuoteOnly ? TEXT("rail station cost quote") : bRemoveMode ? TEXT("rail station removal") : TEXT("rail station construction"), TrackCount,
        TrackCount == 1 ? TEXT("") : TEXT("s"), Length));
    return true;
}

bool ATtdGameWorldActor::RequestNativeRailStationJoinCandidates(ttd3d::sim::TileCoord Start,
    ttd3d::sim::TileCoord End, uint8 Axis, uint8 TrackCount, uint8 RailType, uint32 ExpectedMapGeneration)
{
    return bNativeOpenTTDViewActive && NativeOpenTTDClient &&
        NativeOpenTTDClient->RequestRailStationJoinCandidates(Start.x, Start.y, End.x, End.y, Axis, TrackCount,
            RailType, ExpectedMapGeneration);
}

uint32 ATtdGameWorldActor::GetNativeOpenTTDServerEpoch() const
{
    return NativeOpenTTDClient ? NativeOpenTTDClient->GetConnectedServerEpoch() : 0;
}

bool ATtdGameWorldActor::RequestNativeRailWaypoint(ttd3d::sim::TileCoord Tile, uint8 Axis, uint8 TrackCount, bool bRemoveMode, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || Axis > 1 || TrackCount == 0 || TrackCount > 64) return false;
    auto Submit = [this, Tile, Axis, TrackCount, bRemoveMode, bQuoteOnly]()
    {
        return NativeOpenTTDClient && (bRemoveMode
            ? NativeOpenTTDClient->RequestRemoveRailWaypoint(Tile.x, Tile.y, Axis, TrackCount, bQuoteOnly)
            : NativeOpenTTDClient->RequestBuildRailWaypoint(Tile.x, Tile.y, Axis, TrackCount, bQuoteOnly));
    };
    const TCHAR* Action = bRemoveMode ? TEXT("removal") : (bQuoteOnly ? TEXT("cost quote") : TEXT("construction"));
    const FString Message = FString::Printf(TEXT("Sent native rail waypoint %s request at (%d, %d), %u parallel track%s."),
        Action, Tile.x, Tile.y, TrackCount,
        TrackCount == 1 ? TEXT("") : TEXT("s"));
    if (!PendingNativeActions.IsEmpty() || !Submit())
    {
        if (QueueNativeAction(Submit, Message)) return true;
        SetToast(TEXT("OpenTTD is busy; try the waypoint action again."));
        return false;
    }
    SetToast(Message);
    return true;
}

bool ATtdGameWorldActor::RequestNativeRailWaypointPreview(ttd3d::sim::TileCoord Tile, uint8 Axis, uint8 TrackCount)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || Axis > 1 || TrackCount == 0 || TrackCount > 64 ||
        NativeOpenTTDClient->HasOutstandingRequest() || !PendingNativeActions.IsEmpty()) return false;
    if (!NativeOpenTTDClient->RequestQueryRailWaypointCost(Tile.x, Tile.y, Axis, TrackCount)) return false;
    NativeWaypointPreviewTile = Tile;
    NativeWaypointPreviewAxis = Axis;
    NativeWaypointPreviewTrackCount = TrackCount;
    NativeWaypointPreviewCost = 0;
    bNativeWaypointPreviewValid = false;
    bNativeWaypointPreviewPending = true;
    return true;
}

bool ATtdGameWorldActor::GetNativeRailWaypointPreview(ttd3d::sim::TileCoord Tile, uint8 Axis, uint8 TrackCount, int64& OutCost, bool& bOutPending) const
{
    if (Tile.x != NativeWaypointPreviewTile.x || Tile.y != NativeWaypointPreviewTile.y || Axis != NativeWaypointPreviewAxis ||
        TrackCount != NativeWaypointPreviewTrackCount) return false;
    bOutPending = bNativeWaypointPreviewPending;
    if (!bNativeWaypointPreviewValid) return false;
    OutCost = NativeWaypointPreviewCost;
    return true;
}

bool ATtdGameWorldActor::RequestNativeRoad(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint8 Axis, bool bRemoveMode, uint8 RoadType, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient)
    {
        return false;
    }
	const bool bSubmitted = PendingNativeActions.IsEmpty() && NativeOpenTTDClient->RequestRoadLine(Start.x, Start.y, End.x, End.y, Axis, bRemoveMode, GetNativeRoadTypeForBuild(RoadType), bQuoteOnly);
    if (!bSubmitted)
    {
		if (Axis < 2 && QueueNativeAction([this, Start, End, Axis, bRemoveMode, RoadType, bQuoteOnly]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestRoadLine(Start.x, Start.y, End.x, End.y, Axis, bRemoveMode, GetNativeRoadTypeForBuild(RoadType), bQuoteOnly); },
				bQuoteOnly ? TEXT("Sent native road quote request.") : bRemoveMode ? TEXT("Sent native road removal request.") : TEXT("Sent native road construction request."))) return true;
        SetToast(TEXT("OpenTTD is processing another request; try the road action again shortly."));
    }
    else
    {
		SetToast(bQuoteOnly ? TEXT("Sent native road quote request.") : bRemoveMode ? TEXT("Sent native road removal request.") : TEXT("Sent native road construction request."));
    }
    return bSubmitted;
}

bool ATtdGameWorldActor::RequestNativeRailConversion(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint8 RailType, bool bDiagonal)
{
    RailType = GetNativeRailTypeForBuild(RailType);
    return SubmitOrQueueNativeAction([this, Start, End, RailType, bDiagonal]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestConvertRailArea(Start.x, Start.y, End.x, End.y, RailType, bDiagonal);
    }, TEXT("Sent native rail conversion request."), TEXT("OpenTTD is busy or rejected the rail conversion area."));
}

bool ATtdGameWorldActor::RequestNativeRoadConversion(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint8 RoadType, bool bDiagonal)
{
    RoadType = GetNativeRoadTypeForBuild(RoadType);
    return SubmitOrQueueNativeAction([this, Start, End, RoadType, bDiagonal]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestConvertRoadArea(Start.x, Start.y, End.x, End.y, RoadType, bDiagonal);
    }, TEXT("Sent native road/tram conversion request."), TEXT("OpenTTD is busy or rejected the road conversion area."));
}

bool ATtdGameWorldActor::RequestNativeDockPreview(ttd3d::sim::TileCoord Tile)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || NativeOpenTTDClient->HasOutstandingRequest() ||
        !PendingNativeActions.IsEmpty() || NativeOpenTTDSnapshot.MapGeneration == 0 || GetNativeOpenTTDServerEpoch() == 0) return false;
    if (!NativeOpenTTDClient->RequestBuildDock(Tile.x, Tile.y, true)) return false;
    NativeDockPreview.Begin(NativeOpenTTDClient->GetOutstandingSequence(), Tile.x, Tile.y,
        NativeOpenTTDSnapshot.MapGeneration, GetNativeOpenTTDServerEpoch());
    return true;
}

bool ATtdGameWorldActor::RequestNativeConversionPreview(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, bool bRoad, uint8 Type, bool bDiagonal)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || NativeOpenTTDClient->HasOutstandingRequest() || !PendingNativeActions.IsEmpty()) return false;
    Type = bRoad ? GetNativeRoadTypeForBuild(Type) : GetNativeRailTypeForBuild(Type);
    const bool bSubmitted = bRoad
        ? NativeOpenTTDClient->RequestQueryRoadConversionCost(Start.x, Start.y, End.x, End.y, Type, bDiagonal)
        : NativeOpenTTDClient->RequestQueryRailConversionCost(Start.x, Start.y, End.x, End.y, Type, bDiagonal);
    if (!bSubmitted) return false;
    NativeConversionPreviewStart = Start;
    NativeConversionPreviewEnd = End;
    bNativeConversionPreviewRoad = bRoad;
    NativeConversionPreviewType = Type;
    bNativeConversionPreviewDiagonal = bDiagonal;
    NativeConversionPreviewCost = 0;
    bNativeConversionPreviewValid = false;
    bNativeConversionPreviewResolved = false;
    bNativeConversionPreviewPending = true;
    return true;
}

bool ATtdGameWorldActor::GetNativeConversionPreview(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, bool bRoad, uint8 Type, bool bDiagonal, int64& OutCost, bool& bOutPending, bool& bOutResolved) const
{
    const uint8 EffectiveType = bRoad ? GetNativeRoadTypeForBuild(Type) : GetNativeRailTypeForBuild(Type);
    if (Start.x != NativeConversionPreviewStart.x || Start.y != NativeConversionPreviewStart.y ||
        End.x != NativeConversionPreviewEnd.x || End.y != NativeConversionPreviewEnd.y ||
        bRoad != bNativeConversionPreviewRoad || EffectiveType != NativeConversionPreviewType ||
        bDiagonal != bNativeConversionPreviewDiagonal) { bOutPending = false; bOutResolved = false; return false; }
    bOutPending = bNativeConversionPreviewPending;
    bOutResolved = bNativeConversionPreviewResolved;
    if (!bNativeConversionPreviewValid) return false;
    OutCost = NativeConversionPreviewCost;
    return true;
}

bool ATtdGameWorldActor::RequestNativeTerraform(ttd3d::sim::TileCoord Tile, uint8 Slope, bool bRaise)
{
    return SubmitOrQueueNativeAction([this, Tile, Slope, bRaise]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestTerraform(Tile.x, Tile.y, Slope, bRaise); },
        bRaise ? TEXT("OpenTTD terrain raise requested") : TEXT("OpenTTD terrain lower requested"), TEXT("OpenTTD is busy or rejected the terrain change."));
}

bool ATtdGameWorldActor::RequestNativeLevelLand(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, bool bDiagonal, bool bQuoteOnly)
{
    return SubmitOrQueueNativeAction([this, Start, End, bDiagonal, bQuoteOnly]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestLevelLand(Start.x, Start.y, End.x, End.y, bDiagonal, bQuoteOnly); },
        bQuoteOnly ? TEXT("OpenTTD land leveling estimate requested") : TEXT("OpenTTD land leveling requested"), TEXT("OpenTTD is busy or rejected the leveling area."));
}

bool ATtdGameWorldActor::BuyLandArea(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, bool bDiagonal, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, Start, End, bDiagonal, bQuoteOnly]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuyLandArea(Start.x, Start.y, End.x, End.y, bDiagonal, bQuoteOnly);
    }, bQuoteOnly ? TEXT("OpenTTD land purchase quote requested") : TEXT("OpenTTD land purchase requested"), TEXT("OpenTTD is busy or rejected the land area."));
}

bool ATtdGameWorldActor::PlantNativeTreeArea(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint8 TreeType, bool bDiagonal, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, Start, End, TreeType, bDiagonal, bQuoteOnly]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestPlantTreeArea(Start.x, Start.y, End.x, End.y, TreeType, bDiagonal, bQuoteOnly);
    }, bQuoteOnly ? TEXT("OpenTTD tree planting quote requested") : TEXT("OpenTTD tree planting requested"), TEXT("OpenTTD is busy or rejected the tree planting area."));
}

bool ATtdGameWorldActor::BuildNativeWaterLine(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint8 WaterKind, bool bDiagonal, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive) return false;
    const TCHAR* WaterName = WaterKind == 1 ? TEXT("sea") : WaterKind == 2 ? TEXT("river") : TEXT("canal");
    return SubmitOrQueueNativeAction([this, Start, End, WaterKind, bDiagonal, bQuoteOnly]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuildWaterLine(Start.x, Start.y, End.x, End.y, WaterKind, bDiagonal, bQuoteOnly);
    }, bQuoteOnly ? FString::Printf(TEXT("OpenTTD %s construction quote requested"), WaterName) :
        FString::Printf(TEXT("OpenTTD %s construction requested"), WaterName), TEXT("OpenTTD is busy or rejected the waterway."));
}

bool ATtdGameWorldActor::BuildNativeLock(ttd3d::sim::TileCoord Tile, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, Tile, bQuoteOnly]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuildLock(Tile.x, Tile.y, bQuoteOnly);
    }, bQuoteOnly ? TEXT("OpenTTD lock construction quote requested") : TEXT("OpenTTD lock construction requested"), TEXT("OpenTTD is busy or rejected the lock site."));
}

bool ATtdGameWorldActor::RequestNativeRemoveRoadStop(ttd3d::sim::TileCoord Tile, uint8 Width, uint8 Height, bool bTruckStop, bool bRemoveRoad, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, Tile, Width, Height, bTruckStop, bRemoveRoad, bQuoteOnly]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestRemoveRoadStop(Tile.x, Tile.y, Width, Height, bTruckStop, bRemoveRoad, bQuoteOnly);
    }, bQuoteOnly ? TEXT("OpenTTD road stop removal quote requested") : TEXT("OpenTTD road stop removal requested"), TEXT("OpenTTD is busy or rejected the road stop removal."));
}

bool ATtdGameWorldActor::RequestNativeBuildBuoy(ttd3d::sim::TileCoord Tile, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, Tile, bQuoteOnly]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuildBuoy(Tile.x, Tile.y, bQuoteOnly);
    }, bQuoteOnly ? TEXT("OpenTTD buoy quote requested") : TEXT("OpenTTD buoy construction requested"), TEXT("OpenTTD is busy or rejected the buoy site."));
}

bool ATtdGameWorldActor::RequestNativeBuildRoadWaypoint(ttd3d::sim::TileCoord Tile, uint8 Axis, uint8 Width, uint8 Height, uint32 JoinStationId, bool bAdjacent, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, Tile, Axis, Width, Height, JoinStationId, bAdjacent, bQuoteOnly]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuildRoadWaypoint(Tile.x, Tile.y, Axis, Width, Height, JoinStationId, bAdjacent, bQuoteOnly);
    }, bQuoteOnly ? TEXT("OpenTTD road waypoint quote requested") : TEXT("OpenTTD road waypoint construction requested"), TEXT("OpenTTD is busy or rejected the road waypoint."));
}

bool ATtdGameWorldActor::RequestNativeRemoveRoadWaypoint(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, Start, End, bQuoteOnly]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestRemoveRoadWaypoint(Start.x, Start.y, End.x, End.y, bQuoteOnly);
    }, bQuoteOnly ? TEXT("OpenTTD road waypoint removal quote requested") : TEXT("OpenTTD road waypoint removal requested"), TEXT("OpenTTD is busy or rejected the road waypoint removal."));
}

bool ATtdGameWorldActor::RequestNativeRenameStation(uint32 StationId, const FString& Name)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, StationId, Name]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestRenameStation(StationId, Name);
    }, TEXT("OpenTTD station rename requested"), TEXT("OpenTTD is busy or rejected the station rename."));
}

bool ATtdGameWorldActor::RequestNativeRenameDepot(uint32 DepotId, const FString& Name)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, DepotId, Name]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestRenameDepot(DepotId, Name);
    }, TEXT("OpenTTD depot rename requested"), TEXT("OpenTTD is busy or rejected the depot rename."));
}

bool ATtdGameWorldActor::RequestNativeCloneOrder(uint32 DestVehicleId, uint32 SourceVehicleId, uint8 CloneMode)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, DestVehicleId, SourceVehicleId, CloneMode]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestCloneOrder(DestVehicleId, SourceVehicleId, CloneMode);
    }, TEXT("OpenTTD order clone requested"), TEXT("OpenTTD is busy or rejected the order clone."));
}

bool ATtdGameWorldActor::RequestNativeForceTrainProceed(uint32 VehicleId)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, VehicleId]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestForceTrainProceed(VehicleId);
    }, TEXT("OpenTTD force train proceed requested"), TEXT("OpenTTD is busy or rejected the force proceed request."));
}

bool ATtdGameWorldActor::RequestNativeTurnRoadVehicle(uint32 VehicleId)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, VehicleId]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestTurnRoadVehicle(VehicleId);
    }, TEXT("OpenTTD road vehicle turnaround requested"), TEXT("OpenTTD is busy or rejected the turnaround request."));
}

bool ATtdGameWorldActor::RequestNativeOpenCloseAirport(uint32 StationId)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, StationId]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestOpenCloseAirport(StationId);
    }, TEXT("OpenTTD airport open/close requested"), TEXT("OpenTTD is busy or rejected the airport toggle."));
}

bool ATtdGameWorldActor::RequestNativeMassStartStop(ttd3d::sim::TileCoord DepotTile, bool bStart, bool bVehicleListWindow, uint8 VehicleType)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, DepotTile, bStart, bVehicleListWindow, VehicleType]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestMassStartStop(DepotTile.x, DepotTile.y, bStart, bVehicleListWindow, VehicleType);
    }, bStart ? TEXT("OpenTTD mass start requested") : TEXT("OpenTTD mass stop requested"), TEXT("OpenTTD is busy or rejected the mass start/stop request."));
}

bool ATtdGameWorldActor::RequestNativeDepotMassSell(ttd3d::sim::TileCoord DepotTile, uint8 VehicleType)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, DepotTile, VehicleType]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestDepotMassSell(DepotTile.x, DepotTile.y, VehicleType);
    }, TEXT("OpenTTD depot mass sell requested"), TEXT("OpenTTD is busy or rejected the depot mass sell request."));
}

bool ATtdGameWorldActor::RequestNativeBuildObjectArea(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, uint16 ObjectType, uint8 View, bool bDiagonal, bool bQuoteOnly)
{
    if (!bNativeOpenTTDViewActive) return false;
    return SubmitOrQueueNativeAction([this, Start, End, ObjectType, View, bDiagonal, bQuoteOnly]() {
        return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuildObjectArea(Start.x, Start.y, End.x, End.y, ObjectType, View, bDiagonal, bQuoteOnly);
    }, bQuoteOnly ? TEXT("OpenTTD object placement quote requested") : TEXT("OpenTTD object placement requested"), TEXT("OpenTTD is busy or rejected the object placement."));
}

bool ATtdGameWorldActor::RequestNativeLoan(bool bBorrow, bool bMaximum)
{
    if (!NativeOpenTTDSnapshot.bCompanyValid) return false;
    return SubmitOrQueueNativeAction([this, bBorrow, bMaximum]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestLoan(bBorrow, bMaximum); },
        bBorrow ? TEXT("OpenTTD loan increase requested") : TEXT("OpenTTD loan repayment requested"), TEXT("OpenTTD is busy or rejected the loan change."));
}

void ATtdGameWorldActor::EnsureEnvironmentLighting()
{
    UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }

    bool bHasDirLight = false;
    for (TActorIterator<ADirectionalLight> It(World); It; ++It)
    {
        bHasDirLight = true;
        break;
    }
    if (!bHasDirLight)
    {
        ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(
            FVector(0.0f, 0.0f, 5000.0f),
            FRotator(-42.0f, 32.0f, 0.0f));
        if (Sun)
        {
            if (UDirectionalLightComponent* DirComp = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
            {
                DirComp->SetIntensity(4.4f);
                DirComp->SetLightColor(FLinearColor(1.0f, 0.95f, 0.86f));
                DirComp->SetAtmosphereSunLight(true);
                DirComp->DynamicShadowDistanceMovableLight = 45000.0f;
                DirComp->DynamicShadowCascades = 4;
            }
        }
    }

    bool bHasSkyLight = false;
    for (TActorIterator<ASkyLight> It(World); It; ++It)
    {
        bHasSkyLight = true;
        break;
    }
    if (!bHasSkyLight)
    {
        ASkyLight* Sky = World->SpawnActor<ASkyLight>(FVector::ZeroVector, FRotator::ZeroRotator);
        if (Sky && Sky->GetLightComponent())
        {
            Sky->GetLightComponent()->bRealTimeCapture = true;
            Sky->GetLightComponent()->SetIntensity(0.95f);
            Sky->GetLightComponent()->LowerHemisphereColor = FLinearColor(0.22f, 0.27f, 0.30f);
        }
    }

    bool bHasAtmo = false;
    for (TActorIterator<ASkyAtmosphere> It(World); It; ++It)
    {
        bHasAtmo = true;
        break;
    }
    if (!bHasAtmo)
    {
        World->SpawnActor<ASkyAtmosphere>(FVector::ZeroVector, FRotator::ZeroRotator);
    }

    bool bHasFog = false;
    for (TActorIterator<AExponentialHeightFog> It(World); It; ++It)
    {
        bHasFog = true;
        break;
    }
    if (!bHasFog)
    {
        AExponentialHeightFog* Fog = World->SpawnActor<AExponentialHeightFog>(FVector::ZeroVector, FRotator::ZeroRotator);
        if (Fog && Fog->GetComponent())
        {
            Fog->GetComponent()->SetFogDensity(0.0018f);
            Fog->GetComponent()->SetStartDistance(14000.0f);
            Fog->GetComponent()->SetFogInscatteringColor(FLinearColor(0.58f, 0.74f, 0.92f));
        }
    }

    bool bHasPostProcess = false;
    for (TActorIterator<APostProcessVolume> It(World); It; ++It)
    {
        bHasPostProcess = true;
        break;
    }
    if (!bHasPostProcess)
    {
        APostProcessVolume* PPV = World->SpawnActor<APostProcessVolume>(FVector::ZeroVector, FRotator::ZeroRotator);
        if (PPV)
        {
            PPV->bUnbound = true;
            PPV->Settings.bOverride_AutoExposureMinBrightness = true;
            PPV->Settings.AutoExposureMinBrightness = 1.0f;
            PPV->Settings.bOverride_AutoExposureMaxBrightness = true;
            PPV->Settings.AutoExposureMaxBrightness = 1.0f;
            PPV->Settings.bOverride_AutoExposureBias = true;
            PPV->Settings.AutoExposureBias = 0.0f;
            PPV->Settings.bOverride_AmbientOcclusionIntensity = true;
            PPV->Settings.AmbientOcclusionIntensity = 0.65f;
            PPV->Settings.bOverride_AmbientOcclusionRadius = true;
            PPV->Settings.AmbientOcclusionRadius = 180.0f;
            PPV->Settings.bOverride_BloomIntensity = true;
            PPV->Settings.BloomIntensity = 0.20f;
        }
    }
}

void ATtdGameWorldActor::SetupProceduralVisuals()
{
    UMaterialInterface* VertexColorMat = CookedVertexColorMat.Get();
    if (!VertexColorMat)
    {
        VertexColorMat = LoadObject<UMaterialInterface>(
            nullptr, TEXT("/Game/Materials/M_TtdVertexColor.M_TtdVertexColor"));
    }
    if (!VertexColorMat)
    {
        VertexColorMat = LoadObject<UMaterialInterface>(
            nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
    }
    UMaterialInterface* BaseMat = VertexColorMat;

    UMaterialInterface* TerrainMat = CookedTerrainMat.Get();
    if (!TerrainMat)
    {
        TerrainMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Materials/M_TtdTerrain.M_TtdTerrain"));
    }
    const bool bUsingTerrainFallback = TerrainMat == nullptr;
    if (!TerrainMat) TerrainMat = VertexColorMat;

    UMaterialInterface* WaterMat = CookedWaterMat.Get();
    if (!WaterMat)
    {
        WaterMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Materials/M_TtdWater.M_TtdWater"));
    }
    const bool bUsingWaterFallback = WaterMat == nullptr;
    if (!WaterMat) WaterMat = TerrainMat;

    UMaterialInterface* FoliageMat = VertexColorMat;

    UMaterialInterface* RoadMat = CookedRoadMat.Get();
    if (!RoadMat)
    {
        RoadMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Materials/M_TtdRoad.M_TtdRoad"));
    }
    const bool bUsingRoadFallback = RoadMat == nullptr;
    if (!RoadMat) RoadMat = VertexColorMat;

    UMaterialInterface* BuildingMat = CookedBuildingMat.Get();
    if (!BuildingMat)
    {
        BuildingMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Materials/M_TtdBuilding.M_TtdBuilding"));
    }
    const bool bUsingBuildingFallback = BuildingMat == nullptr;
    if (!BuildingMat) BuildingMat = VertexColorMat;

    UMaterialInterface* VehicleMat = CookedVehicleMat.Get();
    if (!VehicleMat)
    {
        VehicleMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Materials/M_TtdVehicle.M_TtdVehicle"));
    }
    if (!VehicleMat) VehicleMat = BuildingMat;

    auto MaterialName = [](const UMaterialInterface* Material) -> FString
    {
        return Material != nullptr ? Material->GetPathName() : FString(TEXT("None"));
    };
    UE_LOG(LogTemp, Display,
        TEXT("TTD3D native material bindings: terrain=%s (fallback=%s), water=%s (fallback=%s), road=%s (fallback=%s), building=%s (fallback=%s), vehicle=%s, vertex-color=%s"),
        *MaterialName(TerrainMat), bUsingTerrainFallback ? TEXT("yes") : TEXT("no"),
        *MaterialName(WaterMat), bUsingWaterFallback ? TEXT("yes") : TEXT("no"),
        *MaterialName(RoadMat), bUsingRoadFallback ? TEXT("yes") : TEXT("no"),
        *MaterialName(BuildingMat), bUsingBuildingFallback ? TEXT("yes") : TEXT("no"),
        *MaterialName(VehicleMat), *MaterialName(VertexColorMat));

    UStaticMesh* CubeMesh = nullptr;
    {
        ttd3d::presentation::MeshData CrateData;
        const ttd3d::presentation::Vec3f CrateColor{0.86f, 0.62f, 0.20f};
        auto AddFace = [&](ttd3d::presentation::Vec3f A, ttd3d::presentation::Vec3f B,
                           ttd3d::presentation::Vec3f C, ttd3d::presentation::Vec3f D,
                           ttd3d::presentation::Vec3f N)
        {
            const uint32_t Base = static_cast<uint32_t>(CrateData.positions.size());
            CrateData.positions.push_back(A);
            CrateData.positions.push_back(B);
            CrateData.positions.push_back(C);
            CrateData.positions.push_back(D);
            for (int32 i = 0; i < 4; ++i)
            {
                CrateData.normals.push_back(N);
                CrateData.colors.push_back(CrateColor);
            }
            CrateData.uvs.push_back({0.0f, 0.0f});
            CrateData.uvs.push_back({1.0f, 0.0f});
            CrateData.uvs.push_back({1.0f, 1.0f});
            CrateData.uvs.push_back({0.0f, 1.0f});
            CrateData.indices.push_back(Base + 0);
            CrateData.indices.push_back(Base + 1);
            CrateData.indices.push_back(Base + 2);
            CrateData.indices.push_back(Base + 0);
            CrateData.indices.push_back(Base + 2);
            CrateData.indices.push_back(Base + 3);
        };
        constexpr float H = 50.0f;
        AddFace({-H, -H,  H}, {-H,  H,  H}, { H,  H,  H}, { H, -H,  H}, { 0,  0,  1}); // +Z
        AddFace({-H, -H, -H}, { H, -H, -H}, { H,  H, -H}, {-H,  H, -H}, { 0,  0, -1}); // -Z
        AddFace({ H, -H, -H}, { H, -H,  H}, { H,  H,  H}, { H,  H, -H}, { 1,  0,  0}); // +X
        AddFace({-H, -H, -H}, {-H,  H, -H}, {-H,  H,  H}, {-H, -H,  H}, {-1,  0,  0}); // -X
        AddFace({-H,  H, -H}, { H,  H, -H}, { H,  H,  H}, {-H,  H,  H}, { 0,  1,  0}); // +Y
        AddFace({-H, -H, -H}, {-H, -H,  H}, { H, -H,  H}, { H, -H, -H}, { 0, -1,  0}); // -Y
        CubeMesh = BuildRuntimeStaticMesh(this, CrateData, VertexColorMat);
    }

    if (TerrainMat && TerrainMeshComponent)
    {
        TerrainMeshComponent->SetMaterial(0, TerrainMat);
    }
    if (TerrainMat && FarTerrainMeshComponent)
    {
        FarTerrainMeshComponent->SetMaterial(0, TerrainMat);
    }
    if (WaterMat && WaterMeshComponent)
    {
        WaterMeshComponent->SetMaterial(0, WaterMat);
    }
    if (WaterMat && FarWaterMeshComponent)
    {
        FarWaterMeshComponent->SetMaterial(0, WaterMat);
    }
    if (RoadMat && TrackMeshComponent)
    {
        TrackMeshComponent->SetMaterial(0, RoadMat);
    }
    if (CookedVertexColorMat && ReservationMeshComponent)
    {
        ReservationMeshComponent->SetMaterial(0, CookedVertexColorMat);
    }
    if (CookedVertexColorMat && NativePreviewMeshComponent)
    {
        NativePreviewMeshComponent->SetMaterial(0, CookedVertexColorMat);
    }
    if (RoadMat && RoadMeshComponent)
    {
        RoadMeshComponent->SetMaterial(0, RoadMat);
    }
    if (BuildingMat && StructureMeshComponent) StructureMeshComponent->SetMaterial(0, BuildingMat);
    if (BuildingMat && BridgeSpanMeshComponent) BridgeSpanMeshComponent->SetMaterial(0, BuildingMat);
    if (RoadMat && BridgeTrackMeshComponent) BridgeTrackMeshComponent->SetMaterial(0, RoadMat);
    if (BuildingMat)
    {
        for (UProceduralMeshComponent* Component : {CatenaryMeshComponent.Get(), BridgeRoadCatenaryMeshComponent.Get(),
            LowBridgeRailCatenaryMeshComponent.Get(), LowBridgeRoadCatenaryMeshComponent.Get()})
            Component->SetMaterial(0, BuildingMat);
    }

    NativeSolidMaterials.Reset();
    auto bind_proc = [&](UInstancedStaticMeshComponent* Comp, const ttd3d::presentation::MeshData& Data,
        UMaterialInterface* MatOverride = nullptr, const ttd3d::presentation::MeshData* Ground = nullptr)
    {
        if (!Comp) return;
        Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        UMaterialInterface* TargetMat = MatOverride ? MatOverride : BuildingMat;
        UStaticMesh* Mesh = BuildRuntimeStaticMesh(this, Data, TargetMat ? TargetMat : BaseMat, Ground);
        if (Mesh)
        {
            GeneratedMeshes.Add(Mesh);
            Comp->SetStaticMesh(Mesh);
            if (TargetMat)
            {
                for (int32 Slot = 0; Slot < Comp->GetNumMaterials(); ++Slot)
                    Comp->SetMaterial(Slot, TargetMat);
            }
        }
    };

    auto bind_with_ground = [&](UInstancedStaticMeshComponent* Component, auto Build)
    {
        ttd3d::presentation::MeshData Ground;
        const auto AboveGround = Build(&Ground);
        bind_proc(Component, AboveGround, nullptr, &Ground);
    };
    auto bind_airport = [&](UInstancedStaticMeshComponent* Component, ttd3d::presentation::AirportArchetype Archetype)
    {
        bind_with_ground(Component, [Archetype](ttd3d::presentation::MeshData* Ground)
        {
            return ttd3d::presentation::FacilityModels::BuildAirportMesh(Archetype, Ground);
        });
    };
    auto bind_object = [&](UInstancedStaticMeshComponent* Component, uint16 Type)
    {
        bind_with_ground(Component, [Type](ttd3d::presentation::MeshData* Ground)
        {
            return ttd3d::presentation::ProceduralModels::BuildMapObjectMesh(Type, Ground);
        });
    };

    bind_proc(LocomotiveInstances, ttd3d::presentation::ProceduralModels::BuildLocomotiveMesh(0), VehicleMat);
    bind_proc(LocomotiveDieselInstances, ttd3d::presentation::ProceduralModels::BuildLocomotiveMesh(2), VehicleMat);
    bind_proc(LocomotiveElectricInstances, ttd3d::presentation::ProceduralModels::BuildLocomotiveMesh(1), VehicleMat);
    bind_proc(LocomotiveMonorailInstances, ttd3d::presentation::ProceduralModels::BuildLocomotiveMesh(3), VehicleMat);
    bind_proc(LocomotiveMaglevInstances, ttd3d::presentation::ProceduralModels::BuildLocomotiveMesh(4), VehicleMat);
    bind_proc(WagonInstances, ttd3d::presentation::ProceduralModels::BuildWagonMesh(1), VehicleMat);
    bind_proc(WagonPassengerInstances, ttd3d::presentation::ProceduralModels::BuildWagonMesh(0), VehicleMat);
    bind_proc(WagonWoodInstances, ttd3d::presentation::ProceduralModels::BuildWagonMesh(7), VehicleMat);
    bind_proc(WagonGoodsInstances, ttd3d::presentation::ProceduralModels::BuildWagonMesh(5), VehicleMat);
    bind_proc(WagonTankInstances, ttd3d::presentation::ProceduralModels::BuildWagonMesh(3), VehicleMat);
    bind_proc(BusInstances, ttd3d::presentation::ProceduralModels::BuildBusMesh(), VehicleMat);
    bind_proc(TruckInstances, ttd3d::presentation::ProceduralModels::BuildTruckMesh(1), VehicleMat);
    bind_proc(TankTruckInstances, ttd3d::presentation::ProceduralModels::BuildTruckMesh(3), VehicleMat);
    bind_proc(BoxTruckInstances, ttd3d::presentation::ProceduralModels::BuildTruckMesh(5), VehicleMat);
    bind_proc(ShipInstances, ttd3d::presentation::ProceduralModels::BuildShipMesh(), VehicleMat);
    bind_proc(AircraftInstances, ttd3d::presentation::ProceduralModels::BuildAircraftMesh(), VehicleMat);
    bind_proc(DepotInstances, ttd3d::presentation::ProceduralModels::BuildDepotMesh());
    bind_with_ground(RoadDepotInstances, ttd3d::presentation::ProceduralModels::BuildRoadDepotMesh);
    bind_with_ground(BusStopInstances, ttd3d::presentation::ProceduralModels::BuildBusStopMesh);
    bind_with_ground(DriveThroughBusStopInstances, ttd3d::presentation::ProceduralModels::BuildDriveThroughBusStopMesh);
    bind_with_ground(TruckStopInstances, ttd3d::presentation::ProceduralModels::BuildTruckStopMesh);
    bind_with_ground(DriveThroughTruckStopInstances, ttd3d::presentation::ProceduralModels::BuildDriveThroughTruckStopMesh);
    bind_with_ground(HqInstances, ttd3d::presentation::ProceduralModels::BuildHQMesh);
    bind_object(TransmitterInstances, 0);
    bind_object(LighthouseInstances, 1);
    bind_object(StatueInstances, 2);
    bind_object(NativeObjectProxyInstances, UINT16_MAX);
    bind_with_ground(StationPlatformInstances, ttd3d::presentation::ProceduralModels::BuildStationMesh);
    bind_proc(WaypointInstances, ttd3d::presentation::ProceduralModels::BuildWaypointMarkerMesh());
    bind_proc(DockInstances, ttd3d::presentation::FacilityModels::BuildDockMesh());
    bind_proc(ShipDepotInstances, ttd3d::presentation::FacilityModels::BuildShipDepotMesh());
    bind_airport(AirportInstances, ttd3d::presentation::AirportArchetype::SmallAirfield);
    bind_airport(AirportCityInstances, ttd3d::presentation::AirportArchetype::CityAirport);
    bind_airport(AirportInternationalInstances, ttd3d::presentation::AirportArchetype::InternationalHub);
    bind_airport(AirportIntercontinentalInstances, ttd3d::presentation::AirportArchetype::IntercontinentalHub);
    bind_airport(HeliportInstances, ttd3d::presentation::AirportArchetype::Heliport);
    bind_airport(HelidepotInstances, ttd3d::presentation::AirportArchetype::Helidepot);
    bind_airport(HelistationInstances, ttd3d::presentation::AirportArchetype::Helistation);
    bind_proc(OilRigInstances, ttd3d::presentation::FacilityModels::BuildAirportMesh(ttd3d::presentation::AirportArchetype::OilRig));
    bind_proc(SignalGreenInstances, ttd3d::presentation::ProceduralModels::BuildSignalPostMesh(true));
    bind_proc(SignalRedInstances, ttd3d::presentation::ProceduralModels::BuildSignalPostMesh(false));
    bind_proc(PathSignalGreenInstances, ttd3d::presentation::ProceduralModels::BuildPathSignalPostMesh(true));
    bind_proc(PathSignalRedInstances, ttd3d::presentation::ProceduralModels::BuildPathSignalPostMesh(false));
    bind_proc(SemaphoreGreenInstances, ttd3d::presentation::ProceduralModels::BuildSemaphoreSignalMesh(true));
    bind_proc(SemaphoreRedInstances, ttd3d::presentation::ProceduralModels::BuildSemaphoreSignalMesh(false));
    bind_proc(BuoyInstances, ttd3d::presentation::ProceduralModels::BuildBuoyMesh());
    bind_proc(LevelCrossingInstances, ttd3d::presentation::ProceduralModels::BuildLevelCrossingMesh());
    bind_proc(TownHouse0Instances, ttd3d::presentation::TownBuildingModels::BuildMesh(ttd3d::presentation::TownBuildingArchetype::DetachedHome));
    bind_proc(TownHouse1Instances, ttd3d::presentation::TownBuildingModels::BuildMesh(ttd3d::presentation::TownBuildingArchetype::Terrace));
    bind_proc(TownHouse2Instances, ttd3d::presentation::TownBuildingModels::BuildMesh(ttd3d::presentation::TownBuildingArchetype::Manor));
    bind_proc(TownHouse3Instances, ttd3d::presentation::TownBuildingModels::BuildMesh(ttd3d::presentation::TownBuildingArchetype::Shop));
    bind_proc(TownHouse4Instances, ttd3d::presentation::TownBuildingModels::BuildMesh(ttd3d::presentation::TownBuildingArchetype::WalkUpApartment));
    bind_proc(TownHouse5Instances, ttd3d::presentation::TownBuildingModels::BuildMesh(ttd3d::presentation::TownBuildingArchetype::GlazedLowRiseCommercial));
    bind_proc(TownHouseSnow0Instances, ttd3d::presentation::TownBuildingModels::BuildSnowCover(
        ttd3d::presentation::TownBuildingModels::BuildMesh(ttd3d::presentation::TownBuildingArchetype::DetachedHome)));
    bind_proc(TownHouseSnow1Instances, ttd3d::presentation::TownBuildingModels::BuildSnowCover(
        ttd3d::presentation::TownBuildingModels::BuildMesh(ttd3d::presentation::TownBuildingArchetype::Terrace)));
    bind_proc(TownHouseSnow2Instances, ttd3d::presentation::TownBuildingModels::BuildSnowCover(
        ttd3d::presentation::TownBuildingModels::BuildMesh(ttd3d::presentation::TownBuildingArchetype::Manor)));
    bind_proc(TownHouseSnow3Instances, ttd3d::presentation::TownBuildingModels::BuildSnowCover(
        ttd3d::presentation::TownBuildingModels::BuildMesh(ttd3d::presentation::TownBuildingArchetype::Shop)));
    bind_proc(TownHouseSnow4Instances, ttd3d::presentation::TownBuildingModels::BuildSnowCover(
        ttd3d::presentation::TownBuildingModels::BuildMesh(ttd3d::presentation::TownBuildingArchetype::WalkUpApartment)));
    bind_proc(TownHouseSnow5Instances, ttd3d::presentation::TownBuildingModels::BuildSnowCover(
        ttd3d::presentation::TownBuildingModels::BuildMesh(ttd3d::presentation::TownBuildingArchetype::GlazedLowRiseCommercial)));
    bind_with_ground(StadiumInstances, ttd3d::presentation::ProceduralModels::BuildStadiumMesh);
    bind_proc(OfficeTowerInstances, ttd3d::presentation::ProceduralModels::BuildOfficeTowerMesh());
    bind_proc(ChurchInstances, ttd3d::presentation::ProceduralModels::BuildChurchMesh());
    bind_proc(ShedPlotInstances, ttd3d::presentation::ProceduralModels::BuildShedPlotMesh());
    bind_proc(TownFountainInstances, ttd3d::presentation::ProceduralModels::BuildTownFountainMesh());
    bind_proc(TownParkInstances, ttd3d::presentation::ProceduralModels::BuildTownParkMesh());
    bind_proc(TallFlatsInstances, ttd3d::presentation::ProceduralModels::BuildTallFlatsMesh());
    bind_proc(IndustryCoalInstances, ttd3d::presentation::ProceduralModels::BuildIndustryMesh(1));
    bind_proc(IndustryIronInstances, ttd3d::presentation::ProceduralModels::BuildIndustryMesh(8));
    bind_proc(IndustryWoodInstances, ttd3d::presentation::ProceduralModels::BuildIndustryMesh(7));
    bind_proc(IndustryFarmInstances, ttd3d::presentation::ProceduralModels::BuildIndustryMesh(6));
    bind_proc(IndustryFactoryInstances, ttd3d::presentation::ProceduralModels::BuildIndustryMesh(5));
    bind_proc(IndustrySteelInstances, ttd3d::presentation::ProceduralModels::BuildIndustryMesh(9));
    bind_proc(IndustryPowerInstances, ttd3d::presentation::ProceduralModels::BuildIndustryMesh(2));
    for (uint32 FamilyIdx = 0u; FamilyIdx < ttd3d::presentation::ProceduralModels::kNativeTreeFamilyCount; ++FamilyIdx)
    {
        const auto Family = static_cast<ttd3d::presentation::NativeTreeFamily>(FamilyIdx);
        for (uint32 Variant = 0u; Variant < ttd3d::presentation::ProceduralModels::kTreeVariantCount; ++Variant)
        {
            bind_proc(
                GetNativeTreeInstances(Family, Variant),
                ttd3d::presentation::ProceduralModels::BuildNativeTreeMesh(Family, Variant),
                FoliageMat);
        }
    }
    if (const UInstancedStaticMeshComponent* Conifer =
        GetNativeTreeInstances(ttd3d::presentation::NativeTreeFamily::Conifer, 0))
    {
        IndustryForestInstances->SetStaticMesh(Conifer->GetStaticMesh());
        IndustryForestInstances->SetMaterial(0, Conifer->GetMaterial(0));
    }

    if (StationPropInstances && CubeMesh)
    {
        StationPropInstances->SetStaticMesh(CubeMesh);
        if (VertexColorMat)
        {
            StationPropInstances->SetMaterial(0, VertexColorMat);
        }
    }
}

void ATtdGameWorldActor::LoadNativeTransparency()
{
    if (!GConfig) return;
    auto ReadMask = [](const TCHAR* Key)
    {
        int32 Value = 0;
        GConfig->GetInt(NativeTransparencySection, Key, Value, GGameUserSettingsIni);
        return static_cast<uint32>(Value) & FTtdNativeTransparency::SupportedBits();
    };
    NativeTransparency.Transparent = ReadMask(TEXT("Transparent"));
    NativeTransparency.Invisible = ReadMask(TEXT("Invisible"));
    NativeTransparency.Locked = ReadMask(TEXT("Locked"));
}

void ATtdGameWorldActor::SaveNativeTransparency() const
{
    if (!GConfig) return;
    GConfig->SetInt(NativeTransparencySection, TEXT("Transparent"), static_cast<int32>(NativeTransparency.Transparent), GGameUserSettingsIni);
    GConfig->SetInt(NativeTransparencySection, TEXT("Invisible"), static_cast<int32>(NativeTransparency.Invisible), GGameUserSettingsIni);
    GConfig->SetInt(NativeTransparencySection, TEXT("Locked"), static_cast<int32>(NativeTransparency.Locked), GGameUserSettingsIni);
    GConfig->Flush(false, GGameUserSettingsIni);
}

void ATtdGameWorldActor::ChangeNativeTransparency(ETtdTransparencyCategory Category, ETtdTransparencyAction Action)
{
    if (!IsNativeOpenTTDViewActive() || IsNativeMainMenu()) return;
    NativeTransparency.Apply(Category, Action);
    SaveNativeTransparency();
    ApplyNativeTransparency();
}

void ATtdGameWorldActor::ToggleUnlockedNativeTransparency()
{
    if (!IsNativeOpenTTDViewActive() || IsNativeMainMenu()) return;
    NativeTransparency.ToggleUnlocked();
    SaveNativeTransparency();
    ApplyNativeTransparency();
}

void ATtdGameWorldActor::RefreshNativeTransparencyMode()
{
    const bool bAllowInScene = IsNativeOpenTTDViewActive() && !IsNativeMainMenu();
    if (bNativeTransparencyAppliedInGame != bAllowInScene) ApplyNativeTransparency();
}

void ATtdGameWorldActor::ApplyNativeTransparency()
{
    bNativeTransparencyAppliedInGame = IsNativeOpenTTDViewActive() && !IsNativeMainMenu();

    auto GetMode = [this](ETtdTransparencyCategory Category)
    {
        return bNativeTransparencyAppliedInGame ? NativeTransparency.GetVisibility(Category) : ETtdSceneVisibility::Solid;
    };
    auto ApplyMesh = [this, &GetMode](ETtdTransparencyCategory Category, UMeshComponent* Component,
        int32 AboveGroundIndex = INDEX_NONE, bool bLayerVisible = true)
    {
        if (!Component) return;
        const ETtdSceneVisibility Mode = GetMode(Category);
        const bool bSeparateGround = AboveGroundIndex != INDEX_NONE;
        const int32 MaterialIndex = bSeparateGround ? AboveGroundIndex : 0;
        const bool bVisible = bLayerVisible && (bSeparateGround || Mode != ETtdSceneVisibility::Hidden);
        if (Component->IsVisible() != bVisible) Component->SetVisibility(bVisible);

        const auto& SolidMaterial = NativeSolidMaterials.FindOrAdd(Component, Component->GetMaterial(MaterialIndex));
        UMaterialInterface* Material = SolidMaterial.Get();
        if (Mode == ETtdSceneVisibility::Translucent && CookedTransparencyMat)
        {
            Material = CookedTransparencyMat.Get();
        }
        else if (Mode == ETtdSceneVisibility::Hidden && bSeparateGround && CookedTransparencyMat)
        {
            if (!InvisibleSceneMat)
            {
                InvisibleSceneMat = UMaterialInstanceDynamic::Create(CookedTransparencyMat.Get(), this);
                if (InvisibleSceneMat) InvisibleSceneMat->SetScalarParameterValue(TEXT("SceneOpacity"), 0.0f);
            }
            if (InvisibleSceneMat) Material = InvisibleSceneMat.Get();
        }
        if (Component->GetMaterial(MaterialIndex) != Material) Component->SetMaterial(MaterialIndex, Material);
    };
    auto Apply = [&ApplyMesh](ETtdTransparencyCategory Category, UInstancedStaticMeshComponent* Component)
    {
        const UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
        if (Mesh) ApplyMesh(Category, Component, Mesh->GetMaterialIndex(TransparentMaterialSlot));
    };

    ApplyMesh(ETtdTransparencyCategory::Bridges, BridgeSpanMeshComponent.Get());
    ApplyMesh(ETtdTransparencyCategory::Bridges, BridgeTrackMeshComponent.Get());

    // Classic rail wires on a bridge are independent of deck transparency.
    // Road/tram wires on an invisible span disappear with its decking.
    const ETtdSceneVisibility BridgeMode = GetMode(ETtdTransparencyCategory::Bridges);
    const ETtdSceneVisibility WireMode = GetMode(ETtdTransparencyCategory::Catenary);
    auto ApplyCatenary = [&](UProceduralMeshComponent* Component, ETtdCatenaryLayer Layer)
    {
        ApplyMesh(ETtdTransparencyCategory::Catenary, Component, INDEX_NONE,
            IsTtdCatenaryLayerVisible(Layer, WireMode, BridgeMode));
    };
    ApplyCatenary(CatenaryMeshComponent.Get(), ETtdCatenaryLayer::General);
    ApplyCatenary(BridgeRoadCatenaryMeshComponent.Get(), ETtdCatenaryLayer::ElevatedRoad);
    ApplyCatenary(LowBridgeRailCatenaryMeshComponent.Get(), ETtdCatenaryLayer::LowBridgeRail);
    ApplyCatenary(LowBridgeRoadCatenaryMeshComponent.Get(), ETtdCatenaryLayer::LowBridgeRoad);

    for (UInstancedStaticMeshComponent* Component : NativeTreeVariantInstances)
        Apply(ETtdTransparencyCategory::Trees, Component);

    for (UInstancedStaticMeshComponent* Component : {TownHouse0Instances.Get(), TownHouse1Instances.Get(),
        TownHouse2Instances.Get(), TownHouse3Instances.Get(), TownHouse4Instances.Get(), TownHouse5Instances.Get(),
        TownHouseSnow0Instances.Get(), TownHouseSnow1Instances.Get(), TownHouseSnow2Instances.Get(),
        TownHouseSnow3Instances.Get(), TownHouseSnow4Instances.Get(), TownHouseSnow5Instances.Get(),
        StadiumInstances.Get(), OfficeTowerInstances.Get(), ChurchInstances.Get(), ShedPlotInstances.Get(),
        TownFountainInstances.Get(), TownParkInstances.Get(), TallFlatsInstances.Get()})
        Apply(ETtdTransparencyCategory::Houses, Component);

    for (UInstancedStaticMeshComponent* Component : {IndustryCoalInstances.Get(), IndustryIronInstances.Get(),
        IndustryWoodInstances.Get(), IndustryForestInstances.Get(), IndustryFarmInstances.Get(),
        IndustryFactoryInstances.Get(), IndustrySteelInstances.Get(),
        IndustryPowerInstances.Get(), OilRigInstances.Get()})
        Apply(ETtdTransparencyCategory::Industries, Component);

    for (UInstancedStaticMeshComponent* Component : {DepotInstances.Get(), RoadDepotInstances.Get(),
        BusStopInstances.Get(), DriveThroughBusStopInstances.Get(), TruckStopInstances.Get(), DriveThroughTruckStopInstances.Get(), StationPlatformInstances.Get(), WaypointInstances.Get(),
        DockInstances.Get(), ShipDepotInstances.Get(), StationPropInstances.Get(), AirportInstances.Get(), AirportCityInstances.Get(), AirportInternationalInstances.Get(),
        AirportIntercontinentalInstances.Get(), HeliportInstances.Get(), HelidepotInstances.Get(), HelistationInstances.Get()})
        Apply(ETtdTransparencyCategory::Buildings, Component);

    for (UInstancedStaticMeshComponent* Component : {HqInstances.Get(), TransmitterInstances.Get(),
        LighthouseInstances.Get(), StatueInstances.Get(), NativeObjectProxyInstances.Get()})
        Apply(ETtdTransparencyCategory::Structures, Component);
}

void ATtdGameWorldActor::RebuildTerrainMesh()
{
    if (!Engine) return;
    LastMapVersion = Engine->Map().MapVersion();
    TerrainBuilder.BuildTerrainMesh(Engine->Map(), CachedTerrainMesh, TrainController.Config());
    UploadMeshToProcComp(TerrainMeshComponent, CachedTerrainMesh, true);
}

void ATtdGameWorldActor::RebuildNativeOpenTTDWorld()
{
    NativeTerrainMesh.Clear();
    NativeWaterMesh.Clear();
    NativeTrackMesh.Clear();
    NativeRoadMesh.Clear();
    NativeStructureMesh.Clear();
    NativeBridgeSpanMesh.Clear();
    NativeBridgeTrackMesh.Clear();
    TSet<FIntPoint> NativeAuthorityZoneTiles;
    if (NativeTownAuthorityZoneTownId != UINT32_MAX && IsNativeEntityDirectoryComplete())
    {
        if (const Ttd3dBridge::TownDetailRecord* TownDetail = GetNativeTownDetail(NativeTownAuthorityZoneTownId))
        {
            const int32 AuthorityDistance = TownDetail->reserved;
            TArray<ttd3d::presentation::TownCenter> TownCenters;
            TownCenters.Reserve(NativeEntityDirectory.Num());
            const int32 CandidateLimit = FMath::Max(0, AuthorityDistance * 2);
            for (const Ttd3dBridge::NativeEntityRecord& Entity : NativeEntityDirectory)
            {
                if (Entity.kind != static_cast<uint8>(Ttd3dBridge::EntityKind::Town)) continue;
                const int32 DeltaX = FMath::Abs(Entity.tile_x - TownDetail->tile_x);
                const int32 DeltaY = FMath::Abs(Entity.tile_y - TownDetail->tile_y);
                if (DeltaX + DeltaY > CandidateLimit) continue;
                TownCenters.Add({Entity.id, Entity.tile_x, Entity.tile_y});
            }
            if (!TownCenters.ContainsByPredicate([this](const auto& Center)
                { return Center.id == NativeTownAuthorityZoneTownId; }))
            {
                TownCenters.Add({NativeTownAuthorityZoneTownId, TownDetail->tile_x, TownDetail->tile_y});
            }
            static_assert(ttd3d::presentation::kRoadParentHasTownFlag == Ttd3dBridge::ROAD_PARENT_HAS_TOWN_FLAG);
            static_assert(ttd3d::presentation::kRoadParentTownOwnedFlag == Ttd3dBridge::ROAD_PARENT_TOWN_OWNED_FLAG);
            static_assert(ttd3d::presentation::kRoadParentTownIdMask == Ttd3dBridge::ROAD_PARENT_TOWN_ID_MASK);
            const std::span<const ttd3d::presentation::TownCenter> TownSpan(TownCenters.GetData(), TownCenters.Num());
            for (const Ttd3dBridge::TileRecord& Tile : NativeOpenTTDSnapshot.Tiles)
            {
                const ttd3d::presentation::DecodedAuthorityTile Decoded =
                    ttd3d::presentation::DecodeAuthorityTile(Tile.tile_type, Tile.feature_flags, Tile.parent_id);
                if (ttd3d::presentation::IsInTownAuthorityZone(NativeTownAuthorityZoneTownId,
                    Tile.x, Tile.y, Decoded.kind, Decoded.owned_town_id, AuthorityDistance, TownSpan))
                {
                    NativeAuthorityZoneTiles.Add(FIntPoint(Tile.x, Tile.y));
                }
            }
        }
    }

    const float TileSize = TrainController.Config().tile_size_cm;
    const float HeightStep = TrainController.Config().height_step_cm;
    const float CenterZOffset = TrainController.Config().rail_height_cm + TrainController.Config().ballast_height_cm;

    // Most region changes don't move a wire. Keep the uploaded meshes until
    // native geometry, power, or a local scale used by the wires changes.
    const float RouteScale[]{TileSize, HeightStep, CenterZOffset};
    uint32 CatenaryHash = FCrc::MemCrc32(RouteScale, sizeof(RouteScale), NativeOpenTTDSnapshot.MapWidth);
    int32 WirePieces = 0;
    for (const Ttd3dBridge::TileRecord& Tile : NativeOpenTTDSnapshot.Tiles)
    {
        const auto RoadTram = static_cast<uint8>(Tile.road_catenary_bits | Tile.tram_catenary_bits);
        if ((Tile.rail_catenary_track_bits | RoadTram) == 0) continue;
        WirePieces += std::popcount(Tile.rail_catenary_track_bits) + std::popcount(RoadTram);

        const bool bTunnelBridge = Tile.tile_type == 9;
        const uint32 Layout[]{
            (static_cast<uint32>(Tile.x) << 16) | Tile.y,
            (static_cast<uint32>(Tile.corner_north_height) << 24) | (static_cast<uint32>(Tile.corner_east_height) << 16) |
                (static_cast<uint32>(Tile.corner_south_height) << 8) | Tile.corner_west_height,
            (static_cast<uint32>(Tile.rail_catenary_track_bits) << 24) | (static_cast<uint32>(Tile.road_catenary_bits) << 16) |
                (static_cast<uint32>(Tile.tram_catenary_bits) << 8) | Tile.catenary_flags,
            (static_cast<uint32>(Tile.tile_type) << 8) | (bTunnelBridge ? Tile.reserved : 0u),
            bTunnelBridge ? Tile.entity_id : 0u,
        };
        CatenaryHash = FCrc::MemCrc32(Layout, sizeof(Layout), CatenaryHash);
    }
    const bool bRebuildCatenary = !NativeCatenaryLayoutHash.IsSet() || NativeCatenaryLayoutHash.GetValue() != CatenaryHash;
    if (bRebuildCatenary)
    {
        // Separate thresholds keep every route while avoiding frequent detail
        // changes near the budget in a dense region.
        if (WirePieces > 4096) bNativeCatenaryDetailed = false;
        else if (WirePieces < 3072) bNativeCatenaryDetailed = true;
    }

    // UploadMeshToProcComp owns the render copy. Release the CPU build buffers after upload.
    ttd3d::presentation::MeshData NativeCatenaryMesh;
    ttd3d::presentation::MeshData NativeBridgeRoadCatenaryMesh;
    ttd3d::presentation::MeshData NativeLowBridgeRailCatenaryMesh;
    ttd3d::presentation::MeshData NativeLowBridgeRoadCatenaryMesh;

    auto HeightZ = [HeightStep](uint8 Height) { return static_cast<float>(Height) * HeightStep; };
    TMap<FIntPoint, FLinearColor> GroundColorByTile;
    TMap<FIntPoint, uint8> TileTypeByTile;
    TMap<FIntPoint, const Ttd3dBridge::TileRecord*> NativeTileByCoordinate;
    TMap<FIntPoint, FLinearColor> NativeWaterCornerColorByCoordinate;
    GroundColorByTile.Reserve(NativeOpenTTDSnapshot.Tiles.Num());
    TileTypeByTile.Reserve(NativeOpenTTDSnapshot.Tiles.Num());
    NativeTileByCoordinate.Reserve(NativeOpenTTDSnapshot.Tiles.Num());
    for (const Ttd3dBridge::TileRecord& Tile : NativeOpenTTDSnapshot.Tiles)
    {
        NativeTileByCoordinate.Add(FIntPoint(Tile.x, Tile.y), &Tile);
        if (Tile.tile_type != 7)
        {
            GroundColorByTile.Add(FIntPoint(Tile.x, Tile.y), NativeTileColor(Tile, NativeOpenTTDSnapshot.Landscape));
            TileTypeByTile.Add(FIntPoint(Tile.x, Tile.y), Tile.tile_type);
        }
    }
    auto BlendedTerrainCornerColor = [&GroundColorByTile, &TileTypeByTile](int32 CornerX, int32 CornerY,
        const FLinearColor& FallbackColor)
    {
        FLinearColor ColorSum(0.0f, 0.0f, 0.0f, 0.0f);
        int32 Samples = 0;
        for (int32 OffsetY = -1; OffsetY <= 0; ++OffsetY)
        {
            for (int32 OffsetX = -1; OffsetX <= 0; ++OffsetX)
            {
                const FIntPoint NeighborTile(CornerX + OffsetX, CornerY + OffsetY);
                const uint8* NeighborType = TileTypeByTile.Find(NeighborTile);
                // Preserve hard native edges for transport and water. Blending
                // is for natural land classes and building/facility plots.
                if (NeighborType == nullptr || !(*NeighborType == 0 || *NeighborType == 3 ||
                    *NeighborType == 4 || *NeighborType == 8 || *NeighborType == 10)) continue;
                if (const FLinearColor* NeighborColor = GroundColorByTile.Find(NeighborTile))
                {
                    ColorSum += *NeighborColor;
                    ++Samples;
                }
            }
        }
        return Samples > 0 ? ColorSum / static_cast<float>(Samples) : FallbackColor;
    };
    auto NativeWaterCornerColor = [&NativeTileByCoordinate, &NativeWaterCornerColorByCoordinate](int32 CornerX, int32 CornerY)
    {
        const FIntPoint Corner(CornerX, CornerY);
        if (const FLinearColor* Cached = NativeWaterCornerColorByCoordinate.Find(Corner)) return *Cached;

        ttd3d::presentation::NativeWaterCornerTopology Topology{};
        std::size_t SampleIndex = 0;
        for (int32 OffsetY = -3; OffsetY <= 2; ++OffsetY)
        {
            for (int32 OffsetX = -3; OffsetX <= 2; ++OffsetX, ++SampleIndex)
            {
                const Ttd3dBridge::TileRecord* const* Sample = NativeTileByCoordinate.Find(
                    FIntPoint(CornerX + OffsetX, CornerY + OffsetY));
                if (Sample == nullptr) continue;
                Topology[SampleIndex] = {true, (*Sample)->tile_type, (*Sample)->reserved};
            }
        }
        const float Influence = ttd3d::presentation::NativeSeaShoreInfluence(Topology);
        // A restrained teal shallowing tint; topology only controls its blend.
        const FLinearColor ShallowSea(0.055f, 0.205f, 0.30f, 1.0f);
        const FLinearColor DeepSea(0.035f, 0.16f, 0.32f, 1.0f);
        const FLinearColor SeaColor = FMath::Lerp(DeepSea, ShallowSea, Influence * 0.55f);
        const FLinearColor DeepRiver(0.035f, 0.165f, 0.205f, 1.0f);
        const FLinearColor ShallowRiver(0.085f, 0.29f, 0.30f, 1.0f);
        const FLinearColor RiverColor = FMath::Lerp(DeepRiver, ShallowRiver, Influence);
        const FLinearColor Color = FMath::Lerp(SeaColor, RiverColor,
            ttd3d::presentation::NativeRiverCornerWeight(Topology));
        NativeWaterCornerColorByCoordinate.Add(Corner, Color);
        return Color;
    };
    for (const Ttd3dBridge::TileRecord& Tile : NativeOpenTTDSnapshot.Tiles)
    {
        if (Tile.tile_type == 7) continue; // OpenTTD's invisible map border.

        const float X = static_cast<float>(Tile.x) * TileSize;
        const float Y = static_cast<float>(Tile.y) * TileSize;
        const float ZN = HeightZ(Tile.corner_north_height);
        const float ZE = HeightZ(Tile.corner_east_height);
        const float ZS = HeightZ(Tile.corner_south_height);
        const float ZW = HeightZ(Tile.corner_west_height);
        const FVector North(X, Y, ZN);
        const FVector West(X + TileSize, Y, ZW);
        const FVector South(X + TileSize, Y + TileSize, ZS);
        const FVector East(X, Y + TileSize, ZE);
        const float WorldUVScale = 1.0f / TileSize;
        // The terrain detail map should span several tiles; repeating it once
        // per OpenTTD tile creates an artificial checker pattern at distance.
        const float TerrainUVScale = WorldUVScale * 0.25f;
        const FLinearColor NativeGroundColor = NativeTileColor(Tile, NativeOpenTTDSnapshot.Landscape);
        const bool bInAuthorityZone = NativeAuthorityZoneTiles.Contains(FIntPoint(Tile.x, Tile.y));
        const bool bTownCatchmentVisible = NativeTownCatchmentTownId != UINT32_MAX &&
            Tile.town_catchment != static_cast<uint8>(Ttd3dBridge::TownCatchmentHighlight::None);
        const bool bWaypointCatchmentVisible = NativeWaypointCatchmentId != UINT32_MAX &&
            Tile.entity_id == NativeWaypointCatchmentId && Tile.station_type != 0;
        FLinearColor CatchmentColor = FLinearColor::White;
        switch (static_cast<Ttd3dBridge::TownCatchmentHighlight>(Tile.town_catchment))
        {
            case Ttd3dBridge::TownCatchmentHighlight::OwnedStation:
                CatchmentColor = FLinearColor(0.96f, 0.96f, 0.91f, 1.0f);
                break;
            case Ttd3dBridge::TownCatchmentHighlight::ServedHouse:
                CatchmentColor = FLinearColor(0.07f, 0.30f, 0.96f, 1.0f);
                break;
            case Ttd3dBridge::TownCatchmentHighlight::UnservedHouse:
                CatchmentColor = FLinearColor(0.96f, 0.08f, 0.055f, 1.0f);
                break;
            default:
                break;
        }
        if (bWaypointCatchmentVisible) CatchmentColor = FLinearColor(0.06f, 0.30f, 0.96f, 1.0f);
        const FLinearColor GroundColor = bInAuthorityZone
            ? FLinearColor::LerpUsingHSV(NativeGroundColor, FLinearColor(0.72f, 0.035f, 0.025f, 1.0f), 0.38f)
            : ((bTownCatchmentVisible || bWaypointCatchmentVisible)
                ? FLinearColor::LerpUsingHSV(NativeGroundColor, CatchmentColor, 0.72f)
                : NativeGroundColor);
        const bool bBlendGroundTint = Tile.tile_type == 0 || Tile.tile_type == 3 || Tile.tile_type == 4 ||
            Tile.tile_type == 8 || Tile.tile_type == 10;
        const FLinearColor NorthColor = bBlendGroundTint && !bInAuthorityZone && !bTownCatchmentVisible
            ? BlendedTerrainCornerColor(Tile.x, Tile.y, GroundColor) : GroundColor;
        const FLinearColor WestColor = bBlendGroundTint && !bInAuthorityZone && !bTownCatchmentVisible
            ? BlendedTerrainCornerColor(Tile.x + 1, Tile.y, GroundColor) : GroundColor;
        const FLinearColor SouthColor = bBlendGroundTint && !bInAuthorityZone && !bTownCatchmentVisible
            ? BlendedTerrainCornerColor(Tile.x + 1, Tile.y + 1, GroundColor) : GroundColor;
        const FLinearColor EastColor = bBlendGroundTint && !bInAuthorityZone && !bTownCatchmentVisible
            ? BlendedTerrainCornerColor(Tile.x, Tile.y + 1, GroundColor) : GroundColor;
        const bool bEligibleNaturalWater = ttd3d::presentation::IsNativeEligibleSeaWater(Tile.tile_type, Tile.reserved) ||
            ttd3d::presentation::IsNativeEligibleRiverWater(Tile.tile_type, Tile.reserved);
        const bool bTintWaterCorners = bEligibleNaturalWater && !bInAuthorityZone && !bTownCatchmentVisible && !bWaypointCatchmentVisible;
        const FLinearColor NorthSurfaceColor = bTintWaterCorners ? NativeWaterCornerColor(Tile.x, Tile.y)
            : (Tile.tile_type == 6 ? GroundColor : NorthColor);
        const FLinearColor WestSurfaceColor = bTintWaterCorners ? NativeWaterCornerColor(Tile.x + 1, Tile.y)
            : (Tile.tile_type == 6 ? GroundColor : WestColor);
        const FLinearColor SouthSurfaceColor = bTintWaterCorners ? NativeWaterCornerColor(Tile.x + 1, Tile.y + 1)
            : (Tile.tile_type == 6 ? GroundColor : SouthColor);
        const FLinearColor EastSurfaceColor = bTintWaterCorners ? NativeWaterCornerColor(Tile.x, Tile.y + 1)
            : (Tile.tile_type == 6 ? GroundColor : EastColor);
        const auto ApplySlopeReliefTint = [](const FLinearColor& C, const FVector& TriA, const FVector& TriB, const FVector& TriC)
        {
            FVector N = FVector::CrossProduct(TriB - TriA, TriC - TriA).GetSafeNormal();
            if (N.Z < 0.0f) N *= -1.0f;
            const float TiltXY = FMath::Sqrt(N.X * N.X + N.Y * N.Y);
            if (TiltXY < 0.01f) return C;
            const float ReliefStrength = FMath::Clamp(TiltXY * 5.6f, 0.0f, 1.0f);
            const FVector2D HorizDir(N.X / TiltXY, N.Y / TiltXY);
            const float SunAlignment = HorizDir.X * (-0.848f) + HorizDir.Y * (-0.530f);
            const float Brightness = SunAlignment >= 0.0f
                ? (1.0f + ReliefStrength * (0.26f * SunAlignment - 0.05f * (1.0f - SunAlignment)))
                : (1.0f + ReliefStrength * (0.32f * SunAlignment - 0.07f * (1.0f + SunAlignment)));
            const float WarmCool = ReliefStrength * SunAlignment * 0.045f;
            return FLinearColor(
                FMath::Clamp(C.R * Brightness + WarmCool, 0.0f, 1.0f),
                FMath::Clamp(C.G * Brightness + WarmCool * 0.45f, 0.0f, 1.0f),
                FMath::Clamp(C.B * Brightness - WarmCool * 0.55f, 0.0f, 1.0f),
                C.A);
        };
        const bool bApplyTerrainSlopeRelief = Tile.tile_type != 6;
        ttd3d::presentation::MeshData& SurfaceMesh = Tile.tile_type == 6 ? NativeWaterMesh : NativeTerrainMesh;
        AppendNativeTriangle(SurfaceMesh, North, West, South,
            bApplyTerrainSlopeRelief ? ApplySlopeReliefTint(NorthSurfaceColor, North, West, South) : NorthSurfaceColor,
            bApplyTerrainSlopeRelief ? ApplySlopeReliefTint(WestSurfaceColor, North, West, South) : WestSurfaceColor,
            bApplyTerrainSlopeRelief ? ApplySlopeReliefTint(SouthSurfaceColor, North, West, South) : SouthSurfaceColor,
            TerrainUVScale);
        AppendNativeTriangle(SurfaceMesh, North, South, East,
            bApplyTerrainSlopeRelief ? ApplySlopeReliefTint(NorthSurfaceColor, North, South, East) : NorthSurfaceColor,
            bApplyTerrainSlopeRelief ? ApplySlopeReliefTint(SouthSurfaceColor, North, South, East) : SouthSurfaceColor,
            bApplyTerrainSlopeRelief ? ApplySlopeReliefTint(EastSurfaceColor, North, South, East) : EastSurfaceColor,
            TerrainUVScale);
        const bool bIsSlopedTerrainTile = Tile.tile_type != 6 &&
            (!FMath::IsNearlyEqual(ZN, ZE, 0.5f) || !FMath::IsNearlyEqual(ZN, ZS, 0.5f) || !FMath::IsNearlyEqual(ZN, ZW, 0.5f));
        if (bIsSlopedTerrainTile && !bTownCatchmentVisible && !bWaypointCatchmentVisible)
        {
            constexpr float ContourOuter = 0.002f;
            constexpr float ContourInner = 0.013f;
            constexpr float ContourLiftCm = 3.2f;
            const bool bSnowSurface = (Tile.feature_flags & Ttd3dBridge::SurfaceSnow) != 0;
            const FLinearColor ContourColor = bSnowSurface
                ? FLinearColor(GroundColor.R * 0.62f, GroundColor.G * 0.68f, GroundColor.B * 0.78f, 1.0f)
                : FLinearColor(GroundColor.R * 0.62f, GroundColor.G * 0.64f, GroundColor.B * 0.58f, 1.0f);
            const auto AtSlopeHeight = [&](float U, float V)
            {
                const float SideH = U >= V ? (ZW - ZN) * (U - V) : (ZE - ZN) * (V - U);
                const float SampleZ = ZN + SideH + (ZS - ZN) * FMath::Min(U, V);
                return FVector(X + TileSize * U, Y + TileSize * V, SampleZ + ContourLiftCm);
            };
            const auto EmitContourQuad = [&](float U0, float V0, float U1, float V1, float U2, float V2, float U3, float V3)
            {
                const FVector P0 = AtSlopeHeight(U0, V0);
                const FVector P1 = AtSlopeHeight(U1, V1);
                const FVector P2 = AtSlopeHeight(U2, V2);
                const FVector P3 = AtSlopeHeight(U3, V3);
                AppendNativeTriangle(NativeTerrainMesh, P0, P1, P2, ContourColor, ContourColor, ContourColor, TerrainUVScale);
                AppendNativeTriangle(NativeTerrainMesh, P0, P2, P3, ContourColor, ContourColor, ContourColor, TerrainUVScale);
            };
            EmitContourQuad(ContourOuter, ContourOuter, 1.0f - ContourOuter, ContourOuter,
                1.0f - ContourInner, ContourInner, ContourInner, ContourInner);
            EmitContourQuad(1.0f - ContourOuter, ContourOuter, 1.0f - ContourOuter, 1.0f - ContourOuter,
                1.0f - ContourInner, 1.0f - ContourInner, 1.0f - ContourInner, ContourInner);
            EmitContourQuad(1.0f - ContourOuter, 1.0f - ContourOuter, ContourOuter, 1.0f - ContourOuter,
                ContourInner, 1.0f - ContourInner, 1.0f - ContourInner, 1.0f - ContourInner);
            EmitContourQuad(ContourOuter, 1.0f - ContourOuter, ContourOuter, ContourOuter,
                ContourInner, ContourInner, ContourInner, 1.0f - ContourInner);
            if (FMath::Abs((ZN + ZS) - (ZE + ZW)) > 1.0f)
            {
                constexpr float CreaseHalf = 0.006f;
                EmitContourQuad(0.02f, 0.02f - CreaseHalf, 0.98f, 0.98f - CreaseHalf,
                    0.98f, 0.98f + CreaseHalf, 0.02f, 0.02f + CreaseHalf);
            }
        }
        if (bTownCatchmentVisible || bWaypointCatchmentVisible)
        {
            // The edge shows service status over the authority zone tint and
            // stays readable around houses and stations that hide the ground.
            // Inset the ring so adjacent highlighted tiles have distinct
            // borders. Sample the same two triangles as the ground mesh.
            constexpr float OuterInset = 0.025f;
            constexpr float InnerInset = 0.09f;
            constexpr float EdgeLift = 6.0f;
            const auto AtTerrainHeight = [&](float U, float V)
            {
                const float SideHeight = U >= V ? (ZW - ZN) * (U - V) : (ZE - ZN) * (V - U);
                const float Z = ZN + SideHeight + (ZS - ZN) * FMath::Min(U, V);
                return FVector(X + TileSize * U, Y + TileSize * V, Z + EdgeLift);
            };
            const auto BorderCorners = [&](float Inset)
            {
                const float Far = 1.0f - Inset;
                return std::array<FVector, 4>{
                    AtTerrainHeight(Inset, Inset), AtTerrainHeight(Far, Inset),
                    AtTerrainHeight(Far, Far), AtTerrainHeight(Inset, Far)
                };
            };
            const auto Outer = BorderCorners(OuterInset);
            const auto Inner = BorderCorners(InnerInset);
            const FLinearColor EdgeColor = FLinearColor::LerpUsingHSV(CatchmentColor, FLinearColor::White, 0.28f);
            for (int32 Edge = 0; Edge < 4; ++Edge)
            {
                const int32 Next = (Edge + 1) % 4;
                AppendNativeTriangle(NativeTerrainMesh, Outer[Edge], Outer[Next], Inner[Next], EdgeColor, WorldUVScale);
                AppendNativeTriangle(NativeTerrainMesh, Outer[Edge], Inner[Next], Inner[Edge], EdgeColor, WorldUVScale);
            }
        }

        const float CenterZ = (ZN + ZE + ZS + ZW) * 0.25f + CenterZOffset;
        const FVector Center(X + TileSize * 0.5f, Y + TileSize * 0.5f, CenterZ);

        // Render native OpenTTD lock parts as a continuous stone chamber with
        // gates at both ends. reserved carries WaterTileType, LockPart and
        // DiagDirection from the authoritative tile record.
        if (Tile.tile_type == 6 && (Tile.reserved & 0x07u) == 2u)
        {
            const uint8 LockPart = (Tile.reserved >> 3) & 0x03u;
            const uint8 LockDirection = (Tile.reserved >> 5) & 0x03u;
            const bool bAlongX = (LockDirection & 1u) == 0;
            const float WallHeight = 185.0f;
            const float WallThickness = 82.0f;
            const float LockBaseZ = (ZN + ZE + ZS + ZW) * 0.25f;
            const FLinearColor Stone(0.43f, 0.42f, 0.38f, 1.0f);
            const FVector WallSize = bAlongX
                ? FVector(TileSize + WallThickness, WallThickness, WallHeight)
                : FVector(WallThickness, TileSize + WallThickness, WallHeight);
            if (bAlongX)
            {
                AppendNativeBox(NativeStructureMesh,
                    FVector(X + TileSize * 0.5f, Y + TileSize * 0.08f, LockBaseZ + WallHeight * 0.5f), WallSize, Stone, WorldUVScale);
                AppendNativeBox(NativeStructureMesh,
                    FVector(X + TileSize * 0.5f, Y + TileSize * 0.92f, LockBaseZ + WallHeight * 0.5f), WallSize, Stone, WorldUVScale);
            }
            else
            {
                AppendNativeBox(NativeStructureMesh,
                    FVector(X + TileSize * 0.08f, Y + TileSize * 0.5f, LockBaseZ + WallHeight * 0.5f), WallSize, Stone, WorldUVScale);
                AppendNativeBox(NativeStructureMesh,
                    FVector(X + TileSize * 0.92f, Y + TileSize * 0.5f, LockBaseZ + WallHeight * 0.5f), WallSize, Stone, WorldUVScale);
            }
            if (LockPart == 1u || LockPart == 2u)
            {
                const FVector GateSize = bAlongX
                    ? FVector(76.0f, TileSize * 0.68f, 95.0f)
                    : FVector(TileSize * 0.68f, 76.0f, 95.0f);
                const FLinearColor Gate(0.24f, 0.18f, 0.12f, 1.0f);
                AppendNativeBox(NativeStructureMesh, FVector(Center.X, Center.Y, LockBaseZ + 72.0f), GateSize, Gate, WorldUVScale);
            }
        }

        // OpenTTD field stage and farm ownership arrive in the native tile
        // record. Render narrow, terrain-following crop rows with one stable
        // orientation per farm so neighboring field tiles join seamlessly.
        if (Tile.tile_type == 0 && (Tile.reserved & Ttd3dBridge::CLEAR_GROUND_MASK) == 3)
        {
            const uint32 FieldStage = Tile.entity_id & 0x0Fu;
            const uint32 FarmId = Tile.parent_id >> 12;
            const bool bRowsAlongX = (FarmId & 1u) == 0;
            const FLinearColor FurrowColor = FieldStage == 0
                ? FLinearColor(0.23f, 0.17f, 0.10f, 1.0f)
                : (FieldStage >= 8 ? FLinearColor(0.31f, 0.25f, 0.12f, 1.0f)
                                   : FLinearColor(0.19f, 0.24f, 0.10f, 1.0f));
            constexpr int32 RowCount = 5;
            for (int32 Row = 0; Row < RowCount; ++Row)
            {
                const float Alpha = (static_cast<float>(Row) + 0.5f) / RowCount;
                if (bRowsAlongX)
                {
                    const float RowY = Y + TileSize * Alpha;
                    const float StartZ = FMath::Lerp(ZN, ZE, Alpha) + 4.0f;
                    const float EndZ = FMath::Lerp(ZW, ZS, Alpha) + 4.0f;
                    AppendNativeRibbon(NativeTerrainMesh, FVector(X, RowY, StartZ), FVector(X + TileSize, RowY, EndZ),
                        24.0f, FurrowColor, WorldUVScale);
                }
                else
                {
                    const float RowX = X + TileSize * Alpha;
                    const float StartZ = FMath::Lerp(ZN, ZW, Alpha) + 4.0f;
                    const float EndZ = FMath::Lerp(ZE, ZS, Alpha) + 4.0f;
                    AppendNativeRibbon(NativeTerrainMesh, FVector(RowX, Y, StartZ), FVector(RowX, Y + TileSize, EndZ),
                        24.0f, FurrowColor, WorldUVScale);
                }
            }

            // The low 12 bits hold OpenTTD's native 3-bit fence types in
            // NE/SE/SW/NW edge order. Farm tiles share edge records, so each
            // fence segment stays exactly on the source map boundary.
            const uint32 FenceBits = Tile.parent_id & 0x0FFFu;
            for (uint32 Side = 0; Side < 4; ++Side)
            {
                const uint32 FenceType = (FenceBits >> (Side * 3)) & 7u;
                if (FenceType == 0) continue;
                FVector Start, End;
                float StartZ = 0.0f, EndZ = 0.0f;
                bool bRunsAlongX = false;
                switch (Side)
                {
                    case 0: Start = FVector(X, Y, 0); End = FVector(X, Y + TileSize, 0); StartZ = ZN; EndZ = ZE; break; // NE, x-min
                    case 1: Start = FVector(X, Y + TileSize, 0); End = FVector(X + TileSize, Y + TileSize, 0); StartZ = ZE; EndZ = ZS; bRunsAlongX = true; break; // SE, y-max
                    case 2: Start = FVector(X + TileSize, Y, 0); End = FVector(X + TileSize, Y + TileSize, 0); StartZ = ZW; EndZ = ZS; break; // SW, x-max
                    default: Start = FVector(X, Y, 0); End = FVector(X + TileSize, Y, 0); StartZ = ZN; EndZ = ZW; bRunsAlongX = true; break; // NW, y-min
                }
                const bool bHedge = FenceType == 1 || FenceType == 2 || FenceType == 3 || FenceType == 4 || FenceType == 5;
                const float FenceHeight = bHedge ? 72.0f : 92.0f;
                const float Thickness = bHedge ? 48.0f : 18.0f;
                const FLinearColor FenceColor = bHedge
                    ? FLinearColor(0.16f + 0.015f * FenceType, 0.30f + 0.012f * FenceType, 0.12f, 1.0f)
                    : FLinearColor(0.40f, 0.39f, 0.35f, 1.0f);
                for (int32 Post = 0; Post < (bHedge ? 1 : 4); ++Post)
                {
                    const float Alpha = bHedge ? 0.5f : static_cast<float>(Post) / 3.0f;
                    const FVector P = FMath::Lerp(Start, End, Alpha);
                    const float GroundZ = FMath::Lerp(StartZ, EndZ, Alpha);
                    AppendNativeBox(NativeStructureMesh, FVector(P.X, P.Y, GroundZ + FenceHeight * 0.5f),
                        FVector(bRunsAlongX ? (bHedge ? TileSize + 10.0f : Thickness) : Thickness,
                                bRunsAlongX ? Thickness : (bHedge ? TileSize + 10.0f : Thickness),
                                bHedge ? FenceHeight : 20.0f), FenceColor, WorldUVScale);
                }
                if (!bHedge)
                {
                    for (int32 Rail = 0; Rail < 2; ++Rail)
                    {
                        const float RailZ = FenceHeight * (Rail == 0 ? 0.36f : 0.76f);
                        const FVector Mid = FMath::Lerp(Start, End, 0.5f);
                        const float MidGround = (StartZ + EndZ) * 0.5f;
                        AppendNativeBox(NativeStructureMesh, FVector(Mid.X, Mid.Y, MidGround + RailZ),
                            FVector(bRunsAlongX ? TileSize : 14.0f, bRunsAlongX ? 14.0f : TileSize, 12.0f),
                            FenceColor, WorldUVScale);
                    }
                }
            }
        }

        // A bridge has two native ramp records; its intervening tiles retain
        // their terrain type. Pair the reciprocal endpoint records and draw
        // the elevated native span once when both ends are in this snapshot.
        // The bridge heads remain opaque when the middle is translucent or hidden.
        if (Tile.tile_type == 9 && (Tile.reserved & 0x10) == 0 &&
            NativeOpenTTDSnapshot.MapWidth > 0 && Tile.entity_id != 0xFFFFFFFFu &&
            Tile.y * NativeOpenTTDSnapshot.MapWidth + Tile.x < Tile.entity_id)
        {
            const uint32 EndX = Tile.entity_id % NativeOpenTTDSnapshot.MapWidth;
            const uint32 EndY = Tile.entity_id / NativeOpenTTDSnapshot.MapWidth;
            const auto* OtherEnd = NativeOpenTTDSnapshot.Tiles.FindByPredicate(
                [EndX, EndY](const Ttd3dBridge::TileRecord& Candidate)
                {
                    return Candidate.tile_type == 9 && (Candidate.reserved & 0x10) == 0 &&
                        Candidate.x == EndX && Candidate.y == EndY;
                });
            if (OtherEnd && OtherEnd->entity_id == Tile.y * NativeOpenTTDSnapshot.MapWidth + Tile.x &&
                (Tile.x == OtherEnd->x || Tile.y == OtherEnd->y))
            {
                const bool bAlongX = Tile.y == OtherEnd->y;
                const float EndXWorld = static_cast<float>(OtherEnd->x) * TileSize;
                const float EndYWorld = static_cast<float>(OtherEnd->y) * TileSize;
                auto PeakZ = [&HeightZ](const Ttd3dBridge::TileRecord& Endpoint)
                {
                    return HeightZ(FMath::Max(FMath::Max(Endpoint.corner_north_height, Endpoint.corner_east_height),
                        FMath::Max(Endpoint.corner_south_height, Endpoint.corner_west_height)));
                };
                const float DeckZ = FMath::Max(PeakZ(Tile), PeakZ(*OtherEnd)) + 30.0f;
                const FVector StartCenter(X + TileSize * 0.5f, Y + TileSize * 0.5f, DeckZ);
                const FVector EndCenter(EndXWorld + TileSize * 0.5f, EndYWorld + TileSize * 0.5f, DeckZ);
                const FVector Along = bAlongX ? FVector(1.0f, 0.0f, 0.0f) : FVector(0.0f, 1.0f, 0.0f);
                const FVector Across = bAlongX ? FVector(0.0f, 1.0f, 0.0f) : FVector(1.0f, 0.0f, 0.0f);
                const float HeadDistance = FVector::Dist2D(StartCenter, EndCenter);
                const uint32 BridgeType = FMath::Min(Tile.parent_id, 12u);
                const bool bRailBridge = ((Tile.reserved >> 2) & 0x03) == 0;
                const bool bPoweredRail = bRailBridge &&
                    (Tile.rail_catenary_track_bits & OtherEnd->rail_catenary_track_bits) != 0;
                const uint8 RoadCatenary = Tile.road_catenary_bits & OtherEnd->road_catenary_bits;
                const uint8 TramCatenary = Tile.tram_catenary_bits & OtherEnd->tram_catenary_bits;
                const bool bPoweredRoad = !bRailBridge && (RoadCatenary | TramCatenary) != 0;
                const float DeckWidth = TileSize * (bRailBridge ? 0.66f : 0.76f);
                const float DeckThickness = bRailBridge ? 58.0f : 40.0f;
                const FLinearColor DeckColor = BridgeType == 0 ? FLinearColor(0.28f, 0.22f, 0.15f, 1.0f)
                    : (BridgeType < 4 ? FLinearColor(0.32f, 0.31f, 0.28f, 1.0f) : FLinearColor(0.25f, 0.27f, 0.28f, 1.0f));
                const FLinearColor EdgeColor = BridgeType == 0 ? FLinearColor(0.20f, 0.15f, 0.10f, 1.0f)
                    : FLinearColor(0.19f, 0.20f, 0.20f, 1.0f);
                const FLinearColor RailColor(0.48f, 0.49f, 0.50f, 1.0f);
                const FLinearColor SleeperColor(0.24f, 0.19f, 0.13f, 1.0f);
                const float EdgeOffset = DeckWidth * 0.5f - 18.0f;
                const int32 Sleepers = FMath::Max(2, FMath::FloorToInt((HeadDistance + TileSize) / (TileSize * 0.22f)));

                using ttd3d::presentation::NativeBridgeDeckSection;
                using ttd3d::presentation::NativeBridgeRange;
                for (const NativeBridgeDeckSection& Section : ttd3d::presentation::NativeBridgeDeckSections(HeadDistance, TileSize))
                {
                    if (!Section.range.HasLength()) continue;
                    auto& DeckMesh = Section.is_middle ? NativeBridgeSpanMesh : NativeStructureMesh;
                    const float Length = Section.range.end_cm - Section.range.begin_cm;
                    const FVector Mid = StartCenter + Along * ((Section.range.begin_cm + Section.range.end_cm) * 0.5f);
                    AppendNativeBox(DeckMesh, Mid + FVector(0.0f, 0.0f, DeckThickness * 0.5f),
                        bAlongX ? FVector(Length, DeckWidth, DeckThickness) : FVector(DeckWidth, Length, DeckThickness),
                        DeckColor, WorldUVScale);
                    for (const float Side : {-1.0f, 1.0f})
                    {
                        AppendNativeBox(DeckMesh, Mid + FVector(0.0f, 0.0f, DeckThickness + 48.0f) + Across * (EdgeOffset * Side),
                            bAlongX ? FVector(Length, 20.0f, 18.0f) : FVector(20.0f, Length, 18.0f), EdgeColor, WorldUVScale);
                    }

                    if (bRebuildCatenary && (bPoweredRail || bPoweredRoad))
                    {
                        const float FlatDeck = DeckZ + DeckThickness;
                        float StartHeight = FlatDeck;
                        float EndHeight = FlatDeck;
                        if (Section.range.begin_cm < 0.0f)
                        {
                            StartHeight = 0.5f * (ZN + (bAlongX ? ZE : ZW)) + CenterZOffset;
                        }
                        if (Section.range.end_cm > HeadDistance)
                        {
                            const float FarCorner = HeightZ(bAlongX ? OtherEnd->corner_west_height : OtherEnd->corner_east_height);
                            EndHeight = 0.5f * (FarCorner + HeightZ(OtherEnd->corner_south_height)) + CenterZOffset;
                        }

                        auto& WireMesh = bPoweredRoad && Section.is_middle ? NativeBridgeRoadCatenaryMesh : NativeCatenaryMesh;
                        const auto Kind = bPoweredRail ? ttd3d::presentation::NativeOverheadKind::Rail
                            : ttd3d::presentation::NativeOverheadKind::Road;
                        const int32 Runs = FMath::Max(1, FMath::CeilToInt(Length / (TileSize * 2.0f)));
                        FVector Previous = StartCenter + Along * Section.range.begin_cm;
                        Previous.Z = StartHeight;
                        for (int32 Run = 1; Run <= Runs; ++Run)
                        {
                            const float Alpha = static_cast<float>(Run) / Runs;
                            FVector Next = StartCenter + Along * (Section.range.begin_cm + Length * Alpha);
                            Next.Z = FMath::Lerp(StartHeight, EndHeight, Alpha);
                            ttd3d::presentation::AppendNativeCatenaryStraight(CatenaryPosition(Previous), CatenaryPosition(Next),
                                Kind, true, bNativeCatenaryDetailed, WireMesh);
                            Previous = Next;
                        }
                    }

                    if (!bRailBridge) continue;
                    auto& DeckTrackMesh = Section.is_middle ? NativeBridgeTrackMesh : NativeTrackMesh;
                    const NativeBridgeRange Rail = Section.range.Intersect({0.0f, HeadDistance});
                    if (Rail.HasLength())
                    {
                        for (const float Side : {-1.0f, 1.0f})
                        {
                            const FVector RailOffset = Across * (TileSize * 0.13f * Side) + FVector(0.0f, 0.0f, DeckThickness + 18.0f);
                            AppendNativeRibbon(DeckTrackMesh,
                                StartCenter + Along * Rail.begin_cm + RailOffset,
                                StartCenter + Along * Rail.end_cm + RailOffset, 18.0f, RailColor, WorldUVScale);
                        }
                    }

                    for (int32 Index = 0; Index <= Sleepers; ++Index)
                    {
                        const float Position = HeadDistance * static_cast<float>(Index) / Sleepers;
                        const NativeBridgeRange Sleeper = Section.range.Intersect({Position - 15.0f, Position + 15.0f});
                        if (!Sleeper.HasLength()) continue;
                        const float Midpoint = (Sleeper.begin_cm + Sleeper.end_cm) * 0.5f;
                        const float SleeperLength = Sleeper.end_cm - Sleeper.begin_cm;
                        AppendNativeBox(DeckTrackMesh,
                            StartCenter + Along * Midpoint + FVector(0.0f, 0.0f, DeckThickness + 8.0f),
                            bAlongX ? FVector(SleeperLength, TileSize * 0.40f, 12.0f) : FVector(TileSize * 0.40f, SleeperLength, 12.0f),
                            SleeperColor, WorldUVScale);
                    }
                }
            }
        }

        // Native tunnel endpoints carry their paired tile index in entity_id;
        // render an arched masonry portal only for tunnels (bridges remain open).
        if (Tile.tile_type == 9 && (Tile.reserved & 0x10) != 0 &&
            NativeOpenTTDSnapshot.MapWidth > 0 && Tile.entity_id != 0xFFFFFFFFu)
        {
            const uint32 EndX = Tile.entity_id % NativeOpenTTDSnapshot.MapWidth;
            const uint32 EndY = Tile.entity_id / NativeOpenTTDSnapshot.MapWidth;
            const bool bAlongX = FMath::Abs(static_cast<int32>(EndX) - static_cast<int32>(Tile.x)) >=
                                 FMath::Abs(static_cast<int32>(EndY) - static_cast<int32>(Tile.y));
            const float IntoHillSign = bAlongX
                ? (static_cast<int32>(EndX) >= static_cast<int32>(Tile.x) ? 1.0f : -1.0f)
                : (static_cast<int32>(EndY) >= static_cast<int32>(Tile.y) ? 1.0f : -1.0f);
            const float HalfW = TileSize * 0.31f;
            const float Spring = CenterZ + TileSize * 0.30f;
            const float Crown = CenterZ + TileSize * 0.57f;
            const float Face = bAlongX ? Center.X : Center.Y;
            const float Depth = 38.0f * IntoHillSign;
            const float BackWall = 120.0f * IntoHillSign;
            const float WingOut = -140.0f * IntoHillSign;
            const FLinearColor Stone = (Tile.reserved & 0x20) != 0
                ? FLinearColor(0.46f, 0.48f, 0.47f, 1.0f)
                : FLinearColor(0.39f, 0.33f, 0.26f, 1.0f);
            const FLinearColor Coping = Stone * 0.85f;
            const FLinearColor Keystone(0.56f, 0.48f, 0.37f, 1.0f);
            const FLinearColor Darkness(0.018f, 0.022f, 0.026f, 1.0f);
            auto Point = [=](float Across, float Height, float Offset)
            {
                return bAlongX ? FVector(Face + Offset, Center.Y + Across, Height)
                               : FVector(Center.X + Across, Face + Offset, Height);
            };
            auto Quad = [&](const FVector& A, const FVector& B, const FVector& C, const FVector& D, const FLinearColor& Color)
            {
                AppendNativeTriangle(NativeStructureMesh, A, B, C, Color, 1.0f / TileSize);
                AppendNativeTriangle(NativeStructureMesh, A, C, D, Color, 1.0f / TileSize);
                AppendNativeTriangle(NativeStructureMesh, A, C, B, Color, 1.0f / TileSize);
                AppendNativeTriangle(NativeStructureMesh, A, D, C, Color, 1.0f / TileSize);
            };
            // Recessed dark aperture into the hill and two substantial stone/concrete jambs.
            Quad(Point(-HalfW, CenterZ + 25.0f, Depth), Point(HalfW, CenterZ + 25.0f, Depth),
                 Point(HalfW, Spring, Depth), Point(-HalfW, Spring, Depth), Darkness);
            const FVector ApertureCenter = Point(0.0f, Spring, Depth);
            for (int32 Seg = 0; Seg < 8; ++Seg)
            {
                const float A0 = PI * static_cast<float>(Seg) / 8.0f;
                const float A1 = PI * static_cast<float>(Seg + 1) / 8.0f;
                const FVector P0 = Point(FMath::Cos(A0) * HalfW, Spring + FMath::Sin(A0) * (Crown - Spring), Depth);
                const FVector P1 = Point(FMath::Cos(A1) * HalfW, Spring + FMath::Sin(A1) * (Crown - Spring), Depth);
                AppendNativeTriangle(NativeStructureMesh, ApertureCenter, P0, P1, Darkness, 1.0f / TileSize);
                AppendNativeTriangle(NativeStructureMesh, ApertureCenter, P1, P0, Darkness, 1.0f / TileSize);
            }
            // Front portal jambs
            Quad(Point(-HalfW - 95.0f, CenterZ, 0), Point(-HalfW, CenterZ, 0),
                 Point(-HalfW, Spring + 20.0f, 0), Point(-HalfW - 95.0f, Spring + 20.0f, 0), Stone);
            Quad(Point(HalfW, CenterZ, 0), Point(HalfW + 95.0f, CenterZ, 0),
                 Point(HalfW + 95.0f, Spring + 20.0f, 0), Point(HalfW, Spring + 20.0f, 0), Stone);
            // 3D top coping parapet & retaining wing walls on both sides of the portal
            const float ParapetZ = Crown + 95.0f;
            Quad(Point(-HalfW - 110.0f, ParapetZ, 0), Point(HalfW + 110.0f, ParapetZ, 0),
                 Point(HalfW + 110.0f, ParapetZ, BackWall), Point(-HalfW - 110.0f, ParapetZ, BackWall), Coping);
            // Left and right retaining wing walls sloping down toward approach
            Quad(Point(-HalfW - 95.0f, CenterZ, 0), Point(-HalfW - 95.0f, Spring + 20.0f, 0),
                 Point(-HalfW - 135.0f, CenterZ + 60.0f, WingOut), Point(-HalfW - 135.0f, CenterZ, WingOut), Coping);
            Quad(Point(HalfW + 95.0f, CenterZ, 0), Point(HalfW + 95.0f, Spring + 20.0f, 0),
                 Point(HalfW + 135.0f, CenterZ + 60.0f, WingOut), Point(HalfW + 135.0f, CenterZ, WingOut), Coping);
            // Segment the arch ring so it reads as masonry rather than a flat decal.
            constexpr int32 Segments = 8;
            for (int32 Seg = 0; Seg < Segments; ++Seg)
            {
                const float A0 = PI * static_cast<float>(Seg) / Segments;
                const float A1 = PI * static_cast<float>(Seg + 1) / Segments;
                const float InnerR = HalfW;
                const float OuterR = HalfW + 95.0f;
                const FVector Inner0 = Point(FMath::Cos(A0) * InnerR, Spring + FMath::Sin(A0) * (Crown - Spring), 0);
                const FVector Inner1 = Point(FMath::Cos(A1) * InnerR, Spring + FMath::Sin(A1) * (Crown - Spring), 0);
                const FVector Outer0 = Point(FMath::Cos(A0) * OuterR, Spring + FMath::Sin(A0) * (Crown - Spring + 95.0f), 0);
                const FVector Outer1 = Point(FMath::Cos(A1) * OuterR, Spring + FMath::Sin(A1) * (Crown - Spring + 95.0f), 0);
                Quad(Inner0, Outer0, Outer1, Inner1, (Seg == Segments / 2 - 1 || Seg == Segments / 2) ? Keystone : Stone);
            }
        }

        // Tunnel entrances have no ordinary rail_track_bits/road_bits. Extend
        // the native transport from the portal mouth to the outward tile edge
        // so the approach meets the visible aperture instead of stopping at it.
        if (Tile.tile_type == 9 && (Tile.reserved & 0x10) != 0 &&
            NativeOpenTTDSnapshot.MapWidth > 0 && Tile.entity_id != 0xFFFFFFFFu)
        {
            const uint32 EndX = Tile.entity_id % NativeOpenTTDSnapshot.MapWidth;
            const uint32 EndY = Tile.entity_id / NativeOpenTTDSnapshot.MapWidth;
            FVector Away(static_cast<float>(static_cast<int32>(Tile.x) - static_cast<int32>(EndX)),
                         static_cast<float>(static_cast<int32>(Tile.y) - static_cast<int32>(EndY)), 0.0f);
            Away = Away.GetSafeNormal2D();
            if (!Away.IsNearlyZero())
            {
                float EdgeHeight = (ZN + ZE) * 0.5f;
                if (FMath::Abs(Away.X) >= FMath::Abs(Away.Y))
                {
                    EdgeHeight = Away.X < 0.0f ? (ZN + ZE) * 0.5f : (ZW + ZS) * 0.5f;
                }
                else
                {
                    EdgeHeight = Away.Y < 0.0f ? (ZN + ZW) * 0.5f : (ZE + ZS) * 0.5f;
                }
                const FVector Outside = Center + Away * (TileSize * 0.5f);
                const FVector Across(-Away.Y, Away.X, 0.0f);
                const bool bRailTunnel = ((Tile.reserved >> 2) & 0x03) == 0;
                const FLinearColor Ballast(0.20f, 0.19f, 0.17f, 1.0f);
                const FLinearColor Steel(0.43f, 0.45f, 0.46f, 1.0f);
                const FLinearColor Asphalt(0.16f, 0.17f, 0.17f, 1.0f);
                FVector Previous = Outside;
                float PreviousZ = EdgeHeight + CenterZOffset;
                const bool bPowered = bRailTunnel ? Tile.rail_catenary_track_bits != 0
                    : (Tile.road_catenary_bits | Tile.tram_catenary_bits) != 0;
                if (bRebuildCatenary && bPowered)
                {
                    FVector WireStart = Outside;
                    WireStart.Z = PreviousZ;
                    const auto Kind = bRailTunnel ? ttd3d::presentation::NativeOverheadKind::Rail
                        : ttd3d::presentation::NativeOverheadKind::Road;
                    ttd3d::presentation::AppendNativeCatenaryStraight(CatenaryPosition(WireStart), CatenaryPosition(Center),
                        Kind, true, bNativeCatenaryDetailed, NativeCatenaryMesh);
                }
                constexpr int32 ApproachSegments = 5;
                for (int32 Segment = 1; Segment <= ApproachSegments; ++Segment)
                {
                    const float Alpha = static_cast<float>(Segment) / ApproachSegments;
                    const FVector Next = FMath::Lerp(Outside, Center, Alpha);
                    const float NextZ = FMath::Lerp(EdgeHeight, (ZN + ZE + ZS + ZW) * 0.25f, Alpha) + CenterZOffset;
                    FVector A = Previous; A.Z = PreviousZ + 3.0f;
                    FVector B = Next; B.Z = NextZ + 3.0f;
                    if (bRailTunnel)
                    {
                        AppendNativeRibbon(NativeTrackMesh, A, B, 270.0f, Ballast, WorldUVScale);
                        for (float RailSide : {-82.0f, 82.0f})
                        {
                            FVector RailOffset = Across * RailSide;
                            AppendNativeRibbon(NativeTrackMesh, A + RailOffset, B + RailOffset,
                                25.0f, Steel, WorldUVScale);
                        }
                    }
                    else
                    {
                        AppendNativeRibbon(NativeRoadMesh, A, B,
                            ttd3d::presentation::kNativeRoadHalfWidthCm * 2.0f, Asphalt, WorldUVScale);
                    }
                    Previous = Next;
                    PreviousZ = NextZ;
                }
                if (bRailTunnel)
                {
                    for (int32 Sleeper = 1; Sleeper <= 4; ++Sleeper)
                    {
                        const float Alpha = static_cast<float>(Sleeper) / 5.0f;
                        FVector At = FMath::Lerp(Outside, Center, Alpha);
                        At.Z = FMath::Lerp(EdgeHeight, (ZN + ZE + ZS + ZW) * 0.25f, Alpha) + CenterZOffset + 8.0f;
                        AppendNativeRibbon(NativeTrackMesh, At - Across * 125.0f, At + Across * 125.0f,
                            16.0f, FLinearColor(0.29f, 0.23f, 0.17f, 1.0f), WorldUVScale);
                    }
                }
            }
        }

        // OpenTTD track bits are rendered as a visual ballast ribbon; gameplay remains tile-based.
        const FLinearColor BallastColor(0.22f, 0.22f, 0.22f, 1.0f);
        for (uint8 Bit = 0; Bit < 6; ++Bit)
        {
            if ((Tile.rail_track_bits & (1u << Bit)) == 0) continue;
            AppendNativeRailTrack(NativeTrackMesh, Bit, X, Y, TileSize,
                ZN, ZE, ZS, ZW, CenterZOffset, 300.0f, WorldUVScale, BallastColor);

        }
        const bool bIsBayRoadStop = Tile.tile_type == 5 &&
            (Tile.station_type == 2 || Tile.station_type == 3) &&
            (Tile.reserved & Ttd3dBridge::ROAD_STOP_DRIVE_THROUGH) == 0;
        const bool bHasRoad = Tile.road_bits != 0 || ((Tile.feature_flags & ttd3d::presentation::kNativeRoadFeatureTram) != 0 &&
            (Tile.signal_reserved & 0x0Fu) != 0);
        const bool bHasGroundCatenary = bRebuildCatenary && Tile.tile_type != 9 &&
            (Tile.rail_catenary_track_bits | Tile.road_catenary_bits | Tile.tram_catenary_bits) != 0;
        if (bHasRoad || bHasGroundCatenary)
        {
            static_assert(ttd3d::presentation::kNativeSurfaceSnow == Ttd3dBridge::SurfaceSnow);
            static_assert(ttd3d::presentation::kNativeSurfaceDesert == Ttd3dBridge::SurfaceDesert);

            ttd3d::presentation::NativeRoadTileInput RoadInput{};
            RoadInput.tile_x = static_cast<int32>(Tile.x);
            RoadInput.tile_y = static_cast<int32>(Tile.y);
            RoadInput.tile_size_cm = TileSize;
            RoadInput.base_z_offset_cm = CenterZOffset;
            RoadInput.z_north = ZN;
            RoadInput.z_east = ZE;
            RoadInput.z_south = ZS;
            RoadInput.z_west = ZW;
            RoadInput.road_bits = Tile.road_bits;
            RoadInput.tram_bits = (Tile.feature_flags & ttd3d::presentation::kNativeRoadFeatureTram) != 0
                ? static_cast<uint8>(Tile.signal_reserved & 0x0Fu) : 0u;
            RoadInput.rail_track_bits = Tile.rail_track_bits;
            RoadInput.road_type = Tile.road_type;
            RoadInput.feature_flags = Tile.feature_flags;
            RoadInput.is_town_owned = (Tile.parent_id & Ttd3dBridge::ROAD_PARENT_TOWN_OWNED_FLAG) != 0;

            if (bHasRoad && !bIsBayRoadStop)
                ttd3d::presentation::AppendNativeRoadTileSurface(RoadInput, NativeRoadMesh, &NativeTrackMesh);
            if (bHasGroundCatenary)
            {
                ttd3d::presentation::NativeCatenaryTile Catenary{};
                Catenary.surface = RoadInput;
                Catenary.rail_track_bits = Tile.rail_catenary_track_bits;
                Catenary.road_bits = Tile.road_catenary_bits;
                Catenary.tram_bits = Tile.tram_catenary_bits;
                Catenary.allow_rail_masts = (Tile.catenary_flags & Ttd3dBridge::CATENARY_NO_RAIL_MASTS) == 0;
                Catenary.detailed = bNativeCatenaryDetailed;
                if ((Tile.catenary_flags & Ttd3dBridge::CATENARY_UNDER_LOW_BRIDGE) == 0)
                {
                    ttd3d::presentation::AppendNativeTileCatenary(Catenary, NativeCatenaryMesh);
                }
                else
                {
                    auto RailCatenary = Catenary;
                    RailCatenary.road_bits = 0;
                    RailCatenary.tram_bits = 0;
                    Catenary.rail_track_bits = 0;
                    ttd3d::presentation::AppendNativeTileCatenary(RailCatenary, NativeLowBridgeRailCatenaryMesh);
                    ttd3d::presentation::AppendNativeTileCatenary(Catenary, NativeLowBridgeRoadCatenaryMesh);
                }
            }
        }

    }

    // Keep water smooth while preserving crisp directional facet lighting on sloped terrain tiles.
    auto SmoothMapCornerNormals = [](ttd3d::presentation::MeshData& Mesh, float SlopeSmoothWeight)
    {
        TMap<FIntPoint, FVector> CornerNormals;
        for (size_t Index = 0; Index + 2 < Mesh.indices.size(); Index += 3)
        {
            const auto ToVector = [&Mesh](uint32 VertexIndex)
            {
                const auto& P = Mesh.positions[VertexIndex];
                return FVector(P.x, P.y, P.z);
            };
            const FVector A = ToVector(Mesh.indices[Index]);
            const FVector B = ToVector(Mesh.indices[Index + 1]);
            const FVector C = ToVector(Mesh.indices[Index + 2]);
            FVector FaceNormal = FVector::CrossProduct(B - A, C - A).GetSafeNormal();
            if (FaceNormal.Z < 0.0f) FaceNormal *= -1.0f;
            for (uint32 VertexIndex : {Mesh.indices[Index], Mesh.indices[Index + 1], Mesh.indices[Index + 2]})
            {
                const FVector P = ToVector(VertexIndex);
                CornerNormals.FindOrAdd(FIntPoint(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y))) += FaceNormal;
            }
        }
        for (size_t Index = 0; Index < Mesh.positions.size(); ++Index)
        {
            const auto& P = Mesh.positions[Index];
            const FIntPoint Key(FMath::RoundToInt(P.x), FMath::RoundToInt(P.y));
            if (const FVector* SmoothNormal = CornerNormals.Find(Key))
            {
                const auto& Orig = Mesh.normals[Index];
                const FVector OrigNormal(Orig.x, Orig.y, Orig.z);
                const FVector SmoothDir = SmoothNormal->GetSafeNormal();
                const float Blend = OrigNormal.Z < 0.9985f ? SlopeSmoothWeight : 0.75f;
                const FVector N = FMath::Lerp(OrigNormal, SmoothDir, Blend).GetSafeNormal();
                Mesh.normals[Index] = {static_cast<float>(N.X), static_cast<float>(N.Y), static_cast<float>(N.Z)};
            }
        }
    };
    SmoothMapCornerNormals(NativeTerrainMesh, 0.25f);
    SmoothMapCornerNormals(NativeWaterMesh, 1.0f);

    TArray<UInstancedStaticMeshComponent*> NativeInstances = {
        LocomotiveInstances, LocomotiveDieselInstances, LocomotiveElectricInstances,
        LocomotiveMonorailInstances, LocomotiveMaglevInstances, WagonInstances, WagonPassengerInstances,
        WagonWoodInstances, WagonGoodsInstances, WagonTankInstances, BusInstances, TruckInstances, TankTruckInstances, BoxTruckInstances, ShipInstances, AircraftInstances, DepotInstances,
        RoadDepotInstances, BusStopInstances, DriveThroughBusStopInstances, TruckStopInstances, DriveThroughTruckStopInstances, HqInstances, StationPlatformInstances, WaypointInstances, DockInstances, ShipDepotInstances,
        AirportInstances, AirportCityInstances, AirportInternationalInstances, AirportIntercontinentalInstances,
        HeliportInstances, HelidepotInstances, HelistationInstances, OilRigInstances,
        StationPropInstances, SignalGreenInstances, SignalRedInstances, PathSignalGreenInstances, PathSignalRedInstances, SemaphoreGreenInstances, SemaphoreRedInstances, BuoyInstances, LevelCrossingInstances,
        TransmitterInstances, LighthouseInstances, StatueInstances, NativeObjectProxyInstances,
        TownHouse0Instances, TownHouse1Instances, TownHouse2Instances, TownHouse3Instances, TownHouse4Instances,
        TownHouse5Instances, TownHouseSnow0Instances, TownHouseSnow1Instances, TownHouseSnow2Instances,
        TownHouseSnow3Instances, TownHouseSnow4Instances, TownHouseSnow5Instances,
        StadiumInstances, OfficeTowerInstances, ChurchInstances,
        ShedPlotInstances, TownFountainInstances, TownParkInstances, TallFlatsInstances, IndustryCoalInstances,
        IndustryIronInstances, IndustryWoodInstances, IndustryForestInstances, IndustryFarmInstances,
        IndustryFactoryInstances, IndustrySteelInstances, IndustryPowerInstances
    };
    for (UInstancedStaticMeshComponent* TreeVariantComponent : NativeTreeVariantInstances)
    {
        if (TreeVariantComponent)
        {
            NativeInstances.Add(TreeVariantComponent);
        }
    }
    // Replace prototype instances with fallback 3D assets mapped from native tile IDs.
    for (UInstancedStaticMeshComponent* Component : NativeInstances)
    {
        if (Component) Component->ClearInstances();
    }

    // Rebuild static tile markers from this native chunk.
    struct FObservedAirportAggregate
    {
        int32 MinTileX = 0;
        int32 MinTileY = 0;
        int32 MaxTileX = 0;
        int32 MaxTileY = 0;
        float GroundZCm = 0.0f;
        uint8 RawType = 0;
        uint8 Rotation = 0;
    };
    TSet<uint32> SeenIndustries;
    TMap<uint32, FObservedAirportAggregate> ObservedAirports;
    struct FObservedOilRigIndustry
    {
        int32 MinTileX = 0;
        int32 MinTileY = 0;
        int32 MaxTileX = 0;
        int32 MaxTileY = 0;
        float GroundZCm = 0.0f;
    };
    TMap<uint32, FObservedOilRigIndustry> ObservedOilRigIndustries;
    struct FObservedIndustryCompound
    {
        int32 MinTileX = 0;
        int32 MaxTileX = 0;
        int32 MinTileY = 0;
        int32 MaxTileY = 0;
        float MaxGroundZCm = 0.0f;
        ttd3d::presentation::NativeIndustryVisual Kind = ttd3d::presentation::NativeIndustryVisual::Factory;
    };
    TMap<uint32, FObservedIndustryCompound> ObservedIndustries;
    std::vector<ttd3d::presentation::OilRigStationInput> ObservedOilRigStations;
    TSet<uint8> SeenHeadquarters;
    using ttd3d::presentation::NativeIndustryVisual;
    static_assert(static_cast<uint8>(ttd3d::presentation::OpenTtdIndustryType::OilRig) ==
        ttd3d::presentation::FacilityModels::kOpenTtdIndustryTypeOilRig);
    for (const Ttd3dBridge::TileRecord& Tile : NativeOpenTTDSnapshot.Tiles)
    {
        const float X = static_cast<float>(Tile.x) * TileSize;
        const float Y = static_cast<float>(Tile.y) * TileSize;
        const float Z = (HeightZ(Tile.corner_north_height) + HeightZ(Tile.corner_east_height) +
            HeightZ(Tile.corner_south_height) + HeightZ(Tile.corner_west_height)) * 0.25f;
        const FTransform Transform(FRotator::ZeroRotator, FVector(X + TileSize * 0.5f, Y + TileSize * 0.5f, Z), FVector::OneVector);
        const bool bIndustryTile = Tile.tile_type == 8 && Tile.entity_id != UINT32_MAX;
        const NativeIndustryVisual IndustryKind = bIndustryTile
            ? ttd3d::presentation::SelectNativeIndustryVisual(Tile.reserved) : NativeIndustryVisual::Factory;
        if (Tile.tile_type == 3)
        {
            const float ZN = HeightZ(Tile.corner_north_height);
            const float ZE = HeightZ(Tile.corner_east_height);
            const float ZS = HeightZ(Tile.corner_south_height);
            const float ZW = HeightZ(Tile.corner_west_height);
            const float LeveledZ = ttd3d::presentation::TownBuildingModels::ComputeLeveledFoundationZ(ZN, ZE, ZS, ZW);
            if ((Tile.reserved & Ttd3dBridge::HOUSE_NORTH_TILE) != 0)
            {
                const uint8 Footprint = (Tile.reserved & Ttd3dBridge::HOUSE_FOOTPRINT_MASK) >> Ttd3dBridge::HOUSE_FOOTPRINT_SHIFT;
                const float FootprintX = (Footprint & 0x01) != 0 ? 2.0f : 1.0f;
                const float FootprintY = (Footprint & 0x02) != 0 ? 2.0f : 1.0f;

                // Build one skirt across the whole native building footprint.
                // Requiring every tile prevents chunk-clipped houses from
                // receiving a partial skirt that would reintroduce seams.
                TArray<ttd3d::presentation::TownFoundationTileCorners> FoundationCorners;
                FoundationCorners.Reserve(static_cast<int32>(FootprintX * FootprintY));
                bool bCompleteFoundationFootprint = true;
                for (int32 OffsetY = 0; OffsetY < static_cast<int32>(FootprintY); ++OffsetY)
                {
                    for (int32 OffsetX = 0; OffsetX < static_cast<int32>(FootprintX); ++OffsetX)
                    {
                        const FIntPoint PartCoordinate(Tile.x + OffsetX, Tile.y + OffsetY);
                        const Ttd3dBridge::TileRecord* const* Part = NativeTileByCoordinate.Find(PartCoordinate);
                        if (Part == nullptr || *Part == nullptr || (*Part)->tile_type != 3)
                        {
                            bCompleteFoundationFootprint = false;
                            break;
                        }
                        FoundationCorners.Add({{
                            HeightZ((*Part)->corner_north_height),
                            HeightZ((*Part)->corner_east_height),
                            HeightZ((*Part)->corner_south_height),
                            HeightZ((*Part)->corner_west_height),
                        }});
                    }
                    if (!bCompleteFoundationFootprint) break;
                }
                if (bCompleteFoundationFootprint)
                {
                    const std::span<const ttd3d::presentation::TownFoundationTileCorners> CornerSpan(
                        FoundationCorners.GetData(), static_cast<size_t>(FoundationCorners.Num()));
                    const ttd3d::presentation::TownSlopeFoundation Foundation =
                        ttd3d::presentation::TownBuildingModels::ComputeSlopeFoundation(
                            Footprint, LeveledZ, CornerSpan, TileSize);
                    if (Foundation.size_z > 0.0f)
                    {
                        const FVector FoundationCenter(X + TileSize * FootprintX * 0.5f,
                            Y + TileSize * FootprintY * 0.5f, Foundation.center_z);
                        const FVector FoundationSize(Foundation.size_x, Foundation.size_y, Foundation.size_z);
                        AppendNativeBox(NativeStructureMesh, FoundationCenter, FoundationSize,
                            FLinearColor(Foundation.color.x, Foundation.color.y, Foundation.color.z, 1.0f),
                            1.0f / TileSize);
                    }
                }

                const bool bStadium = (Tile.reserved & Ttd3dBridge::HOUSE_STADIUM) != 0;
                const bool bChurch = (Tile.reserved & Ttd3dBridge::HOUSE_CHURCH) != 0;
                UInstancedStaticMeshComponent* const TownHouseComponents[6] = {
                    TownHouse0Instances, TownHouse1Instances, TownHouse2Instances,
                    TownHouse3Instances, TownHouse4Instances, TownHouse5Instances
                };
                UInstancedStaticMeshComponent* const TownHouseSnowComponents[6] = {
                    TownHouseSnow0Instances, TownHouseSnow1Instances, TownHouseSnow2Instances,
                    TownHouseSnow3Instances, TownHouseSnow4Instances, TownHouseSnow5Instances
                };
                const ttd3d::presentation::NativeTownVisualKind VisualKind =
                    ttd3d::presentation::TownBuildingModels::SelectNativeTownVisualKind(Tile.entity_id, bStadium, bChurch);
                UInstancedStaticMeshComponent* House = nullptr;
                switch (VisualKind)
                {
                    case ttd3d::presentation::NativeTownVisualKind::Stadium:
                        House = StadiumInstances.Get();
                        break;
                    case ttd3d::presentation::NativeTownVisualKind::Church:
                        House = ChurchInstances.Get();
                        break;
                    case ttd3d::presentation::NativeTownVisualKind::Statue:
                        House = StatueInstances.Get();
                        break;
                    case ttd3d::presentation::NativeTownVisualKind::Fountain:
                        House = TownFountainInstances.Get();
                        break;
                    case ttd3d::presentation::NativeTownVisualKind::Park:
                        House = TownParkInstances.Get();
                        break;
                    case ttd3d::presentation::NativeTownVisualKind::OfficeTower:
                        House = OfficeTowerInstances.Get();
                        break;
                    case ttd3d::presentation::NativeTownVisualKind::TallFlats:
                        House = TallFlatsInstances.Get();
                        break;
                    case ttd3d::presentation::NativeTownVisualKind::Building:
                    default:
                    {
                        const ttd3d::presentation::TownBuildingArchetype Archetype =
                            ttd3d::presentation::TownBuildingModels::SelectArchetypeForNativeHouseId(Tile.entity_id);
                        House = TownHouseComponents[static_cast<size_t>(Archetype)];
                        break;
                    }
                }
                const uint8 Stage = Tile.reserved & Ttd3dBridge::HOUSE_STAGE_MASK;
                const uint8 TileVariant =
                    ttd3d::presentation::TownBuildingModels::ComputeNativeTileVariant2Bit(Tile.x, Tile.y);
                const bool bHasVisibleBuilding =
                    ttd3d::presentation::TownBuildingModels::HasVisibleBuildingGeometryAtStage(
                        Tile.entity_id, Stage, TileVariant);
                const FVector HouseLocation(X + TileSize * FootprintX * 0.5f,
                    Y + TileSize * FootprintY * 0.5f, LeveledZ);
                const ttd3d::presentation::Vec3f ComputedScale =
                    ttd3d::presentation::TownBuildingModels::ComputeInstanceScale(Footprint, Stage, TileSize);
                const FVector HouseScale(ComputedScale.x, ComputedScale.y, ComputedScale.z);
                if (House && bHasVisibleBuilding)
                {
                    House->AddInstance(FTransform(FRotator::ZeroRotator, HouseLocation, HouseScale), false);
                }
                if (VisualKind == ttd3d::presentation::NativeTownVisualKind::Building &&
                    (Tile.feature_flags & Ttd3dBridge::SurfaceSnow) != 0 && bHasVisibleBuilding)
                {
                    const size_t ArchetypeIndex = static_cast<size_t>(
                        ttd3d::presentation::TownBuildingModels::SelectArchetypeForNativeHouseId(Tile.entity_id));
                    if (ArchetypeIndex < UE_ARRAY_COUNT(TownHouseSnowComponents) && TownHouseSnowComponents[ArchetypeIndex])
                    {
                        TownHouseSnowComponents[ArchetypeIndex]->AddInstance(
                            FTransform(FRotator::ZeroRotator, HouseLocation, HouseScale), false);
                    }
                }
            }
        }
        else if (Tile.tile_type == 4)
        {
            // Retain OpenTTD's climate-specific tree family and growth stage,
            // and deterministically select among the family's procedural
            // species variants from authoritative TileRecord identity.
            const uint32 GrowthStage = Tile.parent_id & 0x7u;
            const uint32 TreeCount = ((Tile.parent_id >> 3) & 0x3u) + 1u;
            const uint32 TreeType = Tile.entity_id;
            const bool bIsDesert = (Tile.feature_flags & Ttd3dBridge::SurfaceDesert) != 0;
            const bool bIsRainforest = (Tile.feature_flags & Ttd3dBridge::SurfaceRainforest) != 0;
            const ttd3d::presentation::NativeTreeFamily Family =
                ttd3d::presentation::ProceduralModels::SelectNativeTreeFamily(
                    TreeType, GrowthStage, bIsDesert, bIsRainforest);
            static const FVector2D TreeOffsets[4] = {
                FVector2D(0.0f, 0.0f), FVector2D(-0.20f, -0.20f),
                FVector2D(0.20f, 0.20f), FVector2D(-0.20f, 0.20f)
            };
            static constexpr float GrowthScales[7] = {0.45f, 0.63f, 0.82f, 1.0f, 0.96f, 0.92f, 0.88f};
            const float GrowthScale = GrowthScales[FMath::Min<uint32>(GrowthStage, UE_ARRAY_COUNT(GrowthScales) - 1)];
            const float TreeScale = 1.25f * GrowthScale;
            const float TreeYaw = static_cast<float>((Tile.entity_id * 37u + Tile.x * 17u + Tile.y * 29u) % 360u);
            for (uint32 TreeIndex = 0; TreeIndex < TreeCount; ++TreeIndex)
            {
                const uint32 Variant = ttd3d::presentation::ProceduralModels::SelectNativeTreeVariant(
                    TreeType, Tile.x, Tile.y, TreeIndex);
                UInstancedStaticMeshComponent* VariantTree = GetNativeTreeInstances(Family, Variant);
                if (!VariantTree)
                {
                    continue;
                }
                const FVector Location(
                    X + TileSize * (0.5f + TreeOffsets[TreeIndex].X),
                    Y + TileSize * (0.5f + TreeOffsets[TreeIndex].Y),
                    Z);
                const float InstanceYaw = TreeYaw + static_cast<float>(TreeIndex) * 83.0f;
                // Keep native tree count, family and growth state exact,
                // while breaking the repeated-clone look of uniform
                // procedural fallback instances. Seed from authoritative
                // tile identity so refreshes produce the same grove.
                uint32 InstanceSeed = Tile.entity_id * 747796405u +
                    static_cast<uint32>(Tile.x) * 2891336453u +
                    static_cast<uint32>(Tile.y) * 277803737u +
                    TreeIndex * 1013904223u;
                InstanceSeed = InstanceSeed * 747796405u + 2891336453u;
                const float CrownScale = FMath::Lerp(0.92f, 1.08f,
                    static_cast<float>((InstanceSeed >> 8) & 0xFFu) / 255.0f);
                const float HeightScale = FMath::Lerp(0.94f, 1.10f,
                    static_cast<float>((InstanceSeed >> 16) & 0xFFu) / 255.0f);
                VariantTree->AddInstance(FTransform(FRotator(0.0f, InstanceYaw, 0.0f), Location,
                    FVector(TreeScale * CrownScale, TreeScale * CrownScale, TreeScale * HeightScale)), false);
            }
        }
        else if (Tile.tile_type == 10 && Tile.raw_type == 4 && HqInstances && !SeenHeadquarters.Contains(Tile.owner))
        {
            SeenHeadquarters.Add(Tile.owner);
            if (NativeOpenTTDSnapshot.MapWidth > 0)
            {
                const uint32 AnchorX = Tile.parent_id % NativeOpenTTDSnapshot.MapWidth;
                const uint32 AnchorY = Tile.parent_id / NativeOpenTTDSnapshot.MapWidth;
                const ttd3d::sim::TileCoord Anchor{static_cast<int32>(AnchorX), static_cast<int32>(AnchorY)};
                const FVector Location((AnchorX + 1.0f) * TileSize, (AnchorY + 1.0f) * TileSize, GetTerrainWorldZ(Anchor));
                HqInstances->AddInstance(FTransform(FRotator(0.0f, NativeHqYawDegrees, 0.0f), Location, FVector::OneVector), false);
            }
        }
        else if (Tile.tile_type == 10 && Tile.raw_type != 4 && NativeOpenTTDSnapshot.MapWidth > 0 &&
            Tile.parent_id == static_cast<uint32>(Tile.x) + static_cast<uint32>(Tile.y) * NativeOpenTTDSnapshot.MapWidth)
        {
            const auto& ObjectSpecs = NativeObjectSpecCatalog.IsEmpty()
                ? NativeOpenTTDSnapshot.ObjectSpecs : NativeObjectSpecCatalog;
            const Ttd3dBridge::ObjectSpecRecord* Spec = ObjectSpecs.FindByPredicate(
                [&Tile](const auto& Entry) { return Entry.type == Tile.raw_type; });
            uint8 WidthTiles = Spec ? FMath::Max<uint8>(Spec->width, 1) : 1;
            uint8 HeightTiles = Spec ? FMath::Max<uint8>(Spec->height, 1) : 1;
            const uint8 ViewCount = Spec ? FMath::Max<uint8>(Spec->views, 1) : 1;
            if ((ViewCount == 2 || ViewCount == 4) && (Tile.reserved & 1u) != 0) Swap(WidthTiles, HeightTiles);
            UInstancedStaticMeshComponent* ObjectMesh = Tile.raw_type == 0 ? TransmitterInstances
                : (Tile.raw_type == 1 ? LighthouseInstances : (Tile.raw_type == 2 ? StatueInstances : NativeObjectProxyInstances));
            const uint32 AnchorX = Tile.x;
            const uint32 AnchorY = Tile.y;
            const FVector ObjectLocation((static_cast<float>(AnchorX) + static_cast<float>(WidthTiles) * 0.5f) * TileSize,
                (static_cast<float>(AnchorY) + static_cast<float>(HeightTiles) * 0.5f) * TileSize, Z);
            const float Yaw = 360.0f * static_cast<float>(Tile.reserved % ViewCount) / static_cast<float>(ViewCount);
            const FVector ObjectScale(static_cast<float>(WidthTiles), static_cast<float>(HeightTiles), 1.0f);
            if (ObjectMesh) ObjectMesh->AddInstance(FTransform(FRotator(0.0f, Yaw, 0.0f), ObjectLocation, ObjectScale), false);
        }
        else if (Tile.tile_type == 5 && Tile.station_type == 0 && StationPlatformInstances)
        {
            const float StationYaw = ttd3d::presentation::NativeRailStationYawDegrees(Tile.rail_track_bits);
            const FTransform StationTransform(
                FRotator(0.0f, StationYaw, 0.0f),
                Transform.GetLocation(),
                Transform.GetScale3D());
            StationPlatformInstances->AddInstance(StationTransform, false);
        }
        else if (Tile.tile_type == 5 && Tile.station_type == 6 && BuoyInstances)
        {
            BuoyInstances->AddInstance(FTransform(FRotator::ZeroRotator, Transform.GetLocation(), FVector::OneVector), false);
        }
        else if (Tile.tile_type == 5 && Tile.station_type == 7 && WaypointInstances)
        {
            const bool bXAxis = Tile.rail_track_bits == 0x01;
            const FVector MarkerLocation = FVector(
                X + TileSize * (bXAxis ? 0.5f : 0.80f),
                Y + TileSize * (bXAxis ? 0.80f : 0.5f), Z);
            const FRotator MarkerRotation(0.0f, bXAxis ? 0.0f : -90.0f, 0.0f);
            WaypointInstances->AddInstance(FTransform(MarkerRotation, MarkerLocation, FVector::OneVector), false);
        }
        else if (Tile.tile_type == 5 && Tile.station_type == 5 && DockInstances)
        {
            ttd3d::presentation::DockPlacementInput DockInput{};
            DockInput.tile_x = static_cast<int32>(Tile.x);
            DockInput.tile_y = static_cast<int32>(Tile.y);
            DockInput.slope = Tile.slope;
            DockInput.native_direction = Tile.reserved;
            DockInput.corner_north_height = Tile.corner_north_height;
            DockInput.corner_east_height = Tile.corner_east_height;
            DockInput.corner_south_height = Tile.corner_south_height;
            DockInput.corner_west_height = Tile.corner_west_height;
            DockInput.tile_size_cm = TileSize;
            DockInput.height_step_cm = HeightStep;
            const ttd3d::presentation::DockPlacement DockPlacement =
                ttd3d::presentation::FacilityModels::ComputeDockPlacement(DockInput);
            if (DockPlacement.should_render)
            {
                DockInstances->AddInstance(
                    FTransform(
                        FRotator(0.0f, DockPlacement.yaw_deg, 0.0f),
                        FVector(DockPlacement.world_origin.x, DockPlacement.world_origin.y, DockPlacement.world_origin.z),
                        FVector(DockPlacement.scale.x, DockPlacement.scale.y, DockPlacement.scale.z)),
                    false);
            }
        }
        else if (Tile.tile_type == 5 &&
            (Tile.station_type == ttd3d::presentation::FacilityModels::kOpenTtdStationTypeOilRig ||
             (Tile.station_type == ttd3d::presentation::FacilityModels::kOpenTtdStationTypeAirport &&
              Tile.raw_type == ttd3d::presentation::FacilityModels::kOpenTtdAirportTypeOilRig)))
        {
            ttd3d::presentation::OilRigStationInput RigStation{};
            RigStation.station_id = Tile.entity_id;
            RigStation.tile_x = static_cast<int32>(Tile.x);
            RigStation.tile_y = static_cast<int32>(Tile.y);
            RigStation.ground_z_cm = Z;
            RigStation.tile_size_cm = TileSize;
            RigStation.height_step_cm = HeightStep;
            ObservedOilRigStations.push_back(RigStation);
        }
        else if (Tile.tile_type == 5 &&
            Tile.station_type == ttd3d::presentation::FacilityModels::kOpenTtdStationTypeAirport)
        {
            const int32 TileX = static_cast<int32>(Tile.x);
            const int32 TileY = static_cast<int32>(Tile.y);
            if (FObservedAirportAggregate* Existing = ObservedAirports.Find(Tile.entity_id))
            {
                Existing->MinTileX = FMath::Min(Existing->MinTileX, TileX);
                Existing->MinTileY = FMath::Min(Existing->MinTileY, TileY);
                Existing->MaxTileX = FMath::Max(Existing->MaxTileX, TileX);
                Existing->MaxTileY = FMath::Max(Existing->MaxTileY, TileY);
                Existing->GroundZCm = FMath::Max(Existing->GroundZCm, Z);
            }
            else
            {
                FObservedAirportAggregate& Agg = ObservedAirports.Add(Tile.entity_id);
                Agg.MinTileX = TileX;
                Agg.MinTileY = TileY;
                Agg.MaxTileX = TileX;
                Agg.MaxTileY = TileY;
                Agg.GroundZCm = Z;
                Agg.RawType = Tile.raw_type;
                Agg.Rotation = Tile.reserved;
            }
        }
        else if (Tile.tile_type == 5 && (Tile.station_type == 3 || Tile.station_type == 2))
        {
            static_assert(ttd3d::presentation::kNativeRoadStopDirectionMask == Ttd3dBridge::ROAD_STOP_DIRECTION_MASK);
            static_assert(ttd3d::presentation::kNativeRoadStopDriveThroughBit == Ttd3dBridge::ROAD_STOP_DRIVE_THROUGH);
            const ttd3d::presentation::NativeRoadStopPlacement Placement =
                ttd3d::presentation::ResolveNativeRoadStopPlacement(Tile.station_type, Tile.reserved);
            UInstancedStaticMeshComponent* StopComponent = nullptr;
            switch (Placement.archetype)
            {
                case ttd3d::presentation::NativeRoadStopArchetype::BusBay:
                    StopComponent = BusStopInstances.Get();
                    break;
                case ttd3d::presentation::NativeRoadStopArchetype::BusDriveThrough:
                    StopComponent = DriveThroughBusStopInstances.Get();
                    break;
                case ttd3d::presentation::NativeRoadStopArchetype::TruckBay:
                    StopComponent = TruckStopInstances.Get();
                    break;
                case ttd3d::presentation::NativeRoadStopArchetype::TruckDriveThrough:
                    StopComponent = DriveThroughTruckStopInstances.Get();
                    break;
                default:
                    break;
            }
            if (StopComponent)
            {
                const FRotator StopRot(0.0f, Placement.yaw_degrees, 0.0f);
                FVector StopLocation = Transform.GetLocation();
                if (!Placement.is_drive_through)
                {
                    // Build an off-street pull-in asphalt bay entering seamlessly from the +X road edge
                    // (kNativeRoadHalfWidthCm = 250 cm, curb = 42 cm) with a raised terminal platform
                    // along -Y so the bus shelter / truck loading dock stands beside the bay rather than
                    // in the middle of the road lane.
                    const bool bSnowStop = (Tile.feature_flags & Ttd3dBridge::SurfaceSnow) != 0;
                    const bool bDesertStop = (Tile.feature_flags & Ttd3dBridge::SurfaceDesert) != 0;
                    const FLinearColor AsphaltCol = bSnowStop
                        ? FLinearColor(0.220f, 0.233f, 0.250f, 1.0f)
                        : (bDesertStop ? FLinearColor(0.198f, 0.189f, 0.173f, 1.0f) : FLinearColor(0.158f, 0.165f, 0.170f, 1.0f));
                    const FLinearColor CurbCol = bSnowStop
                        ? FLinearColor(0.54f, 0.56f, 0.58f, 1.0f)
                        : (bDesertStop ? FLinearColor(0.52f, 0.48f, 0.42f, 1.0f) : FLinearColor(0.48f, 0.49f, 0.47f, 1.0f));
                    const FLinearColor PlazaCol = bSnowStop
                        ? FLinearColor(0.62f, 0.64f, 0.66f, 1.0f)
                        : (bDesertStop ? FLinearColor(0.60f, 0.56f, 0.49f, 1.0f) : FLinearColor(0.56f, 0.57f, 0.55f, 1.0f));
                    const FLinearColor LineCol(0.64f, 0.65f, 0.62f, 1.0f);
                    const FLinearColor HazardCol(0.88f, 0.70f, 0.16f, 1.0f);
                    const float BayUVScale = 1.0f / TileSize;
                    const FVector Origin = Transform.GetLocation();
                    const auto EmitBayLocalQuad = [&](float MinLX, float MaxLX, float MinLY, float MaxLY, float LZ, const FLinearColor& Col)
                    {
                        const FVector P0 = Origin + StopRot.RotateVector(FVector(MinLX, MinLY, LZ));
                        const FVector P1 = Origin + StopRot.RotateVector(FVector(MaxLX, MinLY, LZ));
                        const FVector P2 = Origin + StopRot.RotateVector(FVector(MaxLX, MaxLY, LZ));
                        const FVector P3 = Origin + StopRot.RotateVector(FVector(MinLX, MaxLY, LZ));
                        AppendNativeTriangle(NativeRoadMesh, P0, P1, P2, Col, Col, Col, BayUVScale);
                        AppendNativeTriangle(NativeRoadMesh, P0, P2, P3, Col, Col, Col, BayUVScale);
                    };

                    const float RoadZ = CenterZOffset;
                    const float CurbZ = CenterZOffset + 8.0f;
                    const float MarkZ = CenterZOffset + 2.0f;
                    // Asphalt turnaround bay continuous with adjacent road carriageway [-250, +250] at LX = +800
                    EmitBayLocalQuad(-380.0f, 800.0f, -250.0f, 250.0f, RoadZ, AsphaltCol);
                    // Continuous perimeter stone curbs matching adjacent road curbs [-292..-250] and [+250..+292]
                    EmitBayLocalQuad(500.0f, 800.0f, -292.0f, -250.0f, CurbZ, CurbCol);
                    EmitBayLocalQuad(-422.0f, 800.0f, 250.0f, 292.0f, CurbZ, CurbCol);
                    EmitBayLocalQuad(-422.0f, -380.0f, -292.0f, 292.0f, CurbZ, CurbCol);
                    // Raised concrete terminal platform beside the bay (-Y side) where shelter / freight dock stands
                    EmitBayLocalQuad(-460.0f, 500.0f, -630.0f, -250.0f, CurbZ - 1.0f, CurbCol);
                    EmitBayLocalQuad(-436.0f, 476.0f, -606.0f, -274.0f, CurbZ, PlazaCol);
                    // Bay lane markings, stop bar, and end wheel-stops
                    EmitBayLocalQuad(-340.0f, 770.0f, -234.0f, -222.0f, MarkZ, LineCol);
                    EmitBayLocalQuad(-340.0f, 770.0f, 222.0f, 234.0f, MarkZ, LineCol);
                    EmitBayLocalQuad(-340.0f, -322.0f, -222.0f, 222.0f, MarkZ, LineCol);
                    EmitBayLocalQuad(520.0f, 640.0f, -7.0f, 7.0f, MarkZ, LineCol);
                    EmitBayLocalQuad(690.0f, 785.0f, -7.0f, 7.0f, MarkZ, LineCol);
                    EmitBayLocalQuad(-372.0f, -356.0f, -150.0f, -40.0f, CurbZ + 3.0f, HazardCol);
                    EmitBayLocalQuad(-372.0f, -356.0f, 40.0f, 150.0f, CurbZ + 3.0f, HazardCol);

                    const FVector LocalStopOffset = (Placement.archetype == ttd3d::presentation::NativeRoadStopArchetype::BusBay)
                        ? FVector(-20.0f, -364.0f, CenterZOffset - 14.0f)
                        : FVector(-20.0f, -242.0f, CenterZOffset - 25.0f);
                    StopLocation += StopRot.RotateVector(LocalStopOffset);
                }
                StopComponent->AddInstance(
                    FTransform(StopRot, StopLocation, FVector::OneVector), false);
            }
        }
        if (Tile.tile_type == 2 && Tile.rail_track_bits != 0 && LevelCrossingInstances)
        {
            const float CrossYaw = (Tile.rail_track_bits & 0x01) != 0 ? 0.0f : 90.0f;
            LevelCrossingInstances->AddInstance(FTransform(FRotator(0.0f, CrossYaw, 0.0f), Transform.GetLocation(), FVector::OneVector), false);
        }
        if ((Tile.feature_flags & 0x08) != 0 && DepotInstances)
        {
            const float DepotYaw = ttd3d::presentation::NativeDiagDirectionToUnrealYawDegrees(Tile.reserved);
            DepotInstances->AddInstance(FTransform(FRotator(0.0f, DepotYaw, 0.0f), Transform.GetLocation(), FVector::OneVector), false);
            // Extend a short 3D rail lead track from the depot doorway to the tile exit edge
            // so the depot visually connects seamlessly into adjacent tracks.
            int32 ExitDx = 0, ExitDy = 0;
            ttd3d::presentation::NativeDiagDirectionDelta(Tile.reserved, ExitDx, ExitDy);
            const FVector DepotLoc = Transform.GetLocation();
            const float LeadUVScale = 1.0f / TileSize;
            const FVector LeadStart(DepotLoc.X, DepotLoc.Y, DepotLoc.Z + 18.0f);
            const FVector LeadEnd(
                DepotLoc.X + static_cast<float>(ExitDx) * (TileSize * 0.52f),
                DepotLoc.Y + static_cast<float>(ExitDy) * (TileSize * 0.52f),
                DepotLoc.Z + 18.0f);
            const FVector LeadAcross(-static_cast<float>(ExitDy), static_cast<float>(ExitDx), 0.0f);
            AppendNativeRibbon(NativeTrackMesh, LeadStart, LeadEnd, 270.0f, FLinearColor(0.24f, 0.22f, 0.20f, 1.0f), LeadUVScale);
            for (float RailSide : {-60.0f, 60.0f})
            {
                const FVector Off = LeadAcross * RailSide + FVector(0.0f, 0.0f, 24.0f);
                AppendNativeRibbon(NativeTrackMesh, LeadStart + Off, LeadEnd + Off, 22.0f, FLinearColor(0.84f, 0.87f, 0.90f, 1.0f), LeadUVScale);
            }
        }
        if ((Tile.feature_flags & 0x10) != 0 && RoadDepotInstances)
        {
            const float DepotYaw = ttd3d::presentation::NativeDiagDirectionToUnrealYawDegrees(Tile.reserved);
            RoadDepotInstances->AddInstance(FTransform(FRotator(0.0f, DepotYaw, 0.0f), Transform.GetLocation(), FVector::OneVector), false);
        }
        if (Tile.tile_type == 6 && (Tile.reserved & 0x07) == 3 && ShipDepotInstances)
        {
            const float ShipDepotYaw = ((Tile.reserved >> 5) & 0x01) == 0 ? 0.0f : 90.0f;
            ShipDepotInstances->AddInstance(FTransform(FRotator(0.0f, ShipDepotYaw, 0.0f), Transform.GetLocation(), FVector::OneVector), false);
        }
        else if (IndustryKind == NativeIndustryVisual::Forest)
        {
            for (const auto& Tree : ttd3d::presentation::PlaceNativeForestTrees(Tile.entity_id, Tile.x, Tile.y))
            {
                const float GroundZ = ttd3d::presentation::SampleNativeTileTerrainZ(Tree.tile_u, Tree.tile_v,
                    HeightZ(Tile.corner_north_height), HeightZ(Tile.corner_east_height),
                    HeightZ(Tile.corner_south_height), HeightZ(Tile.corner_west_height));
                const FVector Location(X + Tree.tile_u * TileSize, Y + Tree.tile_v * TileSize, GroundZ);
                IndustryForestInstances->AddInstance(
                    FTransform(FRotator(0.0f, Tree.yaw_degrees, 0.0f), Location, FVector(Tree.scale)), false);
            }
        }
        else if (IndustryKind == NativeIndustryVisual::OilRig)
        {
            // OpenTTD IT_OIL_RIG occupies a 2x3 native industry layout whose (0,0) tile
            // becomes StationType::Oilrig / AT_OILRIG. Aggregate observed industry tiles
            // so CollectOilRigPlacements recovers the full 2x3 anchor and deduplicates
            // against the associated StationType::Oilrig tile.
            const int32 TileX = static_cast<int32>(Tile.x);
            const int32 TileY = static_cast<int32>(Tile.y);
            if (FObservedOilRigIndustry* Existing = ObservedOilRigIndustries.Find(Tile.entity_id))
            {
                Existing->MinTileX = FMath::Min(Existing->MinTileX, TileX);
                Existing->MinTileY = FMath::Min(Existing->MinTileY, TileY);
                Existing->MaxTileX = FMath::Max(Existing->MaxTileX, TileX);
                Existing->MaxTileY = FMath::Max(Existing->MaxTileY, TileY);
                Existing->GroundZCm = FMath::Max(Existing->GroundZCm, Z);
            }
            else
            {
                FObservedOilRigIndustry& Agg = ObservedOilRigIndustries.Add(Tile.entity_id);
                Agg.MinTileX = TileX;
                Agg.MinTileY = TileY;
                Agg.MaxTileX = TileX;
                Agg.MaxTileY = TileY;
                Agg.GroundZCm = Z;
            }
        }
        else if (bIndustryTile)
        {
            const int32 TileX = static_cast<int32>(Tile.x);
            const int32 TileY = static_cast<int32>(Tile.y);
            if (FObservedIndustryCompound* Existing = ObservedIndustries.Find(Tile.entity_id))
            {
                Existing->MinTileX = FMath::Min(Existing->MinTileX, TileX);
                Existing->MinTileY = FMath::Min(Existing->MinTileY, TileY);
                Existing->MaxTileX = FMath::Max(Existing->MaxTileX, TileX);
                Existing->MaxTileY = FMath::Max(Existing->MaxTileY, TileY);
                Existing->MaxGroundZCm = FMath::Max(Existing->MaxGroundZCm, Z);
            }
            else
            {
                FObservedIndustryCompound& Agg = ObservedIndustries.Add(Tile.entity_id);
                Agg.MinTileX = TileX;
                Agg.MinTileY = TileY;
                Agg.MaxTileX = TileX;
                Agg.MaxTileY = TileY;
                Agg.MaxGroundZCm = Z;
                Agg.Kind = IndustryKind;
            }
        }

        // Render signal objects from OpenTTD's per-trackdir presence and aspect snapshot.
        // The native rail command and signal simulation remain authoritative.
        for (uint8 Trackdir = 0; Trackdir < 16; ++Trackdir)
        {
            const uint16 Bit = static_cast<uint16>(1u << Trackdir);
            if ((Tile.signal_trackdirs & Bit) == 0) continue;

            FVector SignalLocation = FVector(X + TileSize * 0.5f, Y + TileSize * 0.5f, Z + CenterZOffset);
            FRotator SignalRotation = FRotator::ZeroRotator;
            switch (Trackdir)
            {
                case 0: case 12: SignalLocation.Y -= TileSize * 0.25f; SignalRotation.Yaw = 90.0f; break;
                case 1: case 13: SignalLocation.X += TileSize * 0.25f; SignalRotation.Yaw = 180.0f; break;
                case 2: case 3: case 10: case 11: SignalLocation.X += TileSize * 0.25f; SignalRotation.Yaw = 0.0f; break;
                case 4: case 5: case 8: case 9: SignalLocation.Y += TileSize * 0.25f; SignalRotation.Yaw = 270.0f; break;
                default: continue;
            }
            const FTransform SignalTransform(SignalRotation, SignalLocation, FVector::OneVector);
            const bool bGreen = (Tile.signal_green_trackdirs & Bit) != 0;
            const bool bSemaphore = (Tile.signal_semaphore_trackdirs & Bit) != 0;
            const uint8 SignalType = static_cast<uint8>((Tile.signal_type_by_trackdir >> (Trackdir * 3)) & 0x07u);
            const bool bPathSignal = (SignalType == 4u || SignalType == 5u);
            UInstancedStaticMeshComponent* SignalInstances = bSemaphore
                ? (bGreen ? SemaphoreGreenInstances : SemaphoreRedInstances)
                : (bPathSignal
                    ? (bGreen ? PathSignalGreenInstances : PathSignalRedInstances)
                    : (bGreen ? SignalGreenInstances : SignalRedInstances));
            if (SignalInstances) SignalInstances->AddInstance(SignalTransform, false);
        }
    }

    // Place each observed OpenTTD airport once using its aggregated footprint,
    // AirportRecord dimensions, and native Direction rotation.
    for (const TPair<uint32, FObservedAirportAggregate>& Entry : ObservedAirports)
    {
        const uint32 StationId = Entry.Key;
        const FObservedAirportAggregate& Agg = Entry.Value;
        ttd3d::presentation::AirportPlacementInput AirportInput{};
        AirportInput.native_airport_type = Agg.RawType;
        AirportInput.native_rotation = Agg.Rotation;
        AirportInput.observed.min_tile_x = Agg.MinTileX;
        AirportInput.observed.min_tile_y = Agg.MinTileY;
        AirportInput.observed.max_tile_x = Agg.MaxTileX;
        AirportInput.observed.max_tile_y = Agg.MaxTileY;
        AirportInput.observed.ground_z_cm = Agg.GroundZCm;
        AirportInput.tile_size_cm = TileSize;

        if (const Ttd3dBridge::AirportRecord* CatalogRecord = NativeOpenTTDSnapshot.Airports.FindByPredicate(
            [RawType = Agg.RawType](const Ttd3dBridge::AirportRecord& Record)
            {
                return Record.type == RawType;
            }))
        {
            AirportInput.catalog_size_x = CatalogRecord->size_x;
            AirportInput.catalog_size_y = CatalogRecord->size_y;
        }
        if (const Ttd3dBridge::NativeEntityRecord* AirportEntity = NativeOpenTTDSnapshot.Entities.FindByPredicate(
            [StationId](const Ttd3dBridge::NativeEntityRecord& Entity)
            {
                return Entity.kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Station) && Entity.id == StationId;
            }))
        {
            AirportInput.has_station_entity_tile = true;
            AirportInput.station_entity_tile_x = static_cast<int32>(AirportEntity->tile_x);
            AirportInput.station_entity_tile_y = static_cast<int32>(AirportEntity->tile_y);
        }

        const ttd3d::presentation::AirportPlacement Placement =
            ttd3d::presentation::FacilityModels::ComputeAirportPlacement(AirportInput);
        UInstancedStaticMeshComponent* TargetComponent = AirportInstances;
        switch (Placement.archetype)
        {
            case ttd3d::presentation::AirportArchetype::SmallAirfield:       TargetComponent = AirportInstances; break;
            case ttd3d::presentation::AirportArchetype::CityAirport:         TargetComponent = AirportCityInstances; break;
            case ttd3d::presentation::AirportArchetype::InternationalHub:    TargetComponent = AirportInternationalInstances; break;
            case ttd3d::presentation::AirportArchetype::IntercontinentalHub: TargetComponent = AirportIntercontinentalInstances; break;
            case ttd3d::presentation::AirportArchetype::Heliport:            TargetComponent = HeliportInstances; break;
            case ttd3d::presentation::AirportArchetype::Helidepot:           TargetComponent = HelidepotInstances; break;
            case ttd3d::presentation::AirportArchetype::Helistation:         TargetComponent = HelistationInstances; break;
            case ttd3d::presentation::AirportArchetype::OilRig:              TargetComponent = OilRigInstances; break;
            default:                                                         TargetComponent = AirportInstances; break;
        }
        if (TargetComponent)
        {
            TargetComponent->AddInstance(
                FTransform(
                    FRotator(0.0f, Placement.yaw_deg, 0.0f),
                    FVector(Placement.world_center.x, Placement.world_center.y, Placement.world_center.z),
                    FVector(Placement.scale.x, Placement.scale.y, Placement.scale.z)),
                false);
        }
    }

    // Place each observed OpenTTD 2x3 offshore oil rig once using IT_OIL_RIG
    // industry tiles/anchors deduplicated against StationType::Oilrig / AT_OILRIG.
    // Place each observed multi-tile industry once at the center of its compound
    // bounding box with monumental scaling so 3D complexes fill their yards cleanly.
    for (const TPair<uint32, FObservedIndustryCompound>& Entry : ObservedIndustries)
    {
        const FObservedIndustryCompound& Agg = Entry.Value;
        UInstancedStaticMeshComponent* IndustryVisual = IndustryFactoryInstances;
        switch (Agg.Kind)
        {
            case ttd3d::presentation::NativeIndustryVisual::CoalMine: IndustryVisual = IndustryCoalInstances; break;
            case ttd3d::presentation::NativeIndustryVisual::IronMine: IndustryVisual = IndustryIronInstances; break;
            case ttd3d::presentation::NativeIndustryVisual::PowerStation: IndustryVisual = IndustryPowerInstances; break;
            case ttd3d::presentation::NativeIndustryVisual::Sawmill: IndustryVisual = IndustryWoodInstances; break;
            case ttd3d::presentation::NativeIndustryVisual::SteelMill: IndustryVisual = IndustrySteelInstances; break;
            case ttd3d::presentation::NativeIndustryVisual::Farm: IndustryVisual = IndustryFarmInstances; break;
            default: break;
        }
        if (!IndustryVisual) continue;
        const int32 SpanX = Agg.MaxTileX - Agg.MinTileX + 1;
        const int32 SpanY = Agg.MaxTileY - Agg.MinTileY + 1;
        const auto Scale = ttd3d::presentation::ComputeNativeIndustryCompoundScale(SpanX, SpanY, TileSize);
        const FVector CenterPos(
            static_cast<float>(Agg.MinTileX + Agg.MaxTileX + 1) * 0.5f * TileSize,
            static_cast<float>(Agg.MinTileY + Agg.MaxTileY + 1) * 0.5f * TileSize,
            Agg.MaxGroundZCm);
        IndustryVisual->AddInstance(FTransform(FRotator::ZeroRotator, CenterPos, FVector(Scale.scale_xy, Scale.scale_xy, Scale.scale_z)), false);
    }

    if (OilRigInstances && (!ObservedOilRigIndustries.IsEmpty() || !ObservedOilRigStations.empty()))
    {
        std::vector<ttd3d::presentation::OilRigIndustryInput> RigIndustries;
        RigIndustries.reserve(static_cast<size_t>(ObservedOilRigIndustries.Num()));
        for (const TPair<uint32, FObservedOilRigIndustry>& Entry : ObservedOilRigIndustries)
        {
            ttd3d::presentation::OilRigIndustryInput IndInput{};
            IndInput.industry_id = Entry.Key;
            IndInput.observed.min_tile_x = Entry.Value.MinTileX;
            IndInput.observed.min_tile_y = Entry.Value.MinTileY;
            IndInput.observed.max_tile_x = Entry.Value.MaxTileX;
            IndInput.observed.max_tile_y = Entry.Value.MaxTileY;
            IndInput.observed.ground_z_cm = Entry.Value.GroundZCm;
            IndInput.tile_size_cm = TileSize;
            IndInput.height_step_cm = HeightStep;
            if (const Ttd3dBridge::NativeEntityRecord* IndustryEntity = NativeOpenTTDSnapshot.Entities.FindByPredicate(
                [IndustryId = Entry.Key](const Ttd3dBridge::NativeEntityRecord& Entity)
                {
                    return Entity.kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Industry) && Entity.id == IndustryId;
                }))
            {
                IndInput.has_industry_entity_anchor = true;
                IndInput.industry_entity_tile_x = static_cast<int32>(IndustryEntity->tile_x);
                IndInput.industry_entity_tile_y = static_cast<int32>(IndustryEntity->tile_y);
            }
            RigIndustries.push_back(IndInput);
        }
        const std::vector<ttd3d::presentation::OilRigPlacement> RigPlacements =
            ttd3d::presentation::FacilityModels::CollectOilRigPlacements(RigIndustries, ObservedOilRigStations);
        for (const ttd3d::presentation::OilRigPlacement& RigPlacement : RigPlacements)
        {
            OilRigInstances->AddInstance(
                FTransform(
                    FRotator(0.0f, RigPlacement.yaw_deg, 0.0f),
                    FVector(RigPlacement.world_center.x, RigPlacement.world_center.y, RigPlacement.world_center.z),
                    FVector(RigPlacement.scale.x, RigPlacement.scale.y, RigPlacement.scale.z)),
                false);
        }
    }

    UploadMeshToProcComp(TerrainMeshComponent, NativeTerrainMesh, true);
    UploadMeshToProcComp(WaterMeshComponent, NativeWaterMesh, false);
    UploadMeshToProcComp(TrackMeshComponent, NativeTrackMesh, false);
    RebuildNativeReservationMesh();
    UploadMeshToProcComp(RoadMeshComponent, NativeRoadMesh, false);
    UploadMeshToProcComp(StructureMeshComponent, NativeStructureMesh, false);
    UploadMeshToProcComp(BridgeSpanMeshComponent, NativeBridgeSpanMesh, false);
    UploadMeshToProcComp(BridgeTrackMeshComponent, NativeBridgeTrackMesh, false);
    if (bRebuildCatenary)
    {
        UploadMeshToProcComp(CatenaryMeshComponent, NativeCatenaryMesh, false);
        UploadMeshToProcComp(BridgeRoadCatenaryMeshComponent, NativeBridgeRoadCatenaryMesh, false);
        UploadMeshToProcComp(LowBridgeRailCatenaryMeshComponent, NativeLowBridgeRailCatenaryMesh, false);
        UploadMeshToProcComp(LowBridgeRoadCatenaryMeshComponent, NativeLowBridgeRoadCatenaryMesh, false);
        NativeCatenaryLayoutHash = CatenaryHash;
    }
    RebuildNativeOverviewTerrain();
    for (UInstancedStaticMeshComponent* Component : NativeInstances)
    {
        if (Component) Component->MarkRenderStateDirty();
    }
    SyncNativeOpenTTDVehicles();
}

void ATtdGameWorldActor::RebuildNativeReservationMesh()
{
    NativeReservationMesh.Clear();
    const float TileSize = TrainController.Config().tile_size_cm;
    const float HeightStep = TrainController.Config().height_step_cm;
    const float RailHeight = TrainController.Config().rail_height_cm + TrainController.Config().ballast_height_cm;
    for (const Ttd3dBridge::TileRecord& Tile : NativeOpenTTDSnapshot.Tiles)
    {
        const uint8 ReservedTrackBits = static_cast<uint8>((Tile.signal_reserved >> 8) & 0x3Fu);
        if (ReservedTrackBits == 0 || Tile.tile_type == 7 || Tile.tile_type == 9) continue;
        const float X = static_cast<float>(Tile.x) * TileSize;
        const float Y = static_cast<float>(Tile.y) * TileSize;
        const float ZN = static_cast<float>(Tile.corner_north_height) * HeightStep;
        const float ZE = static_cast<float>(Tile.corner_east_height) * HeightStep;
        const float ZS = static_cast<float>(Tile.corner_south_height) * HeightStep;
        const float ZW = static_cast<float>(Tile.corner_west_height) * HeightStep;
        for (uint8 Bit = 0; Bit < 6; ++Bit)
        {
            if ((ReservedTrackBits & (1u << Bit)) == 0) continue;
            AppendNativeRailTrack(NativeReservationMesh, Bit, X, Y, TileSize,
                ZN, ZE, ZS, ZW, RailHeight + 40.0f, 92.0f, 1.0f / TileSize,
                FLinearColor(0.04f, 0.78f, 0.92f, 1.0f));
        }
    }
    UploadMeshToProcComp(ReservationMeshComponent, NativeReservationMesh, false);
    NativeReservationHash = 0;
    for (const Ttd3dBridge::TileRecord& Tile : NativeOpenTTDSnapshot.Tiles)
    {
        NativeReservationHash = FCrc::MemCrc32(&Tile.x, sizeof(Tile.x), NativeReservationHash);
        NativeReservationHash = FCrc::MemCrc32(&Tile.y, sizeof(Tile.y), NativeReservationHash);
        const uint8 ReservedTrackBits = static_cast<uint8>(Tile.signal_reserved >> 8);
        NativeReservationHash = FCrc::MemCrc32(&ReservedTrackBits, sizeof(ReservedTrackBits), NativeReservationHash);
    }
}

void ATtdGameWorldActor::RebuildNativeOverviewTerrain()
{
    NativeFarTerrainMesh.Clear();
    NativeFarWaterMesh.Clear();

    const uint32 Side = Ttd3dBridge::MAP_OVERVIEW_SIDE;
    const uint32 MapWidth = NativeMapWidth;
    const uint32 MapHeight = NativeMapHeight;
    if (MapWidth == 0 || MapHeight == 0 ||
        NativeOpenTTDSnapshot.MapOverview.Num() != Ttd3dBridge::MAP_OVERVIEW_CELLS)
    {
        UploadMeshToProcComp(FarTerrainMeshComponent, NativeFarTerrainMesh, false);
        UploadMeshToProcComp(FarWaterMeshComponent, NativeFarWaterMesh, false);
        return;
    }

    const float TileSize = TrainController.Config().tile_size_cm;
    const float HeightStep = TrainController.Config().height_step_cm;
    const float UVScale = 0.25f / TileSize;
    const float CellWidth = static_cast<float>(MapWidth) / Side;
    const float CellHeight = static_cast<float>(MapHeight) / Side;
    TMap<FIntPoint, const Ttd3dBridge::TileRecord*> LoadedTileByCoordinate;
    LoadedTileByCoordinate.Reserve(NativeOpenTTDSnapshot.Tiles.Num());
    for (const Ttd3dBridge::TileRecord& Tile : NativeOpenTTDSnapshot.Tiles)
    {
        LoadedTileByCoordinate.Add(FIntPoint(Tile.x, Tile.y), &Tile);
    }
    auto CornerHeight = [this, &LoadedTileByCoordinate, Side, MapWidth, MapHeight, HeightStep](uint32 GridX, uint32 GridY)
    {
        const uint32 VertexTileX = GridX * MapWidth / Side;
        const uint32 VertexTileY = GridY * MapHeight / Side;
        uint32 LoadedHeightSum = 0;
        uint32 LoadedHeightSamples = 0;
        uint32 OverviewHeightSum = 0;
        uint32 OverviewHeightSamples = 0;
        for (int32 DeltaY : {-1, 0})
        {
            for (int32 DeltaX : {-1, 0})
            {
                const int64 TileX64 = static_cast<int64>(VertexTileX) + DeltaX;
                const int64 TileY64 = static_cast<int64>(VertexTileY) + DeltaY;
                if (TileX64 < 0 || TileY64 < 0 || TileX64 >= MapWidth || TileY64 >= MapHeight) continue;
                const uint32 TileX = static_cast<uint32>(TileX64);
                const uint32 TileY = static_cast<uint32>(TileY64);
                const uint8* NativeCornerHeight = nullptr;
                const Ttd3dBridge::TileRecord* LoadedTile = LoadedTileByCoordinate.FindRef(FIntPoint(TileX, TileY));
                if (LoadedTile != nullptr)
                {
                    if (DeltaX < 0)
                        NativeCornerHeight = DeltaY < 0 ? &LoadedTile->corner_south_height : &LoadedTile->corner_west_height;
                    else
                        NativeCornerHeight = DeltaY < 0 ? &LoadedTile->corner_east_height : &LoadedTile->corner_north_height;
                    LoadedHeightSum += *NativeCornerHeight;
                    ++LoadedHeightSamples;
                }
            }
        }

        for (int32 DeltaY : {-1, 0})
        {
            for (int32 DeltaX : {-1, 0})
            {
                const int64 CellX64 = static_cast<int64>(GridX) + DeltaX;
                const int64 CellY64 = static_cast<int64>(GridY) + DeltaY;
                if (CellX64 < 0 || CellY64 < 0 || CellX64 >= Side || CellY64 >= Side) continue;
                const uint32 CellIndex = static_cast<uint32>(CellY64) * Side + static_cast<uint32>(CellX64);
                const Ttd3dBridge::MapOverviewRecord& Overview = NativeOpenTTDSnapshot.MapOverview[CellIndex];
                const uint8* NativeCornerHeight = nullptr;
                if (DeltaX < 0)
                    NativeCornerHeight = DeltaY < 0 ? &Overview.corner_south_height : &Overview.corner_west_height;
                else
                    NativeCornerHeight = DeltaY < 0 ? &Overview.corner_east_height : &Overview.corner_north_height;
                OverviewHeightSum += *NativeCornerHeight;
                ++OverviewHeightSamples;
            }
        }

        // Exact authoritative near-tile heights define shared LOD boundary
        // vertices. Elsewhere, use the matching corners of adjacent overview
        // samples so every coarse cell shares a continuous height at its edges.
        if (LoadedHeightSamples > 0)
            return static_cast<float>(LoadedHeightSum) / LoadedHeightSamples * HeightStep;
        if (OverviewHeightSamples > 0)
            return static_cast<float>(OverviewHeightSum) / OverviewHeightSamples * HeightStep;
        return 0.0f;
    };
    const uint32 CornerSide = Side + 1;
    TArray<float> CornerHeights;
    CornerHeights.SetNumUninitialized(CornerSide * CornerSide);
    for (uint32 GridY = 0; GridY <= Side; ++GridY)
    {
        for (uint32 GridX = 0; GridX <= Side; ++GridX)
        {
            CornerHeights[GridY * CornerSide + GridX] = CornerHeight(GridX, GridY);
        }
    }

    for (uint32 CellY = 0; CellY < Side; ++CellY)
    {
        for (uint32 CellX = 0; CellX < Side; ++CellX)
        {
            const uint32 Index = CellY * Side + CellX;
            const Ttd3dBridge::MapOverviewRecord& Overview = NativeOpenTTDSnapshot.MapOverview[Index];
            const uint32 TileX = FMath::Min(MapWidth - 1, ((CellX * 2 + 1) * MapWidth) / (Side * 2));
            const uint32 TileY = FMath::Min(MapHeight - 1, ((CellY * 2 + 1) * MapHeight) / (Side * 2));
            const FIntPoint ChunkKey(
                static_cast<int32>(TileX / Ttd3dBridge::MAX_REGION_SIDE),
                static_cast<int32>(TileY / Ttd3dBridge::MAX_REGION_SIDE));
            // Native chunk geometry owns these cells while loaded. Keeping the
            // coarse grid out of that footprint prevents z-fighting at LOD seams.
            if (NativeChunkCache.Contains(ChunkKey)) continue;

            Ttd3dBridge::TileRecord ColorSource{};
            ColorSource.x = static_cast<uint16>(TileX);
            ColorSource.y = static_cast<uint16>(TileY);
            ColorSource.tile_type = Overview.tile_type;
            // Overview flags describe tile classes present in the entire cell.
            // They do not carry the representative tile's climate surface flags.
            ColorSource.slope = Overview.slope;
            FLinearColor Color = NativeTileColor(ColorSource, NativeOpenTTDSnapshot.Landscape);
            if (NativeTownAuthorityZoneTownId != UINT32_MAX &&
                NativeMapOverviewAuthorityTownId == NativeTownAuthorityZoneTownId && Overview.reserved > 0)
            {
                const float ZoneCoverage = static_cast<float>(Overview.reserved) / 255.0f;
                Color = FLinearColor::LerpUsingHSV(Color,
                    FLinearColor(0.72f, 0.035f, 0.025f, 1.0f), 0.38f * ZoneCoverage);
            }
            const float X0 = static_cast<float>(CellX) * CellWidth * TileSize;
            const float X1 = static_cast<float>(CellX + 1) * CellWidth * TileSize;
            const float Y0 = static_cast<float>(CellY) * CellHeight * TileSize;
            const float Y1 = static_cast<float>(CellY + 1) * CellHeight * TileSize;
            const FVector NW(X0, Y0, CornerHeights[CellY * CornerSide + CellX]);
            const FVector SW(X0, Y1, CornerHeights[(CellY + 1) * CornerSide + CellX]);
            const FVector SE(X1, Y1, CornerHeights[(CellY + 1) * CornerSide + CellX + 1]);
            const FVector NE(X1, Y0, CornerHeights[CellY * CornerSide + CellX + 1]);
            ttd3d::presentation::MeshData& Mesh = Overview.tile_type == 6
                ? NativeFarWaterMesh : NativeFarTerrainMesh;
            // Match detailed terrain's XY winding before Unreal's index reversal.
            AppendNativeTriangle(Mesh, NW, SE, SW, Color, UVScale);
            AppendNativeTriangle(Mesh, NW, NE, SE, Color, UVScale);
        }
    }

    UploadMeshToProcComp(FarTerrainMeshComponent, NativeFarTerrainMesh, false);
    UploadMeshToProcComp(FarWaterMeshComponent, NativeFarWaterMesh, false);
}

void ATtdGameWorldActor::SyncNativeOpenTTDVehicles()
{
    const TArray<UInstancedStaticMeshComponent*> VehicleComponents = {
        LocomotiveInstances, LocomotiveDieselInstances, LocomotiveElectricInstances,
        LocomotiveMonorailInstances, LocomotiveMaglevInstances, WagonInstances, WagonPassengerInstances,
        WagonWoodInstances, WagonGoodsInstances, WagonTankInstances, BusInstances, TruckInstances, TankTruckInstances, BoxTruckInstances, ShipInstances, AircraftInstances
    };
    const float PreviousAlpha = NativeVehicleInterpolationDuration > 0.0f
        ? FMath::Clamp(NativeVehicleInterpolationElapsed / NativeVehicleInterpolationDuration, 0.0f, 1.0f)
        : 1.0f;
    if (NativeVehiclePresentations.IsEmpty())
    {
        NativeVehicleInterpolationDuration = 0.06f;
    }
    else
    {
        // Tight cadence clamp (45ms..160ms) ensures an occasional background region sync
        // never stretches interpolation and causes stop-and-go lurches on any vehicle type.
        const float MeasuredCadence = FMath::Clamp(NativeVehicleInterpolationElapsed * 1.15f, 0.045f, 0.16f);
        NativeVehicleInterpolationDuration = FMath::Lerp(NativeVehicleInterpolationDuration, MeasuredCadence, 0.35f);
    }
    NativeVehicleInterpolationElapsed = 0.0f;

    for (UInstancedStaticMeshComponent* Component : VehicleComponents)
    {
        if (Component) Component->ClearInstances();
    }

    TMap<uint32, FNativeVehiclePresentation> NextPresentations;
    NextPresentations.Reserve(NativeOpenTTDSnapshot.Vehicles.Num());
    const float TileSize = TrainController.Config().tile_size_cm;
    const float HeightStep = TrainController.Config().height_step_cm;
    constexpr float VehicleInstanceScale = ttd3d::presentation::kNativeVehicleInstanceScale;
    const FVector VehicleScale(VehicleInstanceScale);
    for (const Ttd3dBridge::VehicleRecord& Vehicle : NativeOpenTTDSnapshot.Vehicles)
    {
        UInstancedStaticMeshComponent* Component = nullptr;
        if (Vehicle.vehicle_type == 0) // Train
        {
            if ((Vehicle.role_flags & 0x01) != 0)
                // The native bridge exports OpenTTD EngineClass values:
                // Steam=0, Diesel=1, Electric=2, Monorail=3, Maglev=4.
                switch (Vehicle.reserved)
                {
                    case 0: Component = LocomotiveInstances; break;
                    case 1: Component = LocomotiveDieselInstances; break;
                    case 2: Component = LocomotiveElectricInstances; break;
                    case 3: Component = LocomotiveMonorailInstances; break;
                    case 4: Component = LocomotiveMaglevInstances; break;
                    default: Component = LocomotiveDieselInstances; break;
                }
            else
            {
                const auto* Cargo = NativeOpenTTDSnapshot.Cargos.FindByPredicate([&Vehicle](const auto& Entry)
                    { return Entry.cargo_type == Vehicle.cargo_type; });
                const uint16 CargoClasses = Cargo ? static_cast<uint16>(Cargo->reserved[0] | (static_cast<uint16>(Cargo->reserved[1]) << 8)) : 0;
                if ((CargoClasses & (1u << 0)) != 0) Component = WagonPassengerInstances; // Passengers
                else if ((CargoClasses & (1u << 6)) != 0) Component = WagonTankInstances; // Liquids
                else if ((CargoClasses & ((1u << 4) | (1u << 5))) != 0) Component = WagonWoodInstances; // Bulk and piece goods
                else Component = Cargo ? WagonGoodsInstances : WagonInstances;
            }
        }
        else if (Vehicle.vehicle_type == 1) // Road vehicle
        {
            const auto* Cargo = NativeOpenTTDSnapshot.Cargos.FindByPredicate([&Vehicle](const auto& Entry)
                { return Entry.cargo_type == Vehicle.cargo_type; });
            const uint16 CargoClasses = Cargo
                ? static_cast<uint16>(Cargo->reserved[0] | (static_cast<uint16>(Cargo->reserved[1]) << 8))
                : 0;
            using ttd3d::presentation::NativeRoadVehicleBody;
            using ttd3d::presentation::SelectNativeRoadVehicleBody;
            switch (SelectNativeRoadVehicleBody(Vehicle.role_flags, CargoClasses))
            {
                case NativeRoadVehicleBody::Bus:        Component = BusInstances; break;
                case NativeRoadVehicleBody::Tank:       Component = TankTruckInstances; break;
                case NativeRoadVehicleBody::BulkTipper: Component = TruckInstances; break;
                default:                                Component = BoxTruckInstances; break;
            }
        }
        else if (Vehicle.vehicle_type == 2) // Ship
        {
            Component = ShipInstances;
        }
        else if (Vehicle.vehicle_type == 3) // Aircraft
        {
            Component = AircraftInstances;
        }
        else
        {
            continue; // Effect and disaster vehicles have separate rendering and visibility rules.
        }
        if (!Component) continue;

        // Align Build*Mesh() local +X with OpenTTD's GetNewVehiclePos delta under
        // direct native (x, y) -> Unreal (X, Y) mapping, and seat ships at their
        // scaled midship waterline on the authoritative Vehicle.z water surface.
        const float Yaw = ttd3d::presentation::NativeDirectionToUnrealYawDegrees(Vehicle.direction);
        // Road vehicle tires touch local Z = 0, so seat them directly on the asphalt surface (+8 cm)
        // instead of floating at the +45 cm default offset.
        const float VehicleZ = Vehicle.vehicle_type == ttd3d::presentation::kNativeVehicleTypeRoad
            ? (ttd3d::presentation::NativeVehicleSurfaceZCm(Vehicle.z, HeightStep) + 8.0f)
            : ttd3d::presentation::NativeVehicleWorldZCm(
                Vehicle.vehicle_type, Vehicle.z, HeightStep, VehicleInstanceScale);
        const FVector Position(
            ttd3d::presentation::NativeVehicleWorldXYCm(Vehicle.x, TileSize),
            ttd3d::presentation::NativeVehicleWorldXYCm(Vehicle.y, TileSize),
            VehicleZ);
        const FQuat TargetRotation = FRotator(0.0f, Yaw, 0.0f).Quaternion();
        FVector StartLocation = Position;
        FQuat StartRotation = TargetRotation;
        float StartYawDeg = Yaw;
        float StartPitchDeg = 0.0f;
        float StartRollDeg = 0.0f;
        const bool bAirborne = (Vehicle.vehicle_type == 3) && (Vehicle.z > 16);
        if (const FNativeVehiclePresentation* Previous = NativeVehiclePresentations.Find(Vehicle.id))
        {
            const bool bIdReused = ttd3d::presentation::ShouldResetVehiclePresentation(
                Previous->VehicleType, Previous->EngineType, Vehicle.vehicle_type, Vehicle.engine_id);
            // Lock onto authoritative pose only when stopped AND already finished the previous visual segment.
            const bool bStoppedInPlace = (Vehicle.speed == 0) &&
                (FVector::DistSquared(Previous->TargetLocation, Position) < 25.0f) &&
                (PreviousAlpha >= 0.99f);
            if (!bIdReused && !bStoppedInPlace)
            {
                const bool bUseCurve = (Previous->VehicleType <= 3);
                const bool bPrevAircraft = (Previous->VehicleType == 3);
                const auto PrevPose = ttd3d::presentation::EvaluateSmoothNativeVehiclePose(
                    static_cast<float>(Previous->StartLocation.X),
                    static_cast<float>(Previous->StartLocation.Y),
                    static_cast<float>(Previous->StartLocation.Z),
                    Previous->StartYawDeg,
                    static_cast<float>(Previous->TargetLocation.X),
                    static_cast<float>(Previous->TargetLocation.Y),
                    static_cast<float>(Previous->TargetLocation.Z),
                    Previous->TargetYawDeg,
                    PreviousAlpha,
                    bUseCurve,
                    TileSize * 4.0f,
                    bPrevAircraft,
                    Previous->bIsAirborne,
                    Previous->StartPitchDeg,
                    Previous->StartRollDeg);
                StartLocation = FVector(PrevPose.x, PrevPose.y, PrevPose.z);
                StartYawDeg = PrevPose.yaw_deg;
                StartPitchDeg = PrevPose.pitch_deg;
                StartRollDeg = PrevPose.roll_deg;
                StartRotation = FRotator(StartPitchDeg, StartYawDeg, StartRollDeg).Quaternion();
            }
        }
        const int32 InstanceIndex = Component->AddInstance(FTransform(StartRotation, StartLocation, VehicleScale), false);
        FNativeVehiclePresentation& Presentation = NextPresentations.Add(Vehicle.id);
        Presentation.Component = Component;
        Presentation.InstanceIndex = InstanceIndex;
        Presentation.VehicleType = Vehicle.vehicle_type;
        Presentation.EngineType = Vehicle.engine_id;
        Presentation.bIsAirborne = bAirborne;
        Presentation.StartLocation = StartLocation;
        Presentation.TargetLocation = Position;
        Presentation.StartRotation = StartRotation;
        Presentation.TargetRotation = TargetRotation;
        Presentation.StartYawDeg = StartYawDeg;
        Presentation.TargetYawDeg = Yaw;
        Presentation.StartPitchDeg = StartPitchDeg;
        Presentation.StartRollDeg = StartRollDeg;
    }
    NativeVehiclePresentations = MoveTemp(NextPresentations);
    for (UInstancedStaticMeshComponent* Component : VehicleComponents)
    {
        if (Component) Component->MarkRenderStateDirty();
    }
}

void ATtdGameWorldActor::UpdateNativeVehiclePresentation(float DeltaTime)
{
    if (!bNativeOpenTTDViewActive) return;
    const bool bAlreadyAtEnd = NativeVehicleInterpolationElapsed >= NativeVehicleInterpolationDuration;
    NativeVehicleInterpolationElapsed += FMath::Max(DeltaTime, 0.0f);
    if (NativeVehiclePresentations.IsEmpty() || NativeVehicleInterpolationDuration <= 0.0f || bAlreadyAtEnd) return;

    const float Alpha = FMath::Clamp(NativeVehicleInterpolationElapsed / NativeVehicleInterpolationDuration, 0.0f, 1.0f);
    TSet<UInstancedStaticMeshComponent*> DirtyComponents;
    const float TileSize = TrainController.Config().tile_size_cm;
    for (const TPair<uint32, FNativeVehiclePresentation>& Pair : NativeVehiclePresentations)
    {
        const FNativeVehiclePresentation& Presentation = Pair.Value;
        if (!Presentation.Component || Presentation.InstanceIndex == INDEX_NONE) continue;
        const bool bUseCurve = (Presentation.VehicleType <= 3);
        const bool bIsAircraft = (Presentation.VehicleType == 3);
        const auto Pose = ttd3d::presentation::EvaluateSmoothNativeVehiclePose(
            static_cast<float>(Presentation.StartLocation.X),
            static_cast<float>(Presentation.StartLocation.Y),
            static_cast<float>(Presentation.StartLocation.Z),
            Presentation.StartYawDeg,
            static_cast<float>(Presentation.TargetLocation.X),
            static_cast<float>(Presentation.TargetLocation.Y),
            static_cast<float>(Presentation.TargetLocation.Z),
            Presentation.TargetYawDeg,
            Alpha,
            bUseCurve,
            TileSize * 4.0f,
            bIsAircraft,
            Presentation.bIsAirborne,
            Presentation.StartPitchDeg,
            Presentation.StartRollDeg);
        const FVector Location(Pose.x, Pose.y, Pose.z);
        const FQuat Rotation = FRotator(Pose.pitch_deg, Pose.yaw_deg, Pose.roll_deg).Quaternion();
        Presentation.Component->UpdateInstanceTransform(Presentation.InstanceIndex,
            FTransform(Rotation, Location, FVector(ttd3d::presentation::kNativeVehicleInstanceScale)), false, false, true);
        DirtyComponents.Add(Presentation.Component);
    }
    for (UInstancedStaticMeshComponent* Component : DirtyComponents)
    {
        Component->MarkRenderStateDirty();
    }
}

void ATtdGameWorldActor::RebuildStaticWorldMarkers()
{
    if (!Engine) return;
    const auto& Map = Engine->Map();

    TownHouse0Instances->ClearInstances();
    TownHouse1Instances->ClearInstances();
    TownHouse2Instances->ClearInstances();
    TownHouse3Instances->ClearInstances();
    TownHouse4Instances->ClearInstances();
    TownHouse5Instances->ClearInstances();
    TownHouseSnow0Instances->ClearInstances();
    TownHouseSnow1Instances->ClearInstances();
    TownHouseSnow2Instances->ClearInstances();
    TownHouseSnow3Instances->ClearInstances();
    TownHouseSnow4Instances->ClearInstances();
    TownHouseSnow5Instances->ClearInstances();
    StadiumInstances->ClearInstances();
    OfficeTowerInstances->ClearInstances();
    ChurchInstances->ClearInstances();
    ShedPlotInstances->ClearInstances();
    TownFountainInstances->ClearInstances();
    TownParkInstances->ClearInstances();
    TallFlatsInstances->ClearInstances();
    OccupiedTownBuildingTiles.Reset();

    for (const auto& Town : Engine->Towns())
    {
        if (!Town.active) continue;
        // Sonnville-style town layout: Office Tower, Stadium, Church, Shed Plot, Park & Tall Flats
        auto place_on_tile = [&](UInstancedStaticMeshComponent* Comp, int32 Dx, int32 Dy, float YawDeg)
        {
            const ttd3d::sim::TileCoord T{Town.tile.x + Dx, Town.tile.y + Dy, 0};
            if (!Map.IsBuildable(T) || HasRoadAtTile(T) || HasDepotAtTile(T)) return;
            OccupiedTownBuildingTiles.Add(FIntPoint(T.x, T.y));
            Comp->AddInstance(FTransform(FRotator(0.0f, YawDeg, 0.0f), TileToWorldCenter(T), FVector::OneVector), false);
        };

        place_on_tile(OfficeTowerInstances, -1, -1, 0.0f);
        place_on_tile(StadiumInstances,      2, -1, 0.0f);
        place_on_tile(ChurchInstances,       1, -1, 0.0f);
        place_on_tile(ShedPlotInstances,    -1,  2, 0.0f);
        place_on_tile(TownParkInstances,    -2,  2, 0.0f);
        place_on_tile(TallFlatsInstances,   -2, -2, 0.0f);

        // Dense curb-aligned terraced blocks matching Sonnville
        place_on_tile(TownHouse0Instances,  -2,  1, 0.0f);
        place_on_tile(TownHouse2Instances,  -1,  1, 0.0f);
        place_on_tile(TownHouse1Instances,   1,  1, 0.0f);
        place_on_tile(TownHouse1Instances,   2,  1, 0.0f);
        place_on_tile(TownHouse1Instances,   1,  2, 90.0f);
        place_on_tile(TownHouse0Instances,   2,  2, 90.0f);
        place_on_tile(TownHouse1Instances,  -2, -1, 180.0f);
        place_on_tile(TownHouse2Instances,   3,  1, 0.0f);
        place_on_tile(TownHouse0Instances,   3,  2, 90.0f);
        place_on_tile(TownHouse1Instances,   1, -3, 180.0f);
    }
    TownHouse0Instances->MarkRenderStateDirty();
    TownHouse1Instances->MarkRenderStateDirty();
    TownHouse2Instances->MarkRenderStateDirty();
    TownHouseSnow0Instances->MarkRenderStateDirty();
    TownHouseSnow1Instances->MarkRenderStateDirty();
    TownHouseSnow2Instances->MarkRenderStateDirty();
    TownHouseSnow3Instances->MarkRenderStateDirty();
    TownHouseSnow4Instances->MarkRenderStateDirty();
    TownHouseSnow5Instances->MarkRenderStateDirty();
    StadiumInstances->MarkRenderStateDirty();
    OfficeTowerInstances->MarkRenderStateDirty();
    ChurchInstances->MarkRenderStateDirty();
    ShedPlotInstances->MarkRenderStateDirty();
    TownFountainInstances->MarkRenderStateDirty();
    TownParkInstances->MarkRenderStateDirty();
    TallFlatsInstances->MarkRenderStateDirty();

    IndustryCoalInstances->ClearInstances();
    IndustryIronInstances->ClearInstances();
    IndustryWoodInstances->ClearInstances();
    IndustryForestInstances->ClearInstances();
    IndustryFarmInstances->ClearInstances();
    IndustryFactoryInstances->ClearInstances();
    IndustrySteelInstances->ClearInstances();
    IndustryPowerInstances->ClearInstances();

    for (const auto& Ind : Engine->Industries())
    {
        if (!Ind.active) continue;
        const FVector Base = TileToWorldCenter(Ind.tile);
        const FTransform T(FRotator::ZeroRotator, Base, FVector::OneVector);
        if (Ind.output_cargo.value == 1u || Ind.output_cargo.value == 8u)
        {
            IndustryCoalInstances->AddInstance(T, false);
        }
        else if (Ind.output_cargo.value == 7u)
        {
            IndustryWoodInstances->AddInstance(T, false);
        }
        else if (Ind.output_cargo.value == 6u)
        {
            IndustryFarmInstances->AddInstance(T, false);
        }
        else if (Ind.output_cargo.value == 9u)
        {
            IndustrySteelInstances->AddInstance(T, false);
        }
        else
        {
            IndustryFactoryInstances->AddInstance(T, false);
        }
    }
    IndustryCoalInstances->MarkRenderStateDirty();
    IndustryIronInstances->MarkRenderStateDirty();
    IndustryWoodInstances->MarkRenderStateDirty();
    IndustryForestInstances->MarkRenderStateDirty();
    IndustryFarmInstances->MarkRenderStateDirty();
    IndustryFactoryInstances->MarkRenderStateDirty();
    IndustrySteelInstances->MarkRenderStateDirty();
    IndustryPowerInstances->MarkRenderStateDirty();

    for (UInstancedStaticMeshComponent* TreeVariantComponent : NativeTreeVariantInstances)
    {
        if (TreeVariantComponent)
        {
            TreeVariantComponent->ClearInstances();
        }
    }
    for (int32 y = 0; y < Map.Height(); ++y)
    {
        for (int32 x = 0; x < Map.Width(); ++x)
        {
            const ttd3d::sim::TileCoord Tile{x, y, 0};
            if (Map.GetTile(Tile).terrain != ttd3d::sim::TerrainType::Forest)
            {
                continue;
            }
            const FVector Center = TileToWorldCenter(Tile);
            for (int32 k = 0; k < 3; ++k)
            {
                const float Angle = static_cast<float>((x * 37 + y * 53 + k * 120) % 360);
                const float Ox = ((k == 0) ? -320.0f : (k == 1 ? 300.0f : 40.0f));
                const float Oy = ((k == 0) ? -240.0f : (k == 1 ? 260.0f : -320.0f));
                const float Scale = 0.85f + 0.12f * static_cast<float>((x + y + k) % 3);
                const FTransform TreeXf(FRotator(0.0f, Angle, 0.0f), Center + FVector(Ox, Oy, 0.0f), FVector(Scale));
                const ttd3d::presentation::NativeTreeFamily Family = (((x + y + k) & 1) == 0)
                    ? ttd3d::presentation::NativeTreeFamily::TemperateDeciduous
                    : ttd3d::presentation::NativeTreeFamily::Broadleaf;
                const uint32 Variant = ttd3d::presentation::ProceduralModels::SelectNativeTreeVariant(
                    static_cast<uint32>((x + y + k) & 1), x, y, static_cast<uint32>(k));
                if (UInstancedStaticMeshComponent* VariantTree = GetNativeTreeInstances(Family, Variant))
                {
                    VariantTree->AddInstance(TreeXf, false);
                }
            }
        }
    }
    for (UInstancedStaticMeshComponent* TreeVariantComponent : NativeTreeVariantInstances)
    {
        if (TreeVariantComponent)
        {
            TreeVariantComponent->MarkRenderStateDirty();
        }
    }
}

void ATtdGameWorldActor::RebuildTrackMeshIfNeeded()
{
    if (!Engine) return;
    const uint64 Version = Engine->Track().TopologyVersion();
    if (Version == LastTopologyVersion)
    {
        return;
    }
    LastTopologyVersion = Version;

    TrackBuilder.BuildTrackMesh(Engine->Track(), Engine->Map(), CachedTrackMesh, TrainController.Config());
    UploadMeshToProcComp(TrackMeshComponent, CachedTrackMesh, false);
}

void ATtdGameWorldActor::RebuildRoadMeshIfNeeded()
{
    if (!Engine) return;
    const uint64 Version = Engine->RoadVersion();
    if (Version == LastRoadVersion)
    {
        return;
    }
    LastRoadVersion = Version;

    TrackBuilder.BuildRoadMesh(CachedSnapshot.roads, Engine->Map(), CachedRoadMesh, TrainController.Config());
    UploadMeshToProcComp(RoadMeshComponent, CachedRoadMesh, false);
}

void ATtdGameWorldActor::SyncDynamicEntities()
{
    if (!Engine) return;
    const auto& Cfg = TrainController.Config();

    // 1. Trains (per-model Locomotive + per-cargo Wagons)
    TrainController.UpdateFromSnapshot(CachedSnapshot, Engine->Track(), CachedTrainPoses);
    LocomotiveInstances->ClearInstances();
    LocomotiveDieselInstances->ClearInstances();
    WagonInstances->ClearInstances();
    WagonPassengerInstances->ClearInstances();
    WagonWoodInstances->ClearInstances();
    WagonGoodsInstances->ClearInstances();
    const auto& SimTrains = Engine->Trains();
    for (size_t t_idx = 0; t_idx < CachedTrainPoses.size(); ++t_idx)
    {
        const auto& Train = CachedTrainPoses[t_idx];
        const auto* SimTrain = (t_idx < SimTrains.size()) ? &SimTrains[t_idx] : nullptr;
        const bool bDiesel = SimTrain && SimTrain->max_speed >= 120u;
        for (size_t i = 0; i < Train.cars.size(); ++i)
        {
            const auto& Car = Train.cars[i];
            const ttd3d::sim::TileCoord Tile = WorldToTile(FVector(
                Car.transform.position.x,
                Car.transform.position.y,
                Car.transform.position.z));
            const float TerrainZ = GetTerrainWorldZ(Tile);
            FTransform Xform = ToUnrealTransform(Car.transform);
            FVector Pos = Xform.GetLocation();
            Pos.Z = TerrainZ + Cfg.ballast_height_cm + Cfg.rail_height_cm;
            Xform.SetLocation(Pos);
            Xform.SetScale3D(FVector(0.95f, 0.95f, 0.95f));

            if (i == 0)
            {
                if (bDiesel) LocomotiveDieselInstances->AddInstance(Xform, false);
                else LocomotiveInstances->AddInstance(Xform, false);
            }
            else
            {
                const uint8 CargoSlot = (SimTrain && i < SimTrain->cars.size())
                    ? SimTrain->cars[i].cargo_type.value
                    : 1u;
                if (CargoSlot == 0u) WagonPassengerInstances->AddInstance(Xform, false);
                else if (CargoSlot == 7u) WagonWoodInstances->AddInstance(Xform, false);
                else if (CargoSlot == 5u) WagonGoodsInstances->AddInstance(Xform, false);
                else WagonInstances->AddInstance(Xform, false);
            }
        }
    }
    LocomotiveInstances->MarkRenderStateDirty();
    LocomotiveDieselInstances->MarkRenderStateDirty();
    WagonInstances->MarkRenderStateDirty();
    WagonPassengerInstances->MarkRenderStateDirty();
    WagonWoodInstances->MarkRenderStateDirty();
    WagonGoodsInstances->MarkRenderStateDirty();

    // 2. Depots
    DepotInstances->ClearInstances();
    for (const auto& Depot : CachedSnapshot.depots)
    {
        const FVector Center = TileToWorldCenter(Depot.tile);
        const float YawDeg = FMath::RadiansToDegrees(ttd3d::presentation::DirectionToYawRad(Depot.facing));
        DepotInstances->AddInstance(
            FTransform(FRotator(0.0f, YawDeg, 0.0f), Center, FVector::OneVector),
            false);
    }
    DepotInstances->MarkRenderStateDirty();

    // 3. Stations (train platforms, bus stations, truck loading bays)
    StationPlatformInstances->ClearInstances();
    DockInstances->ClearInstances();
    if (ShipDepotInstances) ShipDepotInstances->ClearInstances();
    AirportInstances->ClearInstances();
    if (AirportCityInstances) AirportCityInstances->ClearInstances();
    if (AirportInternationalInstances) AirportInternationalInstances->ClearInstances();
    if (AirportIntercontinentalInstances) AirportIntercontinentalInstances->ClearInstances();
    if (HeliportInstances) HeliportInstances->ClearInstances();
    if (HelidepotInstances) HelidepotInstances->ClearInstances();
    if (HelistationInstances) HelistationInstances->ClearInstances();
    if (OilRigInstances) OilRigInstances->ClearInstances();
    BusStopInstances->ClearInstances();
    if (DriveThroughBusStopInstances) DriveThroughBusStopInstances->ClearInstances();
    TruckStopInstances->ClearInstances();
    if (DriveThroughTruckStopInstances) DriveThroughTruckStopInstances->ClearInstances();
    if (Engine)
    {
        for (const auto& Town : Engine->Towns())
        {
            if (!Town.active) continue;
            const ttd3d::sim::TileCoord StopTile{Town.tile.x + 1, Town.tile.y, 0};
            if (Engine->Map().IsBuildable(StopTile))
            {
                BusStopInstances->AddInstance(
                    FTransform(FRotator::ZeroRotator, TileToWorldCenter(StopTile) + FVector(0.0f, -390.0f, 0.0f), FVector::OneVector),
                    false);
            }
        }
    }
    for (const auto& St : CachedSnapshot.stations)
    {
        const FVector Center = TileToWorldCenter(St.tile);
        const FIntPoint Key(St.tile.x, St.tile.y);
        if (BusStopTiles.Contains(Key))
        {
            BusStopInstances->AddInstance(
                FTransform(FRotator::ZeroRotator, Center, FVector::OneVector),
                false);
        }
        else if (TruckStopTiles.Contains(Key))
        {
            TruckStopInstances->AddInstance(
                FTransform(FRotator::ZeroRotator, Center, FVector::OneVector),
                false);
        }
        else
        {
            const ttd3d::presentation::Vec3f LegacyOffset = ttd3d::presentation::LegacyRailStationCenterOffsetCm();
            const float LegacyYaw = ttd3d::presentation::LegacyRailStationYawDegrees();
            StationPlatformInstances->AddInstance(
                FTransform(FRotator(0.0f, LegacyYaw, 0.0f),
                    Center + FVector(LegacyOffset.x, LegacyOffset.y, LegacyOffset.z),
                    FVector::OneVector),
                false);
        }
    }
    StationPlatformInstances->MarkRenderStateDirty();
    DockInstances->MarkRenderStateDirty();
    if (ShipDepotInstances) ShipDepotInstances->MarkRenderStateDirty();
    AirportInstances->MarkRenderStateDirty();
    if (AirportCityInstances) AirportCityInstances->MarkRenderStateDirty();
    if (AirportInternationalInstances) AirportInternationalInstances->MarkRenderStateDirty();
    if (AirportIntercontinentalInstances) AirportIntercontinentalInstances->MarkRenderStateDirty();
    if (HeliportInstances) HeliportInstances->MarkRenderStateDirty();
    if (HelidepotInstances) HelidepotInstances->MarkRenderStateDirty();
    if (HelistationInstances) HelistationInstances->MarkRenderStateDirty();
    if (OilRigInstances) OilRigInstances->MarkRenderStateDirty();
    BusStopInstances->MarkRenderStateDirty();
    if (DriveThroughBusStopInstances) DriveThroughBusStopInstances->MarkRenderStateDirty();
    TruckStopInstances->MarkRenderStateDirty();
    if (DriveThroughTruckStopInstances) DriveThroughTruckStopInstances->MarkRenderStateDirty();

    // 4. Station cargo props
    PropRenderer.BuildPropInstances(CachedSnapshot, CachedProps);
    StationPropInstances->ClearInstances();
    for (const auto& Prop : CachedProps)
    {
        const ttd3d::sim::TileCoord Tile = WorldToTile(FVector(
            Prop.transform.position.x,
            Prop.transform.position.y,
            Prop.transform.position.z));
        const float TerrainZ = GetTerrainWorldZ(Tile);
        FTransform Xform = ToUnrealTransform(Prop.transform);
        FVector Pos = Xform.GetLocation();
        Pos.Z = TerrainZ + 125.0f;
        Xform.SetLocation(Pos);
        Xform.SetScale3D(Xform.GetScale3D() * 0.65f);
        StationPropInstances->AddInstance(Xform, false);
    }
    StationPropInstances->MarkRenderStateDirty();

    // 5. Signals
    SignalGreenInstances->ClearInstances();
    SignalRedInstances->ClearInstances();
    SemaphoreGreenInstances->ClearInstances();
    SemaphoreRedInstances->ClearInstances();
    for (const auto& Sig : CachedSnapshot.signals)
    {
        const FVector Center = TileToWorldCenter(Sig.tile);
        const float YawDeg = FMath::RadiansToDegrees(ttd3d::presentation::DirectionToYawRad(Sig.heading));
        const FTransform T(
            FRotator(0.0f, YawDeg, 0.0f),
            Center + FVector(160.0f, -220.0f, 0.0f),
            FVector::OneVector);
        if (Sig.aspect == ttd3d::sim::SignalAspect::Green)
        {
            SignalGreenInstances->AddInstance(T, false);
        }
        else
        {
            SignalRedInstances->AddInstance(T, false);
        }
    }
    SignalGreenInstances->MarkRenderStateDirty();
    SignalRedInstances->MarkRenderStateDirty();
    SemaphoreGreenInstances->MarkRenderStateDirty();
    SemaphoreRedInstances->MarkRenderStateDirty();

    // 6. Road vehicles (Buses & Trucks) in proper right/left traffic lane
    BusInstances->ClearInstances();
    TruckInstances->ClearInstances();
    for (const auto& RV : CachedSnapshot.road_vehicles)
    {
        const ttd3d::sim::TileCoord Tile{
            RV.sub_tile.x / ttd3d::sim::TILE_SIZE,
            RV.sub_tile.y / ttd3d::sim::TILE_SIZE,
            0};
        const float TerrainZ = GetTerrainWorldZ(Tile) + 20.0f;
        const float YawRad = ttd3d::presentation::DirectionToYawRad(RV.heading);
        const float YawDeg = FMath::RadiansToDegrees(YawRad);
        const FVector RightVec(-FMath::Sin(YawRad), FMath::Cos(YawRad), 0.0f);
        const float LaneOffset = bRightHandTraffic ? 115.0f : -115.0f;
        const FVector Pos = FVector(
            static_cast<float>(RV.sub_tile.x) * Cfg.subtile_size_cm,
            static_cast<float>(RV.sub_tile.y) * Cfg.subtile_size_cm,
            TerrainZ) + RightVec * LaneOffset;
        const FTransform T(FRotator(0.0f, YawDeg, 0.0f), Pos, FVector(0.95f));
        if (RV.kind == ttd3d::sim::RoadVehicleKind::Bus)
        {
            BusInstances->AddInstance(T, false);
        }
        else
        {
            TruckInstances->AddInstance(T, false);
        }
    }
    BusInstances->MarkRenderStateDirty();
    TruckInstances->MarkRenderStateDirty();

    // 7. Road Depots
    RoadDepotInstances->ClearInstances();
    for (const auto& RD : CachedSnapshot.road_depots)
    {
        const FVector Center = TileToWorldCenter(RD.tile);
        const float YawDeg = FMath::RadiansToDegrees(ttd3d::presentation::DirectionToYawRad(RD.facing));
        RoadDepotInstances->AddInstance(FTransform(FRotator(0.0f, YawDeg, 0.0f), Center, FVector::OneVector), false);
    }
    RoadDepotInstances->MarkRenderStateDirty();

    // 8. Company HQ
    HqInstances->ClearInstances();
    for (const auto& C : CachedSnapshot.companies)
    {
        if (!C.has_hq) continue;
        const FVector Center = TileToWorldCenter(C.hq_tile);
        HqInstances->AddInstance(FTransform(FRotator::ZeroRotator, Center, FVector::OneVector), false);
    }
    HqInstances->MarkRenderStateDirty();
}

void ATtdGameWorldActor::SetSimSpeed(int32 Multiplier)
{
    if (bNativeOpenTTDViewActive)
    {
        if (Multiplier == 0)
        {
            RequestNativePause(!NativeOpenTTDSnapshot.bPaused);
        }
        else if (Multiplier == 1)
        {
            RequestNativeFastForward(false);
        }
        else
        {
            RequestNativeFastForward(true);
        }
        return;
    }
    SimSpeedMultiplier = FMath::Clamp(Multiplier, 0, 8);
    SetToast(SimSpeedMultiplier == 0
        ? TEXT("Simulation PAUSED")
        : FString::Printf(TEXT("Simulation speed: %dx"), SimSpeedMultiplier));
}

bool ATtdGameWorldActor::QuickSave()
{
    if (bNativeOpenTTDViewActive)
    {
        return SubmitOrQueueNativeAction([this]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestQuickSave(); },
            TEXT("Saving the OpenTTD game…"), TEXT("OpenTTD is busy; try Quick Save again."));
    }
    if (!Engine) return false;
    std::vector<uint8_t> Bytes;
    Engine->SaveState(Bytes);
    const FString SavePath = FPaths::ProjectSavedDir() / TEXT("Ttd3dQuickSave.bin");
    TArrayView<const uint8> View(Bytes.data(), static_cast<int32>(Bytes.size()));
    const bool bOk = FFileHelper::SaveArrayToFile(View, *SavePath);
    SetToast(bOk ? TEXT("Quick Save completed (Ttd3dQuickSave.bin)") : TEXT("Quick Save FAILED"));
    return bOk;
}

bool ATtdGameWorldActor::QuickLoad()
{
    if (bNativeOpenTTDViewActive)
    {
        return SubmitOrQueueNativeAction([this]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestQuickLoad(); },
            TEXT("Loading the OpenTTD quick save…"), TEXT("OpenTTD is busy; try Quick Load again."));
    }
    if (!Engine) return false;
    const FString SavePath = FPaths::ProjectSavedDir() / TEXT("Ttd3dQuickSave.bin");
    TArray<uint8> Loaded;
    if (!FFileHelper::LoadFileToArray(Loaded, *SavePath))
    {
        SetToast(TEXT("No Quick Save file found"));
        return false;
    }
    const bool bOk = Engine->LoadState(std::span<const uint8_t>(Loaded.GetData(), static_cast<size_t>(Loaded.Num())));
    if (bOk)
    {
        LastTopologyVersion = UINT64_MAX;
        LastMapVersion = UINT64_MAX;
        Runner->CaptureSnapshot(CachedSnapshot);
        RebuildTerrainMesh();
        RebuildStaticWorldMarkers();
        RebuildTrackMeshIfNeeded();
        SyncDynamicEntities();
        SetToast(TEXT("Quick Load completed"));
    }
    else
    {
        SetToast(TEXT("Quick Load FAILED (corrupt save)"));
    }
    return bOk;
}

bool ATtdGameWorldActor::StartNativeNewGame(const FTtdOpenTTDNewGameOptions& Options)
{
    const bool bRequested = SubmitOrQueueNativeAction([this, Options]()
        {
            if (!NativeOpenTTDClient || !NativeOpenTTDClient->RequestStartNewGame(Options)) return false;
            PendingNewGameSessionEpoch = NativeSessionEpoch;
            PendingNewGamePreviousMapGeneration = NativeMapGeneration;
            return true;
        },
        FString::Printf(TEXT("Starting a new OpenTTD game (%u x %u, climate %u). The current unsaved game will be replaced."),
            1u << Options.MapX, 1u << Options.MapY, Options.Landscape), TEXT("OpenTTD is busy; try starting a new game again."));
    if (bRequested)
    {
        bNativeGenerationToastPending = true;
        PendingNewGameMapX = Options.MapX;
        PendingNewGameMapY = Options.MapY;
        PendingNewGameLandscape = Options.Landscape;
    }
    return bRequested;
}

bool ATtdGameWorldActor::RequestNativeScriptCatalog(bool bGameScript, uint8 CompanySlot)
{
    return NativeOpenTTDClient && PendingNativeActions.IsEmpty() &&
        NativeOpenTTDClient->RequestScriptCatalog(bGameScript, CompanySlot, 0);
}

bool ATtdGameWorldActor::RequestNativeScriptSettings(bool bGameScript, uint8 CompanySlot, uint32 Offset, uint32 Limit)
{
    return NativeOpenTTDClient && PendingNativeActions.IsEmpty() &&
        NativeOpenTTDClient->RequestScriptSettings(bGameScript, CompanySlot, Offset, Limit);
}

bool ATtdGameWorldActor::SelectNativeScript(bool bGameScript, uint8 CompanySlot, const FString& Name, int32 Version)
{
    return NativeOpenTTDClient && PendingNativeActions.IsEmpty() &&
        NativeOpenTTDClient->RequestSelectScript(bGameScript, CompanySlot, Name, Version);
}

bool ATtdGameWorldActor::SetNativeScriptSetting(bool bGameScript, uint8 CompanySlot, const FString& Name, int32 Value)
{
    return NativeOpenTTDClient && PendingNativeActions.IsEmpty() &&
        NativeOpenTTDClient->RequestSetScriptSetting(bGameScript, CompanySlot, Name, Value);
}

bool ATtdGameWorldActor::StartNativeMultiplayerHost(const FTtdOpenTTDNewGameOptions& Options,
    const Ttd3dBridge::MultiplayerHostConfigRecord& HostConfig, const FString& Password)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || NativeOpenTTDSnapshot.bNativeNetworking ||
        NativeOpenTTDSnapshot.NativeGameMode != 0 || HostConfig.visibility > 2 ||
        HostConfig.max_clients < 2 || HostConfig.max_clients > 255 ||
        HostConfig.max_companies < 1 || HostConfig.max_companies > 15) return false;
    const char* NameEnd = static_cast<const char*>(std::memchr(HostConfig.server_name, '\0', sizeof(HostConfig.server_name)));
    if (NameEnd == nullptr || NameEnd == HostConfig.server_name) return false;
    return SubmitOrQueueNativeAction(
        [this, Options, HostConfig, Password]()
        { return NativeOpenTTDClient && NativeOpenTTDClient->RequestStartHostedNewGame(Options, HostConfig, Password); },
        TEXT("Starting the native OpenTTD hosted multiplayer game; the current unsaved map will be replaced."),
        TEXT("OpenTTD is busy; try hosting the game again."));
}

bool ATtdGameWorldActor::StopNativeMultiplayerHost()
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient ||
        !NativeOpenTTDSnapshot.bNativeNetworking || !NativeOpenTTDSnapshot.bNativeNetworkServer) return false;
    return SubmitOrQueueNativeAction([this]()
        { return NativeOpenTTDClient && NativeOpenTTDClient->RequestStopHostedGame(); },
        TEXT("Stopping the OpenTTD multiplayer server and returning to the main menu."),
        TEXT("OpenTTD is busy; try stopping the hosted game again."));
}

bool ATtdGameWorldActor::SetNativeVehicleBreakdowns(uint8 Value)
{
    if (Value > 2) return false;
    return SubmitOrQueueNativeAction(
        [this, Value]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSetVehicleBreakdowns(Value); },
        TEXT("OpenTTD accepted the vehicle-breakdown setting request."),
        TEXT("OpenTTD rejected the vehicle-breakdown setting request."));
}

bool ATtdGameWorldActor::SetNativeEconomyInflation(bool bEnabled)
{
    return SubmitOrQueueNativeAction(
        [this, bEnabled]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSetEconomyInflation(bEnabled); },
        TEXT("OpenTTD accepted the economy-inflation setting request."),
        TEXT("OpenTTD rejected the economy-inflation setting request."));
}

bool ATtdGameWorldActor::SetNativeDisastersEnabled(bool bEnabled)
{
    return SubmitOrQueueNativeAction(
        [this, bEnabled]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSetDisastersEnabled(bEnabled); },
        TEXT("OpenTTD accepted the disaster-setting request."),
        TEXT("OpenTTD rejected the disaster-setting request."));
}

bool ATtdGameWorldActor::SetNativeGameOption(const FString& Name, int32 Value)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    return SubmitOrQueueNativeAction(
        [this, Name, Value]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSetNativeGameOption(Name, Value); },
        FString::Printf(TEXT("OpenTTD accepted %s = %d."), *Name, Value),
        FString::Printf(TEXT("OpenTTD rejected %s = %d."), *Name, Value));
}

bool ATtdGameWorldActor::SetNativeStringGameOption(const FString& Name, const FString& Value, bool bResetToDefault)
{
    if (Name != TEXT("network.client_name")) return false;
    NativeClientNameFeedback.Reset();
    bNativeClientNameFeedbackSucceeded = false;
    NativeClientNameFeedbackSequence = 0;
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient)
    {
        NativeClientNameFeedback = TEXT("OpenTTD is not connected; the client name was not sent.");
        SetToast(NativeClientNameFeedback);
        return false;
    }
    // This command has its own result label. Reject it while another command is
    // active instead of queueing an uncorrelated result against this label.
    if (NativeOpenTTDClient->HasOutstandingRequest() || !PendingNativeActions.IsEmpty())
    {
        NativeClientNameFeedback = TEXT("OpenTTD is busy; the client name was not sent.");
        SetToast(NativeClientNameFeedback);
        return false;
    }
    if (!NativeOpenTTDClient->RequestSetNativeStringGameOption(Name, Value, bResetToDefault))
    {
        NativeClientNameFeedback = TEXT("The client name request could not be sent.");
        SetToast(NativeClientNameFeedback);
        return false;
    }
    NativeClientNameFeedback = TEXT("Waiting for OpenTTD to validate the client name...");
    NativeClientNameFeedbackSequence = NativeOpenTTDClient->GetOutstandingSequence();
    SetToast(NativeClientNameFeedback);
    return true;
}

bool ATtdGameWorldActor::StartNativeScenarioEditor(const FTtdOpenTTDScenarioEditorOptions& Options)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    return SubmitOrQueueNativeAction([this, Options]()
        {
            return NativeOpenTTDClient && NativeOpenTTDClient->RequestStartScenarioEditor(Options);
        },
        TEXT("Entering the OpenTTD Scenario Editor; the current world will be replaced."),
        TEXT("OpenTTD is busy; try opening Scenario Editor again."));
}

bool ATtdGameWorldActor::ReturnNativeToMainMenu()
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient) return false;
    return SubmitOrQueueNativeAction([this]()
        {
            return NativeOpenTTDClient && NativeOpenTTDClient->RequestReturnToMenu();
        },
        TEXT("Returning to the OpenTTD main menu."),
        TEXT("OpenTTD is busy; try returning to the main menu again."));
}

bool ATtdGameWorldActor::RequestNativeQuit()
{
    NativeQuitFailure.Reset();
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected())
    {
        NativeQuitFailure = TEXT("OpenTTD is not connected. The game was not closed.");
        return false;
    }
    if (NativeSessionEpoch == 0 ||
        NativeOpenTTDClient->GetConnectedServerEpoch() != NativeSessionEpoch)
    {
        NativeQuitFailure = TEXT("OpenTTD's current session is not ready to quit.");
        return false;
    }
    if (bNativeQuitRequestPending || NativeOpenTTDClient->HasOutstandingRequest() || !PendingNativeActions.IsEmpty())
    {
        NativeQuitFailure = TEXT("OpenTTD is busy. Finish the current action before quitting.");
        return false;
    }
    bNativeQuitRequestAccepted = false;
    NativeQuitRequestEpoch = NativeSessionEpoch;
    if (!NativeOpenTTDClient->RequestConfirmedQuit())
    {
        NativeQuitRequestEpoch = 0;
        NativeQuitFailure = TEXT("The OpenTTD quit request could not be sent.");
        return false;
    }
    bNativeQuitRequestPending = true;
    return true;
}

bool ATtdGameWorldActor::ConnectNativeMultiplayer(const FString& Address, const FString& ClientName, const FString& Password, bool bJoinAsSpectator)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || Address.IsEmpty() || ClientName.IsEmpty()) return false;
    return SubmitOrQueueNativeAction([this, Address, ClientName, Password, bJoinAsSpectator]()
        {
            return NativeOpenTTDClient && NativeOpenTTDClient->RequestConnectMultiplayer(Address, ClientName, Password, bJoinAsSpectator);
        },
        TEXT("Connecting to the OpenTTD multiplayer server."),
        TEXT("OpenTTD is busy; try joining again."));
}

bool ATtdGameWorldActor::DisconnectNativeMultiplayer()
{
    const auto MultiplayerState = static_cast<Ttd3dBridge::MultiplayerJoinState>(NativeOpenTTDSnapshot.Multiplayer.state);
    const bool bJoinCanBeCancelled =
        (MultiplayerState >= Ttd3dBridge::MultiplayerJoinState::Connecting &&
            MultiplayerState <= Ttd3dBridge::MultiplayerJoinState::RegisteringCompany) ||
        MultiplayerState == Ttd3dBridge::MultiplayerJoinState::PasswordRequired;
    const bool bConnected = MultiplayerState == Ttd3dBridge::MultiplayerJoinState::Connected;
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || (!bConnected && !bJoinCanBeCancelled)) return false;
    return SubmitOrQueueNativeAction([this]()
        {
            return NativeOpenTTDClient && NativeOpenTTDClient->RequestDisconnectMultiplayer();
        },
        TEXT("Disconnecting from the OpenTTD multiplayer server."),
        TEXT("OpenTTD is busy; try disconnecting again."));
}

bool ATtdGameWorldActor::RequestMoveNativeMultiplayerCompany(uint8 CompanyId)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient ||
        NativeOpenTTDSnapshot.Multiplayer.state != static_cast<uint32>(Ttd3dBridge::MultiplayerJoinState::Connected)) return false;
    bool bAllowed = CompanyId == 0xFF;
    for (const auto& Company : NativeOpenTTDSnapshot.MultiplayerCompanies)
        if (Company.company_id == CompanyId && (Company.flags & (1u << 1)) != 0) { bAllowed = true; break; }
    if (!bAllowed) return false;
    return SubmitOrQueueNativeAction([this, CompanyId]()
        { return NativeOpenTTDClient && NativeOpenTTDClient->RequestMoveMultiplayerCompany(CompanyId); },
        TEXT("Changing multiplayer company."), TEXT("OpenTTD is busy; try changing company again."));
}

bool ATtdGameWorldActor::RequestCreateNativeMultiplayerCompany()
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient ||
        NativeOpenTTDSnapshot.Multiplayer.state != static_cast<uint32>(Ttd3dBridge::MultiplayerJoinState::Connected) ||
        !NativeOpenTTDSnapshot.bMultiplayerCanCreateCompany) return false;
    return SubmitOrQueueNativeAction([this]()
        { return NativeOpenTTDClient && NativeOpenTTDClient->RequestCreateMultiplayerCompany(); },
        TEXT("Creating a multiplayer company."), TEXT("OpenTTD is busy; try creating a company again."));
}

bool ATtdGameWorldActor::RequestSendNativeMultiplayerChat(uint32 DestinationType, uint32 DestinationId, const FString& Message)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || Message.IsEmpty() || DestinationType > 2 ||
        NativeOpenTTDSnapshot.Multiplayer.state != static_cast<uint32>(Ttd3dBridge::MultiplayerJoinState::Connected)) return false;
    return SubmitOrQueueNativeAction([this, DestinationType, DestinationId, Message]()
        { return NativeOpenTTDClient && NativeOpenTTDClient->RequestSendMultiplayerChat(DestinationType, DestinationId, Message); },
        TEXT("Sending multiplayer chat."), TEXT("OpenTTD is busy; try sending the message again."));
}

bool ATtdGameWorldActor::RequestNativeMultiplayerServerSearch(bool bInternet)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || NativeOpenTTDClient->HasOutstandingRequest() ||
        !PendingNativeActions.IsEmpty() || NativeOpenTTDSnapshot.MultiplayerServerSearchState ==
            static_cast<uint32>(Ttd3dBridge::MultiplayerServerSearchState::Searching)) return false;
    if (!NativeOpenTTDClient->RequestSearchMultiplayerServers(bInternet)) return false;
    NativeOpenTTDSnapshot.MultiplayerServerSource = bInternet
        ? static_cast<uint32>(Ttd3dBridge::MultiplayerServerSource::Internet)
        : static_cast<uint32>(Ttd3dBridge::MultiplayerServerSource::LAN);
    NativeOpenTTDSnapshot.MultiplayerServerSearchState =
        static_cast<uint32>(Ttd3dBridge::MultiplayerServerSearchState::Searching);
    NativeOpenTTDSnapshot.MultiplayerServers.Reset();
    NativeOpenTTDSnapshot.MultiplayerServerTotalCount = 0;
    NativeOpenTTDSnapshot.MultiplayerServerOffset = 0;
    NativeOpenTTDSnapshot.bMultiplayerServersTruncated = false;
    NativeMultiplayerServerPollSeconds = -1.0f;
    return true;
}

bool ATtdGameWorldActor::RequestNativeMultiplayerServerPage(uint32 Offset)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || NativeOpenTTDClient->HasOutstandingRequest() ||
        !PendingNativeActions.IsEmpty()) return false;
    return NativeOpenTTDClient->RequestQueryMultiplayerServers(Offset, Ttd3dBridge::MAX_MULTIPLAYER_SERVER_RECORDS);
}

bool ATtdGameWorldActor::RequestNativeMultiplayerServerRefresh(const FString& Address)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || NativeOpenTTDClient->HasOutstandingRequest() ||
        !PendingNativeActions.IsEmpty() || Address.IsEmpty()) return false;
    return NativeOpenTTDClient->RequestRefreshMultiplayerServer(Address, NativeOpenTTDSnapshot.MultiplayerServerOffset);
}

bool ATtdGameWorldActor::SubmitNativeMultiplayerPassword(const FString& Password)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || Password.IsEmpty() ||
        NativeOpenTTDSnapshot.Multiplayer.state != static_cast<uint32>(Ttd3dBridge::MultiplayerJoinState::PasswordRequired)) return false;
    return SubmitOrQueueNativeAction([this, Password]()
        {
            return NativeOpenTTDClient && NativeOpenTTDClient->RequestMultiplayerPassword(Password);
        },
        TEXT("Submitting the OpenTTD multiplayer password."),
        TEXT("OpenTTD is busy; try submitting the password again."));
}

bool ATtdGameWorldActor::RequestNativeSavegameList()
{
    return RequestNativeFileList(0);
}

bool ATtdGameWorldActor::RequestNativeNewGRFCatalog(uint8 Kind)
{
    if (Kind > 1 || !NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() ||
        NativeOpenTTDClient->HasOutstandingRequest()) return false;
    TArray<Ttd3dBridge::NewGRFRecord>& Destination = Kind == 0 ? NativeActiveNewGRFs : NativeInstalledNewGRFs;
    Destination.Reset();
    NativeNewGRFTotals[Kind] = 0;
    PendingNativeNewGRFKind = Kind;
    if (NativeOpenTTDClient->RequestNewGRFCatalog(Kind, 0)) return true;
    PendingNativeNewGRFKind = UINT8_MAX;
    return false;
}

bool ATtdGameWorldActor::ModifyNativeNewGRFs(uint8 Operation, int32 Index)
{
    if (!NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() || NativeOpenTTDClient->HasOutstandingRequest() ||
        !NativeOpenTTDClient->RequestModifyNewGRFs(Operation, Index)) return false;
    PendingNativeNewGRFOperation = Operation;
    return true;
}

const TArray<Ttd3dBridge::NewGRFRecord>& ATtdGameWorldActor::GetNativeNewGRFs(uint8 Kind) const
{
    return Kind == 0 ? NativeActiveNewGRFs : NativeInstalledNewGRFs;
}

bool ATtdGameWorldActor::RequestNativeNewGRFParameters(uint32 ActiveGRFIndex)
{
    if (!NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() || NativeOpenTTDClient->HasOutstandingRequest()) return false;
    NativeNewGRFParameters.Reset();
    NativeNewGRFParameterTotal = 0;
    NativeNewGRFParameterFlags = 0;
    NativeNewGRFParameterGRFIndex = ActiveGRFIndex;
    if (NativeOpenTTDClient->RequestNewGRFParameters(ActiveGRFIndex, 0)) return true;
    NativeNewGRFParameterGRFIndex = UINT32_MAX;
    return false;
}

bool ATtdGameWorldActor::ModifyNativeNewGRFParameter(uint32 ActiveGRFIndex, uint32 ParameterIndex, uint32 Value)
{
    if (!NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() || NativeOpenTTDClient->HasOutstandingRequest() ||
        !NativeOpenTTDClient->RequestSetNewGRFParameter(ActiveGRFIndex, ParameterIndex, Value)) return false;
    PendingNativeNewGRFOperation = 6;
    NativeNewGRFParameterGRFIndex = ActiveGRFIndex;
    return true;
}

bool ATtdGameWorldActor::RequestNativeNewGRFContentRefresh()
{
    if (!NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() || NativeOpenTTDClient->HasOutstandingRequest() ||
        !NativeOpenTTDClient->RequestRefreshNewGRFContent()) return false;
    NativeNewGRFOnlineContent.Reset();
    NativeNewGRFOnlineContentTotalCount = 0;
    NativeNewGRFOnlineContentState = Ttd3dBridge::NewGRFContentLoading;
    NativeNewGRFContentNextPollOffset = 0;
    NativeNewGRFContentPollSeconds = -1.0f;
    NativeNewGRFContentDownloadTotalFiles = 0;
    NativeNewGRFContentDownloadCompletedFiles = 0;
    NativeNewGRFContentDownloadTotalBytes = 0;
    NativeNewGRFContentDownloadedBytes = 0;
    return true;
}

bool ATtdGameWorldActor::SetNativeNewGRFContentSelected(uint32 ContentId, bool bSelected)
{
    if (!NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() || NativeOpenTTDClient->HasOutstandingRequest() ||
        !NativeOpenTTDClient->RequestSelectNewGRFContent(ContentId, bSelected)) return false;
    NativeNewGRFContentNextPollOffset = 0;
    NativeNewGRFContentPollSeconds = -1.0f;
    return true;
}

bool ATtdGameWorldActor::DownloadNativeNewGRFContent()
{
    if (!NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() || NativeOpenTTDClient->HasOutstandingRequest() ||
        !NativeOpenTTDClient->RequestDownloadNewGRFContent()) return false;
    NativeNewGRFOnlineContentState = Ttd3dBridge::NewGRFContentDownloading;
    NativeNewGRFContentPollSeconds = -1.0f;
    return true;
}

bool ATtdGameWorldActor::CancelNativeNewGRFContentDownload()
{
    if (!NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() || NativeOpenTTDClient->HasOutstandingRequest() ||
        !NativeOpenTTDClient->RequestCancelNewGRFContentDownload()) return false;
    NativeNewGRFContentPollSeconds = -1.0f;
    return true;
}

bool ATtdGameWorldActor::RequestNativeFileList(uint8 FileType, uint32 Offset)
{
    if (FileType > 2 || !bNativeOpenTTDViewActive || !NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected()) return false;
    if (Offset > static_cast<uint32>(MAX_int32)) return false;
    PendingNativeFileListOffset = Offset;
    if (!NativeOpenTTDClient->RequestSavegameList(FileType, Offset))
    {
        PendingNativeFileListType = FileType;
        SetToast(TEXT("File list refresh queued while OpenTTD finishes its current request."));
        return true;
    }
    PendingNativeFileListType = -1;
    return true;
}

bool ATtdGameWorldActor::RequestNativeScenarioPreview(const FString& FilePath)
{
    if (!NativeOpenTTDClient || !IsNativeBridgeConnected() || bNativeScenarioPreviewPending) return false;
    NativeScenarioPreview = {};
    NativeScenarioPreview.Error = TEXT("Reading scenario details from OpenTTD...");
    NativeScenarioPreviewPath = FilePath;
    bNativeScenarioPreviewPending = NativeOpenTTDClient->RequestScenarioPreview(FilePath);
    if (!bNativeScenarioPreviewPending)
    {
        NativeScenarioPreview.Error = TEXT("OpenTTD is busy with another request.");
    }
    return bNativeScenarioPreviewPending;
}

bool ATtdGameWorldActor::BrowseNativeFileDirectory(uint8 FileType, int32 Index)
{
    const TArray<FTtdOpenTTDSavegame>& Files = GetNativeFiles(FileType);
    if (FileType > 2 || !Files.IsValidIndex(Index) || Files[Index].ModifiedTime != Ttd3dBridge::FIOS_DIRECTORY_MTIME ||
        !bNativeOpenTTDViewActive || !NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected()) return false;
    const FString EntryName = Files[Index].Name;
    if (FileType == 2)
    {
        PendingOverwriteSavegameName.Reset();
        PendingOverwriteSavegameDirectory.Reset();
        PendingOverwriteSavegameFileType = UINT8_MAX;
    }
    if (FileType <= 2) NativeFileOffsets[FileType] = 0;
    return SubmitOrQueueNativeAction(
        [this, FileType, EntryName]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestBrowseFileDirectory(FileType, EntryName); },
        FString::Printf(TEXT("Opening OpenTTD folder %s…"), *EntryName),
        TEXT("Could not open that OpenTTD folder."));
}

const TArray<FTtdOpenTTDSavegame>& ATtdGameWorldActor::GetNativeFiles(uint8 FileType) const
{
    if (FileType == 1) return NativeScenarios;
    if (FileType == 2) return NativeHeightmaps;
    return NativeSavegames;
}

bool ATtdGameWorldActor::SaveNativeSavegame(const FString& Name)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected()) return false;
    if (Name.TrimStartAndEnd().IsEmpty())
    {
        SetToast(TEXT("Enter a savegame name first."));
        return false;
    }
    const FString CleanName = Name.TrimStartAndEnd();
    const bool bScenarioEditor = !NativeOpenTTDSnapshot.bCompanyValid;
    const uint8 FileType = bScenarioEditor ? 1 : 0;
    const bool bConfirmOverwrite = PendingOverwriteSavegameFileType == FileType &&
        PendingOverwriteSavegameName.Equals(CleanName, ESearchCase::IgnoreCase);
    PendingNativeSavegameName = CleanName;
    PendingNativeSavegameDirectory.Reset();
    PendingNativeSavegameFileType = FileType;
    return SubmitOrQueueNativeAction([this, CleanName, bConfirmOverwrite, bScenarioEditor]()
        { return NativeOpenTTDClient && NativeOpenTTDClient->RequestNamedSavegame(CleanName, false, bConfirmOverwrite, bScenarioEditor ? 1 : 0); },
        bScenarioEditor
            ? (bConfirmOverwrite ? FString::Printf(TEXT("Overwriting OpenTTD scenario %s…"), *CleanName) : FString::Printf(TEXT("Saving OpenTTD scenario as %s…"), *CleanName))
            : (bConfirmOverwrite ? FString::Printf(TEXT("Overwriting OpenTTD save %s…"), *CleanName) : FString::Printf(TEXT("Saving OpenTTD as %s…"), *CleanName)),
        TEXT("Could not send the save request; check the name and try again."));
}

bool ATtdGameWorldActor::SaveNativeHeightmap(const FString& Name)
{
    if (!bNativeOpenTTDViewActive || !NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected()) return false;
    if (NativeOpenTTDSnapshot.NativeGameMode != 2)
    {
        SetToast(TEXT("OpenTTD heightmaps can only be exported from Scenario Editor."));
        return false;
    }
    const FString CleanName = Name.TrimStartAndEnd();
    if (CleanName.IsEmpty())
    {
        SetToast(TEXT("Enter a heightmap name first."));
        return false;
    }
    const FString Directory = GetNativeFileDirectory(2);
    if (Directory.IsEmpty())
    {
        SetToast(TEXT("Wait for OpenTTD's heightmap folder to finish loading."));
        return false;
    }
    const bool bConfirmOverwrite = PendingOverwriteSavegameFileType == 2 &&
        PendingOverwriteSavegameName.Equals(CleanName, ESearchCase::IgnoreCase) &&
        PendingOverwriteSavegameDirectory == Directory;
    PendingNativeSavegameName = CleanName;
    PendingNativeSavegameDirectory = Directory;
    PendingNativeSavegameFileType = 2;
    return SubmitOrQueueNativeAction(
        [this, CleanName, Directory, bConfirmOverwrite]()
        { return NativeOpenTTDClient && NativeOpenTTDClient->RequestNamedSavegame(CleanName, false, bConfirmOverwrite, 2, false, Directory); },
        bConfirmOverwrite ? FString::Printf(TEXT("Overwriting OpenTTD heightmap %s..."), *CleanName) :
            FString::Printf(TEXT("Exporting OpenTTD heightmap %s..."), *CleanName),
        TEXT("Could not send the heightmap export request; check the name and try again."));
}

bool ATtdGameWorldActor::LoadNativeSavegame(int32 Index)
{
    return LoadNativeFile(0, Index);
}

bool ATtdGameWorldActor::LoadNativeFile(uint8 FileType, int32 Index, bool bEditScenario, int32 HeightmapSizeXBits, int32 HeightmapSizeYBits, int32 HeightmapPeak, int32 HeightmapRotation)
{
    const TArray<FTtdOpenTTDSavegame>& Files = GetNativeFiles(FileType);
    if (FileType > 2 || (bEditScenario && FileType != 1) || !bNativeOpenTTDViewActive || !NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() || !Files.IsValidIndex(Index)) return false;
    if (FileType == 2 && !ttd3d::presentation::IsValidNativeHeightmapOptions(HeightmapSizeXBits, HeightmapSizeYBits, HeightmapPeak, HeightmapRotation))
    {
        SetToast(TEXT("Heightmap options are outside OpenTTD's supported range."));
        return false;
    }
    if (FileType <= 1 && (!NativeFileLoadCheck.bAllowed || NativeFileLoadCheck.Name != Files[Index].Name ||
        NativeFileLoadCheck.Directory != Files[Index].Directory || NativeFileLoadCheck.FileType != FileType))
    {
        SetToast(TEXT("OpenTTD has not approved this exact file selection yet. Select the file and wait for its check."));
        return false;
    }
    const FString Name = Files[Index].Name;
    const FString Directory = Files[Index].Directory;
    const TCHAR* KindName = FileType == 1 ? (bEditScenario ? TEXT("scenario for editing") : TEXT("scenario")) : FileType == 2 ? TEXT("heightmap") : TEXT("save");
    return SubmitOrQueueNativeAction([this, Name, Directory, FileType, bEditScenario, HeightmapSizeXBits, HeightmapSizeYBits, HeightmapPeak, HeightmapRotation]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestNamedSavegame(Name, true, false, FileType, bEditScenario, Directory, HeightmapSizeXBits, HeightmapSizeYBits, HeightmapPeak, HeightmapRotation); },
        FString::Printf(TEXT("Loading OpenTTD %s %s…"), KindName, *Name), TEXT("Could not send the load request; try again."));
}

bool ATtdGameWorldActor::RequestNativeFileLoadCheck(uint8 FileType, int32 Index)
{
    const TArray<FTtdOpenTTDSavegame>& Files = GetNativeFiles(FileType);
    if (FileType > 1 || !bNativeOpenTTDViewActive || !NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() || !Files.IsValidIndex(Index)) return false;
    const FTtdOpenTTDSavegame& Entry = Files[Index];
    NativeFileLoadCheckPolicy.Select(Entry.Name, Entry.Directory, FileType, Index);
    NativeFileLoadCheck = {};
    NativeFileLoadCheck.Name = Entry.Name;
    NativeFileLoadCheck.Directory = Entry.Directory;
    NativeFileLoadCheck.FileType = FileType;
    NativeFileLoadCheck.Error = TEXT("Checking file with OpenTTD…");
    if (!NativeFileLoadCheckPolicy.ShouldDispatch(!NativeOpenTTDClient->HasOutstandingRequest() && PendingNativeActions.IsEmpty())) return true;
    return DispatchDesiredFileLoadCheck();
}

bool ATtdGameWorldActor::DispatchDesiredFileLoadCheck()
{
    if (!NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() ||
        !NativeFileLoadCheckPolicy.ShouldDispatch(!NativeOpenTTDClient->HasOutstandingRequest() && PendingNativeActions.IsEmpty())) return false;
    const auto& Desired = NativeFileLoadCheckPolicy.desired;
    const TArray<FTtdOpenTTDSavegame>& Files = GetNativeFiles(Desired.type);
    if (!Files.IsValidIndex(Desired.index) || Files[Desired.index].Name != Desired.name || Files[Desired.index].Directory != Desired.directory)
    {
        InvalidateFileLoadCheck();
        return false;
    }
    if (!NativeOpenTTDClient->RequestFileLoadCheck(Desired.type, Desired.name, Desired.directory))
    {
        NativeFileLoadCheck.Error = TEXT("OpenTTD could not check this file. Select it again to retry.");
        NativeFileLoadCheckPolicy.DispatchFailed();
        return false;
    }
    NativeFileLoadCheckPolicy.DispatchSucceeded();
    return true;
}

void ATtdGameWorldActor::InvalidateFileLoadCheck()
{
    NativeFileLoadCheckPolicy.Invalidate();
    NativeFileLoadCheck = {};
}

bool ATtdGameWorldActor::BuildTrackLine(ttd3d::sim::TileCoord TileA, ttd3d::sim::TileCoord TileB, bool bRemoveMode)
{
    if (!Engine) return false;
    if (!Engine->Map().IsBuildable(TileA) || !Engine->Map().IsBuildable(TileB))
    {
        SetToast(TEXT("Cannot build track on water or out of bounds"));
        return false;
    }
    if (TileA.x == TileB.x && TileA.y == TileB.y)
    {
        return false;
    }

    int32 Count = 0;
    ttd3d::sim::TileCoord Cur = TileA;
    const int64 ExecTick = Engine->CurrentTick();

    auto step_tile = [&](int32 Dx, int32 Dy) -> bool
    {
        const ttd3d::sim::TileCoord Next{Cur.x + Dx, Cur.y + Dy, 0};
        if (!Engine->Map().IsBuildable(Next))
        {
            return false;
        }
        if (bRemoveMode)
        {
            for (const auto& Edge : Engine->Track().Edges())
            {
                if (!Edge.active) continue;
                if ((Edge.start_tile.x == Cur.x && Edge.start_tile.y == Cur.y &&
                     Edge.end_tile.x == Next.x && Edge.end_tile.y == Next.y) ||
                    (Edge.start_tile.x == Next.x && Edge.start_tile.y == Next.y &&
                     Edge.end_tile.x == Cur.x && Edge.end_tile.y == Cur.y))
                {
                    ttd3d::sim::SimCommand Cmd{};
                    Cmd.execute_tick = ExecTick;
                    Cmd.company = ttd3d::sim::CompanyId{0};
                    Cmd.type = ttd3d::sim::CommandType::RemoveTrackEdge;
                    Cmd.edge_id = Edge.id;
                    Cmd.flag = true;
                    Engine->EnqueueCommand(Cmd);
                    ++Count;
                    break;
                }
            }
        }
        else
        {
            if (!CanBuildRailOnTile(Cur, Next))
            {
                SetToast(TEXT("Rail cannot overlap buildings or run parallel on a road (perpendicular crossing only)"));
                return false;
            }
            ttd3d::sim::SimCommand Cmd{};
            Cmd.execute_tick = ExecTick;
            Cmd.company = ttd3d::sim::CompanyId{0};
            Cmd.type = ttd3d::sim::CommandType::BuildTrackEdge;
            Cmd.tile_a = Cur;
            Cmd.tile_b = Next;
            Cmd.direction = DirectionBetweenTiles(Cur, Next);
            Cmd.flag = true;
            Engine->EnqueueCommand(Cmd);
            ++Count;
        }
        Cur = Next;
        return true;
    };

    // Diagonal 45-degree stretch when |dx| == |dy|, otherwise L-shaped axial stretch
    if (FMath::Abs(TileB.x - Cur.x) == FMath::Abs(TileB.y - Cur.y))
    {
        const int32 Dx = (TileB.x > Cur.x) ? 1 : -1;
        const int32 Dy = (TileB.y > Cur.y) ? 1 : -1;
        while (Cur.x != TileB.x)
        {
            if (!step_tile(Dx, Dy)) break;
        }
    }
    else
    {
        while (Cur.x != TileB.x)
        {
            if (!step_tile(TileB.x > Cur.x ? 1 : -1, 0)) break;
        }
        while (Cur.y != TileB.y)
        {
            if (!step_tile(0, TileB.y > Cur.y ? 1 : -1)) break;
        }
    }

    if (Count > 0 && SimSpeedMultiplier == 0)
    {
        Engine->StepTick();
    }
    SetToast(bRemoveMode
        ? FString::Printf(TEXT("Removed %d track segments"), Count)
        : FString::Printf(TEXT("Built %d track segments"), Count));
    return Count > 0;
}

bool ATtdGameWorldActor::BuildSingleTrack(ttd3d::sim::TileCoord Tile, ttd3d::sim::Direction Dir, bool bRemoveMode)
{
    const auto Delta = ttd3d::sim::DirectionDelta(Dir);
    const ttd3d::sim::TileCoord Next{Tile.x + Delta.x, Tile.y + Delta.y, 0};
    return BuildTrackLine(Tile, Next, bRemoveMode);
}

bool ATtdGameWorldActor::DemolishAtTile(ttd3d::sim::TileCoord Tile)
{
    if (bNativeOpenTTDViewActive)
    {
        return SubmitOrQueueNativeAction([this, Tile]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestClearArea(Tile.x, Tile.y, Tile.x, Tile.y, false); },
            TEXT("OpenTTD demolition requested"), TEXT("OpenTTD demolition could not be queued"));
    }
    if (!Engine) return false;
    int32 Removed = 0;
    for (const auto& Edge : Engine->Track().Edges())
    {
        if (!Edge.active) continue;
        if ((Edge.start_tile.x == Tile.x && Edge.start_tile.y == Tile.y) ||
            (Edge.end_tile.x == Tile.x && Edge.end_tile.y == Tile.y))
        {
            ttd3d::sim::SimCommand Cmd{};
            Cmd.execute_tick = Engine->CurrentTick();
            Cmd.company = ttd3d::sim::CompanyId{0};
            Cmd.type = ttd3d::sim::CommandType::RemoveTrackEdge;
            Cmd.edge_id = Edge.id;
            Cmd.flag = true;
            Engine->EnqueueCommand(Cmd);
            ++Removed;
        }
    }
    if (Removed > 0 && SimSpeedMultiplier == 0)
    {
        Engine->StepTick();
    }
    if (Engine->Map().ClearTileTerrain(Tile))
    {
        ++Removed;
    }
    SetToast(Removed > 0 ? TEXT("Demolished tile contents") : TEXT("Nothing to demolish on tile"));
    return Removed > 0;
}

bool ATtdGameWorldActor::DemolishArea(ttd3d::sim::TileCoord Start, ttd3d::sim::TileCoord End, bool bDiagonal)
{
    if (!bNativeOpenTTDViewActive) return DemolishAtTile(End);
    return SubmitOrQueueNativeAction([this, Start, End, bDiagonal]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestClearArea(Start.x, Start.y, End.x, End.y, bDiagonal); },
        TEXT("OpenTTD area demolition requested"), TEXT("OpenTTD demolition could not be queued"));
}

bool ATtdGameWorldActor::CycleSignalAtTile(ttd3d::sim::TileCoord Tile, bool bRemoveMode)
{
    if (!Engine) return false;
    for (const auto& Edge : Engine->Track().Edges())
    {
        if (!Edge.active) continue;
        if (Edge.start_tile.x == Tile.x && Edge.start_tile.y == Tile.y)
        {
            ttd3d::sim::SimCommand Cmd{};
            Cmd.execute_tick = Engine->CurrentTick();
            Cmd.company = ttd3d::sim::CompanyId{0};
            Cmd.tile_a = Tile;
            Cmd.edge_id = Edge.id;
            if (bRemoveMode || Edge.signal_kind == ttd3d::sim::SignalKind::OneWay)
            {
                Cmd.type = ttd3d::sim::CommandType::RemoveSignal;
                SetToast(TEXT("Removed Signal"));
            }
            else if (Edge.signal_kind == ttd3d::sim::SignalKind::None)
            {
                Cmd.type = ttd3d::sim::CommandType::PlaceSignal;
                Cmd.signal_kind = static_cast<uint8_t>(ttd3d::sim::SignalKind::TwoWay);
                SetToast(TEXT("Placed Two-Way Block Signal ($250)"));
            }
            else
            {
                Cmd.type = ttd3d::sim::CommandType::PlaceSignal;
                Cmd.signal_kind = static_cast<uint8_t>(ttd3d::sim::SignalKind::OneWay);
                SetToast(TEXT("Switched to One-Way Block Signal"));
            }
            Engine->EnqueueCommand(Cmd);
            if (SimSpeedMultiplier == 0) Engine->StepTick();
            return true;
        }
    }
    SetToast(TEXT("No track edge starting on this tile for signal"));
    return false;
}

bool ATtdGameWorldActor::BuildStationAtTile(ttd3d::sim::TileCoord Tile)
{
    if (!Engine) return false;
    if (!Engine->Map().IsBuildable(Tile))
    {
        SetToast(TEXT("Cannot build station on water"));
        return false;
    }
    if (HasAnyBuildingAtTile(Tile))
    {
        SetToast(TEXT("Cannot build station: tile is already occupied by a building"));
        return false;
    }
    if (HasRoadAtTile(Tile))
    {
        SetToast(TEXT("Place station next to a road, not on top of it"));
        return false;
    }

    ttd3d::sim::TownId NearestTown{0};
    int32 BestDist = INT32_MAX;
    for (const auto& T : Engine->Towns())
    {
        if (!T.active) continue;
        const int32 D = FMath::Abs(T.tile.x - Tile.x) + FMath::Abs(T.tile.y - Tile.y);
        if (D < BestDist)
        {
            BestDist = D;
            NearestTown = T.id;
        }
    }

    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::BuildStation;
    Cmd.tile_a = Tile;
    Cmd.town_id = NearestTown;
    Cmd.param1 = 4;
    Cmd.amount = static_cast<int64_t>((1ULL << 0) | (1ULL << 1) | (1ULL << 5) | (1ULL << 6) | (1ULL << 7) | (1ULL << 8));
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();

    SetToast(FString::Printf(TEXT("Built Station at (%d, %d) ($3,500)"), Tile.x, Tile.y));
    return true;
}

bool ATtdGameWorldActor::BuildDepotAtTile(ttd3d::sim::TileCoord Tile, ttd3d::sim::Direction Facing)
{
    if (!Engine) return false;
    if (!Engine->Map().IsBuildable(Tile))
    {
        SetToast(TEXT("Cannot build depot on water"));
        return false;
    }
    if (HasAnyBuildingAtTile(Tile))
    {
        SetToast(TEXT("Cannot build depot: tile is already occupied by a building"));
        return false;
    }
    if (HasRoadAtTile(Tile))
    {
        SetToast(TEXT("Place depot next to a road, not on top of it"));
        return false;
    }
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::BuildDepot;
    Cmd.tile_a = Tile;
    Cmd.direction = Facing;
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Built Train Depot at (%d, %d) ($2,500)"), Tile.x, Tile.y));
    return true;
}

bool ATtdGameWorldActor::BuildHqAtTile(ttd3d::sim::TileCoord Tile)
{
    if (bNativeOpenTTDViewActive)
    {
        if (!NativeOpenTTDClient || !NativeOpenTTDClient->IsConnected() || !NativeOpenTTDSnapshot.bCompanyValid)
        {
            SetToast(TEXT("OpenTTD company is not available"));
            return false;
        }
        return SubmitOrQueueNativeAction([this, Tile]() { return NativeOpenTTDClient && NativeOpenTTDClient->RequestBuildCompanyHQ(Tile.x, Tile.y); },
            TEXT("OpenTTD company headquarters requested"), TEXT("OpenTTD command queue is busy; try placing the HQ again"));
    }
    if (!Engine || !Engine->Map().IsBuildable(Tile))
    {
        SetToast(TEXT("Cannot build Headquarters on water"));
        return false;
    }
    if (HasAnyBuildingAtTile(Tile))
    {
        SetToast(TEXT("Cannot place Company HQ: tile is already occupied by a building"));
        return false;
    }
    if (HasRoadAtTile(Tile))
    {
        SetToast(TEXT("Place Company HQ next to a road, not on top of it"));
        return false;
    }
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::BuildHQ;
    Cmd.tile_a = Tile;
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Placed Company HQ at (%d, %d) ($5,000)"), Tile.x, Tile.y));
    return true;
}

bool ATtdGameWorldActor::BuildRoadLine(ttd3d::sim::TileCoord TileA, ttd3d::sim::TileCoord TileB, bool bRemoveMode)
{
    if (!Engine) return false;
    if (!Engine->Map().IsBuildable(TileA) || !Engine->Map().IsBuildable(TileB))
    {
        SetToast(TEXT("Cannot build road on water"));
        return false;
    }
    int32 Count = 0;
    ttd3d::sim::TileCoord Cur = TileA;
    const int64 ExecTick = Engine->CurrentTick();

    auto emit = [&](ttd3d::sim::TileCoord T)
    {
        if (!Engine->Map().IsBuildable(T)) return false;
        if (!bRemoveMode && !CanBuildRoadOnTile(T))
        {
            SetToast(TEXT("Road cannot overlap buildings or run parallel on rail (perpendicular crossing only)"));
            return false;
        }
        ttd3d::sim::SimCommand Cmd{};
        Cmd.execute_tick = ExecTick;
        Cmd.company = ttd3d::sim::CompanyId{0};
        Cmd.type = bRemoveMode ? ttd3d::sim::CommandType::RemoveRoad : ttd3d::sim::CommandType::BuildRoad;
        Cmd.tile_a = T;
        Engine->EnqueueCommand(Cmd);
        ++Count;
        return true;
    };

    emit(Cur);
    while (Cur.x != TileB.x)
    {
        Cur.x += (TileB.x > Cur.x) ? 1 : -1;
        if (!emit(Cur)) break;
    }
    while (Cur.y != TileB.y)
    {
        Cur.y += (TileB.y > Cur.y) ? 1 : -1;
        if (!emit(Cur)) break;
    }
    if (Count > 0 && SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(bRemoveMode
        ? FString::Printf(TEXT("Removed %d road tiles"), Count)
        : FString::Printf(TEXT("Built %d road tiles"), Count));
    return Count > 0;
}

bool ATtdGameWorldActor::BuildRoadDepotAtTile(ttd3d::sim::TileCoord Tile, ttd3d::sim::Direction Facing)
{
    if (!Engine || !Engine->Map().IsBuildable(Tile))
    {
        SetToast(TEXT("Cannot build road depot on water"));
        return false;
    }
    if (HasAnyBuildingAtTile(Tile))
    {
        SetToast(TEXT("Cannot build Road Depot: tile is already occupied by a building"));
        return false;
    }
    if (HasRoadAtTile(Tile))
    {
        SetToast(TEXT("Place Road Depot next to a road, not on top of it"));
        return false;
    }
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::BuildRoadDepot;
    Cmd.tile_a = Tile;
    Cmd.direction = Facing;
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Built Road Depot at (%d, %d) ($1,800)"), Tile.x, Tile.y));
    return true;
}

bool ATtdGameWorldActor::BuildBusStopAtTile(ttd3d::sim::TileCoord Tile)
{
    if (!Engine || !Engine->Map().IsBuildable(Tile))
    {
        SetToast(TEXT("Cannot build Bus Station on water"));
        return false;
    }
    if (HasAnyBuildingAtTile(Tile))
    {
        SetToast(TEXT("Cannot build Bus Station: tile is already occupied by a building"));
        return false;
    }
    if (HasRoadAtTile(Tile))
    {
        SetToast(TEXT("Place Bus Station next to a road, not on top of it"));
        return false;
    }

    ttd3d::sim::TownId NearestTown{0};
    int32 BestDist = INT32_MAX;
    for (const auto& T : Engine->Towns())
    {
        if (!T.active) continue;
        const int32 D = FMath::Abs(T.tile.x - Tile.x) + FMath::Abs(T.tile.y - Tile.y);
        if (D < BestDist)
        {
            BestDist = D;
            NearestTown = T.id;
        }
    }

    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::BuildStation;
    Cmd.tile_a = Tile;
    Cmd.town_id = NearestTown;
    Cmd.param1 = 4;
    Cmd.amount = static_cast<int64_t>(1ULL << 0);  // Passengers
    Engine->EnqueueCommand(Cmd);
    BusStopTiles.Add(FIntPoint(Tile.x, Tile.y));
    if (SimSpeedMultiplier == 0) Engine->StepTick();

    SetToast(FString::Printf(TEXT("Built Bus Station at (%d, %d) ($1,200)"), Tile.x, Tile.y));
    return true;
}

bool ATtdGameWorldActor::BuildTruckStopAtTile(ttd3d::sim::TileCoord Tile)
{
    if (!Engine || !Engine->Map().IsBuildable(Tile))
    {
        SetToast(TEXT("Cannot build Truck Loading Bay on water"));
        return false;
    }
    if (HasAnyBuildingAtTile(Tile))
    {
        SetToast(TEXT("Cannot build Truck Loading Bay: tile is already occupied by a building"));
        return false;
    }
    if (HasRoadAtTile(Tile))
    {
        SetToast(TEXT("Place Truck Loading Bay next to a road, not on top of it"));
        return false;
    }

    ttd3d::sim::TownId NearestTown{0};
    int32 BestDist = INT32_MAX;
    for (const auto& T : Engine->Towns())
    {
        if (!T.active) continue;
        const int32 D = FMath::Abs(T.tile.x - Tile.x) + FMath::Abs(T.tile.y - Tile.y);
        if (D < BestDist)
        {
            BestDist = D;
            NearestTown = T.id;
        }
    }

    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::BuildStation;
    Cmd.tile_a = Tile;
    Cmd.town_id = NearestTown;
    Cmd.param1 = 4;
    Cmd.amount = static_cast<int64_t>((1ULL << 1) | (1ULL << 5) | (1ULL << 6) | (1ULL << 7) | (1ULL << 8));
    Engine->EnqueueCommand(Cmd);
    TruckStopTiles.Add(FIntPoint(Tile.x, Tile.y));
    if (SimSpeedMultiplier == 0) Engine->StepTick();

    SetToast(FString::Printf(TEXT("Built Truck Loading Bay at (%d, %d) ($1,500)"), Tile.x, Tile.y));
    return true;
}

bool ATtdGameWorldActor::BuyRoadVehicleAtTile(ttd3d::sim::TileCoord Tile, bool bIsBus, uint8 CargoSlot)
{
    if (!Engine) return false;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::BuyRoadVehicle;
    Cmd.tile_a = Tile;
    Cmd.param1 = bIsBus ? 0u : 1u;
    Cmd.cargo_type = ttd3d::sim::CargoTypeId{bIsBus ? uint8{0} : CargoSlot};
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(bIsBus
        ? TEXT("Purchased City Bus (STOPPED — add destination orders, then click Start)")
        : TEXT("Purchased Cargo Truck (STOPPED — add destination orders, then click Start)"));
    return true;
}

UStaticMesh* ATtdGameWorldActor::BuildProceduralMeshForTest(
    UObject* Outer,
    const ttd3d::presentation::MeshData& Data, const ttd3d::presentation::MeshData* Ground)
{
    UMaterialInterface* Mat = LoadObject<UMaterialInterface>(
        nullptr, TEXT("/Game/Materials/M_TtdVertexColor.M_TtdVertexColor"));
    if (!Mat)
    {
        Mat = LoadObject<UMaterialInterface>(
            nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
    }
    return BuildRuntimeStaticMesh(Outer, Data, Mat, Ground);
}

bool ATtdGameWorldActor::RaiseLandAtTile(ttd3d::sim::TileCoord Tile)
{
    if (!Engine || !Engine->Map().IsInBounds(Tile)) return false;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::RaiseLand;
    Cmd.tile_a = Tile;
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Raised land at (%d, %d)"), Tile.x, Tile.y));
    return true;
}

bool ATtdGameWorldActor::LowerLandAtTile(ttd3d::sim::TileCoord Tile)
{
    if (!Engine || !Engine->Map().IsInBounds(Tile)) return false;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::LowerLand;
    Cmd.tile_a = Tile;
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Lowered land at (%d, %d)"), Tile.x, Tile.y));
    return true;
}

bool ATtdGameWorldActor::LevelLandArea(ttd3d::sim::TileCoord TileA, ttd3d::sim::TileCoord TileB, bool bDiagonal, bool bQuoteOnly)
{
    if (bNativeOpenTTDViewActive) return RequestNativeLevelLand(TileA, TileB, bDiagonal, bQuoteOnly);
    if (!Engine || !Engine->Map().IsInBounds(TileA) || !Engine->Map().IsInBounds(TileB)) return false;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::LevelLand;
    Cmd.tile_a = TileA;
    Cmd.tile_b = TileB;
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Leveled land (%d,%d) to (%d,%d)"), TileA.x, TileA.y, TileB.x, TileB.y));
    return true;
}

bool ATtdGameWorldActor::PlantTreeAtTile(ttd3d::sim::TileCoord Tile)
{
    if (!Engine || !Engine->Map().IsBuildable(Tile)) return false;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::PlantTree;
    Cmd.tile_a = Tile;
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Planted trees at (%d, %d) ($50)"), Tile.x, Tile.y));
    return true;
}

bool ATtdGameWorldActor::BuyLocomotiveAtDepot(uint32 DepotId, uint8 ModelId, uint8 CargoSlot)
{
    if (!Engine || DepotId >= Engine->Depots().size()) return false;
    const auto& Depot = Engine->Depots()[DepotId];
    ttd3d::sim::EdgeId FoundEdge = ttd3d::sim::EdgeId::Invalid();
    int32 BestDist = INT32_MAX;
    for (const auto& Edge : Engine->Track().Edges())
    {
        if (!Edge.active) continue;
        const int32 D = FMath::Abs(Edge.start_tile.x - Depot.tile.x) + FMath::Abs(Edge.start_tile.y - Depot.tile.y);
        if (D < BestDist && D <= 4)
        {
            BestDist = D;
            FoundEdge = Edge.id;
        }
    }
    if (!FoundEdge.IsValid())
    {
        SetToast(TEXT("Connect track within 4 tiles of Depot before buying a train"));
        return false;
    }

    const auto& Spec = ttd3d::sim::kLocomotiveCatalog[ModelId % ttd3d::sim::kLocomotiveCatalog.size()];

    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::BuyTrain;
    Cmd.edge_id = FoundEdge;
    Cmd.cargo_type = ttd3d::sim::CargoTypeId{CargoSlot};
    Cmd.num_cars = 3;
    Cmd.car_capacity = 40;
    Cmd.max_speed = Spec.max_speed;
    Cmd.vehicle_accel = Spec.accel;
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Purchased %s + 3 wagons (STOPPED — add orders, then Start)"), UTF8_TO_TCHAR(Spec.name)));
    return true;
}

bool ATtdGameWorldActor::AttachWagonToTrain(uint32 TrainId, uint8 CargoSlot)
{
    if (!Engine || TrainId >= Engine->Trains().size()) return false;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::AttachWagon;
    Cmd.train_id = ttd3d::sim::TrainId{TrainId};
    Cmd.cargo_type = ttd3d::sim::CargoTypeId{CargoSlot};
    Cmd.car_capacity = 40;
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Attached wagon to Train #%u ($2,500)"), TrainId + 1));
    return true;
}

void ATtdGameWorldActor::ToggleTrainStartStop(uint32 TrainId)
{
    if (!Engine || TrainId >= Engine->Trains().size()) return;
    const bool bCurrentlyStopped = Engine->Trains()[TrainId].stopped;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::StartStopTrain;
    Cmd.train_id = ttd3d::sim::TrainId{TrainId};
    Cmd.flag = bCurrentlyStopped;
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(bCurrentlyStopped ? TEXT("Train started") : TEXT("Train stopped"));
}

void ATtdGameWorldActor::ReverseTrain(uint32 TrainId)
{
    if (!Engine || TrainId >= Engine->Trains().size()) return;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::ReverseTrain;
    Cmd.train_id = ttd3d::sim::TrainId{TrainId};
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Reversed Train #%u"), TrainId + 1));
}

void ATtdGameWorldActor::SendTrainToDepot(uint32 TrainId)
{
    if (!Engine || TrainId >= Engine->Trains().size()) return;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::SendTrainToDepot;
    Cmd.train_id = ttd3d::sim::TrainId{TrainId};
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Train #%u sent to depot"), TrainId + 1));
}

void ATtdGameWorldActor::SellTrain(uint32 TrainId)
{
    if (!Engine || TrainId >= Engine->Trains().size()) return;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::SellTrain;
    Cmd.train_id = ttd3d::sim::TrainId{TrainId};
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Sold Train #%u"), TrainId + 1));
}

void ATtdGameWorldActor::AddStationOrderToTrain(uint32 TrainId, uint32 StationId)
{
    if (!Engine || TrainId >= Engine->Trains().size()) return;
    auto Orders = Engine->Trains()[TrainId].orders;
    Orders.push_back(ttd3d::sim::OrderEntry{ttd3d::sim::StationId{StationId}, true, true});
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::SetTrainOrders;
    Cmd.train_id = ttd3d::sim::TrainId{TrainId};
    Cmd.orders = std::move(Orders);
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Added %s to Train #%u orders"), *GetStationName(StationId), TrainId + 1));
}

void ATtdGameWorldActor::ClearTrainOrders(uint32 TrainId)
{
    if (!Engine || TrainId >= Engine->Trains().size()) return;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::ClearTrainOrders;
    Cmd.train_id = ttd3d::sim::TrainId{TrainId};
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Cleared Train #%u orders"), TrainId + 1));
}

void ATtdGameWorldActor::ToggleRoadVehicleStartStop(uint32 VehicleId)
{
    if (!Engine || VehicleId >= Engine->RoadVehicles().size()) return;
    const auto& RV = Engine->RoadVehicles()[VehicleId];
    if (RV.stopped && RV.orders.size() < 2 && RV.route_tiles.size() < 2)
    {
        SetToast(TEXT("Add at least 2 destination orders (+Go To) before starting!"));
        return;
    }
    const bool bCurrentlyStopped = RV.stopped;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::ToggleRoadVehicleStop;
    Cmd.param1 = static_cast<uint16_t>(VehicleId);
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(bCurrentlyStopped ? TEXT("Road vehicle started") : TEXT("Road vehicle stopped"));
}

void ATtdGameWorldActor::AddRoadVehicleOrderAtTile(uint32 VehicleId, ttd3d::sim::TileCoord Tile)
{
    if (!Engine || VehicleId >= Engine->RoadVehicles().size()) return;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::AddRoadVehicleOrder;
    Cmd.param1 = static_cast<uint16_t>(VehicleId);
    Cmd.tile_a = Tile;
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Added destination (%d, %d) to Vehicle #%u"), Tile.x, Tile.y, VehicleId + 1));
}

void ATtdGameWorldActor::ClearRoadVehicleOrders(uint32 VehicleId)
{
    if (!Engine || VehicleId >= Engine->RoadVehicles().size()) return;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::ClearRoadVehicleOrders;
    Cmd.param1 = static_cast<uint16_t>(VehicleId);
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Cleared Vehicle #%u orders"), VehicleId + 1));
}

void ATtdGameWorldActor::SellRoadVehicle(uint32 VehicleId)
{
    if (!Engine || VehicleId >= Engine->RoadVehicles().size()) return;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::SellRoadVehicle;
    Cmd.param1 = static_cast<uint16_t>(VehicleId);
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(FString::Printf(TEXT("Sold Road Vehicle #%u"), VehicleId + 1));
}

void ATtdGameWorldActor::BorrowOrRepayLoan(int64 Delta)
{
    if (!Engine) return;
    ttd3d::sim::SimCommand Cmd{};
    Cmd.execute_tick = Engine->CurrentTick();
    Cmd.company = ttd3d::sim::CompanyId{0};
    Cmd.type = ttd3d::sim::CommandType::BorrowRepayLoan;
    Cmd.amount = Delta;
    Engine->EnqueueCommand(Cmd);
    if (SimSpeedMultiplier == 0) Engine->StepTick();
    SetToast(Delta >= 0 ? TEXT("Borrowed $10,000") : TEXT("Repaid $10,000 loan"));
}

int32 ATtdGameWorldActor::FindDepotAtTile(ttd3d::sim::TileCoord Tile) const
{
    for (const auto& D : CachedSnapshot.depots)
    {
        if (D.tile.x == Tile.x && D.tile.y == Tile.y) return static_cast<int32>(D.id);
    }
    return -1;
}

int32 ATtdGameWorldActor::FindStationAtTile(ttd3d::sim::TileCoord Tile) const
{
    for (const auto& S : CachedSnapshot.stations)
    {
        if (S.tile.x == Tile.x && S.tile.y == Tile.y) return static_cast<int32>(S.id.value);
    }
    return -1;
}

int32 ATtdGameWorldActor::FindRoadDepotAtTile(ttd3d::sim::TileCoord Tile) const
{
    for (const auto& D : CachedSnapshot.road_depots)
    {
        if (D.tile.x == Tile.x && D.tile.y == Tile.y) return static_cast<int32>(D.id);
    }
    return -1;
}

void ATtdGameWorldActor::SetSunTimePreset(int32 Preset)
{
    SunTimePreset = FMath::Clamp(Preset, 0, 2);
    UWorld* World = GetWorld();
    if (!World) return;
    for (TActorIterator<ADirectionalLight> It(World); It; ++It)
    {
        ADirectionalLight* Sun = *It;
        if (!Sun) continue;
        UDirectionalLightComponent* DirComp = Cast<UDirectionalLightComponent>(Sun->GetLightComponent());
        if (SunTimePreset == 0)
        {
            Sun->SetActorRotation(FRotator(-28.0f, 55.0f, 0.0f));
            if (DirComp) { DirComp->SetIntensity(2.8f); DirComp->SetLightColor(FLinearColor(1.0f, 0.92f, 0.80f)); }
        }
        else if (SunTimePreset == 1)
        {
            Sun->SetActorRotation(FRotator(-48.0f, 25.0f, 0.0f));
            if (DirComp) { DirComp->SetIntensity(3.4f); DirComp->SetLightColor(FLinearColor(1.0f, 0.96f, 0.88f)); }
        }
        else
        {
            Sun->SetActorRotation(FRotator(-22.0f, -20.0f, 0.0f));
            if (DirComp) { DirComp->SetIntensity(3.0f); DirComp->SetLightColor(FLinearColor(1.0f, 0.80f, 0.56f)); }
        }
        break;
    }
}

int32 ATtdGameWorldActor::FindTrainNearTile(ttd3d::sim::TileCoord Tile) const
{
    for (const auto& Tr : CachedSnapshot.trains)
    {
        const ttd3d::sim::TileCoord TrTile{
            Tr.sub_tile.x / ttd3d::sim::TILE_SIZE,
            Tr.sub_tile.y / ttd3d::sim::TILE_SIZE,
            0};
        if (FMath::Abs(TrTile.x - Tile.x) <= 1 && FMath::Abs(TrTile.y - Tile.y) <= 1)
        {
            return static_cast<int32>(Tr.id.value);
        }
    }
    return -1;
}

int32 ATtdGameWorldActor::FindRoadVehicleNearTile(ttd3d::sim::TileCoord Tile) const
{
    for (const auto& RV : CachedSnapshot.road_vehicles)
    {
        const ttd3d::sim::TileCoord RTile{
            RV.sub_tile.x / ttd3d::sim::TILE_SIZE,
            RV.sub_tile.y / ttd3d::sim::TILE_SIZE,
            0};
        if (FMath::Abs(RTile.x - Tile.x) <= 1 && FMath::Abs(RTile.y - Tile.y) <= 1)
        {
            return static_cast<int32>(RV.id);
        }
    }
    return -1;
}

int32 ATtdGameWorldActor::GetNewestTrainId() const
{
    if (!Engine || Engine->Trains().empty()) return -1;
    return static_cast<int32>(Engine->Trains().size() - 1);
}

int32 ATtdGameWorldActor::GetNewestRoadVehicleId() const
{
    if (!Engine || Engine->RoadVehicles().empty()) return -1;
    return static_cast<int32>(Engine->RoadVehicles().size() - 1);
}

FString ATtdGameWorldActor::GetTownName(uint32 TownId) const
{
    static constexpr const TCHAR* kTownNames[] = {
        TEXT("Sonnville"), TEXT("Coalbrook"), TEXT("Riverford"),
        TEXT("Highgate"), TEXT("Westfield"), TEXT("Ironbridge")
    };
    return kTownNames[TownId % UE_ARRAY_COUNT(kTownNames)];
}

FString ATtdGameWorldActor::GetStationName(uint32 StationId) const
{
    if (!Engine || StationId >= Engine->Stations().StationCount())
    {
        return FString::Printf(TEXT("Station #%u"), StationId + 1);
    }
    const auto& St = Engine->Stations().GetStation(ttd3d::sim::StationId{StationId});
    const FString Base = GetTownName(St.town.value);
    return (StationId % 2 == 0) ? (Base + TEXT(" North")) : (Base + TEXT(" Central"));
}

FString ATtdGameWorldActor::GetIndustryName(uint8 CargoSlot) const
{
    switch (CargoSlot)
    {
        case 1: return TEXT("Coal Mine");
        case 8: return TEXT("Iron Ore Mine");
        case 7: return TEXT("Forestry & Sawmill");
        case 6: return TEXT("Grain Farm");
        case 9: return TEXT("Steel Mill");
        case 5: return TEXT("Goods Factory");
        default: return TEXT("Industry");
    }
}

FString ATtdGameWorldActor::DescribeTileEntity(ttd3d::sim::TileCoord Tile) const
{
    if (!Engine || !Engine->Map().IsInBounds(Tile))
    {
        return TEXT("Out of bounds");
    }

    const auto TileInfo = Engine->Map().GetTile(Tile);
    const TCHAR* TerrainName = TEXT("Grass");
    if (TileInfo.terrain == ttd3d::sim::TerrainType::Water) TerrainName = TEXT("Water");
    else if (TileInfo.terrain == ttd3d::sim::TerrainType::Forest) TerrainName = TEXT("Forest");
    else if (TileInfo.terrain == ttd3d::sim::TerrainType::Hill) TerrainName = TEXT("Hill");

    FString Desc = FString::Printf(TEXT("Tile (%d, %d) | H=%d | %s"), Tile.x, Tile.y, TileInfo.height, TerrainName);

    if (const int32 StId = FindStationAtTile(Tile); StId >= 0)
    {
        const auto& St = CachedSnapshot.stations[StId];
        uint32 TotalWait = 0;
        for (uint32 W : St.waiting_cargo) TotalWait += W;
        Desc += FString::Printf(TEXT("\n%s | Waiting: %u | Rating: %u%%"),
            *GetStationName(static_cast<uint32>(StId)), TotalWait, (static_cast<uint32>(St.ratings[1]) * 101u) >> 8);
    }
    if (const int32 DpId = FindDepotAtTile(Tile); DpId >= 0)
    {
        Desc += FString::Printf(TEXT("\nTrain Depot #%d"), DpId + 1);
    }
    for (const auto& Ind : CachedSnapshot.industries)
    {
        if (Ind.tile.x == Tile.x && Ind.tile.y == Tile.y)
        {
            Desc += FString::Printf(TEXT("\n%s | Prod/cycle: %u"),
                *GetIndustryName(Ind.output_cargo.value), Ind.production_per_cycle);
        }
    }
    for (const auto& Town : CachedSnapshot.towns)
    {
        if (Town.tile.x == Tile.x && Town.tile.y == Tile.y)
        {
            Desc += FString::Printf(TEXT("\n%s | Pop: %u"), *GetTownName(Town.id.value), Town.population);
        }
    }
    if (const int32 TrId = FindTrainNearTile(Tile); TrId >= 0)
    {
        const auto& Tr = CachedSnapshot.trains[TrId];
        Desc += FString::Printf(TEXT("\nTrain #%u | Speed: %u km/h | Cars: %llu | Rel: %u%%"),
            Tr.id.value + 1, Tr.cur_speed, static_cast<unsigned long long>(Tr.cars.size()), Tr.reliability);
    }
    return Desc;
}

ttd3d::sim::TileCoord ATtdGameWorldActor::WorldToTile(const FVector& WorldPos) const
{
    const float Ts = TrainController.Config().tile_size_cm;
    const int32 Tx = FMath::FloorToInt(WorldPos.X / Ts);
    const int32 Ty = FMath::FloorToInt(WorldPos.Y / Ts);
    return ttd3d::sim::TileCoord{Tx, Ty, 0};
}

float ATtdGameWorldActor::GetTerrainWorldZ(ttd3d::sim::TileCoord Tile) const
{
    if (bNativeOpenTTDViewActive)
    {
        for (const Ttd3dBridge::TileRecord& NativeTile : NativeOpenTTDSnapshot.Tiles)
        {
            if (NativeTile.x == Tile.x && NativeTile.y == Tile.y)
            {
                const float HeightStep = TrainController.Config().height_step_cm;
                return (static_cast<float>(NativeTile.corner_north_height) + NativeTile.corner_east_height +
                    NativeTile.corner_south_height + NativeTile.corner_west_height) * 0.25f * HeightStep;
            }
        }
        return 0.0f;
    }
    if (!Engine || !Engine->Map().IsInBounds(Tile)) return 0.0f;
    const auto& Cfg = TrainController.Config();
    const auto& Map = Engine->Map();
    if (!Map.CornerHeights().empty())
    {
        const float h00 = static_cast<float>(Map.GetCornerHeight(Tile.x, Tile.y));
        const float h10 = static_cast<float>(Map.GetCornerHeight(Tile.x + 1, Tile.y));
        const float h11 = static_cast<float>(Map.GetCornerHeight(Tile.x + 1, Tile.y + 1));
        const float h01 = static_cast<float>(Map.GetCornerHeight(Tile.x, Tile.y + 1));
        return ((h00 + h10 + h11 + h01) * 0.25f) * Cfg.height_step_cm;
    }
    return static_cast<float>(Map.GetHeight(Tile)) * Cfg.height_step_cm;
}

FVector ATtdGameWorldActor::TileToWorldCenter(ttd3d::sim::TileCoord Tile) const
{
    const auto& Cfg = TrainController.Config();
    return FVector(
        (static_cast<float>(Tile.x) + 0.5f) * Cfg.tile_size_cm,
        (static_cast<float>(Tile.y) + 0.5f) * Cfg.tile_size_cm,
        GetTerrainWorldZ(Tile));
}

FString ATtdGameWorldActor::GetNativeTileDescription(ttd3d::sim::TileCoord Tile) const
{
    if (!bNativeOpenTTDViewActive) return TEXT("Native OpenTTD viewport is not active.");
    const Ttd3dBridge::TileRecord* Record = NativeOpenTTDSnapshot.Tiles.FindByPredicate(
        [Tile](const Ttd3dBridge::TileRecord& Entry) { return Entry.x == Tile.x && Entry.y == Tile.y; });
    if (!Record) return FString::Printf(TEXT("Tile %d,%d is outside the visible OpenTTD chunk."), Tile.x, Tile.y);

    static const TCHAR* TileNames[] = {
        TEXT("Clear"), TEXT("Railway"), TEXT("Road"), TEXT("House"), TEXT("Trees"), TEXT("Station"),
        TEXT("Water"), TEXT("Void"), TEXT("Industry"), TEXT("Tunnel / bridge"), TEXT("Object")
    };
    const TCHAR* TileName = Record->tile_type < UE_ARRAY_COUNT(TileNames) ? TileNames[Record->tile_type] : TEXT("Unknown");
    FString Details = FString::Printf(TEXT("OpenTTD tile %d,%d: %s | slope 0x%02x | ground corners N/E/S/W %u/%u/%u/%u"),
        Tile.x, Tile.y, TileName, Record->slope, Record->corner_north_height, Record->corner_east_height,
        Record->corner_south_height, Record->corner_west_height);
    if (Record->rail_track_bits != 0)
    {
        Details += FString::Printf(TEXT(" | rail bits 0x%02x type %u"), Record->rail_track_bits, Record->rail_type);
    }
    if (Record->road_bits != 0)
    {
        Details += FString::Printf(TEXT(" | road bits 0x%02x type %u"), Record->road_bits, Record->road_type);
    }
    if ((Record->feature_flags & 0x08) != 0)
    {
        Details += FString::Printf(TEXT(" | train depot entrance direction %u"), Record->reserved);
    }
    if ((Record->feature_flags & 0x10) != 0)
    {
        Details += FString::Printf(TEXT(" | road depot entrance direction %u"), Record->reserved);
    }
    if (Record->tile_type == 5)
    {
        const auto* Entity = NativeOpenTTDSnapshot.Entities.FindByPredicate([Record](const Ttd3dBridge::NativeEntityRecord& Entry)
        {
            return Entry.kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Station) && Entry.id == Record->entity_id;
        });
        if (Entity)
        {
            const int32 NameLength = static_cast<int32>(std::strlen(Entity->name));
            FUTF8ToTCHAR Name(Entity->name, NameLength);
            auto CargoIds = [](uint64_t Mask)
            {
                FString Ids;
                for (uint32 Cargo = 0; Cargo < 64; ++Cargo)
                {
                    if ((Mask & (uint64_t{1} << Cargo)) == 0) continue;
                    if (!Ids.IsEmpty()) Ids += TEXT(",");
                    Ids += FString::FromInt(static_cast<int32>(Cargo));
                }
                return Ids.IsEmpty() ? FString(TEXT("none")) : Ids;
            };
            const uint32 AverageRatingPercent = Entity->metric_d == 0 ? 0 : (Entity->metric_c * 101u) >> 8;
            Details += FString::Printf(TEXT(" | %s | station ID %u | facilities 0x%02x | owner %u | waiting %u | average rating %u%% (%u cargo types) | accepted cargo IDs %s | rated cargo IDs %s"),
                *FString(Name.Length(), Name.Get()), Entity->id, Entity->metric_a, Entity->owner, Entity->metric_b,
                AverageRatingPercent, Entity->metric_d, *CargoIds(Entity->cargo_acceptance_mask), *CargoIds(Entity->cargo_rating_mask));
            uint32 ShownCargoRows = 0;
            uint32 MatchingCargoRows = 0;
            for (const Ttd3dBridge::StationCargoRecord& Cargo : NativeOpenTTDSnapshot.StationCargo)
            {
                if (Cargo.station_id != Entity->id) continue;
                ++MatchingCargoRows;
                if (ShownCargoRows >= 8) continue;
                const bool bAccepted = (Cargo.flags & 0x01) != 0;
                const bool bHasRating = (Cargo.flags & 0x02) != 0;
                const uint32 RatingPercent = bHasRating ? (static_cast<uint32>(Cargo.rating) * 101u) >> 8 : 0u;
                Details += FString::Printf(TEXT(" | cargo %u waiting %u%s"), Cargo.cargo_type, Cargo.waiting,
                    bHasRating ? *FString::Printf(TEXT(" rating %u%%"), RatingPercent) : TEXT(""));
                if (bAccepted) Details += TEXT(" accepted");
                ++ShownCargoRows;
            }
            if (MatchingCargoRows > ShownCargoRows)
            {
                Details += FString::Printf(TEXT(" | +%u cargo rows"), MatchingCargoRows - ShownCargoRows);
            }
            if (NativeOpenTTDSnapshot.bStationCargoTruncated) Details += TEXT(" | cargo detail table truncated");
        }
        else
        {
            Details += FString::Printf(TEXT(" | station ID %u type %u"), Record->entity_id, Record->station_type);
        }
    }
    else if (Record->tile_type == 8)
    {
        const auto* Entity = NativeOpenTTDSnapshot.Entities.FindByPredicate([Record](const Ttd3dBridge::NativeEntityRecord& Entry)
        {
            return Entry.kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Industry) && Entry.id == Record->entity_id;
        });
        if (Entity)
        {
            const int32 NameLength = static_cast<int32>(std::strlen(Entity->name));
            FUTF8ToTCHAR Name(Entity->name, NameLength);
            Details += FString::Printf(TEXT(" | %s | industry ID %u | output rate %u | output waiting %u"),
                *FString(Name.Length(), Name.Get()), Entity->id, Entity->metric_a, Entity->metric_b);
        }
        else
        {
            Details += FString::Printf(TEXT(" | industry ID %u"), Record->entity_id);
        }
    }
    else if (Record->tile_type == 3)
    {
        const auto* Entity = NativeOpenTTDSnapshot.Entities.FindByPredicate([Record](const Ttd3dBridge::NativeEntityRecord& Entry)
        {
            return Entry.kind == static_cast<uint8>(Ttd3dBridge::EntityKind::Town) && Entry.id == Record->parent_id;
        });
        if (Entity)
        {
            const int32 NameLength = static_cast<int32>(std::strlen(Entity->name));
            FUTF8ToTCHAR Name(Entity->name, NameLength);
            Details += FString::Printf(TEXT(" | house spec %u | %s | population %u | houses %u"),
                Record->entity_id, *FString(Name.Length(), Name.Get()), Entity->metric_a, Entity->metric_b);
        }
        else
        {
            Details += FString::Printf(TEXT(" | house spec %u town ID %u"), Record->entity_id, Record->parent_id);
        }
    }
    const int32 TileX = static_cast<int32>(Tile.x);
    const int32 TileY = static_cast<int32>(Tile.y);
    for (const Ttd3dBridge::VehicleRecord& Vehicle : NativeOpenTTDSnapshot.Vehicles)
    {
        if (Vehicle.x < 0 || Vehicle.y < 0 || Vehicle.x / Ttd3dBridge::WORLD_UNITS_PER_TILE != TileX ||
            Vehicle.y / Ttd3dBridge::WORLD_UNITS_PER_TILE != TileY) continue;
        const auto* Detail = NativeOpenTTDSnapshot.VehicleDetails.FindByPredicate([&Vehicle](const Ttd3dBridge::VehicleDetailRecord& Entry)
        {
            return Entry.id == Vehicle.id;
        });
        Details += FString::Printf(TEXT(" | vehicle %u type %u engine %u speed %s cargo %u/%u owner %u"),
            Vehicle.id, Vehicle.vehicle_type, Vehicle.engine_id, *TtdNativeSpeedText(Vehicle.display_speed_text), Vehicle.cargo_type, Vehicle.cargo_capacity, Vehicle.owner);
        if (Detail)
        {
            const uint32 ReliabilityPercent = (static_cast<uint32>(Detail->reliability) * 100u) / 65535u;
            static const TCHAR* OrderNames[] = {
                TEXT("none"), TEXT("station"), TEXT("depot"), TEXT("loading"), TEXT("leaving station"),
                TEXT("dummy"), TEXT("waypoint"), TEXT("conditional"), TEXT("implicit")
            };
            const TCHAR* OrderName = Detail->current_order_type < UE_ARRAY_COUNT(OrderNames)
                ? OrderNames[Detail->current_order_type] : TEXT("unknown");
            const FString Destination = Detail->order_destination == UINT16_MAX
                ? TEXT("none") : FString::FromInt(Detail->order_destination);
            Details += FString::Printf(TEXT(" reliability %u%% orders %u (%u manual), current %s order %u destination %s profit this/last year %lld/%lld"),
                ReliabilityPercent, Detail->order_count, Detail->manual_order_count, OrderName,
                Detail->current_order_index, *Destination,
                static_cast<long long>(Detail->profit_this_year), static_cast<long long>(Detail->profit_last_year));
            if ((Detail->state_flags & 0x01) != 0) Details += TEXT(" stopped");
            if ((Detail->state_flags & 0x02) != 0) Details += TEXT(" hidden");
            if ((Detail->state_flags & 0x04) != 0) Details += TEXT(" crashed");
            if ((Detail->state_flags & 0x08) != 0) Details += TEXT(" broken");
            TArray<const Ttd3dBridge::VehicleOrderRecord*> Orders;
            for (const Ttd3dBridge::VehicleOrderRecord& Order : NativeOpenTTDSnapshot.VehicleOrders)
            {
                if (Order.vehicle_id == Vehicle.id) Orders.Add(&Order);
            }
            Orders.Sort([](const Ttd3dBridge::VehicleOrderRecord& A, const Ttd3dBridge::VehicleOrderRecord& B)
            {
                return A.order_index < B.order_index;
            });
            for (int32 OrderRow = 0; OrderRow < FMath::Min(Orders.Num(), 5); ++OrderRow)
            {
                const Ttd3dBridge::VehicleOrderRecord& Order = *Orders[OrderRow];
                const FString OrderDestination = Order.destination == UINT16_MAX
                    ? TEXT("none") : FString::FromInt(Order.destination);
                Details += FString::Printf(TEXT(" | order %u type %u destination %s load %u unload %u stop mode %u wait %u travel %u max speed %u"),
                    Order.order_index, Order.order_type, *OrderDestination, Order.load_type, Order.unload_type,
                    Order.non_stop_flags, Order.wait_time, Order.travel_time, Order.max_speed);
                if ((Order.flags & 0x01) != 0) Details += TEXT(" wait timetabled");
                if ((Order.flags & 0x02) != 0) Details += TEXT(" travel timetabled");
                if ((Order.flags & 0x04) != 0) Details += FString::Printf(TEXT(" refit %u%s"), Order.refit_cargo,
                    (Order.flags & 0x08) != 0 ? TEXT(" auto") : TEXT(""));
            }
            if (Orders.Num() > 5) Details += FString::Printf(TEXT(" | +%d orders"), Orders.Num() - 5);
            if (NativeOpenTTDSnapshot.bVehicleOrdersTruncated) Details += TEXT(" order table truncated");
        }
        if (NativeOpenTTDSnapshot.bVehicleDetailsTruncated) Details += TEXT(" vehicle details truncated");
    }
    return Details;
}

bool ATtdGameWorldActor::IsTileBuildable(ttd3d::sim::TileCoord Tile) const
{
    return Engine && Engine->Map().IsBuildable(Tile);
}

bool ATtdGameWorldActor::HasRoadAtTile(ttd3d::sim::TileCoord Tile) const
{
    for (const auto& R : CachedSnapshot.roads)
    {
        if (R.tile.x == Tile.x && R.tile.y == Tile.y) return true;
    }
    return false;
}

bool ATtdGameWorldActor::HasDepotAtTile(ttd3d::sim::TileCoord Tile) const
{
    for (const auto& D : CachedSnapshot.depots)
    {
        if (D.tile.x == Tile.x && D.tile.y == Tile.y) return true;
    }
    for (const auto& RD : CachedSnapshot.road_depots)
    {
        if (RD.tile.x == Tile.x && RD.tile.y == Tile.y) return true;
    }
    return false;
}

bool ATtdGameWorldActor::HasAnyBuildingAtTile(ttd3d::sim::TileCoord Tile) const
{
    const FIntPoint Key(Tile.x, Tile.y);
    if (OccupiedTownBuildingTiles.Contains(Key) || BusStopTiles.Contains(Key) || TruckStopTiles.Contains(Key))
    {
        return true;
    }
    if (HasDepotAtTile(Tile))
    {
        return true;
    }
    for (const auto& St : CachedSnapshot.stations)
    {
        if (St.tile.x == Tile.x && St.tile.y == Tile.y) return true;
    }
    for (const auto& C : CachedSnapshot.companies)
    {
        if (C.has_hq && C.hq_tile.x == Tile.x && C.hq_tile.y == Tile.y) return true;
    }
    if (Engine)
    {
        for (const auto& Ind : Engine->Industries())
        {
            if (Ind.active && Ind.tile.x == Tile.x && Ind.tile.y == Tile.y) return true;
        }
    }
    return false;
}

bool ATtdGameWorldActor::CanBuildRailOnTile(ttd3d::sim::TileCoord TileA, ttd3d::sim::TileCoord TileB) const
{
    if (!Engine || !Engine->Map().IsBuildable(TileA) || !Engine->Map().IsBuildable(TileB))
    {
        return false;
    }
    if (HasAnyBuildingAtTile(TileA) || HasAnyBuildingAtTile(TileB))
    {
        return false;
    }
    const int32 Dx = TileB.x - TileA.x;
    const int32 Dy = TileB.y - TileA.y;
    const bool bDiagonal = (Dx != 0 && Dy != 0);

    auto check_crossing = [&](ttd3d::sim::TileCoord T) -> bool
    {
        if (!HasRoadAtTile(T)) return true;
        if (bDiagonal) return false;
        const bool bRoadEW = HasRoadAtTile({T.x - 1, T.y, 0}) || HasRoadAtTile({T.x + 1, T.y, 0});
        const bool bRoadNS = HasRoadAtTile({T.x, T.y - 1, 0}) || HasRoadAtTile({T.x, T.y + 1, 0});
        if (bRoadEW && bRoadNS) return false;  // No crossing on road intersections/corners
        if (Dx != 0) return bRoadNS && !bRoadEW;  // E-W rail can only cross N-S road
        if (Dy != 0) return bRoadEW && !bRoadNS;  // N-S rail can only cross E-W road
        return false;
    };

    return check_crossing(TileA) && check_crossing(TileB);
}

bool ATtdGameWorldActor::CanBuildRoadOnTile(ttd3d::sim::TileCoord Tile) const
{
    if (!Engine || !Engine->Map().IsBuildable(Tile) || HasAnyBuildingAtTile(Tile))
    {
        return false;
    }

    auto get_rail_axes = [&](ttd3d::sim::TileCoord T, bool& bOutEW, bool& bOutNS, bool& bOutDiag)
    {
        bOutEW = false;
        bOutNS = false;
        bOutDiag = false;
        for (const auto& Edge : Engine->Track().Edges())
        {
            if (!Edge.active) continue;
            const bool bTouches = (Edge.start_tile.x == T.x && Edge.start_tile.y == T.y) ||
                                  (Edge.end_tile.x == T.x && Edge.end_tile.y == T.y);
            if (!bTouches) continue;
            const int32 EDx = Edge.end_tile.x - Edge.start_tile.x;
            const int32 EDy = Edge.end_tile.y - Edge.start_tile.y;
            if (EDx != 0 && EDy != 0) { bOutDiag = true; }
            else if (EDx != 0) { bOutEW = true; }
            else if (EDy != 0) { bOutNS = true; }
        }
    };

    bool bRailEW = false, bRailNS = false, bRailDiag = false;
    get_rail_axes(Tile, bRailEW, bRailNS, bRailDiag);
    if (bRailDiag || (bRailEW && bRailNS))
    {
        return false;
    }
    if (bRailEW || bRailNS)
    {
        const bool bRoadEW = HasRoadAtTile({Tile.x - 1, Tile.y, 0}) || HasRoadAtTile({Tile.x + 1, Tile.y, 0});
        const bool bRoadNS = HasRoadAtTile({Tile.x, Tile.y - 1, 0}) || HasRoadAtTile({Tile.x, Tile.y + 1, 0});
        if (bRailEW && bRoadEW) return false;
        if (bRailNS && bRoadNS) return false;
        if (bRoadEW && bRoadNS) return false;
    }

    // Prevent turning an adjacent road+rail level crossing into an intersection or parallel overlap
    const int32 Dirs[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    for (const auto& D : Dirs)
    {
        const ttd3d::sim::TileCoord Adj{Tile.x + D[0], Tile.y + D[1], 0};
        if (!HasRoadAtTile(Adj)) continue;
        bool bAdjEW = false, bAdjNS = false, bAdjDiag = false;
        get_rail_axes(Adj, bAdjEW, bAdjNS, bAdjDiag);
        if (!bAdjEW && !bAdjNS) continue;
        if (D[0] != 0 && bAdjEW) return false;  // Would create E-W road along E-W rail
        if (D[1] != 0 && bAdjNS) return false;  // Would create N-S road along N-S rail
    }
    return true;
}

UMaterialInterface* ATtdGameWorldActor::GetGhostMaterial() const
{
    if (CookedGhostMat)
    {
        return CookedGhostMat.Get();
    }
    return LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Materials/M_TtdGhost.M_TtdGhost"));
}

UStaticMesh* ATtdGameWorldActor::GetPreviewMeshForTool(uint8 ToolModeIndex) const
{
    switch (ToolModeIndex)
    {
        case 7:  return DepotInstances ? DepotInstances->GetStaticMesh() : nullptr;           // Depot
        case 9:  return StationPlatformInstances ? StationPlatformInstances->GetStaticMesh() : nullptr;  // Station
        case 10: return SignalGreenInstances ? SignalGreenInstances->GetStaticMesh() : nullptr; // Signal
        case 14: return TreeInstances ? TreeInstances->GetStaticMesh() : nullptr;              // PlantTrees
        case 17: return RoadDepotInstances ? RoadDepotInstances->GetStaticMesh() : nullptr;   // RoadDepot
        case 18: return BusStopInstances ? BusStopInstances->GetStaticMesh() : nullptr;       // BusStop
        case 19: return TruckStopInstances ? TruckStopInstances->GetStaticMesh() : nullptr;   // TruckStop
        case 20: return HqInstances ? HqInstances->GetStaticMesh() : nullptr;                 // BuildHQ
        case 22: return DockInstances ? DockInstances->GetStaticMesh() : nullptr;             // Dock
        case 23: return ShipDepotInstances ? ShipDepotInstances->GetStaticMesh() : nullptr;   // ShipDepot
        default: return nullptr;
    }
}

UStaticMesh* ATtdGameWorldActor::GetPreviewPadMesh()
{
    if (!PreviewPadMesh)
    {
        PreviewPadMesh = BuildRuntimeStaticMesh(this, ttd3d::presentation::BuildPreviewPadMesh(), GetGhostMaterial());
    }
    return PreviewPadMesh.Get();
}

UStaticMesh* ATtdGameWorldActor::GetPreviewArrowMesh()
{
    if (!PreviewArrowMesh)
    {
        PreviewArrowMesh = BuildRuntimeStaticMesh(this, ttd3d::presentation::BuildPreviewArrowMesh(), GetGhostMaterial());
    }
    return PreviewArrowMesh.Get();
}

void ATtdGameWorldActor::UpdateNativePreviewOverlay(
    const ttd3d::presentation::NativePlacementPreviewResult& Preview,
    const ttd3d::sim::TileCoord& HoverTile,
    bool bVisible)
{
    if (!NativePreviewMeshComponent) return;
    if (!bVisible || Preview.tiles.empty())
    {
        NativePreviewMeshComponent->ClearAllMeshSections();
        NativePreviewMeshComponent->SetVisibility(false);
        return;
    }

    ttd3d::presentation::MeshData PreviewMesh;
    const ttd3d::presentation::Vec3f Col = ttd3d::presentation::NativePreviewColorToRgb(Preview.color);
    const FLinearColor PreviewLinear(Col.x, Col.y, Col.z, 1.0f);
    const float TileSizeCm = TrainController.Config().tile_size_cm;
    const float PreviewUVScale = 1.0f / TileSizeCm;
    for (const ttd3d::presentation::NativePreviewTile& PT : Preview.tiles)
    {
        const FVector Center = TileToWorldCenter({PT.x, PT.y, 0});
        if (PT.track_bit < 6u)
        {
            // Classic OpenTTD Autorail highlight: render a glowing 3D rail ribbon directly
            // along the exact kNativeRailPaths[track_bit] chord (straight or half-tile 45-deg
            // diagonal) so the highlighted line matches the exact built track cell-by-cell.
            const auto& Path = ttd3d::presentation::kNativeRailPaths[PT.track_bit];
            const float OriginX = static_cast<float>(PT.x) * TileSizeCm;
            const float OriginY = static_cast<float>(PT.y) * TileSizeCm;
            const float BaseZ = static_cast<float>(Center.Z) + 52.0f;
            const FVector P0(OriginX + Path.start.x * TileSizeCm, OriginY + Path.start.y * TileSizeCm, BaseZ);
            const FVector P1(OriginX + Path.end.x * TileSizeCm, OriginY + Path.end.y * TileSizeCm, BaseZ);
            AppendNativeRibbon(PreviewMesh, P0, P1, 260.0f, PreviewLinear, PreviewUVScale);
        }
        else
        {
            ttd3d::presentation::AppendPreviewTileFrame(
                PreviewMesh,
                static_cast<float>(Center.X),
                static_cast<float>(Center.Y),
                static_cast<float>(Center.Z),
                TileSizeCm,
                Col);
        }
    }
    if (!Preview.catchment_tiles.empty())
    {
        const ttd3d::presentation::Vec3f CatchmentCol{0.18f, 0.86f, 0.52f};
        for (const ttd3d::presentation::NativePreviewTile& CT : Preview.catchment_tiles)
        {
            const FVector CCenter = TileToWorldCenter({CT.x, CT.y, 0});
            ttd3d::presentation::AppendPreviewCatchmentTile(
                PreviewMesh,
                static_cast<float>(CCenter.X),
                static_cast<float>(CCenter.Y),
                static_cast<float>(CCenter.Z),
                TileSizeCm,
                CatchmentCol);
        }
    }
    if (Preview.has_direction_arrow)
    {
        const FVector HoverCenter = TileToWorldCenter(HoverTile) + FVector(
            Preview.arrow_offset_x * TileSizeCm,
            Preview.arrow_offset_y * TileSizeCm,
            0.0f);
        ttd3d::presentation::AppendPreviewDirectionArrow(
            PreviewMesh,
            static_cast<float>(HoverCenter.X),
            static_cast<float>(HoverCenter.Y),
            static_cast<float>(HoverCenter.Z),
            static_cast<float>(Preview.arrow_dx),
            static_cast<float>(Preview.arrow_dy));
        if (Preview.bidirectional_arrow)
        {
            ttd3d::presentation::AppendPreviewDirectionArrow(
                PreviewMesh,
                static_cast<float>(HoverCenter.X),
                static_cast<float>(HoverCenter.Y),
                static_cast<float>(HoverCenter.Z),
                static_cast<float>(-Preview.arrow_dx),
                static_cast<float>(-Preview.arrow_dy));
        }
    }

    UploadMeshToProcComp(NativePreviewMeshComponent, PreviewMesh, false);
    if (CookedVertexColorMat)
    {
        NativePreviewMeshComponent->SetMaterial(0, CookedVertexColorMat);
    }
    NativePreviewMeshComponent->SetVisibility(true);
}

void ATtdGameWorldActor::SetToast(const FString& Msg)
{
    bNativeGenerationToastPending = false;
    NativeSubmissionToast = {};
    LastToastMessage = Msg;
    bLastToastIsNativeConnectionStatus = false;
    // Preserve an active native error banner for at least 6 seconds so background
    // "Sent request..." / refresh toasts never clobber an OpenTTD build/purchase failure.
    if (bLastToastIsNativeError)
    {
        const double Now = FPlatformTime::Seconds();
        if (Now - NativeErrorBannerTimestampSeconds >= 6.0)
        {
            bLastToastIsNativeError = false;
            NativeErrorBannerMessage.Reset();
        }
    }
}

void ATtdGameWorldActor::SetNativeErrorToast(const FString& Msg)
{
    bNativeGenerationToastPending = false;
    NativeSubmissionToast = {};
    LastToastMessage = Msg;
    NativeErrorBannerMessage = Msg;
    NativeErrorBannerTimestampSeconds = FPlatformTime::Seconds();
    bLastToastIsNativeConnectionStatus = false;
    bLastToastIsNativeError = !Msg.IsEmpty();
}

void ATtdGameWorldActor::SetNativeConnectionToast(const FString& Msg)
{
    bNativeGenerationToastPending = false;
    NativeSubmissionToast = {};
    LastToastMessage = Msg;
    bLastToastIsNativeConnectionStatus = true;
}

bool ATtdGameWorldActor::GetNativeVehicleWorldLocation(uint32 VehicleId, FVector& OutLocation) const
{
    if (!bNativeOpenTTDViewActive) return false;
    const FNativeVehiclePresentation* Presentation = NativeVehiclePresentations.Find(VehicleId);
    if (!Presentation) return false;
    const float Alpha = NativeVehicleInterpolationDuration > 0.0f
        ? FMath::Clamp(NativeVehicleInterpolationElapsed / NativeVehicleInterpolationDuration, 0.0f, 1.0f)
        : 1.0f;
    const float TileSize = TrainController.Config().tile_size_cm;
    const bool bUseCurve = (Presentation->VehicleType <= 3);
    const bool bIsAircraft = (Presentation->VehicleType == 3);
    const auto Pose = ttd3d::presentation::EvaluateSmoothNativeVehiclePose(
        static_cast<float>(Presentation->StartLocation.X),
        static_cast<float>(Presentation->StartLocation.Y),
        static_cast<float>(Presentation->StartLocation.Z),
        Presentation->StartYawDeg,
        static_cast<float>(Presentation->TargetLocation.X),
        static_cast<float>(Presentation->TargetLocation.Y),
        static_cast<float>(Presentation->TargetLocation.Z),
        Presentation->TargetYawDeg,
        Alpha,
        bUseCurve,
        TileSize * 4.0f,
        bIsAircraft);
    OutLocation = FVector(Pose.x, Pose.y, Pose.z);
    return true;
}

void ATtdGameWorldActor::PlayUiAudioCue(uint8 CueKind)
{
    if (IsRunningCommandlet() || GIsAutomationTesting || !GetWorld()) return;
    if (const ATtdPlayerController* PC = Cast<ATtdPlayerController>(GetWorld()->GetFirstPlayerController()))
    {
        if (PC->IsAudioMuted() || PC->GetAudioVolume() <= 0.01f) return;
    }
    UE_LOG(LogTemp, Verbose, TEXT("TTD3D UI Audio Cue: %u"), static_cast<uint32>(CueKind));
}

FString ATtdGameWorldActor::GetNativeLatestNewsTickerText() const
{
    if (!bNativeOpenTTDViewActive || NativeOpenTTDSnapshot.News.IsEmpty())
    {
        return FString();
    }
    const Ttd3dBridge::NewsRecord& Latest = NativeOpenTTDSnapshot.News[0];
    FString Headline = UTF8_TO_TCHAR(Latest.headline);
    Headline.TrimStartAndEndInline();
    if (Headline.Len() > 96)
    {
        Headline = Headline.Left(93) + TEXT("...");
    }
    return Headline;
}

FString ATtdGameWorldActor::GetNativeSubsidiesTableText() const
{
    if (!bNativeOpenTTDViewActive || NativeOpenTTDSnapshot.Subsidies.IsEmpty())
    {
        return TEXT("No active or offered subsidies right now.");
    }
    FString Out = TEXT("STATUS     | CARGO        | ROUTE\n");
    Out += TEXT("-----------+--------------+------------------------------\n");
    const int32 MaxRows = FMath::Min(NativeOpenTTDSnapshot.Subsidies.Num(), 16);
    for (int32 i = 0; i < MaxRows; ++i)
    {
        const auto& Sub = NativeOpenTTDSnapshot.Subsidies[i];
        const FString Status = Sub.awarded_company != 0xFF ? TEXT("Awarded") : TEXT("Offered");
        const FString Cargo = UTF8_TO_TCHAR(Sub.cargo_name);
        const FString Route = FString::Printf(TEXT("%s -> %s"),
            *FString(UTF8_TO_TCHAR(Sub.source_name)), *FString(UTF8_TO_TCHAR(Sub.destination_name)));
        Out += FString::Printf(TEXT("%-10s | %-12s | %s\n"), *Status.Left(10), *Cargo.Left(12), *Route.Left(36));
    }
    return Out;
}

FString ATtdGameWorldActor::GetNativeLeagueTableText() const
{
    if (!bNativeOpenTTDViewActive)
    {
        return TEXT("Company league table unavailable.");
    }
    FString Out = TEXT("RANK | COMPANY                  | PRESIDENT / NET WORTH\n");
    Out += TEXT("-----+--------------------------+------------------------\n");
    if (NativeOpenTTDSnapshot.MultiplayerCompanies.IsEmpty())
    {
        const FString Name = NativeOpenTTDSnapshot.NativeCompanyName.IsEmpty()
            ? TEXT("Player Company") : NativeOpenTTDSnapshot.NativeCompanyName;
        const int64 NetWorth = NativeOpenTTDSnapshot.CompanyMoney - NativeOpenTTDSnapshot.CompanyLoan;
        Out += FString::Printf(TEXT("#1   | %-24s | $%lld\n"),
            *Name.Left(24), static_cast<long long>(NetWorth));
        return Out;
    }
    for (int32 i = 0; i < NativeOpenTTDSnapshot.MultiplayerCompanies.Num(); ++i)
    {
        const auto& Co = NativeOpenTTDSnapshot.MultiplayerCompanies[i];
        const FString Name = UTF8_TO_TCHAR(Co.name);
        const FString Pres = UTF8_TO_TCHAR(Co.president_name);
        Out += FString::Printf(TEXT("#%-3d | %-24s | %s\n"),
            i + 1, *Name.Left(24), *Pres.Left(24));
    }
    return Out;
}

bool ATtdGameWorldActor::DismissNativeErrorPresentation()
{
    if (!HasActiveNativeErrorPresentation()) return false;
    if (LastToastMessage == NativeErrorBannerMessage)
    {
        LastToastMessage.Reset();
    }
    NativeErrorBannerMessage.Reset();
    NativeErrorBannerTimestampSeconds = 0.0;
    bLastToastIsNativeError = false;
    return true;
}
