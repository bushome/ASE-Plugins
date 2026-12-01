# Ark Survival Evolved

This repository holds official and open-source plugins for ARK: Survival Evolved

Join the discord https://discord.gg/2uRNp99M9r


## About this fork

This is a maintained fork of [ArkServerApi/ASE-Plugins](https://github.com/ArkServerApi/ASE-Plugins) with fixes for **Permissions** and **ArkShop** on the current **Aquatica** build of the ARK: Survival Evolved server, built against the [AseApi fork](https://github.com/bushome/AseApi). Its releases include this Permissions build.

- **Permissions 2.1 (fixed):** `RemoveGroup` crash, callback cache, sync failures, config load and MySQL safety, ported from the ASA fixes; MariaDB Connector/C 3.4.11, SQLite 3.54.1, SQLiteCpp 3.3.3. Database notes are in `Permissions/Configs/notes.txt`. Offered upstream as a pull request.
- **ArkShop 3.06:** points and purchase safety (64-bit amounts, `MaxAmountPerCommand`, atomic spending, refunds), crash protection, kit data safety, database fixes and library updates, and sell entries that give items (`Gives`) or run commands (`Commands`). Still being tested in game; offered upstream once that is done.

Both bundle nlohmann/json 3.12.0 and build with Visual Studio 2026 (v145 toolset).
