# Windows package contents

Run `package_windows.ps1` after building the TTD3D Unreal target and the protocol-v121 OpenTTD target in `build/openttd-windowed-v121/Release`. The script builds/cooks/archives TTD3D and places the native helper at `dist/Windows/OpenTTD/openttd.exe`, with its matching language and AI/game script data. If `D:\Program Files\OpenTTD\baseset` exists, the script copies that local base set into the package so the helper can start without the classic install. The packaged Unreal app prefers this sidecar runtime before workspace build paths.

The local package may contain base-set files copied from the developer's own OpenTTD installation. Those original graphics and sound assets are not licensed for redistribution; remove `dist/Windows/OpenTTD/baseset` before sharing the package. Without a copied base set, the player must provide valid files through their OpenTTD installation or normal OpenTTD user data path. For development, `TTD3D_OPENTTD_EXE` can still select another bridge-enabled executable with the exact protocol marker compiled into this client.


