# ArkShop: kit data and database handling

**Plugin:** ArkShop (ASE) · **Category:** bug fixes · **Since:** 3.06

## Problems

- Kit data that couldn't be read (a database error, no row, bad JSON) was treated as "no kits", and every kit was saved back at its default amount, giving used kits back.
- The bundled MySQL wrapper returned empty results silently on failure; with the database down at boot, queries ran on a null connection.
- A kit name with an apostrophe broke the MySQL update; the spawn hook logged a duplicate key on every spawn.

## Change

- Unreadable kit data stops the kit operation instead of being saved over. The shop UI's kit setup only writes when a kit was added.
- Every MySQL query logs its error code and message when it fails. With the database down at boot, the plugin retries opening it at most once a minute with a 5-second timeout and creates the table once connected.
- Kit JSON is escaped; new players are inserted with `INSERT IGNORE`.
- MariaDB Connector/C 3.4.11, SQLite 3.54.1.

## How to verify it yourself

Run on a test server, never live, with a copy of your database or a fresh one. Our runs used the ASE dedicated server, Aquatica build (`version.txt` 358.24); the steps hold on any build where the functions involved are unchanged. The case numbers refer to the table in [TESTING.md](../../TESTING.md#arkshop), which lists what each case should show.

- Stop the database server, start the game server, then start the database: ArkShop retries once a minute and connects (case 6).
- Set a player's kit data to `{bad` in the database, then `/buykit`: refunded, and the row is left as it was (case 19).
- A kit named `Bob's` on MariaDB (case 15).

## Testing

Covered by the 35 in-game cases, including the database down at boot and a corrupt kit row. See [TESTING.md](../../TESTING.md#arkshop).
