Changes since 0.4.11:

- Fixes the full-screen flashes and most of the stray lines on consoles without the Super Game Module.
- When the console misreads a byte from the cart, the stray line or wrong colour it leaves now goes away by itself within a second or two.
- More USB pads work: Xbox 360, Xbox One and Series pads, and the Logitech F310 in either mode. Pads that showed up but never sent their buttons work now too. The Xbox pad support is ported from OGX-Mini (MIT).

It's made with QuickNES by Shay Green (blargg), from the frank-nes fork (LGPL-2.1-or-later), emu2413 by Mitsutaka Okazaki, TinyUSB (MIT) and OGX-Mini's Xbox pad drivers (MIT). The plugin is under the LGPL-2.1. The README and THIRD-PARTY.md have the full credits, and the source below has the changes made to QuickNES.

Source: https://github.com/plasticbugs/parrot-plugin-nes/tree/v0.4.14
