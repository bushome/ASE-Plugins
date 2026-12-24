# ArkShop: kit data and database handling

**Plugin:** ArkShop (ASE) · **Category:** bug fixes · **Since:** 3.06

## Problems

- Kit data that couldn't be read (a database error, no row, bad JSON) was treated as "no kits", and every kit was saved back at its default amount, giving used kits back.
- The bundled MySQL wrapper returned empty results silently on failure; with the database down at boot, queries ran on a null connection.
- A kit name with an apostrophe broke the MySQL update; the spawn hook logged a duplicate key on every spawn.
- On SQLite, every spawn added another row for the same player ([upstream issue #1](https://github.com/ArkServerApi/ASE-Plugins/issues/1)). The spawn hook adds the player without checking whether they already exist, and the SQLite `Players` table had no unique key on `SteamId`. MySQL's table already had one, which is why the same call logged duplicate keys there instead.

## Change

- Unreadable kit data stops the kit operation instead of being saved over. The shop UI's kit setup only writes when a kit was added.
- Every MySQL query logs its error code and message when it fails. With the database down at boot, the plugin keeps trying and creates the table once connected ([4.1](arkshop-database-outages.md) does this without holding up the map).
- Kit JSON is escaped; new players are inserted with `INSERT IGNORE`.
- SQLite: at startup, duplicate rows for the same player are removed and a unique index on `SteamId` is added; new players are inserted with `INSERT OR IGNORE`, so repeat calls do nothing. Before anything is removed, the database is backed up to `ArkShop.db.before-dedupe` (with a number added if that file exists), and the row with the lowest `Id` is kept. If a player's duplicate rows differ in kits, points or `TotalSpent`, nothing is removed: ArkShop stops at startup with an error naming the backup, so the rows can be reconciled by hand.
- The log says at startup which database is in use: the MySQL/MariaDB host, database and table, or the SQLite file. The password is never logged. Before, a shop left on SQLite because `UseMysql` was off looked the same as one connected to MariaDB.
- A failed connection is logged with the server's reason, such as a wrong password or no access to the database.
- A players table made by ArkShop for ASA is reported as unusable. Both games use the table name `ArkShopPlayers` but different player IDs, so each needs its own database or another `MysqlPlayersTable`.
- MariaDB Connector/C 3.4.11, SQLite 3.54.1.

## How to verify it yourself

Run on a test server, never live, with a copy of your database or a fresh one. Our runs used the ASE dedicated server, Aquatica build (`version.txt` 358.24); the steps hold on any build where the functions involved are unchanged. The case numbers refer to the table in [TESTING.md](../../TESTING.md#arkshop), which lists what each case should show.

- Stop the database server, start the game server, then start the database: ArkShop connects by itself (case 6).
- Set a player's kit data to `{bad` in the database, then `/buykit`: refunded, and the row is left as it was (case 19).
- A kit named `Bob's` on MariaDB (case 15).
- On SQLite, stop the server, add a second, identical row for a player, and start it: the duplicate is removed, the backup is written, and the original row is kept (case 26). Give the copy different points instead and ArkShop refuses to start until the rows are reconciled.

## Testing

Covered by the 35 in-game cases, including the database down at boot and a corrupt kit row. See [TESTING.md](../../TESTING.md#arkshop).

The startup messages were checked on 23 December 2026 with the plugin's database code compiled on Linux against MariaDB 10.11: an empty and an existing database, a missing database, a user without the right to create tables, a wrong password, no server, an empty database name, and a table made by the other game's ArkShop. On an ASE server the message for a working MariaDB database was seen the same day; the failure messages have not been run in game.
