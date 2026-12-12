Changes since 0.4.14:

- Two players with any mix of controllers: the ColecoVision controllers in ports 1 and 2, and two USB pads.
- Hold Select (minus) on a USB pad and press R to make it player 2, or L to make it player 1. One pad is enough to be player 2.
- The Switch 2 Pro Controller works, plugged in with a cable.
- New USB pads work as soon as the cart's firmware knows them (firmware 1.17 and later), without a new version of this plugin.
- When the cart's light is turned off in the menu (firmware 1.18), it stays off while you play.
- Files stored on the card in more than 1,024 pieces open now.

It's made with QuickNES by Shay Green (blargg), from the frank-nes fork (LGPL-2.1-or-later), emu2413 by Mitsutaka Okazaki, TinyUSB (MIT) and OGX-Mini's Xbox pad drivers (MIT). The plugin is under the LGPL-2.1. The README and THIRD-PARTY.md have the full credits, and the source below has the changes made to QuickNES.

Source: https://github.com/plasticbugs/parrot-plugin-nes/tree/v0.5.1
