# ArkShop: config reads, Gacha resources, kits and timed rewards

**Plugin:** ArkShop (ASE) · **Category:** bug fixes and additions · **Since:** 4.0

## Problem

- Config sections were read with `config["General"]` and similar. On a section missing from `config.json`, that inserted an empty value, and reading a setting from it then threw. `/sell`, `/shopsell` and every timed points reward also copied the whole `SellItems` or `General` section on each use.
- `GachaResources` could only be written as an object (`{"<blueprint>": quantity}`). JSON objects have no order, so the Gacha's resource slots were filled in alphabetical order of the blueprint paths, not the order the owner wrote them.
- `TotalSpent` could pass the largest value an int can hold. On MySQL the statement updating it then failed with an out-of-range error.
- A kit with no `Items`, `Dinos` or `Commands` could be bought (points taken, nothing given) and redeemed (nothing given), and it was listed like any other kit.
- Buying a kit when the player's count for it was already at the largest int value took the points and then failed to add the kit.
- With `StackRewards` on, group amounts were added without a limit, so large values could overflow the timed reward.

## Change

- Config sections are read in place with `ConfigSection`: a missing or malformed section counts as empty, so its settings use their defaults. Nothing is inserted into the loaded config, and nothing is copied per call.
- `GachaResources` also takes a list, `[{"Blueprint": "...", "Quantity": 60}, ...]`, which fills the Gacha's slots in the order written: slot 1 is its very rare or rare resource, then the uncommon ones, then the common ones. The object form still works and keeps its alphabetical order. The shipped `config.json` and `Commented.json` use the list form.
- `TotalSpent` stays between 0 and the largest int on both backends. A purchase that would pass it still goes through; the total stops at the maximum.
- A kit that gives nothing is reported once when the config loads (`Kit '<name>' has nothing to give ...`). Buying or redeeming it is refused with ConfigError before any points are taken, and it is left out of the `/kit` list. [ArkShopUI](https://github.com/bushome/ArkShopUI) 1.31 also leaves it out of the shop window and the kit stash.
- `/buykit` checks that the player's kit count has room before charging. If it doesn't, the player gets the can't-buy message and keeps their points.
- Stacked timed rewards are added in 64-bit and checked. If the total is out of range, no points are given and a warning is logged once per server run: `TimedPointsReward: stacked group amounts are out of range; no timed points are given until the config is fixed`.

## Compatibility

No config changes are needed. Existing `GachaResources` objects keep working. Upstream ArkShop 3.06 added its own overflow guards for the same areas; this fork's checks happen before any points are taken.

`TimedPointsReward.Enabled` and `Interval` take effect for a player when they log in; a reload changes the amounts paid from the next interval, as before.

## How to verify it yourself

On a test server, with a test player:

1. **Gacha order:** give a Gacha entry the list form with six resources, buy it, and open a crystal. The resources come in the order written.
2. **TotalSpent:** set the player's `TotalSpent` to `2147483640` in the ArkShop table, buy something costing 8 points or more, and check it reads `2147483647`. Before: on MySQL the `TotalSpent` update fails once the total passes the maximum.
3. **Empty kit:** add a kit with empty `Items`, `Dinos` and `Commands` and reload. The log warns; `/kit` and `/buykit` for it give ConfigError and leave points unchanged; it isn't listed. Before: `/buykit` takes the points for a kit that gives nothing.
4. **Kit count:** set the player's count for a kit to `2147483647` in the `Kits` column and `/buykit` it. Refused, points unchanged.
5. **Stacked rewards:** with `StackRewards` on and the player in two groups at 10 and 20, an interval pays 30. Set one to `2147483647` and reload: nothing is paid and one warning is logged. Set it back and reload: 30 again.

## Testing

All five passed on the Aquatica test server on 20–21 December 2026, on MariaDB, with ArkShopUI loaded; the `TotalSpent` cap also on SQLite. The empty-kit listing change was rechecked with ArkShopUI 1.31: the kit was absent from the shop window and the stash. See [TESTING.md](../../TESTING.md#arkshop-40).
