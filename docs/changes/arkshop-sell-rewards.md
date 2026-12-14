# ArkShop: sell entries that give items or run commands

**Plugin:** ArkShop (ASE) · **Category:** addition · **Since:** 3.06, rollback after 3.06

A `SellItems` entry can give items (`"Gives"`, same fields as a shop item's `Items`) or run console commands (`"Commands"`) in exchange, with or without points.

After 3.06, a sale that can't be completed is rolled back: the sold items are restored, a partly delivered reward is taken back, and no points are paid. Restored items go back into the inventory; if it's full, they are dropped at the player. Each command must set `"ExpectedOutput"`, the exact console response that confirms the reward, and a command without it is refused before any items are removed. Game effects already applied by a command can outlast a failed sale.

## Testing

Covered by the in-game cases: item and command rewards, too few items, and an invalid reward configuration. The rollback after 3.06 was reviewed separately, including a live failed-payout case; its rebuild and smoke test on the test server are pending. See [TESTING.md](../../TESTING.md#arkshop).
