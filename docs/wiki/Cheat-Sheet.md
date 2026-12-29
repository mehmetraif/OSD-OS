# Cheat sheet

Every button and combination on one page. Details: [Controls](https://github.com/mehmetraif/OSD-OS/wiki/Controls) and [Arcade](https://github.com/mehmetraif/OSD-OS/wiki/Arcade).

**COIN** is a cabinet's coin button. On a pad it is **Back** (Select, View, Share or −), **START** is Start (Options, Menu or +). On a keyboard they are **5** and **1**.

## In an arcade game

The rule: **COIN + START leave the game.** In the recomp engines a **short press opens the engine's menu** and a **long press, two seconds, leaves**.

| The game plays in | COIN + START, pressed | COIN + START, held 2 seconds | Esc on a keyboard | The engine's own menu |
|---|---|---|---|---|
| **MAME** | Leaves the game | Leaves the game | Leaves the game | **Tab**, a pad's guide button, **MODE** on the JAMMA board |
| **FinalBurn Neo**, **TAD reComp** (RetroArch) | Leaves the game | Leaves the game | Leaves the game | **F1** |
| **CPS-2 Recomp**, **SF3comp**, **Spelunkomp**, **Neogecomp**, on the OSD/OS image and Linux | **Opens the menu** | **Leaves the game** | Opens the menu | COIN + START, a short press |
| The same four, on Windows, macOS and the BSDs | **Opens the menu** | Opens the menu | Opens the menu | COIN + START, then **Quit game** to leave |
| **TAD reComp Programs** | Nothing | **Leaves the game** | Leaves the game | None |

- **With a remote alone** (Raspberry Pi): hold its **Back** for two seconds. It leaves any game.
- **A pad with no Back or Select**: hold its **START** alone for **five seconds** (recomp engines, on Linux and the Raspberry Pi).
- **A game that hangs** in MAME or RetroArch: hold **BACK + START** for **five seconds** (Linux and the Raspberry Pi).
- **COIN + START of the same player.** One player's COIN with the other's START never leaves a game.
- **Which engine plays a game** is in its options, on the line **Engine**. The screen before a game names its way back too.
- **In a recomp engine's menu**, button 1 (A) chooses, button 2 (B) goes back, ◄ ► change the page's tab or a value, and **Quit game** leaves.

### Playing

| | Cabinet | Pad | Keyboard, player 1 | Keyboard, player 2 |
|---|---|---|---|---|
| Move | Joystick | D-pad, left stick | Arrows | R, F, D, G |
| Buttons 1, 2, 3 | 1, 2, 3 | A, B, X | Left Ctrl, Left Alt, Space | A, S, Q |
| Buttons 4, 5, 6 | 4, 5, 6 | Y, LB, RB | Left Shift, Z, X | W, E, none |
| Coin | COIN | Back | 5 | 6 |
| Start | START | Start | 1 | 2 |
| Player 2's coin on a cabinet with one slot | Hold player 2's START, press COIN | | | |

A pad's buttons can be laid out another way: [Game Buttons](https://github.com/mehmetraif/OSD-OS/wiki/Controls#game-buttons).

### Saving a game's state

| The game plays in | How |
|---|---|
| **MAME** | **F6** saves, **F7** loads; then the key or button that names the place, the same for both. **Shift+F6** and **Shift+F7** do it at once |
| **FinalBurn Neo** | **F1**, then **Quick Menu → Save State**, **Load State**. Not with RetroAchievements signed in (hardcore) |
| **CPS-2 Recomp**, **SF3comp**, **Spelunkomp**, **Neogecomp** | In their menu |

## The Arcade screen

| Do this | Cabinet, pad | Keyboard |
|---|---|---|
| Another game | Joystick ▲ ▼ | ▲ ▼ |
| Another filter (Favorites, Fighters, an engine...) | Joystick ◄ ► | ◄ ► |
| Put a credit in | **COIN** | **5** |
| Play | **START** or button 1 | **1**, **Enter** or **Space** |
| The game's options (engine, details, favorites, host a game) | **Hold button 1** | **Hold Enter** |
| Leave the Arcade screen | Button 2 | **Esc** |

In the original screen's tree, ► on a game opens its options.

## The menus

| Do this | Pad | Cabinet | Remote | Keyboard |
|---|---|---|---|---|
| Move, change a value | D-pad, left stick | Joystick | Arrows | Arrows |
| Select | A | Button 1 | OK | **Enter** |
| Back | B, or Back | Button 2, or COIN | Back | **Esc**, **Backspace** |
| An entry's options | ► | ► | ► | ► |
| Settings | Back on the main menu | Button 2 on the main menu | Back on the main menu | **Esc** on the main menu |
| Stop the video behind the menus | Start, on the main menu | START, on the main menu | | **Space**, on the main menu |
| Quit OSD/OS | Settings → Quit | Settings → Quit | Settings → Quit | **Ctrl+Q** (⌘Q on a Mac) |

## During a video

| Do this | Pad | Remote | Keyboard |
|---|---|---|---|
| Pause, play | A, or Start | OK | **Enter**, **Space** |
| 5 seconds back, forward | ◄ ► | ◄ ► | ◄ ► |
| The deck's menu: audio, subtitles, crop, stop | ▲ or ▼ | ▲ or ▼ | ▲ or ▼ |
| The next, previous film of a folder or playlist | In the deck's menu, > and < | Channel + / − | **Page Up**, **Page Down** |
| Leave, or the video's own menu | B | Back | **Esc** |
| Close Netflix's, Prime Video's or YouTube's sign-in browser | Hold B, 2 seconds | Hold Back, 2 seconds, or Home | Hold **Esc**, or **Ctrl+W** |
| A page back in that browser | B | Back | **Alt+◄** |
| Type in that browser | Select on the field opens the on-screen keyboard | The same | Type |

## See also

- [Controls](https://github.com/mehmetraif/OSD-OS/wiki/Controls): changing any of these
- [Arcade → Playing](https://github.com/mehmetraif/OSD-OS/wiki/Arcade#playing)
- [Troubleshooting](https://github.com/mehmetraif/OSD-OS/wiki/Troubleshooting)
