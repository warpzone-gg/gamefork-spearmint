# Changelog

## 0.16.0
- Now on macOS: one app for Apple Silicon and Intel Macs (macOS 11 or newer). The Warpzone launcher installs and updates it like on every other platform.
- The game is now called Warpzone Arena and its source is open: https://github.com/warpzone-gg/gamefork-spearmint. It plays your own Quake III Arena, or the free OpenArena data, as before; your settings, friends, ladders and achievements stay.
- Every release is also on the GitHub releases page, for Linux, Windows, macOS, Android and PortMaster handhelds.
- Crash reports now go to Warpzone directly, without personal data.

## 0.15.1
- Updated the game's description in the launcher and the README that comes with the game.

## 0.15.0
- Android: smooth 60 frames per second. The game now waits for the screen's refresh instead of running at its own 85 fps, keeps its clock in step with the screen (no more judder while turning), draws the 3D view at 720 lines and lets the phone scale it up, and leaves out effects that phones cannot afford at 60 fps. Phones with 90 or 120 Hz screens switch to 60 Hz while you play.
- Android: fixed blocky or flickering patches on walls on many phones (Mali graphics): the shaders now compute with full precision.
- Less work per frame for the OpenGL 2 renderer on every platform: moving things (players, items, effects, the HUD) are sent to the graphics card in a much cheaper way.

## 0.14.0
- Online matches carry on when someone drops: if a player on another machine leaves or loses the connection, a bot named "<their name> (bot)" takes their place and keeps their frags. When they join the room again they get their seat back, frags included, and the bot leaves.
- Joining a match that is already running takes the seat of one of the host's bots (the one with the fewest frags), so the match does not grow with every guest. Not in duels and ranked matches.
- Watch online matches: rooms you host can be watched (public rooms by everyone, friends-only and code rooms by your friends). On the ONLINE screen pick WATCH next to a room, or use Watch in the launcher. Watchers see the match through any player's eyes (ATTACK switches to the next player), never take a seat and earn nothing.

## 0.13.0
- Your settings follow your Warpzone account: game options (always run, weapon auto-switch, gun, handicap, turn speeds, stick dead zone) and your controller buttons are saved with the account of your seat and come back on every device as soon as you pick that account on the join screen. Player 1's account also keeps the keyboard and mouse keys, field of view, crosshair, mouse sensitivity and the other display options.
- Every match is recorded: at the end it appears as a replay in the launcher's Replays tab, with who played, a frag chart per player, every frag on the timeline and the final scoreboard (score, accuracy, medals). Watch starts the game and plays the match again with everyone's split screen view. Recordings stay on the device that played them (the newest 100 are kept).
- Achievements: 13 to earn, each on the account of the player who earned it, offline too (they are sent the next time you are online): First Frag, Humiliation, Impressive, Excellent, Wrong Place Wrong Time, Rampage, Champion, Flawless, Flag Runner, Nightmare Slayer, Full Couch, Out There, and a hidden one. A new one is shown on that player's screen. Guests earn nothing; watching a replay earns nothing.

