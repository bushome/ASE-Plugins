# ArkShop: crash protection, startup and reload

**Plugin:** ArkShop (ASE) · **Category:** bug fixes · **Since:** 3.06, startup rework after 3.06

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
- After 3.06, startup runs from `Plugin_Init` and is rolled back if it fails part-way: everything already registered is removed and the plugin doesn't load, with the reason in the log. Before the shop starts, SQLite player records are checked: identical duplicate rows are removed after a backup copy of the database is written next to it (`.before-dedupe`), and conflicting duplicates stop the plugin with the backup path in the log.
- Export ordinals are pinned in `ArkShop.def` to the order of the official release (1–18), with `RefundPoints` at 19, `ArkShop_TransferPoints` at 20 and `Plugin_Init` at 21.

## Testing

3.06: covered by the 35 in-game cases, including reload with a syntax error, boot with a missing config and the SQLite duplicate-row clean-up with its backup. The startup rework after 3.06 still needs its rebuild and smoke test on the test server. See [TESTING.md](../../TESTING.md#arkshop).
