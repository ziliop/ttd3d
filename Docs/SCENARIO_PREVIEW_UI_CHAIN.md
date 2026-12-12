# Scenario / save file check UI call chain

The live selection path is the file load check, not the older scenario-preview API.

1. User selects a row in the native file dialog (scenario or savegame).
2. HUD calls `ATtdGameWorldActor::RequestNativeFileLoadCheck(FileType, Index)`.
3. Actor stores the requested name/directory/type, sets a pending "Checking…" state,
   and calls `FTtdOpenTTDClient::RequestFileLoadCheck`.
4. On tick, actor calls `TryConsumeFileLoadCheck`.
   - Still waiting: consumer returns false; pending stays set.
   - Timeout / malformed / no outstanding request: actor clears pending and sets
     a visible error ("Select the file again to retry"). Same-file retry is then
     possible because pending is false and `RequestNativeFileLoadCheck` can run again.
   - Response for a different name/directory/type (stale selection): actor discards
     it and sets "The selected file changed… Select it again."
   - Matching response: actor stores the check. Load stays disabled unless
     `Check.FileType/Name/Directory` match the exact selected entry and `bAllowed`.
5. `BuildNativeScenarioPreviewPanel` reads `GetNativeFileLoadCheck()` and renders
   the result. It does not call `RequestNativeScenarioPreview` (that API has no UI caller).
6. Load buttons are enabled only when the check matches the exact selected entry
   and `Check.bAllowed` is true. Invalid loads stay disabled.

`RequestNativeScenarioPreview` / `TryConsumeScenarioPreview` remain a dedicated
typed consumer (generic `TryConsumeCommand` does not compete). They are not on
the live UI path. Status/payload are read only after the response sequence matches.

## Latest-desired selection (A then B)

- `RequestNativeFileLoadCheck` always records the latest desired name/directory/type/index.
- If the client is busy (A in flight), B is remembered and not dropped.
- On tick, when idle, `DispatchDesiredFileLoadCheck` sends the latest desired selection.
- A response for A cannot authorize B: the actor only accepts a check whose name/directory/type match the request that was actually dispatched, and the UI only enables load when the check matches the currently selected entry.
- Opening the dialog (navigation) and closing it both call `InvalidateFileLoadCheck`, clearing the desired selection.
- `CheckNamedLoad` is excluded from generic `TryConsumeCommand`.
