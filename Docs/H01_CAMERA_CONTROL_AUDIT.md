# H01 first view, camera control and follow audit

Base: `abd6df6`. Issue #209. Status: audit only; no implementation changes.

## Proven paths

- Camera pawn: `ATtdCameraPawn` in `TtdCameraPawn.cpp`. Spring arm and camera are created at `TtdCameraPawn.cpp:16-26`.
- Startup framing uses `presentation_3d/NativeStartupFraming.hpp` (included at `TtdCameraPawn.cpp:10`).
  `FrameNativeWorldBounds` at `TtdCameraPawn.cpp:143` chooses the startup pitch via `ChooseStartupPitch` at `TtdCameraPawn.cpp:189`.
- Centering: `ATtdCameraPawn::CenterOnWorldLocation` at `TtdCameraPawn.cpp:132`.
  Controller centers on the first town at `TtdPlayerController.cpp:188-195`.
- Jump-to-entity: `ATtdPlayerController::JumpCameraToTile` is called from town and industry detail opens at `TtdPlayerController.cpp:1224` and `TtdPlayerController.cpp:1259`.

## Gaps

- No continuous follow symbol was found. The camera jumps or centers; it does not track a vehicle over time.
- Manual pan and pitch exist (`TtdCameraPawn.cpp:65`, `TtdCameraPawn.cpp:89`, `TtdCameraPawn.cpp:117`), but edge-scroll and zoom limits are not fully audited here.
- Startup framing is computed from bounds; a live check that the first view shows the whole map is not proven.

## Win64 manual verification

1. Start a new game and confirm the camera frames the map on the first view.
2. Pan, zoom, and pitch; confirm the camera stays inside the map bounds.
3. Open a town and an industry detail and confirm the camera jumps to the entity.
4. Select a vehicle and confirm there is no continuous follow (or record if one appears).
5. Switch between native view and other modes and confirm the camera resets or retains position as designed.
