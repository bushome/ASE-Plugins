# Plugin set, API lines and builds

**Category:** repository and build

## Plugins in this repository

| Plugin | Version |
|---|---|
| AdminsPermissions | 1.6 |
| ArkAdvert | 1.4 |
| ArkHomes | 1.4 |
| ArkShop | 4.0 |
| CustomChat | 1.5 |
| ExtendedRcon | 2.9 |
| Permissions | 3.0 |
| PersonalOwnership | 1.3 |
| SafeZone | 3.47 |
| StructuresLimit | 2.7 |

Retired from this repository, because the base game's settings already cover them or maintained open-source alternatives exist: AllEngrams, AlternativeCommands, AntiFlyerCarry, AtlasShop, DinoColors, NoCollision, PluginCrashManager, ShopRewards, TribeMotd, UnicodeRcon.

ExtendedRcon looks up its tribe-log functions at run time, so it builds and runs on the official AseApi too. SafeZone loads and reloads on the test server; its zones have not been tested with a player yet.

## API lines

The plugins build against either maintained AseApi line, cloned next to this repository as `ARK-Server-API`:

| Server build | API |
|---|---|
| Aquatica (current Steam build) | [bushome/AseApi-Aquatica](https://github.com/bushome/AseApi-Aquatica) |
| Pre-Aquatica (Steam `preaquatica` branch) | [bushome/AseApi](https://github.com/bushome/AseApi) |

Built against either line, ArkShop and Permissions need only the exports the official AseApi 3.56 already has, so they also load on the official API.

## Build

- Visual Studio 2026 (v145 toolset).
- Every plugin builds as C++20, which the current AseApi headers need, without whole-program optimization except ArkShop and Permissions. ArkShop's sold-item restore uses the 10-argument `AddItem` that every AseApi build has.
- nlohmann/json 3.12.0; build warnings cleared.

## How to verify it yourself

- Build ArkShop or Permissions against either AseApi line, then run `tests/Check-OfficialImports.ps1` from the [AseApi-Aquatica](https://github.com/bushome/AseApi-Aquatica/tree/main/tests) or [AseApi](https://github.com/bushome/AseApi/tree/main/tests) repository on the DLL: every import is in the official 3.56 export list.
- Put the DLL on a server running the official AseApi 3.56: it loads.

## Testing

ArkShop and Permissions built against the pre-Aquatica line need 12 and 8 API imports, all present in the official AseApi, and loaded on a pre-Aquatica server running the official API. See [TESTING.md](../../TESTING.md).
