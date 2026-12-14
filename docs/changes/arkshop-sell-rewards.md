# ArkShop: sell entries that give items or run commands

**Plugin:** ArkShop (ASE) · **Category:** addition · **Since:** 3.06, rollback after 3.06

A `SellItems` entry can give items (`"Gives"`, same fields as a shop item's `Items`) or run console commands (`"Commands"`) in exchange, with or without points.

After 3.06, a sale that can't be completed is rolled back: the sold items are restored, a partly delivered reward is taken back, and no points are paid. Restored items go back into the inventory; if it's full, they are dropped at the player. Each command must set `"ExpectedOutput"`, the exact console response that confirms the reward, and a command without it is refused before any items are removed. Game effects already applied by a command can outlast a failed sale.

## How to verify it yourself

Run on a test server, never live, with a copy of your database or a fresh one. Our runs used the ASE dedicated server, Aquatica build (`version.txt` 358.24); the steps hold on any build where the functions involved are unchanged. The case numbers refer to the table in [TESTING.md](../../TESTING.md#arkshop), which lists what each case should show.

- Sell metal for ingots, with enough and with too little metal (cases 28, 29).
- A sell entry with a misspelled reward blueprint keeps the items (case 30).
- A command reward sold by a player who isn't an admin (case 31). With this build the command entry needs `"ExpectedOutput"` set to the console reply that confirms it; without it the entry is refused before anything is removed.

## Testing

Covered by the in-game cases: item and command rewards, too few items, and an invalid reward configuration. The rollback after 3.06 was reviewed separately, including a live failed-payout case; its rebuild and smoke test on the test server are pending. See [TESTING.md](../../TESTING.md#arkshop).
