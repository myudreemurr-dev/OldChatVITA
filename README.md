# OldChat for PS Vita

An unofficial [Character.AI](https://character.ai) client for a modded PS Vita. The PS Vita version of
[OldChat for old iPhones](https://github.com/myudreemurr-dev/Oldchat).

> **Early version, not yet tested on a real console.** Reports are welcome.

## What it does

**Chatting**
- All your recent chats (more load as you scroll down), with search
- Older messages load at the top of a chat
- Write with the Vita keyboard, Continue, `*actions*` and `**bold**` styling
- On a message: copy, edit, delete, rewind, regenerate, switch between versions
- New chat, chat history, rename, choose the model, pick a persona, lorebook
- Save a conversation as a text file

**Discover and characters**
- For You, Discover, character search, open a link or ID
- Character and creator profiles, character pictures
- Save a character (picture and text) to `ux0:data/OldChat/saved/`
- Create a character with a photo from your Vita, and edit your own

**Your account**
- Edit your name, username and bio
- Personas: create, edit, delete, set a default one
- Lorebooks: search and read them

**App**
- Dark or light theme, touch screen or buttons
- Offline copy of your lists, clear cache
- Update check from GitHub releases, with SHA-256 verification

**Not supported:** voice, images inside messages, group chats, creating or editing lorebooks, changing your profile
picture. Some emoji and rare symbols may not show (they are never in colour).

There is an easter egg hidden somewhere in the app.

## Install

1. Get `OldChatVita.vpk` (from the releases, or from the `build` branch).
2. Copy it to your Vita and install it with VitaShell.
3. The app asks for **extended permissions** (it needs them to read your photos). If the Vita refuses to install it,
   turn on **Settings > HENkaku Settings > Enable Unsafe Homebrew**.
4. Put your token in `ux0:data/OldChat/token.txt`, or open the app and type it with Triangle.

## Get your token

1. On a computer, log in at [character.ai](https://character.ai).
2. Press F12, open the **Network** tab and reload the page.
3. Click a request to `plus.character.ai` or `neo.character.ai`.
4. In the request headers, find `Authorization: Token xxxxxxxx`. Copy the part after `Token `.

The token gives access to your account. Never share it, and never put it in an issue, a screenshot or a commit.
The app keeps it encrypted with a key tied to your console, and removes `token.txt` after reading it. Software
running on your Vita could still work that key out.

## Controls

| Button | What it does |
| --- | --- |
| L / R | Change tab (in a chat: scroll fast) |
| D-pad, left stick | Move and scroll |
| Cross | Open; on a message, its menu |
| Circle | Back; while the character writes, stop waiting |
| Triangle | Write in a chat, search, or create (shown at the bottom) |
| Square | Continue in a chat, refresh, and so on |
| Start | Options |

The touch screen works too: tap to open, drag to scroll, hold for a menu.

For long character texts (over 2000 letters, the keyboard's limit), use the files `greeting.txt`,
`description.txt` or `definition.txt` in `ux0:data/OldChat/`.

## Build

Needs [VitaSDK](https://vitasdk.org).

```sh
cmake -S . -B build && cmake --build build
```

Every push is also built by GitHub Actions; the VPK and the log go to the `build` branch.

## Notes

Symbol fonts: Noto, SIL Open Font License (`assets/fonts/OFL.txt`). Licensed MIT.

Not affiliated with Character.AI. It uses an unofficial API that can change or stop working at any time.
