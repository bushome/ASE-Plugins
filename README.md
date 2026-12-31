# ASE-Plugins

ArkShop, Permissions and other server plugins for **ARK: Survival Evolved**, maintained in this repository.

This is an independently maintained fork of [ArkServerApi/ASE-Plugins](https://github.com/ArkServerApi/ASE-Plugins). It is not affiliated with the ArkServerApi team, and the changes in it are maintained here, separately from the upstream project. The plugins build against either maintained AseApi line and also load on the official AseApi:

| ASE dedicated server build | API to build against |
|---|---|
| Aquatica (current Steam build) | [bushome/AseApi-Aquatica](https://github.com/bushome/AseApi-Aquatica) |
| Pre-Aquatica (Steam `preaquatica` branch) | [bushome/AseApi](https://github.com/bushome/AseApi) |

The AseApi-Aquatica release archives may include a Permissions build. The independently versioned Permissions release in this repository is the source for the latest plugin update.

## Changes from ArkShop 3.05 and Permissions 2.1

These are the original versions this fork started from.

Each change has its own page in [docs/changes](docs/changes/README.md) with the problem, the change and the test results.

### ArkShop 4.1

- A MySQL or MariaDB server that stops answering no longer holds up the map; the shop pauses and carries on by itself, also when the database is down at the start. [Details](docs/changes/arkshop-database-outages.md)
- The log says which database is in use and why a connection failed. [Details](docs/changes/arkshop-kit-data-and-database.md)

### ArkShop 4.0

The fork's ArkShop moved to 4.0 so its version stays above upstream's (upstream released its own 3.06 on 16 December 2026). Everything listed under 3.06 below is included.

- Config sections read in place, with missing sections treated as empty; `GachaResources` list form that fills the Gacha's slots in the order written; `TotalSpent` capped at the int maximum; kits that give nothing refused, warned about and hidden; kit count checked before charging; stacked timed rewards bounded. [Details](docs/changes/arkshop-config-and-kits.md)

When upgrading, replace `ArkShop.dll` and `PluginInfo.json` (the server shows the version from `PluginInfo.json`) and keep your own `config.json`.

### ArkShop 3.06

- Amounts that overflowed are refused, `MaxAmountPerCommand` limit, points spent in one statement, refunds when delivery fails, atomic point transfers. [Details](docs/changes/arkshop-points-and-trades.md)
- Commands, hooks and timers can't crash the server; safe reload; startup rolled back if it fails; SQLite duplicate player rows cleaned up with a backup; export ordinals pinned. [Details](docs/changes/arkshop-crash-protection-and-startup.md)
- Unreadable kit data never saved over; no more duplicate player rows on SQLite; MySQL errors logged and the connection retried; MariaDB Connector/C 3.4.11 and SQLite 3.54.1. [Details](docs/changes/arkshop-kit-data-and-database.md)
- Gacha resource offset, item stats, store checks on `/buykit` and `/sell`, Discord posts, kit quality and experience amounts. [Details](docs/changes/arkshop-items-and-store.md)
- Sell entries that give items (`Gives`) or run commands (`Commands`), rolled back if they can't complete. [Details](docs/changes/arkshop-sell-rewards.md)

### Permissions 3.0

- Group change notifications for other plugins (the ASA exports, keyed by SteamID); permission callbacks that remove themselves or throw no longer endanger the server; tribe groups check the world. Plugins built for 2.x keep working. `Permissions.lib` in the repository is updated for plugins that want the notifications. [Details](docs/changes/permissions-notifications-and-callbacks.md)

### Permissions 2.2

- Database outages during boot and runtime no longer prevent Permissions from recovering: cached groups are preserved, unsafe writes are refused, and administrators are notified until synchronization succeeds. [Details](docs/changes/permissions-fixes.md)
- `Permissions.Reload` applies `ClusterSyncTime` without a restart; delayed timed-group extensions preserve the activation timestamp. SQLite defaults to full commit durability; faster commits are opt-in. [Testing](TESTING.md#permissions)
- The ASA Permissions fixes, ported: `RemoveGroup` crash, sync failures, SQL escaping, callbacks, timed groups; `UseMysql` backend setting. [Details](docs/changes/permissions-fixes.md)

### Repository

- Plugin set and versions, retired plugins, API lines, C++20 builds for every plugin, ExtendedRcon on the official API. [Details](docs/changes/plugins-and-builds.md)

Both ArkShop and Permissions bundle nlohmann/json 3.12.0 and build with Visual Studio 2026 (v145 toolset).

### Testing

How this fork is tested: the test procedure, the game and API builds, every plugin on the test and live servers with its version, the results for each change, and what is not covered. See [TESTING.md](TESTING.md).

### Building

The projects find the server API by a relative path, so clone the AseApi line for your server **next to** this repository, as a folder named `ARK-Server-API`:

```
<any folder>\ARK-Server-API  git clone https://github.com/bushome/AseApi-Aquatica.git ARK-Server-API
<any folder>\ASE-Plugins     this repository
```

Both AseApi lines carry their `out_lib\ArkApi.lib`, so the API doesn't need building. For a pre-Aquatica server, clone `https://github.com/bushome/AseApi.git` instead. Then build `Permissions\Permissions.sln` (**Ark / x64**) and `ArkShop\ArkShop.sln` (**Release / x64**). The `ARK-Server-API` submodule listed in `.gitmodules` isn't used by these paths.

## AI assistance

The code reviews and the changes in this fork were done with the help of AI models: Claude Opus 5.5 and GPT 6.2 Sol. Every change is tested privately on a separate test server first, then runs on the maintainer's live production cluster, where it gets further review under real player load before and after release. The results and the steps to check them yourself are in [docs/changes](docs/changes/README.md) and [TESTING.md](TESTING.md).

The coding conventions and the review and testing process are documented in [bushome/standards](https://github.com/bushome/standards).

## Credits

These plugins are published upstream by the `ArkServerApi` organization, and many descend from the original ASE plugins by Michidu. This fork builds on their work.
