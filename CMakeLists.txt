# NES: NES games on the ColecoVision. Pick a .nes in the menu and press A:
# QuickNES runs it on the cart, and nescv sends each picture and the sound
# to the console as the Game Boy kernel's lists. RESET goes back to the menu.
#
#   cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
#   ninja -C build                      -> build/NES.CVP
#
# Copy NES.CVP into the card's /PLUGINS folder.
cmake_minimum_required(VERSION 3.13)

# the cart's SDK: the copy in sdk/ (sdk/README.md)
set(PARROTCART_SDK ${CMAKE_CURRENT_LIST_DIR}/sdk/firmware/revc)
set(PICO_BOARD_HEADER_DIRS ${PARROTCART_SDK}/cvcart_revc/boards)
set(PICO_BOARD cvcart_revc)
set(PICO_PLATFORM rp2350-arm-s)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
# the USB host: sdk/tinyusb (TinyUSB 0.21 and its fixes since), not the pico-sdk's 0.18
include(${PARROTCART_SDK}/sdk/cvpad_tinyusb.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/cmake/pico_sdk_import.cmake)

project(nes C CXX ASM)
pico_sdk_init()
include(${PARROTCART_SDK}/sdk/cvplugin.cmake)

# The same source makes the same file, whenever it's built: the compiler's
# __DATE__ and __TIME__ (the build date in the binary info) come from
# SOURCE_DATE_EPOCH, fixed here at the build's day, 2026-11-28.
set(BUILD_EPOCH 1795867200)
set(CMAKE_C_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})
set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})

set(Q ${CMAKE_CURRENT_LIST_DIR}/vendor/quicknes)
file(GLOB QSRC ${Q}/core_quicknes/*.cpp ${Q}/emu2413/*.cpp)
# vendored: its own warnings aren't ours to fix
set_source_files_properties(${QSRC} PROPERTIES COMPILE_OPTIONS "-w")
# ours: nes_data.h's four-character tags aside
set_source_files_properties(src/nes.cpp src/nescv.c PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wno-multichar")
# Built for size, so that the card's writer (fsro's, about 16K in 0.6.0)
# leaves QuickNES its heap: the saves, the card's file system, and the parts
# of QuickNES that don't run every frame (files, save states, the APU's
# state, the sound buffers this plugin doesn't use, and the VRC7's sound
# chip, of which only the registers are written).
set_source_files_properties(src/nessave.c src/nessqueeze.c PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Os")
set_source_files_properties(${CVSDK_REVC}/sdplayer/fsro.c PROPERTIES COMPILE_OPTIONS "-Os")
set_source_files_properties(${PARROTCART_SDK}/midihello/vdp.c PROPERTIES COMPILE_OPTIONS "-Os")   # (the messages before the game)
set(QCOLD emu2413/emu2413.cpp emu2413/emu2413_state.cpp core_quicknes/nes_vrc7.cpp core_quicknes/nes_state.cpp core_quicknes/apu_state.cpp
    core_quicknes/nes_file.cpp core_quicknes/abstract_file.cpp core_quicknes/data_reader.cpp core_quicknes/nes_cart.cpp
    core_quicknes/effects_buffer.cpp core_quicknes/multi_buffer.cpp core_quicknes/nes_buffer.cpp
    core_quicknes/nes_effects_buffer.cpp core_quicknes/blip_buffer.cpp)
list(TRANSFORM QCOLD PREPEND ${Q}/)
set_source_files_properties(${QCOLD} PROPERTIES COMPILE_OPTIONS "-w;-Os")

set(NES_VERSION 0.6.3)
# What a save state says it was made by: the first version with its layout
# (QuickNES's Nes_State as it lies in memory). Change it to NES_VERSION when
# vendor/quicknes or the compiler's flags change that, and only then: a state
# with another tag doesn't load.
set(NES_STATE_TAG 0.6.1)
add_executable(nes src/nes.cpp src/nescv.c src/nessave.c src/nessqueeze.c ${PARROTCART_SDK}/midihello/vdp.c ${QSRC})
target_compile_definitions(nes PRIVATE NES_STATE_TAG="${NES_STATE_TAG}")
target_include_directories(nes PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src ${PARROTCART_SDK}/midihello)
target_include_directories(nes SYSTEM PRIVATE ${Q}/core_quicknes ${Q}/emu2413)
# NO_UNALIGNED_ACCESS: else the PPU's unaligned 32-bit accesses may become
# LDRD/STRD, which fault (vendor/quicknes/VENDORED.md). QNES_EXT_TILE_CACHE:
# a CHR ROM's tile cache where nes.cpp says.
target_compile_definitions(nes PRIVATE NO_UNALIGNED_ACCESS QNES_EXT_TILE_CACHE)
# NESCV_HEAL: each list sends a register and a slice of VRAM again, so a byte
# the console read wrong off the bus is gone within a second or two (nescv.h).
target_compile_definitions(nes PRIVATE NESCV_HEAL)
# -DNES_NESCV_020=ON: nescv's slot choice as 0.2.0 and 0.4.0 had it (nescv.c:
# no refresh, a full third overwrites a slot on screen), to compare on the
# console
option(NES_NESCV_020 "nescv as NES 0.2.0 had it" OFF)
if (NES_NESCV_020)
  target_compile_definitions(nes PRIVATE NESCV_020)
endif()
# RAM for QuickNES's heap (the plugin runs from SRAM: code is heap lost).
# QuickNES's one fprintf (stderr: an unsupported mapper, which nes.cpp
# shows) brings in newlib's whole printf and stdio, 19K that write nowhere:
# nes.cpp's __wrap_fprintf instead. And the SDK's printf without floats
# (nothing here prints one).
target_link_options(nes PRIVATE -Wl,--wrap=fprintf)
target_compile_definitions(nes PRIVATE PICO_PRINTF_SUPPORT_FLOAT=0 PICO_PRINTF_SUPPORT_EXPONENTIAL=0)
# -DNES_CACHE_SPARE=40000: a CHR RAM's tile cache in the PSRAM whatever the
# heap has (nes.cpp's CACHE_SPARE), to try that way on the console
if (NES_CACHE_SPARE)
  target_compile_definitions(nes PRIVATE CACHE_SPARE=${NES_CACHE_SPARE})
endif()
cvframes_use(nes)
cvframes_serve2(nes)   # core 1's bus loop acts on two samples of the pins that agree (sdk/cvfserve.S)
cvframes_controller2(nes)   # the kernel reads controller 2 too: player 2 (cvf_input2)
cvsd_use(nes)
cvpsram_use(nes)
cvpad_use(nes)                              # USB game pads: the port is a host
pico_enable_stdio_usb(nes 0)
pico_enable_stdio_uart(nes 0)
cvcart_plugin(nes ID parrotcart.nes NAME "NES" VERSION ${NES_VERSION} BY "Parrot Cart"
              HOME /NES OPENS .nes USES usb-host psram ICON src/nes_icon.txt FILE_ICON src/nes_file_icon.txt HEAP
              ROOM 52200           # QuickNES's memory (50,116 bytes for a game with CHR RAM) and the 2,048
                                   # its tile cache leaves (CACHE_SPARE): that cache stays on the heap
              README CART-README.md)
