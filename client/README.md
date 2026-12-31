# Feed Wega: the client's source code

The code of the game that runs on the consoles, version 1.4.6. You may read it. You may not copy, change, build or reuse it: see [LICENSE.txt](LICENSE.txt).

| Folder | What is in it |
| --- | --- |
| `source`, `include` | The game itself, and everything only the DS and DSi need |
| `port` | What the other consoles share: drawing, sound, files |
| `3ds`, `wii`, `wiiu`, `psp` | What each of those consoles needs |

## What is not here

- The server, and everything that runs it
- The private key that signs updates. A console only installs an update signed with that key, so nothing made from this code can be sent out as an update. `include/patch_key.h` is the public half, which can only check a signature
- The server's address, in `include/server.h`
- The pictures, models, sounds and music, and the tools that make them. So this does not build as it is
