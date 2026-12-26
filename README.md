# NES

This plugin plays NES games on the ColecoVision.

## Setup

Copy `NES.CVP` into the `/PLUGINS` folder on the card. Put your `.nes` files in `/NES`, or anywhere else on the card. Pick one in the menu to play it.

USB pads need a powered hub on the cart's USB port, because the cart can't power them. A Switch Pro Controller, an 8BitDo pad in Switch mode, or a plain HID pad works.

## Controls

On the ColecoVision controller:

- The joystick is the D-pad.
- Left fire is B, and right fire is A.
- Keypad # is Start, and keypad * is Select.
- Keypad 2 and 8 move the view up and down by 8 lines. These and the next three are on the controller in port 1.
- Keypad 5 puts the view back where it started.
- Keypad 3 switches between 192 lines at full size and 224 lines squeezed to fit.
- Keypad 0 switches between smooth scrolling and scrolling by tiles.
- Hold keypad 7 for a second to save the game's state. Hold keypad 9 for a second to load it.
- Press RESET on the console to go back to the menu, or hold both fire buttons and \* for 2 seconds (Select and Start on a USB pad).

On a USB pad:

- The D-pad or the left stick is the D-pad.
- The right face button is A, and the bottom one is B, as on a Nintendo pad.
- Plus is Start, and minus is Select.
- L and R move the view up and down.
- The left face button (Y on a Nintendo pad) puts the view back where it started.
- The top face button (X on a Nintendo pad) switches the scrolling.
- Hold ZL for a second to save the game's state. Hold ZR for a second to load it.

## Two players

- Player 1 has the ColecoVision controller in port 1, or the first USB pad.
- Player 2 has the controller in port 2, or the second USB pad. Any mix works.
- To make a USB pad player 2, hold Select (minus) on it and press R. To make it player 1, hold Select and press L. The other pad becomes the other player. With only one pad, this lets one person use the pad and the other a ColecoVision controller.

## Notes

- The TV shows 192 of the NES's 240 lines. Use keypad 2, 8 and 5 to see the rest, or keypad 3 to squeeze 224 lines in. Those are the lines most TVs showed.
- Squeezing leaves out one line in seven, so small text looks a little rougher. Games that scroll up or down can update the picture less often. Keypad 2, 8 and 5 do nothing while it's squeezed.
- Smooth scrolling moves the way the NES does. Scrolling by tiles moves 8 pixels at a time, but the picture updates more often.
- A game with a battery keeps its save in a .sav file next to the .nes file, with the same name. It's the plain battery RAM, so saves move between the cart and emulators or flash carts.
- The cart writes the save a second or two after the game changes it, and again when you go back to the menu. Wait a few seconds after saving before you turn the console off, or press RESET first.
- /NES/Saves.jnl keeps a save safe if the power goes off while it's being written. Leave it on the card.
- A .sav of the wrong size is left alone, and the game starts without it.
- Each game has one save state, in a .state file next to the .nes file. Saving again replaces it.
- The game stops for a moment while a state is saved or loaded. Then the screen says STATE SAVED, STATE LOADED, NO STATE TO LOAD, STATE NOT SAVED or STATE NOT LOADED.
- A state loads only in the same game. States from version 0.6.1 still work. A .state of the wrong size is left alone, so delete it to save a new one.
- Loading a state brings back the game's battery RAM too, and the .sav is written a second or two later.
- Sampled (DMC) sound doesn't play.

## Credits

- QuickNES, from Nes_Emu 0.7.0 by Shay Green (blargg), in the frank-nes fork, under the LGPL-2.1-or-later. The source is at https://github.com/rh1tech/frank-nes
- emu2413 by Mitsutaka Okazaki, changed for VRC7 by xodnizel, under its own permissive license.
- TinyUSB by Ha Thach, under the MIT license. The source is at https://github.com/hathach/tinyusb
- OGX-Mini's Xbox pad drivers by wiredOpposite, OpenStickCommunity, Jason Skuby and Ryan Wendland, under the MIT license. The source is at https://github.com/wiredopposite/OGX-Mini
- The plugin itself is by Parrot Cart. Its source, with the changes made to QuickNES, is linked next to its download.

NES is a trademark of its owner. This plugin isn't made or approved by them.

## Build it yourself

You need the Raspberry Pi Pico SDK 2.1.1, an Arm GNU toolchain, CMake,
Ninja, Python 3, sjasmplus and picotool. Releases are built with the Arm
GNU Toolchain 9-2019-q4 (GCC 9.2.1) and picotool 2.3.1. With those you get
the same file, byte for byte.

```sh
cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
ninja -C build
```

This makes `build/NES.CVP`. Copy it into the `/PLUGINS` folder on the card.

On Ubuntu, `tools/ci/setup.sh` installs the same tools that GitHub uses to
build each release.

`CART-README.md` is the text the cart shows on the plugin's page. It is
the start of this README.

## License

The plugin is under the GNU LGPL, version 2.1 (`LICENSE`).
`THIRD-PARTY.md` lists the parts that came from elsewhere, and their
licenses.
