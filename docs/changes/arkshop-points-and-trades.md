# ArkShop: amounts, points and trades

**Plugin:** ArkShop (ASE) · **Category:** bug fixes (security) · **Since:** 3.06, trade and rollback changes in 4.0

## Problems

- Amounts typed by players in `/buy`, `/buykit` and `/sell` were multiplied in 32-bit and could wrap around, so a purchase could cost almost nothing and a sale could pay far too much.
- Points were checked and spent in separate steps; a missing player row read as an uninitialised value; points could be taken for a purchase that then failed to deliver.
- A trade could take the sender's points without crediting the receiver.

## Change

- Amounts are multiplied in 64-bit and refused if the result doesn't fit in an `int`. New `General.MaxAmountPerCommand` (default 1000) limits `/buy`, `/buykit` and `/sell` amounts, with the `AmountTooHigh` message.
- Spending checks the balance in the same statement (MySQL and SQLite) and succeeds only if one row changed. `TotalSpent` is added after the spend and counted on SQLite too.
- A missing player reads as 0 points.
- New exported `RefundPoints`: a quiet add that reverts `TotalSpent`, used when a dino, kit or trade fails after the points were taken. Every blueprint is resolved, and commands formatted, before anything is spent.
- In 4.0, a point transfer is atomic: both balances change or neither does. The exported `ArkShop_TransferPoints` gives the shop UI the same transfer.

## Reproduction

Full reproduction steps will be published here on 13 January 2027. Until then, the problem is described in general terms only, because every server still running the official build (ASE ArkShop 3.05) can be exploited by any player. The maintainers were notified on the original pull request.

## How to verify it yourself

Run on a test server, never live, with a copy of your database or a fresh one. Our runs used the ASE dedicated server, Aquatica build (`version.txt` 358.24); the steps hold on any build where the functions involved are unchanged. The case numbers refer to the table in [TESTING.md](../../TESTING.md#arkshop), which lists what each case should show.

- Amount limit: `/buy <item> 1001` is refused with AmountTooHigh; `/buy <item> 2` then costs twice the price (case 8).
- Not enough points for `/buy`, `/buykit` or `/trade`: nothing changes (case 10).
- A dino purchase with a misspelled blueprint refunds the points (case 16).
- `/trade` to an online player, and a shop-window trade to an offline player (cases 17, 18).

## Testing

35 in-game cases on MariaDB and then SQLite, including overflowing amounts, the amount limit, atomic spending, refunds and trades. All passed on 3.06. 4.0: purchases charged correctly and `TotalSpent` capped in the 4.0 test pass on 20–21 December 2026. A cross-server window trade to an offline player, which uses the atomic transfer, worked as expected (case 4.8). See [TESTING.md](../../TESTING.md#arkshop).
