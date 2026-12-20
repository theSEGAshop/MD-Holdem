# MD Hold'em (Mega Drive) - TSS Studios

Texas Hold'em for the Sega Mega Drive, for up to 8 players. Play on your own against 7 CPU players, or **online with up
to 7 friends**, each on their own Mega Drive with an [MD-Link](https://github.com/theSEGAshop/MD-Link) adapter in port 2
(or in a web browser).

**Lobby page:** https://thesegashop.github.io/MD-Holdem/

## Playing online

1. **Your adapter.** The MD-Link adapter you already use for Neo-Pool MD, MDMC and the other games works here. It needs the
   newest MD-Link firmware (with MD Hold'em in it): make your adapter file again in the lobby page (or the Neo-Pool MD
   Link page), or update it over Wi-Fi from the Neo-Pool MD Link page. On the same computer the lobby page already knows
   your adapter; on another one, copy the adapter code across (under More settings).
2. **One player opens a table** in the lobby page: name, 2-8 seats, starting chips, blinds (and how often they double),
   time to act, and whether CPU players fill the empty seats. **Their adapter is the dealer**: it shuffles, deals and runs
   the game, and keeps going even while their Mega Drive is off or playing something else.
3. **Everyone else picks the table** in the list: **Sit down (Mega Drive)**, or **Play in this browser** to play right in
   the page with no Mega Drive at all.
4. **On each Mega Drive:** ONLINE TABLE on the title screen. The table appears by itself once you have a seat. The host
   presses **START** to deal, and START again for a new match once someone has won every chip.

On the Mega Drive: LEFT/RIGHT choose fold / check-call / bet-raise / all-in, UP/DOWN set the amount, A or C does it,
B folds. START leaves the table (A to confirm). A player who goes away (Mega Drive off, adapter unplugged) isn't
waited for: their turns check if that's free, otherwise they fold, after a few seconds. Someone who joins
during a match sits down at the next hand, with the starting chips, taking over a CPU's seat if one is there.

**What's private:** names and the table itself go through a free public message server, where anyone could see them.
Your two cards and your moves are sealed with a key that only the dealer's adapter and your own adapter (or page) know:
nobody else can read your cards or play for you, not even the other players. The check code next to each seat in the page
is the same on the host's page and the player's: if you read it to each other and it matches, nobody sat in the middle.

## Testing before MD-Link (adapter-test/)

Until MD Hold'em is proven on real hardware, MD-Link itself stays as it is: `adapter-test/` is a copy of MD-Link with
MD Hold'em added, and the Lobby page workflow builds its firmware and puts it next to the page, so "Make my adapter file"
gives you an adapter with MD Hold'em in it (Neo-Pool MD and SMS, MDMC and MSMC still work on it). Once it's proven,
those changes go into MD-Link and `adapter-test/` is deleted (see `adapter-test/README-TEST.md`).

## Building

SGDK 2.11, as for the other games: `build` (build.bat) or SGDK's `make` makes `out\rom.bin`. GitHub builds it too
(`.github/workflows/rom.yml`, the "mdholdem_rom" download). The ROM is 128 KB and needs no save memory.

## What's in here

| | |
|---|---|
| `src/main.c` | the title screen and the single player game |
| `src/holdem.c`, `src/poker_eval.c` | the game's rules, the CPU players and the hand evaluator. **The same files** as MD-Link's `holdem/`: the dealer's adapter runs them for online tables |
| `src/ui_md.c` | the table, cards and screens |
| `src/online.c` | ONLINE TABLE: the screens, turning the table round so you sit at the bottom, your moves |
| `src/mdnet.c` | the link to the adapter (packets in both directions, kept in step through lost transactions); the same file as MD-Link's `holdem/mdnet.c` |
| `src/mdlink.c` | port 2: one transaction with the adapter (the Mega Drive Media Centre's lines and handshake) |
| `inc/mdhe_proto.h` | the protocol, console - adapter - adapter - page: **a copy of MD-Link's**, keep them the same |
| `site/index.html` | the lobby page: tables, seats, the secure key exchange, the adapter file, the browser seat |
| `tests/` | the page against MD-Link's real adapter code: `web_table_test.mjs` (a host, a Mega Drive player and a browser player) and `web_ui_test.mjs` (the page's own buttons, in jsdom) |

The Lobby page workflow (`.github/workflows/pages.yml`) checks that the shared files are the same as MD-Link's, runs the
tests and puts the page on GitHub Pages with MD-Link's firmware next to it. Set the repository's Settings > Pages >
Source to "GitHub Actions" once.

Tests by hand, with MD-Link next to this folder (`../MD-Link`):

    cc -O2 -I../MD-Link -I../MD-Link/holdem -o mdhe_bridge ../MD-Link/tests/mdhe_bridge.c ../MD-Link/mdhe.c \
       ../MD-Link/npl_sec.c ../MD-Link/holdem/holdem.c ../MD-Link/holdem/poker_eval.c ../MD-Link/holdem/mdnet.c
    node tests/web_table_test.mjs ./mdhe_bridge
    npm i --no-save jsdom@24 && node tests/web_ui_test.mjs ./mdhe_bridge
