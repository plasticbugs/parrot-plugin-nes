Changes since 0.5.1:

- Battery saves. A game with a battery keeps its save in a .sav file next to the .nes file, with the same name. It's the plain battery RAM, so saves move between the cart and emulators or flash carts.
- The save is written a second or two after the game changes it, and again when you go back to the menu. Wait a few seconds after saving before you turn the console off, or press RESET first.
- If the power goes off while a save is being written, the last good save is kept. /NES/Saves.jnl does this, so leave it on the card.

It's made with QuickNES by Shay Green (blargg), from the frank-nes fork (LGPL-2.1-or-later), emu2413 by Mitsutaka Okazaki, TinyUSB (MIT) and OGX-Mini's Xbox pad drivers (MIT). The plugin is under the LGPL-2.1. The README and THIRD-PARTY.md have the full credits, and the source below has the changes made to QuickNES.

Source: https://github.com/plasticbugs/parrot-plugin-nes/tree/v0.6.0
