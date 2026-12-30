# OldChat 3DS

An unofficial Character.AI client for the Nintendo 3DS family (including the old 2DS).

**Early test version.** It has not been tried on a console yet.

## What it does
- Sign in with your Character.AI token
- List your recent chats (more are loaded at the bottom of the list)
- Read a chat (older messages are loaded at the top), write a message, let the character go on

Not there yet: pictures, search, For You, profiles, message editing, a HOME menu version (CIA).

## Install
You need a modded console with the Homebrew Launcher.

1. Copy `OldChat3DS.3dsx` to the `3ds` folder of the SD card.
2. Put your token in `3ds/OldChat/token.txt` (or type it in the app with A).
3. Open the Homebrew Launcher and start OldChat.

## Your token
It gives access to your account. Never share it, and never put it in an issue, a screenshot or a commit.
In this test version it is stored **unencrypted** in `3ds/OldChat/token.txt`: delete that file if you lend or sell the SD card.

## Controls
| Screen | Controls |
| --- | --- |
| Chats | Up/Down or touch to choose, A open, X reload, Y change the token |
| Chat | Up/Down, circle pad or drag to scroll, A write, Y go on, B back |
| Everywhere | START quits |

## Build
devkitARM with `3ds-curl`, `3ds-mbedtls` and `citro2d`, then `make`. GitHub Actions builds it and puts the result on the `build` branch.

Not affiliated with Character.AI or Nintendo. MIT license.