## 0.12.0
- Friends: ONLINE → FRIENDS lists your Warpzone friends and what they are doing (playing this game, another game, online or offline). When a friend is in a match you can join, select them to jump in.
- Add friends by their player name or their friend code (yours is shown at the top of the FRIENDS screen); accept or decline requests right there.
- ROOM FOR on the ONLINE screen chooses who may join the matches you host: everyone, friends only (your friends see it in their list, no code needed) or only who has the code.
- The game now speaks your language: the join screen, warp menu, ONLINE, RANKED, FRIENDS, standings, the controller-lost screen and the touch buttons are in English, German, French, Spanish, Simplified Chinese and Russian. It follows the language set in the Warpzone launcher (or your system's); `wz_language de` in the console picks another.
- The launcher's display mode, resolution, vsync and volumes are now the game's defaults. Changing them in the game's own menus still works and stays until you change them in the launcher again.

## 0.11.0
- Android: play without a controller. In a match the screen now has touch controls: a move stick on the left (it follows your thumb), and on the right FIRE, jump, crouch, next/previous weapon, zoom and use item. Drag anywhere on the right half to look around; dragging on FIRE aims while you shoot.
- The button at the top left opens the menu, TAB shows the scores. In the menus, tap what you want; in the warp menu the buttons at the bottom can be tapped too (hold "quit to menu" to leave).
- As soon as a controller is connected, the touch controls step aside and the controller plays as before.
- Android: the game always runs in landscape, also when the phone's screen rotation is locked.
- Android: the tilt sensor no longer counts as a controller (it used to take player 1).
- Fixed a false crash report that Android sent after the game had been closed by the system.

## 0.10.0
- Ranked play: ONLINE → RANKED DUEL (one on one) or RANKED FFA (free-for-all with three players) looks for opponents of your skill. The match starts by itself; at the end the result counts for your Warpzone rating. Press the same button again to stop looking.
- STANDINGS (on the ONLINE screen) shows this season's duel and free-for-all ladders, and the "most frags in one online match" leaderboard. Your frags are entered after every online match.
- Mods: maps, player models and textures from the Warpzone mod archive. Pick them in the launcher's Mods tab; the game loads them on the next start. Rooms remember the mods of their host, and joining a room with other mods gets them first, so everyone plays with the same files.
- Ranked play needs a Warpzone player name (pick one in the launcher). Only player 1 of a machine plays ranked.

## 0.9.0
- Every bot now has its own difficulty: on the GAME SERVER screen each bot has a skill from one star (I Can Win) to five (Nightmare!) next to its name. Bot Skill at the top still sets all of them at once.
- Warp mode and the next match remember each bot's skill.
- For tinkerers: bots can be trained without a screen. The server lets many copies of one bot fight each other and keeps the best one's way of choosing items; that bot then plays this way in your matches (`quake-iii-arena-server +set bot_interbreedchar sarge +set bot_interbreedgens 10 +devmap oa_dm4 +set timescale 8`).

## 0.8.0
- Quake III Arena is now on Android phones and tablets: install it from the Warpzone app. The free OpenArena game data is downloaded once on the first start (about 400 MB, Wi-Fi recommended).
- On Android, play with controllers: every connected controller is a player, as on the PC. The menus also work with touch; there are no on-screen controls for the match yet.
- Handhelds with PortMaster: a PortMaster version is available for download (64-bit ARM devices).
- The Windows version from 0.7.0 is included again.

## 0.7.0
- Quake III Arena now runs on Windows too (64-bit Windows 10 or newer): install it from the Warpzone launcher as usual.
- Everything works the same as on Linux: split screen for up to 12 controllers, online play, warp mode and accounts per seat.
- Your own Quake III Arena (Steam or GOG) is used when it is installed; otherwise the free OpenArena data is downloaded once on the first start.

## 0.6.0
- Every player now has their own Warpzone account: on the PLAYERS screen the first row of each card is the account. Pick one of the accounts on this machine, make a new one, or play as a guest.
- An account remembers its name, model and colour and brings them back at once, on this machine and on any other one where you use it.
- Playing on a friend's machine: pick "Enter link code" and spell the link code from your launcher's Players page (or `wz link-code`); your account and its settings come along.
- Spell your own name with X on the Name row (up/down change the letter, B deletes, A done).
- Each controller keeps the account it had last time; player 1 follows the player picked in the Warpzone launcher.
- Online, your room shows player 1's account as the host, and the other players at your machine are named to the room with their accounts.

## 0.5.0
- A controller that runs out of battery or gets unplugged no longer ruins the match: a local match pauses and asks what to do.
- Plug the controller back in and the player is right back in their seat. Any new controller plugged in takes the seat of the player who lost theirs.
- Press START on a free controller to take over the seat of the player whose controller dropped out.
- A: a bot plays for that player until their controller comes back; then the bot leaves and the player drops back in. B: the player leaves the match. Y: carry on, the seat waits.
- In online matches nothing pauses: the player sees a notice and gets their seat back the same way.

## 0.4.0
- WARP on the main menu (and Warp in the Warpzone launcher) drops everybody straight into a match: every connected controller is a player, with the same mode, map and bots as your last match (a free for all with three bots the very first time).
- In a warp match START or Esc opens the warp menu: the match at the top, a tile for every player and bot with their controller and score, and the actions A resume, Y change mode, map and settings, X switch game, RB add a bot, LB remove a bot, hold B to quit to the main menu.
- Switch game lists the other Warpzone games your group can play and takes all your players there; games that are not installed yet are installed by the launcher first. Switching works in local matches; online matches stay in Quake III Arena for now.

## 0.3.0
- Online play through Warpzone: main menu → ONLINE. HOST A MATCH sets up a match as usual and opens it online; friends join from the room list there, with the room code, or with Join in the Warpzone launcher.
- Split screen and online mix: every machine brings all its players. More players drop in with START during the match, on the host and on the guests.
- Connections find their way through home routers by themselves, with a relay as fallback.
- Host and Join in the Warpzone launcher start the game straight into hosting or joining.

## 0.2.1
- Split screen picks the grid that fits your screen best: on a wide screen 9 players get 3x3 and 12 players get 4x3, with the scoreboard in any empty cell.
- HUD text grows and shrinks with the size of each view, so names, messages and the scoreboard stay readable with 9 or 12 players.
- Setup → Game Options → Splitscreen Layout: Auto, Side by side (two players left and right) or Stacked (two players top and bottom, more rows for big groups); Splitscreen Text: auto, small, medium or large.

## 0.2.0
- New PLAY screen for local matches: every controller presses START to join, picks a name, a character and a colour with the d-pad and presses A when ready. When everyone is ready, START goes on to the map and the match.
- Pressing START on the main menu takes you straight there.
- Xbox-style button hints in the menus show what A, B and START do; on the map and match settings screens START means "next" and "fight".
- Fixed a crash shortly after the first frag in matches with bots and several players.

## 0.1.0
- First preview: Quake III Arena with split screen for up to 12 players.
- Every connected controller is a player; press START during a match to join, the screen splits by itself (2, 4, 6, 9 or 12 views).
- Controllers work out of the box: left stick moves, right stick looks, right trigger fires, A jumps, B crouches, bumpers switch weapons, START opens the menu.
- Uses your own Quake III Arena when it is installed; otherwise the free OpenArena game data is downloaded once on the first start.
- Start a local match from Multiplayer → Create: every controller gets a human slot, the rest are bots.
