# Testing

How the ArkShop and Permissions changes in this fork were tested. Updated 17 December 2026. Changes made after ArkShop 3.06 and Permissions 2.1 still need their rebuild and smoke test; see [docs/changes](docs/changes/README.md).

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

## Permissions

Permissions 2.1.

Ported from the ASA fixes. Tested on the Aquatica test server on 1 December 2026, on both backends:

- **MySQL:** boot; `AddGroup`, `AddTimed`, `Add`, `Remove`, `PlayerGroups`; groups kept across a restart.
- **SQLite (fresh file):** admin auto-add; timed-group extension, expiry and delayed activation; tribe groups; restart.

All passed.

### Parity follow-ups (17 December 2026)

The stacked timed-reward bounds, kit capacity guard, MariaDB startup recovery, table-unavailable status and administrator-notice fixes are present in the parity work. Both source editions passed MSVC syntax checks for the outage/status and notification changes, plus the focused simulated sync (10 checks) and admin-notice (9 checks) tests. ASA live recovery was verified; the equivalent ASE functional coverage is still pending.

- Confirm existing/new player login and admin-group preservation, pending timed-group extension, and Reload applying `ClusterSyncTime`.
- Verify timed-reward stacking, overflow refusal, resumed rewards and kit-capacity refusal without point loss.
- Verify cold-start outage recovery and post-recovery RCON writes; then rename an isolated test database while running, check `/groups`, RCON refusal and the red admin notice, restore the database, and check groups and writes again.

## C++20 builds

On 15 December 2026 all ten plugins (AdminsPermissions, ArkAdvert, ArkHomes, ArkShop, CustomChat, ExtendedRcon, Permissions, PersonalOwnership, SafeZone and StructuresLimit) were rebuilt as C++20 and installed together on the Aquatica test server. All ten loaded at boot without errors. SafeZone, which had not been built in this repository before, logged (server time, UTC):

```
12/15/26 09:03 [API][info] Loaded plugin Safe Zone V3.46 ((3.46 local) Create Safe Zones)
```

This was a boot test only: the functional cases above have not yet been rerun on the C++20 builds, and SafeZone has no functional tests yet.

## Not covered

- ArkShop trades between two real players on different maps.
