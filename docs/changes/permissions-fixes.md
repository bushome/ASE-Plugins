# Permissions (ASE)

**Plugin:** Permissions (ASE) · **Category:** bug fixes · **Since:** 2.1, config and sync changes after 2.1

Ported from the [ASA Permissions fixes](https://github.com/bushome/ASA-Plugins/blob/master/docs/changes/README.md#permissions), which have the full write-ups:

- `Permissions.RemoveGroup` no longer crashes the server on SQLite.
- A failed sync keeps everyone's groups; syncs don't stall permission checks; at most one sync runs; the sync has its own MySQL connection. After 2.1, a failed sync is retried on the next timer tick.
- SQL values are escaped; group names can't contain `,` or `;`; permission callbacks and `/groups` fixed.
- Extending an active timed group adds only the active time; admin auto-add notifies subscribed plugins; cheaper SQLite commits with WAL.
- No hang at boot from the worker thread.

After 2.1:

- The backend is chosen with `"UseMysql": true` or `false`. Older configs with `"Database": "mysql"` or `"sqlite"` still work; startup fails with a clear error if both settings are present and disagree.
- Startup needs a readable, valid `config.json`; if it can't be read, the reason is logged and Permissions doesn't load. This is deliberate: on defaults, Permissions would open a fresh local SQLite database, so players on that map would lose their groups and any group changes would be written where the rest of the cluster never sees them.

Libraries: MariaDB Connector/C 3.4.11, SQLite 3.54.1, SQLiteCpp. Database notes, including the TLS requirement for MySQL 8 and MariaDB 11.4 and later, are in `Permissions/Configs/notes.txt`.

## How to verify it yourself

Run on a test server. The steps are the same as for the ASA Permissions; see [the ASA pages](https://github.com/bushome/ASA-Plugins/blob/master/docs/changes/README.md#permissions), using SteamIDs in place of EOS IDs. In short:

- On SQLite: `Permissions.AddGroup ZTest`, then `Permissions.RemoveGroup ZTest`. Official: crash. Fork: removed.
- `Permissions.AddGroup O'Test` on MySQL works.
- Rename `Permissions/config.json` and start: Permissions logs the error and doesn't load.
- Set both `"UseMysql"` and an old `"Database"` setting that disagree: startup fails with an error naming both.

## Testing

On the Aquatica test server, on both backends: MySQL boot, `AddGroup`, `AddTimed`, `Add`, `Remove`, `PlayerGroups`, groups kept across a restart; SQLite (fresh file) admin auto-add, timed-group extension, expiry and delayed activation, tribe groups, restart. All passed on 2.1. The changes after 2.1 still need their rebuild and smoke test on the test server. See [TESTING.md](../../TESTING.md#permissions).
