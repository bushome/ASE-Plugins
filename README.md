# Ark Survival Evolved

This repository holds official and open-source plugins for ARK: Survival Evolved

Join the discord https://discord.gg/2uRNp99M9r


## About this fork

This is a maintained fork of [ArkServerApi/ASE-Plugins](https://github.com/ArkServerApi/ASE-Plugins) with fixes for **Permissions** and **ArkShop** on the current **Aquatica** build of the ARK: Survival Evolved server, built against the [AseApi fork](https://github.com/bushome/AseApi-Aquatica). Its releases include this Permissions build.

- **Permissions 2.1 (fixed):** `RemoveGroup` crash, callback cache, sync failures, config load and MySQL safety, ported from the ASA fixes; MariaDB Connector/C 3.4.11, SQLite 3.54.1, SQLiteCpp 3.3.3. Database notes are in `Permissions/Configs/notes.txt`. Offered upstream as [#2](https://github.com/ArkServerApi/ASE-Plugins/pull/2).
- **ArkShop 3.06:** points and purchase safety (64-bit amounts, `MaxAmountPerCommand`, atomic spending, refunds), crash protection, kit data safety, database fixes and library updates, and sell entries that give items (`Gives`) or run commands (`Commands`). All 35 in-game test cases passed; offered upstream as [#3](https://github.com/ArkServerApi/ASE-Plugins/pull/3).

Both bundle nlohmann/json 3.12.0 and build with Visual Studio 2026 (v145 toolset).

### Testing

How this fork is tested: the test procedure, the game and API builds, every plugin on the test and live servers with its version, the results for each change, and what is not covered. See [TESTING.md](TESTING.md).

### Building

The projects find the server API by a relative path, so clone the [AseApi fork](https://github.com/bushome/AseApi-Aquatica) **next to** this repository, as a folder named `ARK-Server-API` (the name the upstream projects use):

```
<any folder>\ARK-Server-API  git clone https://github.com/bushome/AseApi-Aquatica.git ARK-Server-API
<any folder>\ASE-Plugins     this repository
```

The AseApi fork carries its `out_lib\ArkApi.lib`, so the API doesn't need building. Then build `Permissions\Permissions.sln` (**Ark / x64**) and `ArkShop\ArkShop.sln` (**Release / x64**). The `ARK-Server-API` submodule listed in `.gitmodules` is upstream's and isn't used by these paths.
