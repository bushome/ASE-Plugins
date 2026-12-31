# ArkShop: database outages

**Plugin:** ArkShop (ASE) · **Category:** bug fixes, performance · **Since:** 4.1 · **Affects:** servers with `UseMysql` on; SQLite is unchanged

## Problems

The shop's queries run on the game thread.

- **Host stops answering while connected** (it hangs, or drops off the network): there was no limit on how long a query waits for its answer. The map stood still until the connection was given up.
- **Host can't be reached:** every query waited up to 30 seconds for a new connection. Each login, shop command and player's timed points runs at least one, so the waits added up.
- **Down when the game server starts:** ArkShop retried once a minute, and each try could hold the map for 5 seconds. Players who had joined in the meantime got no timed points until they joined again.

## Change

- Connecting, sending and waiting for an answer are limited to 5 seconds each.
- The first query that loses the connection pauses the shop. From then on nothing is sent to the database and the map doesn't wait. A thread in the background tries to connect, at once and then every 10 seconds.
- Once the server answers, the shop opens its connection again and carries on. Players who joined during the outage are registered then, so they get their timed points. The same happens when the database is down as the game server starts.
- While the shop is paused, `/buy`, `/buykit`, `/kit`, `/sell`, `/trade` and `/points` answer with the new message `DatabaseUnavailable`. Timed points that fall due during an outage are not given later.
- The log has one line when an outage starts, one every 10 minutes and one when it ends, instead of one for every query.
- If the connection is lost while a change is being saved, nobody can know whether the server still saved it. The log then shows that change with its values, so it can be checked by hand.
- A row or table locked by someone else is given up after 3 seconds, and then it is certain that nothing was changed.

## Compatibility

`DatabaseUnavailable` is optional in `config.json`; without it a built-in text is used. Exported functions are unchanged. During an outage they return `false`, or 0 points, as they did after a failed query. Unloading the plugin during an outage can take up to 5 seconds.

## How to verify it yourself

Only on a test server with its own database server, or with a relay between the game server and the database that can be paused. Never pause a database that other servers use.

1. Join, then stop the traffic to the database without closing the connections. Use `/points`: the map holds for at most 5 seconds, then `DatabaseUnavailable`. Use it again: the answer comes at once.
2. Let the traffic through again: within about 10 seconds the log says the database answers again, and `/points` shows the balance.
3. Start the game server with the database unreachable, join, then make it reachable: the shop starts to work without a reload, and timed points arrive.

## Testing

On 24 December 2026 the plugin's database code was compiled on Linux, with a thread checker, and run against a MariaDB server that was frozen, stopped and restarted. Covered: normal use, frozen while idle, frozen during a trade, stopped, restarted between two queries, a locked row, down at the start, and unloading during an outage. The longest wait was 5 seconds, once per outage; every later query returned at once. Before the change a query was still waiting after 75 seconds, and with the connection already lost every query took 30 seconds.

On the Aquatica test server the 4.1 build started with the database unreachable and connected by itself later (24 December 2026, no players online). On 31 December 2026 it ran with a player online and a relay that stayed silent for two minutes: the player got the `DatabaseUnavailable` message, no freeze was noticed, the log had one line for the change that was under way, one for the outage and one for a kit lookup, and the shop carried on by itself when the relay answered again. Buying and timed points worked before and after it, and on SQLite. Not run in game: joining while the database is down at the start, and unloading during an outage.
