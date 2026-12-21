# Permissions: group change notifications and safe callbacks

**Plugin:** Permissions (ASE) · **Category:** addition and bug fixes · **Since:** 3.0

## Problem

- Other plugins had no way to learn that a player's or tribe's groups had changed, except by checking again later. ASA Permissions has exported notifications for this; ASE didn't.
- Permission callbacks (other plugins adding their own groups) were called straight from the live list. A callback that removed itself or another one during a lookup could leave the loop reading freed memory, and an exception from a callback reached the game's call stack and could end the server.
- The tribe default groups (`TribeSize:<n>`, `TribeOnline:<n>`) used the game world without checking it existed, so a lookup early in boot or during shutdown could crash.

## Change

- Four exports, as in ASA Permissions but keyed by SteamID:
  - `SubscribePermissionGroupUpdatedCallback(name, callback(steam_id, tribe_id))` and `UnSubscribePermissionGroupUpdatedCallback(name)`
  - `SubscribePermissionGroupUpdatedDetailedCallback(name, callback(steam_id, tribe_id, group, added, timed, tribe_group))` and its unsubscribe

  They are called on the game thread after a group change made through Permissions: chat and console commands, RCON, or another plugin. `steam_id` is 0 for a tribe change and `tribe_id` is 0 for a player change. The detailed callback is only sent when the change succeeded. Changes made on another thread are queued and delivered from the sync timer.
- Callbacks and subscribers are called from a copy of the list, only on the game thread, and each is checked again before it's called, so one removed during the loop is skipped. An exception from one is caught and logged once per name: `Permissions subscriber '<name>' threw: ... (further errors from it are not logged)`.
- Group lookups that need game objects (tribe groups, tribe default groups, callback groups) only run on the game thread with a world; otherwise the lookup returns the stored groups. The tribe default groups check the world.
- Removing a callback or subscription after Permissions has stopped does nothing, so plugins unloading after it don't fail.

## Compatibility

Only exports are added. Plugins built against 2.x keep working without a rebuild; plugins that use the new functions need 3.0. Subscribe and unsubscribe from the game thread (for example in `Plugin_Init` and `Plugin_Unload`). The RCON and console `Permissions.PlayerGroups` command still lists the stored groups only.

### For plugin developers

The repository's `Permissions.lib` is updated to 3.0 in both places plugins link it from: `Permissions/out_lib` (AdminsPermissions, SafeZone) and `Permissions/Permissions/Public` (ArkShop). To use the notifications, include `Permissions/Permissions/Public/ArkPermissions.h`, link that lib, and require Permissions 3.0 on the server. A plugin that subscribes should unsubscribe in `Plugin_Unload`:

```cpp
// Plugin_Init
Permissions::SubscribePermissionGroupUpdatedCallback(L"MyPlugin",
    [](uint64 steam_id, int tribe_id) { /* refresh cached groups */ });

// Plugin_Unload
Permissions::UnSubscribePermissionGroupUpdatedCallback(L"MyPlugin");
```

## How to verify it yourself

Use the test plugin in [`Permissions/tests/PermissionsProbe`](../../Permissions/tests/PermissionsProbe/README.md). It logs every notification and can register callbacks that remove themselves or throw. Its README has the full table; in short:

1. `Permissions.Add <SteamID> ProbeTest`: a `groups updated` line and a `detailed ... added=true` line. Remove, timed and tribe variants give the matching flags.
2. `Permissions.Add <SteamID> NoSuchGroup`: `groups updated` only, no detailed line.
3. `PermissionsProbe selfremove <SteamID>`: no crash, and the callback after the self-removing one still runs. Before 3.0: the loop kept reading the list it had just changed.
4. `PermissionsProbe throw <SteamID>`: no crash, one warning, normal groups returned. Before 3.0: the exception isn't caught.

## Testing

Every row of the probe's table passed on the Aquatica test server on 20–21 December 2026, on MariaDB: player add, remove, timed add and timed remove; tribe add and remove (`steam_id=0`, `tribe_group=true`); the failed add with no detailed line; the self-removing callback (ran once, the next callback still ran, its group in both lookups); the throwing callback (one warning, normal groups); a clean probe unload. The exported lookup listed `TribeSize:1` and `TribeOnline:1` with the player online in a tribe. PlayerStatPerks kept reading groups through the new build. See [TESTING.md](../../TESTING.md#permissions-30).
