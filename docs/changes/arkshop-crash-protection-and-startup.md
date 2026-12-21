# ArkShop: crash protection, startup and reload

**Plugin:** ArkShop (ASE) · **Category:** bug fixes · **Since:** 3.06, startup rework in 4.0

## Problems

- The API calls plugin callbacks without a `try`/`catch`, so an exception in any ArkShop command, hook or timer ended the server.
- The login hook modified the config and threw on every login when the timed reward section was missing.
- `ItemsPerPage` below 1 divided by zero.
- A missing or broken `config.json` threw out of the DLL's load routine; `ArkShop.Reload` with a syntax error left a half-loaded config.

## Change

- Every chat, console and RCON command runs through a guard that logs an exception instead of letting it end the server. The spawn hook and timed reward callbacks catch their own errors, so one failed reward doesn't stop the others.
- The login hook reads the timed reward settings without changing the config and always calls the original game function; a non-positive interval is logged and skipped.
- `/shop`, `/shopfind` and `/shopsell` read `Price`, `Type` and `Level` with defaults; `ItemsPerPage` below 1 falls back to 20.
- `ArkShop.Reload` parses into a copy and swaps it in only on success.
- In 4.0, startup runs from `Plugin_Init` and is rolled back if it fails part-way: everything already registered is removed and the plugin doesn't load, with the reason in the log. Before the shop starts, SQLite player records are checked: identical duplicate rows are removed after a backup copy of the database is written next to it (`.before-dedupe`), and conflicting duplicates stop the plugin with the backup path in the log.
- Export ordinals are pinned in `ArkShop.def` to the order of the official release (1–18), with `RefundPoints` at 19, `ArkShop_TransferPoints` at 20 and `Plugin_Init` at 21.

## How to verify it yourself

Run on a test server, never live, with a copy of your database or a fresh one. Our runs used the ASE dedicated server, Aquatica build (`version.txt` 358.24); the steps hold on any build where the functions involved are unchanged. The case numbers refer to the table in [TESTING.md](../../TESTING.md#arkshop), which lists what each case should show.

- Rename `ArkShop/config.json` and start: the server starts (case 2). Official 3.05: the plugin throws while loading.
- Add a syntax error and run `ArkShop.Reload`: the old config keeps working (case 3).
- `ItemsPerPage: 0`: the list shows 20 per page (case 4).
- Remove the `TimedPointsReward` section and log in: no crash (case 5).
- SQLite with a duplicate player row added by hand: removed at startup, with a `.before-dedupe` backup next to the database (case 26).
- `dumpbin /exports ArkShop.dll`: 1–18 in the official order, then `RefundPoints` 19, `ArkShop_TransferPoints` 20, `Plugin_Init` 21.

## Testing

3.06: covered by the 35 in-game cases, including reload with a syntax error, boot with a missing config and the SQLite duplicate-row clean-up with its backup. 4.0: the reworked startup booted and reloaded normally throughout the 4.0 test pass on 20–21 December 2026, on MariaDB and SQLite. A startup that fails part-way was not re-run on 4.0. See [TESTING.md](../../TESTING.md#arkshop).
