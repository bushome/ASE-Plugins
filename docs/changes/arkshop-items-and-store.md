# ArkShop: Gacha, item stats and store checks

**Plugin:** ArkShop (ASE) · **Category:** bug fixes · **Since:** 3.06

- **Gacha resources:** the resource list offset was added to a typed dino pointer (scaled by the size of the class), writing into unrelated memory. It's now a byte offset. Entries whose blueprint can't be loaded or whose amount isn't a number are skipped and logged, since this runs after the points were taken.
- **Item stats:** the stat buffer is sized for the game's struct, and null items are skipped.
- **Store checks:** `/buykit` and `/sell` apply the same checks as `/buy` and `/kit` (closed store, unconscious, carried, handcuffed, Noglin). The controlled-dino Noglin check used the wrong buff class and never loaded.
- **Discord posts:** the payload is built with the JSON library, so a quote, backslash or newline in a name no longer breaks the post.
- **Kits:** kit amounts add in 64-bit and clamp instead of wrapping; kit `Quality` and experience amounts are no longer cut to whole numbers.
- The sell list text is UTF-8 decoded like the shop list; shop and kit lookups no longer copy the whole config section on every command.

## How to verify it yourself

Run on a test server, never live, with a copy of your database or a fresh one. Our runs used the ASE dedicated server, Aquatica build (`version.txt` 358.24); the steps hold on any build where the functions involved are unchanged. The case numbers refer to the table in [TESTING.md](../../TESTING.md#arkshop), which lists what each case should show.

- A Gacha with `GachaResources`: spawns without a crash (case 23).
- Store closed, or the player unconscious or handcuffed: `/buykit` and `/sell` do nothing, like `/buy` (case 21).
- Discord on, kit named `Bob"s`: the post arrives with the name intact (case 22).
- Kit items with `Quality` 2.5 and an experience entry with `Amount` 2.5 (cases 33, 34).

## Testing

Covered by the 35 in-game cases, including a Gacha purchase. See [TESTING.md](../../TESTING.md#arkshop).
