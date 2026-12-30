# OldChat 3DS

An unofficial Character.AI client for the Nintendo 3DS family (including the old 2DS).

**Test version 0.2.** The sign-in of 0.1 worked on an old 2DS; the features added in 0.2 have not been tried on a console yet.

## What it does
- **Chats**: all your recent chats (loaded page after page), search, remove from the list
- **A chat**: write, let the character go on, older messages when you scroll up
- **A message**: copy, edit, delete, rewind, regenerate, previous/next version
- **Chat options**: new chat, history, rename, model, persona, lorebook, save as `.txt`, character profile
- **For You** and **Discover**: recommended and featured characters, search, open a link
- **Characters**: profile, creator, save (text and picture), create and edit
- **Me**: profile, personas, lorebooks, dark or light theme, cache, token, updates
- Pictures, and *actions*, **bold**... shown as such
- An easter egg. Good luck.

Limits: emojis and some special symbols are not in the console font; the keyboard takes 2000 characters at most
(longer character texts can be read from `3ds/OldChat/greeting.txt`, `description.txt`, `definition.txt`).
There is no HOME menu version (CIA) yet.

## Install
You need a modded console with the Homebrew Launcher.

1. Copy `OldChat3DS.3dsx` to the `3ds` folder of the SD card.
2. Put your token in `3ds/OldChat/token.txt` (or type it in the app).
3. Open the Homebrew Launcher and start OldChat.

The date and time of the console must be right, or the secure connection can fail.

## Your token
It gives access to your account. Never share it, and never put it in an issue, a screenshot or a commit.
The app encrypts it with a key of your console (`token.bin`) and deletes `token.txt`. If the encryption does not
work on your console, `token.txt` stays, unencrypted.

## Controls
| Button | Does |
| --- | --- |
| Up/Down, A, B | choose, open, back |
| Touch | open, drag to scroll, hold for the menu |
| L / R | change tab (main screens), scroll (elsewhere) |
| Circle pad | scroll |
| X, Y, SELECT | the actions written at the bottom |
| START | quit |

## Pictures for your characters
They are taken from `DCIM` (camera photos saved on the SD card) or `3ds/OldChat/pictures`.

## Updates
Releases must carry `OldChat3DS.3dsx` and be tagged with the plain version number (e.g. `0.2`).

## Build
devkitARM with `3ds-curl`, `3ds-mbedtls`, `3ds-libjpeg-turbo`, `3ds-libpng` and `citro2d`, then `make`.
libwebp (BSD license, in `third_party/`) is built with it. GitHub Actions builds it and puts the result on the `build` branch.

Not affiliated with Character.AI or Nintendo. MIT license.
