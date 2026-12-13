# F02 contextual hotkeys and time controls audit

Base: `abd6df6`. Issue #198. Status: audit only; no implementation changes.

## Proven paths

- Hotkey policy: `src/presentation_3d/NativeHotkeyPolicy.hpp` (`NativeHotkeyModifiers`, `NativeHotkeyKey`, `ResolveNativeHotkey` at line 189).
- Controller builds context in `ATtdPlayerController::BuildNativeHotkeyContext` at `TtdPlayerController.cpp:2312`.
- Escape fence: `ATtdPlayerController::MarkNativeEscapeConsumedBySlate` at `TtdPlayerController.cpp:2307`; consumed in the tick at `TtdPlayerController.cpp:2403` and passed to `ResolveNativeHotkey` at `TtdPlayerController.cpp:2417`.
- Fence reset: `TtdPlayerController.cpp:204` and `TtdPlayerController.cpp:1041`.
- Pause: `RequestKind::SetPaused`. Client `FTtdOpenTTDClient::RequestPause` at `TtdOpenTTDClient.cpp:346`. Actor `ATtdGameWorldActor::RequestNativePause` at `TtdGameWorldActor.cpp:4686`.
- Fast forward: client `FTtdOpenTTDClient::RequestFastForward` at `TtdOpenTTDClient.cpp:351`. Actor `ATtdGameWorldActor::RequestNativeFastForward` at `TtdGameWorldActor.cpp:4692` and `RequestNativeFastForwardTab` at `TtdGameWorldActor.cpp:4712`.

## Gaps

- Contextual tool-state mapping is present for Inspect, Signal, BridgeRail, BridgeRoad, BuildIndustry, and BuildEditorObject (`TtdPlayerController.cpp:2338-2344`); other tools fall through to OtherPlacement.
- Escape-consumed-by-Slate is fenced for one tick; multi-window focus changes are not live-verified.
- Pause and fast-forward are submitted; the HUD time indicator and the OpenTTD pause state are not proven to stay in sync.

## Win64 manual verification

1. Press Escape with a tool active and confirm it returns to Inspect.
2. Press Escape while a Slate window has focus and confirm it closes the window instead of changing the tool.
3. Pause and unpause with the hotkey and the HUD button; confirm OpenTTD matches.
4. Hold the fast-forward key and confirm it enables and releases correctly.
5. Switch tools and confirm tool-specific hotkeys still resolve.
