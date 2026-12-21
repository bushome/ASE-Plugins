# PermissionsProbe (ASE) - test servers only

Checks the Permissions 3.0 additions: it subscribes to both group change notifications and logs every one it
receives, and it can register permission callbacks that remove themselves or throw.

Build Permissions first (its build output provides the 3.0 `Permissions.lib`), then `PermissionsProbe.sln`
(Ark | x64) from this folder. Copy `out\PermissionsProbe\` to `ArkApi\Plugins\` on a test server; it needs
Permissions 3.0 loaded.

Log lines start with `PermissionsProbe:`. The `selfremove` and `throw` tests remove their callbacks again when they finish. RCON:

```
PermissionsProbe selfremove <SteamID>   a callback that removes itself during a group lookup, then one after it
PermissionsProbe throw <SteamID>        a callback that throws during a group lookup
PermissionsProbe clear <SteamID>        remove any probe callbacks left over and show the groups again
```

## Checks

Use a test player's SteamID and a test tribe id. Create the test group first with `Permissions.AddGroup ProbeTest`.

| Steps | Expected |
|---|---|
| Load the probe | `subscribed to group change notifications` |
| `Permissions.Add <SteamID> ProbeTest` | `groups updated steam_id=<id> tribe_id=0` and `detailed ... group=ProbeTest added=true timed=false tribe_group=false` |
| `Permissions.Remove <SteamID> ProbeTest` | the same with `added=false` |
| `Permissions.AddTimed <SteamID> ProbeTest 1 0`, then `Permissions.RemoveTimed <SteamID> ProbeTest` | `timed=true`, added then removed |
| `Permissions.AddTribe <TribeId> ProbeTest`, then `Permissions.RemoveTribe <TribeId> ProbeTest` | `steam_id=0 tribe_id=<tribe>` and `tribe_group=true` |
| `Permissions.Add <SteamID> NoSuchGroup` | `groups updated` only, no `detailed` line (the change failed) |
| `PermissionsProbe selfremove <SteamID>` | no crash; the self-removing callback runs once, the one after it runs, and the reply lists `ProbeGroup` in both lookups |
| `PermissionsProbe throw <SteamID>` | no crash; the Permissions log has `Permissions subscriber 'PermissionsProbe.Throw' threw: ...` and the player's normal groups are still listed |
| `plugins.unload PermissionsProbe` | unload clean, no more probe log lines on group changes |

Remove the probe when you're done.
