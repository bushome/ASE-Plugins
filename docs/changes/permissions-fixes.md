# Permissions (ASE)

**Plugin:** Permissions (ASE) · **Category:** bug fixes and reliability · **Versions:** 2.1–2.2 (3.0 additions: [notifications and callbacks](permissions-notifications-and-callbacks.md))

Ported from the [ASA Permissions fixes](https://github.com/bushome/ASA-Plugins/blob/master/docs/changes/README.md#permissions), which have the full write-ups:

- `Permissions.RemoveGroup` no longer crashes the server on SQLite.
- A failed sync keeps everyone's groups; syncs don't stall permission checks; at most one sync runs; the sync has its own MySQL connection. After 2.1, a failed sync is retried on the next timer tick.
- SQL values are escaped; group names can't contain `,` or `;`; permission callbacks and `/groups` fixed.
- Extending an active timed group adds only the active time; admin auto-add notifies subscribed plugins; cheaper SQLite commits with WAL.
- No hang at boot from the worker thread.

## Permissions 2.2

- The backend is chosen with `"UseMysql": true` or `false`. Older configs with `"Database": "mysql"` or `"sqlite"` still work; startup fails with a clear error if both settings are present and disagree.
- Startup needs a readable, valid `config.json`; if it can't be read, the reason is logged and Permissions doesn't load. This is deliberate: on defaults, Permissions would open a fresh local SQLite database, so players on that map would lose their groups and any group changes would be written where the rest of the cluster never sees them.
- RAII ownership for the sync worker, hooks, registrations and MariaDB resources. A new player is added by the sync worker rather than blocking the login path. Existing administrator group assignments are preserved during synchronization.
- MariaDB startup and runtime failures are reported without crashing Permissions. The sync worker retries and clears the outage only after all required tables are successfully synchronized. Failed SELECT results do not overwrite the corresponding cache with an empty snapshot. Administrators see a red message, `/groups` reports the outage alongside cached groups, and mutation commands refuse unsafe writes.
- `Permissions.Reload` (RCON and admin console) applies `ClusterSyncTime` (minimum 20 seconds); bad config reloads preserve the previous setting. Changes to the backend, connection or table names require a restart.
- Extending a delayed timed group retains its activation timestamp and adds the full requested value to its expiration. SQLite defaults to `synchronous=FULL`; `SqliteFastCommits` opts into lower durability when WAL is active.
- C++20 build and DLL version metadata derived from `PluginInfo.json`. The minimum plugin-facing API version remains 3.55.

Libraries: MariaDB Connector/C 3.4.11, SQLite 3.54.1, SQLiteCpp. Database notes, including the TLS requirement for MySQL 8 and MariaDB 11.4 and later, are in `Permissions/Configs/notes.txt`.

## How to verify it yourself

Run on a test server. The steps are the same as for the ASA Permissions; see [the ASA pages](https://github.com/bushome/ASA-Plugins/blob/master/docs/changes/README.md#permissions), using SteamIDs in place of EOS IDs. In short:

- On SQLite: `Permissions.AddGroup ZTest`, then `Permissions.RemoveGroup ZTest`. Official: crash. Fork: removed.
- `Permissions.AddGroup O'Test` on MySQL works.
- Rename `Permissions/config.json` and start: Permissions logs the error and doesn't load.
- Set both `"UseMysql"` and an old `"Database"` setting that disagree: startup fails with an error naming both.

## Testing

On the Aquatica test server, on both backends: MySQL boot, `AddGroup`, `AddTimed`, `Add`, `Remove`, `PlayerGroups`, groups kept across a restart; SQLite (fresh file) admin auto-add, timed-group extension, expiry and delayed activation, tribe groups, restart. All passed on 2.1.

The 2.2 source changes were verified on Aquatica on 18–19 December 2026: MariaDB unavailable at startup and during runtime, isolated database loss and restoration (including the ASE-specific failed-query correction), cached group preservation, refused writes, automatic recovery, delayed timed-group extension, valid and invalid reload, SQLite group persistence, and normal server shutdown during an outage. The first client login during the cold-start test crashed, then the second succeeded; its cause was not determined. The version-stamped DLL and release archive were checked for their version metadata; the functional results come from the runtime-identical build before it, and the maintainer did not require them to be repeated. Pre-Aquatica and official API runtime verification of this particular release is not claimed. See [TESTING.md](../../TESTING.md#permissions).
