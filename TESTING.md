# Testing

How the ArkShop and Permissions changes in this fork were tested. Updated 31 December 2026, for ArkShop 4.1 and Permissions 3.0. Each change has its page in [docs/changes](docs/changes/README.md).

Every build runs on a separate ASE test server (Aquatica build) before it goes live, with the same mods and plugins as the live maps, including third-party plugins and a Tip4serv web store. The full environment (game build, API build, every plugin and its version) is in [AseApi-Aquatica's TESTING.md](https://github.com/bushome/AseApi-Aquatica/blob/main/TESTING.md). ArkShop 3.06 and Permissions 2.1 run on all 8 live maps.

## ArkShop

ArkShop 3.06.

35 cases, run on MariaDB first and then on SQLite. **All passed**, between 30 November and 2 December 2026.

| # | Case | Expected and seen |
|---|---|---|
| 1 | Normal boot | No ArkShop errors; MariaDB table created on an empty database |
| 2 | `config.json` missing | Server starts; ArkShop logs that it is not started |
| 3 | Syntax error in `config.json`, then `ArkShop.Reload` | "Failed to reload config"; `/shop` and messages still work on the old config |
| 4 | `ItemsPerPage: 0` | List shows 20 per page, no crash |
| 5 | No `TimedPointsReward` section, player logs in | No crash, no timed points |
| 6 | Database down at boot, then started | Server starts, retries every 60 s, connects within a minute, `/points` works |
| 7, 9 | Oversized amounts on `/buy`, `/buykit`, `/sell` | Refused with AmountTooHigh, no points taken, no freeze |
| 8 | `/buy <item> 1001`, then `/buy <item> 2` | AmountTooHigh; then the purchase works and points and TotalSpent change by twice the price |
| 10 | Not enough points for `/buy`, `/buykit`, `/trade` | NoPoints; balance and TotalSpent unchanged |
| 11–12 | `ChangePoints` below the balance or to the smallest int; `SetPoints` negative | Refused, no crash, balance never negative |
| 13 | Misspelled blueprint | ConfigError, no points taken |
| 14 | Command with an unknown placeholder | ConfigError, no points taken |
| 15 | Kit named `Bob's` | Works on MariaDB (escaping) |
| 16 | Dino purchase that fails (bad blueprint) | RefundError, points and TotalSpent back, no "received points" message |
| 17 | `/trade` by name to an online player | Works |
| 18 | Window trade by Steam ID to an offline player | No crash; the receiver has the points on login |
| 19 | Kit data set to `{bad` in the database | `/buykit` refunds with RefundError; the row is left as it was |
| 20 | `ChangeKitAmount` with the largest int, twice | Count capped, never negative |
| 21 | Store closed, or player unconscious or handcuffed | `/buykit` and `/sell` do nothing, like `/buy` |
| 22 | Discord on, kit named `Bob"s` | Post arrives with the name intact |
| 23 | Gacha with `GachaResources` | Spawns, no crash |
| 24 | Tek Stryder with the radar head (`StryderHead` 3) | Fitted |
| 25 | Tip4serv test purchase (points and a kit command) | Same replies as before |
| 26 | SQLite with a duplicate player row (added by hand) | Removed at boot; backup `ArkShop.db.before-dedupe` written; the original row kept |
| 27 | Buy and trade after the clean-up | Work; one row changes |
| 28–29 | Sell metal for ingots: amount 1 and 2, and not enough metal | Items given, points unchanged; NotEnoughItems with nothing changed |
| 30 | Sell entry with a misspelled reward blueprint | ConfigError, metal kept |
| 31 | Sell a gamma Manticore trophy as a non-admin | Trophy taken, boss win granted |
| 32 | Sell entry command with an unknown placeholder | ConfigError, trophy kept |
| 33 | Kit items with `Quality` 2 and 2.5 | Apprentice and Ascendant, so 2.5 is no longer read as 2 |
| 34 | Experience entry with `Amount` 2.5 | 2.5 XP added |
| 35 | Build warnings | None of C4267, C4101, C4005, C4244 or C4305 from ArkShop's own files |

Window tests (18) used [ArkShopUI](https://github.com/bushome/ArkShopUI).

### ArkShop 4.0

Aquatica test server, 20–21 December 2026, MariaDB, with ArkShopUI loaded (buying, selling and kits through its window; chat commands it handles give no chat reply). Build with version resource 4.0.0.0. **All passed.**

| # | Case | Expected and seen |
|---|---|---|
| 4.1 | Boot | Loads; DLL version 4.0.0.0. The server window shows the version from the deployed `PluginInfo.json`, so that file must be replaced with the DLL |
| 4.2 | Buy an item x2, sell, buy and redeem a kit, timed reward | All work; config sections read in place |
| 4.3 | Gacha with `GachaResources` in the list form (six resources) | Crystal resources in the order written. Extends case 23 |
| 4.4 | `TotalSpent` at 2147483640, then five purchases of 500 | `TotalSpent` 2147483647 and stays there; each purchase charged once (4397 to 3897 for one, checked in the table). Repeated on SQLite: capped at 2147483647 |
| 4.5 | Kit with empty `Items`, `Dinos`, `Commands` | Warning at load; redeem and buy give ConfigError, points unchanged. With ArkShopUI 1.31 the kit is absent from the shop window and the stash; `/kit` skips it |
| 4.6 | Player's count for a kit at 2147483647, `/buykit` | Can't-buy message, points unchanged |
| 4.7 | `StackRewards`, groups at 10 and 20 | +30 per interval. One group at 2147483647: nothing paid, one warning per server run (none after a relog). Back to 20: +30 again |
| 4.8 | Cross-server window trade to an offline player (atomic transfer) | Works as expected. Extends case 18 |

`TimedPointsReward.Enabled` and `Interval` apply to a player from their next login; a reload changes the amounts from the next interval. Not run on 4.0: a startup that fails part-way.

### ArkShop 4.1

Aquatica test server, with ArkShopUI loaded and a relay between this one server and a test database.

| Case | Result |
|---|---|
| Database unreachable at the start, no players (24 December 2026) | Boots, connects by itself once the database answers |
| Database line in the log (31 December 2026) | Names the database, address and table |
| Buying and timed points on MariaDB | Work, balances right |
| Relay silent for two minutes with a player online | `DatabaseUnavailable` message, no freeze noticed, no flood of log lines |
| Relay up again | Log: the database answers again after 120 seconds. Buying and timed points work without a reload |
| Shop window trade to a player without a shop row | Refused, nothing moves |
| SQLite: buying and timed points | Work |

Not run in game on 4.1: joining while the database is down at the start, unloading during an outage, `/kit` and `/sell`.

## Permissions

Permissions 2.1.

Ported from the ASA fixes. Tested on the Aquatica test server on 1 December 2026, on both backends:

- **MySQL:** boot; `AddGroup`, `AddTimed`, `Add`, `Remove`, `PlayerGroups`; groups kept across a restart.
- **SQLite (fresh file):** admin auto-add; timed-group extension, expiry and delayed activation; tribe groups; restart.

All passed.

### Parity follow-ups (17 December 2026)

The stacked timed-reward bounds, kit capacity guard, MariaDB startup recovery, table-unavailable status and administrator-notice fixes are present in the parity work. Both source editions passed MSVC syntax checks for the outage/status and notification changes, plus the focused simulated sync (10 checks) and admin-notice (9 checks) tests. ASA live recovery was verified; ASE results follow below.

- Confirm existing/new player login and admin-group preservation. The ASA-style `Permissions.Reload` command was ported and tested below.
- Verify timed-reward stacking, overflow refusal, resumed rewards and kit-capacity refusal without point loss.
- Remaining group-management checks. SQLite regression and shutdown during an outage passed below; Permissions is marked `PreventUnloading`.

### Aquatica MariaDB field checks (18 December 2026)

| Case | Result |
|---|---|
| Normal operation | PASS: `RecoveryTest` added, listed and removed through RCON. |
| MariaDB stopped while the server was running | PASS: red administrator notice and `/groups` outage warning; group creation succeeded after MariaDB restarted without an ARK restart. Write refusal during the outage was not independently confirmed. |
| MariaDB unavailable at server boot | PASS for Permissions after disabling suspected third-party plugins which had blocked boot; red notice and `/groups` warning on login. The first client login crashed, but the server stayed running and the second login succeeded; cause not established. |
| Cold-start recovery | PASS: after MariaDB restarted, `/groups` returned `Default, Admins` and the existing `RecoveryTest` group was successfully removed via RCON, with no ARK restart. |
| Isolated `permissions_test` database renamed while running, first build | FAIL: no administrator notice or console error, and `/groups` returned blank. Original database name restored. ASE's bundled MySQL wrapper returns a failed query result rather than throwing, unlike ASA's wrapper. The sync was incorrectly treating failed SELECTs as empty successful snapshots. Fixed by explicitly validating SELECT results and retaining each failed read's previous snapshot. |
| Isolated database renamed, corrected build | PASS: red administrator notice, `/groups` warning with cached groups retained, and RCON `Permissions.AddGroup RecoveryTest` refused with `MySql::InitTribes: MariaDB 1146: Table 'permissions_test.tribepermissions' doesn't exist`. After restoring the database name, `/groups` worked without a warning and RCON returned `Successfully added group`, without restarting ARK. This was a database-wide table-availability test, not a single-table rename. |
| Pending player timed-group extension | PASS: `Permissions.AddTimed <SteamID> RecoveryTest 1 1` twice. The database row was created; the second command left the activation timestamp unchanged and extended expiry by 7,200 seconds. |
| Valid configuration reload | PASS: changed `ClusterSyncTime` to 20, ran `Permissions.Reload` (`Reloaded config`), then renamed the isolated test database. The administrator confirmed the outage detection timing matched the changed interval. Console reported `MySql::InitGroups: MariaDB 1146` at 00:11 on 19 December (server log time). |
| Invalid configuration reload | PASS for rejection: `ClusterSyncTime` set to `"invalid"`; RCON replied `Failed to reload config, kept the current settings (see the Permissions log)`. The previous interval is retained by the implementation; its timing was not independently remeasured after this rejection. |
| Shutdown during MariaDB service outage | PASS: Discord RCON was unavailable while the database service was stopped, so the administrator closed the server window manually. World save was observed before closure, and the server exited normally without forced termination. Individual Permissions worker teardown was not independently traced. |

### Aquatica SQLite regression (19 December 2026)

The administrator completed the requested checks with `UseMysql: false`: server boot, administrator login and `/groups`, group creation, server restart and group persistence. No abnormalities were reported. PASS.

### Permissions 2.2 release build (19 December 2026)

The rebuilt native DLL reports FileVersion `2.2.0.0` and ProductVersion `2.2`, matching the packaged manifest. The release archive includes the DLL, matching PDB, default config and notes, and the freshly built developer import library in a separate folder. The ZIP was checked against the build outputs and tested for archive integrity. The version-stamped rebuild was checked for its version metadata only; the functional results above come from the runtime-identical build before it, and the maintainer did not require them to be repeated.

### Permissions 3.0 (20–21 December 2026)

Aquatica test server, MariaDB, with the test plugin in [`Permissions/tests/PermissionsProbe`](Permissions/tests/PermissionsProbe/README.md). **All passed.**

| Case | Result |
|---|---|
| `Permissions.Add` / `Remove <SteamID> ProbeTest` | `groups updated` and `detailed ... added=true`, then `added=false` |
| `AddTimed` / `RemoveTimed` | `timed=true`, added then removed. `AddTimed` while the player was still permanently in the group was refused ("already permanently in this group"), as before |
| `AddTribe` / `RemoveTribe <TribeId> ProbeTest` | `steam_id=0 tribe_id=<id> ... tribe_group=true`, added then removed |
| `Permissions.Add <SteamID> NoSuchGroup` | "Group does not exist"; `groups updated` only, no detailed line |
| Callback that removes itself during a lookup | Ran once; the next callback still ran; its group listed in both lookups; no crash |
| Callback that throws | One warning ending "(further errors from it are not logged)"; normal groups returned; no crash |
| Probe unloaded, then a group change | Clean unload; no probe lines |
| Exported group lookup, player online in a tribe | `Default, Admins, TribeSize:1, TribeOnline:1` |

PlayerStatPerks kept applying perks from the groups. `Permissions.PlayerGroups` (RCON and console) lists stored groups only, unchanged from 2.2.

## C++20 builds

On 15 December 2026 all ten plugins (AdminsPermissions, ArkAdvert, ArkHomes, ArkShop, CustomChat, ExtendedRcon, Permissions, PersonalOwnership, SafeZone and StructuresLimit) were rebuilt as C++20 and installed together on the Aquatica test server. All ten loaded at boot without errors. SafeZone, which had not been built in this repository before, logged (server time, UTC):

```
12/15/26 09:03 [API][info] Loaded plugin Safe Zone V3.46 ((3.46 local) Create Safe Zones)
```

This was a boot test only: the functional cases above have not yet been rerun on the C++20 builds, and SafeZone has no functional tests yet.

## Not covered

- ArkShop trades between two real players on different maps.
