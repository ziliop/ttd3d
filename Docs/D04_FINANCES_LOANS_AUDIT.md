# D04 finances, loans and economic history audit

Base: `abd6df6`. Issue #175. Status: audit only; no implementation changes.

## Proven paths

- `IncreaseLoan` / `DecreaseLoan`: `RequestKind::IncreaseLoan` at `src/ttd3d_bridge_protocol.h:206`, `RequestKind::DecreaseLoan` at `src/ttd3d_bridge_protocol.h:207`.
  Client `FTtdOpenTTDClient::RequestLoan` at `TtdOpenTTDClient.cpp:2349` selects the kind by `bBorrow`.
  Actor `ATtdGameWorldActor::RequestNativeLoan` at `TtdGameWorldActor.cpp:4999`.
  HUD borrow/repay buttons at `TtdHudWidget.cpp:4255` and `TtdHudWidget.cpp:4257`.
- `CompanyFinanceYearRecord`: `src/ttd3d_bridge_protocol.h:766`.
  Snapshot copy at `TtdOpenTTDClient.cpp:2649-2654`.
- Finance window toggle: `TtdHudWidget.cpp:3105` and `TtdHudWidget.cpp:4184`.

## Missing

- `SetCompanyMaxLoan`: no RequestKind or Unreal entry point found.
- Paused-loan rejection is not a separate request; it depends on the native command rejecting while paused. No Unreal-side fence was found.

## Win64 UX gaps

- Borrow and repay are submitted; cash and loan readback after the command are not live-verified.
- Maximum-loan flag on `RequestNativeLoan` is not separately audited.
- Finance year history is copied into the snapshot; the window's display of those years is not proven.
- Paused-loan rejection is not proven to surface a clear error in the HUD.
- `SetCompanyMaxLoan` cannot be changed from Unreal.
