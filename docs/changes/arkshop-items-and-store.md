# ArkShop: Gacha, item stats and store checks

**Plugin:** ArkShop (ASE) · **Category:** bug fixes · **Since:** 3.06

- **Gacha resources:** the resource list offset was added to a typed dino pointer (scaled by the size of the class), writing into unrelated memory. It's now a byte offset. Entries whose blueprint can't be loaded or whose amount isn't a number are skipped and logged, since this runs after the points were taken.
- **Item stats:** the stat buffer is sized for the game's struct, and null items are skipped.
- **Store checks:** `/buykit` and `/sell` apply the same checks as `/buy` and `/kit` (closed store, unconscious, carried, handcuffed, Noglin). The controlled-dino Noglin check used the wrong buff class and never loaded.
- **Discord posts:** the payload is built with the JSON library, so a quote, backslash or newline in a name no longer breaks the post.
- **Kits:** kit amounts add in 64-bit and clamp instead of wrapping; kit `Quality` and experience amounts are no longer cut to whole numbers.
- The sell list text is UTF-8 decoded like the shop list; shop and kit lookups no longer copy the whole config section on every command.

## Testing

Covered by the 35 in-game cases, including a Gacha purchase. See [TESTING.md](../../TESTING.md#arkshop).
