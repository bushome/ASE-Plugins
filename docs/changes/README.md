# Changes in this fork

Each change made in this fork has a page here: the problem, what changed, what it means for server owners, and how it was tested. The repository [README](../../README.md) lists them in short; [TESTING.md](../../TESTING.md) has the test environment and the full results.

"Since" marks the release a change first shipped in: ArkShop 3.06 or 4.0, Permissions 2.1, 2.2 or 3.0. This fork's version numbers stay above upstream's, so a fork release never shares a number with an upstream one.

New changes get a page here when they are added.

## ArkShop

- [Amounts, points and trades](arkshop-points-and-trades.md)
- [Crash protection, startup and reload](arkshop-crash-protection-and-startup.md)
- [Kit data and database handling](arkshop-kit-data-and-database.md)
- [Gacha, item stats and store checks](arkshop-items-and-store.md)
- [Sell entries that give items or run commands](arkshop-sell-rewards.md)
- [Config reads, Gacha resources, kits and timed rewards](arkshop-config-and-kits.md) (4.0)

## Permissions

- [Permissions (ASE)](permissions-fixes.md)
- [Group change notifications and safe callbacks](permissions-notifications-and-callbacks.md) (3.0)

## Repository

- [Plugin set, API lines and builds](plugins-and-builds.md)
- [C++ and resource ownership review of the smaller plugins](smaller-plugins-review.md)
