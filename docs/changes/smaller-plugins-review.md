# C++ and resource ownership review of the smaller plugins

**Category:** bug fixes, build · **Affects:** AdminsPermissions 1.6, ArkHomes 1.4, CustomChat 1.5, ExtendedRcon 2.9, PersonalOwnership 1.3, SafeZone 3.47, StructuresLimit 2.7

ArkShop and Permissions went through the same review earlier. ArkAdvert was reviewed with these and then retired: the server's own message of the day and an RCON scheduler cover what it did.

## Problem

- **All of them** were still set to C++17, which the current AseApi headers no longer support.
- **ExtendedRcon:** several commands used the game world, a player's character or a player's cheat manager without checking that it exists. Used while the map was loading, or on a player without a character, they could crash the server. Dino IDs above 2147483647 were refused, although IDs go up to 4294967295.
- **SafeZone:** an error inside one of its 16 hooks, for example from a wrong value in `config.json`, ended the server. It kept the shield's class across map changes, used the world and game mode without checking them, and `SZCreateZone` emptied `config.json` before writing it, so a failure lost the file.
- **StructuresLimit, ArkHomes:** an error inside a hook ended the server.
- **StructuresLimit** also counted every structure again every `CheckInterval` seconds (30 by default), going through every actor of the map in one tick.
- **AdminsPermissions:** if giving a player the temporary admin rights failed half way, the admin flag stayed on.
- **ArkHomes** closed its database, and **StructuresLimit** and **SafeZone** freed game memory, while Windows was already removing the DLL.

## Change

- C++20 for every plugin, with whole-program optimization off.
- Hooks, commands and timers are held by the guard classes in [`Common/PluginGuards.h`](../../Common/PluginGuards.h), the same file Permissions uses. A start that fails half way takes back what it had registered, and unloading releases everything in a fixed order.
- Nothing a plugin does inside a hook can end the server any more. The error is logged and the game's own rules apply for that call.
- The missing checks are in place, and commands answer with the reason, such as `The server is still starting`.
- **ExtendedRcon:** the full range of dino IDs works. `DinoColor` accepts color regions 0 to 5 only.
- **StructuresLimit:** the regular check corrects the counts in small steps of about half a millisecond per tick, and the counts stay usable meanwhile. A new map is still counted at once, before anyone can build. After a tribe change the check starts at the next second.
- **SafeZone:** with an unusable `config.json` it now starts without zones instead of not starting, so `SZReloadConfig` can load the corrected file. `SZCreateZone` writes a new file and then swaps it in. `SZGiveItems` works the same from the console and RCON.
- Unused Atlas code and tracked build output are removed.

## Compatibility

Settings, commands and messages are unchanged. SafeZone's exported classes keep their layout.

## Testing

On 24 December 2026, on Linux:

- All 15 source files, ArkAdvert's included, were checked against the real AseApi headers with Clang. The only message left is about `std::atomic<std::shared_ptr>`, which Clang's library doesn't have and Visual Studio's does.
- CustomChat's source was run with a stand-in for the API: start, reload with added, changed and removed commands, an invalid config, a registration that fails half way, unload, and a failed start. 9 of 9 checks passed.
- StructuresLimit's counting was compared with a full recount over 120,000 random events (placed, destroyed, changed hands, gone without notice), with the check running in steps in between.
- The dino ID range and AdminsPermissions' flag handling were run the same way, including a failure between the two flags.

All eight, ArkAdvert included, were then built with Visual Studio 2026. On the Aquatica test server the same day, with ExtendedRcon, PersonalOwnership, StructuresLimit and SafeZone among the usual plugins:

- All four loaded at startup and were reloaded while the server was running, without errors.
- SafeZone reloaded with a `config.json` that was cut off logged the error and started without zones. With the file restored, it reloaded normally.

StructuresLimit's stepwise check was added after that build and has not been built with Visual Studio or run on a server. Also not run yet: the commands and the zones with a player in game, and AdminsPermissions, ArkHomes and CustomChat on a server.
