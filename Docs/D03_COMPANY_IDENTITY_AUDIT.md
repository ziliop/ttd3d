# D03 company identity, colors and headquarters audit

Base: `abd6df6`. Issue #174. Status: audit only; no implementation changes.

## Proven paths

- `RenameCompany`: client `FTtdOpenTTDClient::RequestRenameCompany` at `TtdOpenTTDClient.cpp:1769`.
  Actor submits it at `TtdGameWorldActor.cpp:4053`.
- `RenamePresident`: client `FTtdOpenTTDClient::RequestRenamePresident` at `TtdOpenTTDClient.cpp:1800`.
  Actor submits it at `TtdGameWorldActor.cpp:4060`.
- `BuildCompanyHQ`: `RequestKind::BuildCompanyHQ` at `src/ttd3d_bridge_protocol.h:240`.
  Client `FTtdOpenTTDClient::RequestBuildCompanyHQ` at `TtdOpenTTDClient.cpp:2304`.
  Actor submits it at `TtdGameWorldActor.cpp:8540`.

## Missing

- `SetCompanyColour`: no RequestKind or Unreal entry point found.
- `SetCompanyManagerFace`: no RequestKind or Unreal entry point found.

## Win64 UX gaps

- Company and president rename are submitted, but the HUD text fields and readback are not live-verified.
- Colour and face changes have no bridge path, so they cannot be changed from Unreal.
- HQ placement is submitted; confirmation that the building appears at the clicked tile is not proven.
- No live check that a rename updates the company window and the HUD company label together.
