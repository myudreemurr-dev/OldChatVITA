# OldChat for PS Vita

An unofficial [Character.AI](https://character.ai) client for a modded PS Vita. The PS Vita version of
[OldChat for old iPhones](https://github.com/myudreemurr-dev/Oldchat).

> **Early version, not yet tested on a real console.** Reports are welcome.

## What it does

- Your recent chats
- Reading a chat (the latest messages)
- Sending a message with the Vita keyboard, with the answer shown as it is written
- Continue (let the character go on without writing anything)

## Install

1. Get `OldChatVita.vpk` (from the releases, or from the `build` branch).
2. Copy it to your Vita and install it with VitaShell.
3. Put your token in `ux0:data/OldChat/token.txt`, or open the app and type it with Triangle.

## Get your token

1. On a computer, log in at [character.ai](https://character.ai).
2. Press F12, open the **Network** tab and reload the page.
3. Click a request to `plus.character.ai` or `neo.character.ai`.
4. In the request headers, find `Authorization: Token xxxxxxxx`. Copy the part after `Token `.

The token gives access to your account. Never share it, and never put it in an issue, a screenshot or a commit.
It is stored as plain text on the memory card.

## Controls

| Button | Chat list | Chat |
| --- | --- | --- |
| Cross | Open | |
| Circle | Stop loading | Back / stop waiting |
| Triangle | Change token | Write |
| Square | Refresh | Continue |
| D-pad, left stick | Choose | Scroll |
| L / R | | Scroll faster |
| Start | Quit | Quit |

## Build

Needs [VitaSDK](https://vitasdk.org).

```sh
cmake -S . -B build && cmake --build build
```

Every push is also built by GitHub Actions; the VPK and the log go to the `build` branch.

## Notes

Not affiliated with Character.AI. It uses an unofficial API that can change or stop working at any time.
