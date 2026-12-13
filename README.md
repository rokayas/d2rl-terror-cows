# Terror Cows

A plugin for [D2RLoader](https://d2rloader.net) (Diablo II: Resurrected).

Click the exploding cow in Tristram and the Cow Level (the Moo Moo Farm) becomes a terror zone for that game. The plugin does not make its own kind of terror zone: it asks the game's own terror zone routine, the same one the game's own on-demand terror items use, so the cows get exactly the game's terror zone treatment.

## What it does

- **Click the cow in Tristram.** It explodes as it always does, and the Cow Level becomes a terror zone. Once per game.
- **The game's rules still apply.** The plugin first asks the game whether terror zones are allowed in this game, with the game's own check: the game's Terror Zones option is on, it is not a classic game, and the game's own record shows Baal (Eve of Destruction) beaten on the game's difficulty. If a rule says no, nothing happens, and the log says which rule it was.
- **Everything else is the game's.** Monster levels, experience, drops and the way the game shows a terror zone come from the game's own terror zone code.
- **It does not open a portal.** Open the Cow Level portal the usual way, with the cube (Wirt's Leg and a Tome of Town Portal). If you also use [Convenient Cows](https://github.com/rokayas/d2rl-convenient-cows), a separate plugin by the same author, the same click on the cow also opens the portal next to it. The two plugins work together and each works on its own.

Only the exploding cow in Tristram counts, and only when a player sets it off.

## How long it lasts

These points come from reading the game's code. They have not yet been watched in play:

- It lasts for the rest of that game. A new game starts without it; click the cow in the new game.
- The game's timed terror zone of the moment stays as it is, so you then have two terror zones.
- The game's 30-minute change of the timed terror zone does not remove the Cow Level.
- If the timed rotation itself lands on the Cow Level, nothing changes for the cows: they stay a terror zone.

## Multiplayer

The plugin works in the part of the game that runs the world, so it is active in single player and when you host a TCP/IP game. Only the host needs it. When you join someone else's game it does nothing. D2RLoader records plugins of this kind (Server role) in each character's plugin history.

## Settings

`d2rloader\config\terror-cows.toml`, written at the first start:

```toml
enabled = true
```

Set it to `false` and the plugin hooks nothing at all. The file is read when the game starts.

## Tested with

- Diablo II: Resurrected 3.4.95041 (Steam) with D2RLoader 1.4.0-beta, single player, one game on Hell in the Reign of the Warlock game version, with Convenient Cows installed, using version 0.1.0: the click made the Cow Level a terror zone, the game showed it as terrorized, the cows were at terror zone strength, and the timed terror zone of the moment was kept.
- Version 0.1.1 differs from 0.1.0 only in three texts and the version number. It has since been played with D2RLoader 1.4.0-beta and with D2RLoader 1.4.1-beta (single player, Hell, with Convenient Cows installed): the click made the Cow Level a terror zone each time.
- Not tested: without Convenient Cows, TCP/IP games (hosting or joining), expansion games outside the Reign of the Warlock version, Normal and Nightmare, the 30-minute change in play, Heralds.

At every start the plugin looks up each game routine it uses by its bytes and cross-checks them. If anything differs, for example after a game update, it hooks nothing and says so in its log.

## Install

With the game closed, copy `d2rl-terror-cows.dll` into `d2rloader\plugins` in your game folder, or install it from the D2RLoader hub. Start the game through D2RLoader.

- **Log:** `d2rloader\logs\terror-cows.log`. It says at start whether the plugin is ready, and for every click on the cow in Tristram whether the Cow Level was terrorized, or why not. The loader starts the log afresh at every start.
- **Remove:** with the game closed, delete `d2rloader\plugins\d2rl-terror-cows.dll`. The settings file can be deleted too.
- **A problem?** Please open an issue at https://github.com/rokayas/d2rl-terror-cows/issues and attach `d2rloader\logs\terror-cows.log` from the start where it happened, before you start the game again.

## How it works

When a player uses an object, the game runs that object's "operate" routine. The plugin hooks the game's routine for a player using an object, through the loader. The game's routine always runs first, unchanged. Only when it has just exploded the cow in Tristram does the plugin ask the game's own terror zone check, find the Cow Level's terror zone in the game's terror zone data (the zone that is the Cow Level alone), and call the game's terror zone routine with it exactly the way the game's on-demand terror item does, then let the game send the update to the players.

Convenient Cows hooks the cow's own routine, one step further in. The loader allows one hook per routine, so the two plugins use different routines and do not get in each other's way, whichever loads first.

The details, with the game's addresses, are at the top of `src/terror-cows.cpp`.

## Build from source

You need [w64devkit](https://github.com/skeeto/w64devkit) (MinGW-w64 GCC). Version 0.1.1 was built with w64devkit 2.11.0 (GCC 16.2.0).

```powershell
.\build.ps1 -Compiler "C:\path\to\w64devkit\bin"
```

The result is `build\d2rl-terror-cows.dll`. The same sources and compiler give the same file byte for byte. For 0.1.1 its SHA-256 is:

```
31E56FFE514E1BEE1AD0647AF38A5ACB9F61C7A745E8DB89B00E6BBD86F54B72
```

`tests\test_terror_cows.cpp` is an offline test that needs no running game. Its first part searches a copy of the game's memory image, which is not part of this repository; without it that part is skipped. How to run it is described at the top of the file.

## Licence

MIT, see [LICENSE](LICENSE). The headers in `sdk/` are the D2RLoader plugin SDK (SDK 0.4.0, plugin ABI 5), also MIT, see `sdk/LICENSE`.

This is a fan-made plugin. It is not affiliated with or endorsed by Blizzard Entertainment or the D2RLoader project.
