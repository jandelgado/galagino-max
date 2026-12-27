![galaginomax logo](logos/maxlogo.png)

Arcade emulator for the ESP32 with a 240x320 SPI display and for the RP2350 (Raspberry Pi Pico 2 W,
Waveshare RP2350-PiZero) over HDMI. Fork of Galagino, now with **152 games**.

Using compression, galagino**max** can **squeeze up to 112 games into the classic ESP-WROOM-32's 4 MB 
of flash**, and up to 104 into the 4 MB of the Pico 2 W. You can also **have all 152 games in flash, with some ROMs downloaded on demand**. No need for more flash or PSRAM.

* **New platforms and games:**
  * Atari DVG/AVG vector machines: Asteroids, Asteroids Deluxe, Star Wars, Battle Zone, Lunar Lander, Tempest, Space Duel,
     Gravitar, Major Havoc, Black Widow. With HDMI on the HSTX pins (Pico 2 W), the vector games use the higher
     resolution.
  * More Atari classics: Centipede, Missile Command, Tetris, Millipede, Crystal Castles
  * Sega System 1 and 2: Pitfall II, Flicky, Wonder Boy, Mister Viking, Up'n Down, Star Jacker,
    Choplifter. 
  * Williams: Defender, Robotron, Joust, Sinistar, Bubbles
  * Midway MCR: Tron, Discs of Tron, Tapper, Satan's Hollow
  * Gottlieb: Q*bert, Faster, Harder, More Challenging Q*bert, Krull, Tylz
  * Data East DECO Cassette: Boulder Dash
  * Bally Astrocade: Gorf
  * SNK: Vanguard, Vanguard II, HAL21, Ikari Warriors, T.N.K III, ASO
  * **more highlights:** Contra, Zaxxon, Bubble Bobble, 1943, Ghosts'n Goblins, Commando, Mario Bros., Moon Patrol, Arkanoid, Green Beret, Track & Field, Yie Ar Kung-Fu, Pole Position, Pole Position II.
* **Bonus: native ports** of Marble Madness (arcade) and H.E.R.O. (Atari 2600) run as C++ rewrites with
  graphics and levels from the original ROM.
* **New CPUs:** Intel 8088 (Q*bert), Fujitsu MB88xx (Namco 54xx sound MCU), Zilog Z8002 (Pole Position, Pole Position II).
* **New sound hardware:** POKEY, TMS5220, S14001A, Votrax SC-01, VLM5030, YM2203 FM, Astrocade,
  Exidy 6840, HC-55516 CVSD. C64 SID music for games whose arcade sound is not emulated.
* **Smoother video:** smoother scrolling and less sprite wobble. Wide playfields pan with the
  player (Mario Bros., Marble Madness, Solomon's Key, Motoracer USA).
* **Performance optimizations** so heavy games reach 60 Hz.
* Bootup "self-test", FPS display, new [menu styles](#menu-styles).
* **Fast, portable ROM conversion.** Converts games in parallel and uses 
  [uv](https://docs.astral.sh/uv/) to ease the setup.
* ESP32 version builds on ESP-IDF SDK now, no Arduino or FastLED dependencies needed.

<p>
  <img src="images/galagino_cabinet.jpg" height="340" alt="Galagino cabinet">
  <img src="images/pizero.webp" height="340" alt="Waveshare RP2350-PiZero">
  <img src="images/rp2350_hstx_top.webp" height="340" alt="Pico 2 W with DVI Sock, top">
  <img src="images/rp2350_hstx_back.webp" height="340" alt="Pico 2 W with DVI Sock, bottom">
</p>

From left to right: the [original Galagino build](https://github.com/harbaum/galagino) by Till
Harbaum, a Waveshare RP2350-PiZero with the Nunchuk wires connected, and a Raspberry Pi Pico 2 W
with a soldered Adafruit DVI Sock on the HSTX pins (top and bottom).

## ESP32 vs RP2350

The following table gives an overview of per-platform features:

| Feature         | ESP32                                 | RP2350 Pico 2 W                               | RP2350 Waveshare PiZero                 |
| ---             | ---                                   | ---                                           | ---                                     |
| SPI TFT 240x320 | yes                                   | planned                                          | planned                                    |
| HDMI (DVI)      | no                                    | 640x480 60 Hz, HSTX, adapter on GPIO 12..19   | 640x480 60 Hz, PIO, onboard socket      |
| VGA      | no                                    | planned   | planned      |
| Vector games    | scaled to the TFT                     | native 640x480                                | scaled up from 256x288                  |
| Audio           | built-in DAC, ES8311 codec (FNK0104)  | over HDMI                                     | over HDMI                               |
| Bluetooth pad   | via galagino controller (I2C)         | built in, tested with 8BitDo SN30 Pro         | via galagino controller (set pins)      |
| Wired input     | GPIO, Nunchuk, galagino controller    | same                                          | same              |
| Frame rate      | 60 Hz (80 MHz SPI), 30 Hz (40 MHz)    | 60 Hz                                         | 60 Hz                                   |
| Games in flash  | up to 112 (4 MB), all 152 (S3, 16 MB) | up to 104 (4 MB)                              | all 152 (16 MB)                         |
| ROM downloads   | yes, WiFi                             | yes, WiFi                                     | no                                      |
| Toolchain       | PlatformIO, ESP-IDF 6.1               | pico-sdk 2.2.0, CMake, no PlatformIO          | same as Pico 2 W                        |
| Flashing        | USB serial                            | UF2 file onto the USB drive                   | same as Pico 2 W                        |

## Prior work and credits

This builds on a lot of other people's great work.

* [harbaum/galagino](https://github.com/harbaum/galagino) (Till Harbaum): the original ESP32
  arcade emulator. Galaga, Pac-Man, Donkey Kong, Frogger, Dig Dug, 1942 and the rest of the first
  games. Uses the Z80 core of [Marat Fayzullin](https://fms.komkon.org/).
* [speckhoiler/galagino](https://github.com/speckhoiler/galagino): PlatformIO port, the CYD in
  an Arcade Galaga Micro Player build.
* [galagino/galagino](https://github.com/galagino/galagino): the repo this fork started from.
  Moon Cresta, Scramble, Super Cobra. Bluetooth controller over I2C with several fire buttons, ESP32-S3 16 MB board with external DAC (ES8311), 240 px
  portrait and landscape-on-portrait games, Time Pilot sprite multiplexing, Gyruss drums, display
  flip/invert fixes, Linux ROM conversion scripts, game selection in `platformio.ini` (now `firmware.toml`).
* [Alby1970](https://github.com/Alby1970): Bombjack, Mr. Do!, Pengo, Donkey Kong Jr.,
  Donkey Kong 3, Star Force.
* [SurvivalHacking/galagino3](https://github.com/SurvivalHacking/galagino3): Gyruss, Lady Bug,
  Ms. Pac-Man, Time Pilot, Tutankham, Space Invaders, Galaxian, ESP32-2432S024 support.
* [SurvivalHacking/spinnerino](https://github.com/SurvivalHacking/spinnerino): Phoenix.
* [VirtualClaudioBoy/GalaginoPlus](https://github.com/VirtualClaudioBoy/GalaginoPlus): Pooyan,
  Donkey Kong 3 sound, 48 game build.
* [BaasPierre/GalaginoPlusXT](https://github.com/BaasPierre/GalaginoPlusXT): new games for
  GalaginoPlus
* [galagino/galagino-controller](https://github.com/galagino/galagino-controller): the
  Bluetooth controller, read over I2C.
* [aedile/PELLETINO](https://github.com/aedile/PELLETINO) /
  [QUALIFIER](https://github.com/aedile/QUALIFIER): Pole Position machine model, custom chip
  protocols and sound.
* [FabGL](https://github.com/fdivitto/FabGL): i8086 core (MIT), basis of the 8088 core.
* [LZMA SDK](https://www.7-zip.org/sdk.html) (Igor Pavlov): decompression of ROM data.
* [MAME](https://www.mamedev.org/): the reference; Z8000 core by Juergen Buchmueller and
  Ernesto Corvi, basis of the Z8002 core
* [PicoDVI](https://github.com/Wren6991/PicoDVI) (Luke Wren): libdvi, basis of the PIO TMDS
  serialiser (BSD-3-Clause).
* [PicoPlus-devel/pico-galagino](https://github.com/PicoPlus-devel/pico-galagino): HDMI encoding,
  picture scaling and RP2350-PiZero HDMI pins.
* [pico-examples](https://github.com/raspberrypi/pico-examples) (Raspberry Pi): basis of the HSTX
  DVI setup.
* [ymfm](https://github.com/aaronsgiles/ymfm) (Aaron Giles): basis of the YM2203 and YM3526 FM
  sound.
* TinySID from [Rockbox](https://www.rockbox.org/) (Tammo Hinrichs, Rainer Sinsch): basis of the
  SID sound.
* [asig/kosmos-cp1](https://github.com/asig/kosmos-cp1): basis of the 8048 core.
* [Marble Love](https://github.com/magno73/marble-love): Marble Madness game logic.
* [Bluepad32](https://github.com/ricardoquesada/bluepad32) (Ricardo Quesada) and
  [BTstack](https://github.com/bluekitchen/btstack): Pico 2 W gamepad.
* Espressif's es8311 driver: audio DAC setup.
* oraQuadra Nano arcade emulator: the Lady Bug port.

## License

GPLv3, see [LICENSE](LICENSE). Some parts keep their own license, listed in
[NOTICE.md](NOTICE.md).

## Hardware

### ESP32

Any ESP32 board with a 240x320 ILI9341 or ST7789 display, a speaker and a stick with one fire
button works. Pins and display type are set in `config_local.h` or `platformio.ini`.

Supported boards (`source/platformio.ini`, `[board_*]`):

| Board                     | Env prefix       | Notes                                              |
| ---                       | ---              | ---                                                |
| AZ-Delivery DevKit V4     | `azdelivery`     | Original galagino wiring, own pins in `config_local.h` |
| CYD ESP32-2432S028R       | `cyd2432s028r`   | ILI9341, 40 MHz SPI                                |
| Freenove FNK0103F         | `fnk0103f`       | ILI9341, 40 MHz SPI                                |
| Freenove FNK0103B         | `fnk0103b`       | ST7789, 80 MHz SPI                                 |
| Freenove FNK0104 (S3)     | `fnk0104`        | ESP32-S3, 16 MB flash, ES8311 DAC, all games built in |
| Hand-wired CYD (JC2432W328C) | `cydmanual`   | ST7789, 80 MHz SPI, pins in `boards/cyd_manual.h`  |

Env names are `<board>-<mode>`. Modes: `local` (76 games), `max` (100+ games at once), `remote` (flash + WiFi download), `full` (16 MB, everything in flash). Board mounted with the USB connector up: `BOARD_USBUP` in `config_local.h`.

Builds and sources:

* Original build with PCB: [harbaum/galagino](https://github.com/harbaum/galagino).
* 3D printed build by John Bradnam (this is my build. I recommend to soldier the cables to avoid 
  contact problems): [hackster.io](https://www.hackster.io/john-bradnam/galagino-esp32-arcade-355dde).
* 3D printed Cheap Yellow Display (CYD) cabinet by Gavin Knight:
  [hackster.io](https://www.hackster.io/dynamight/cyd-galagino-arcade-cabinet-369ce9).
* Galagino CYD based handheld: [hackster.io](https://www.hackster.io/dynamight/cyd-galagino-handheld-7c796c)
*  CYD in an Arcade Galaga Micro Player:
  [speckhoiler/galagino](https://github.com/speckhoiler/galagino) README, with schematics.
* Freenove boards: [Freenove_ESP32_Display](https://github.com/Freenove/Freenove_ESP32_Display),
  [Freenove_ESP32_S3_Display](https://github.com/Freenove/Freenove_ESP32_S3_Display).

### RP2350

The RP2350 boards show the games on a TV or monitor: 640x480 at 60 Hz, with sound, over an HDMI
cable. There is no HDMI chip on the board. The RP2350 generates the DVI signal itself (plus the
audio that HDMI adds) on eight GPIOs, which are wired to the HDMI socket through resistors. The
eight GPIOs form four differential pairs: three data lanes (D0, D1, D2) and one clock (CK).

Which GPIOs the socket is wired to decides how the firmware produces the signal:

* **GPIO 12..19:** the RP2350 has a peripheral for fast serial output on these pins, called HSTX.
  The Pico 2 W setup uses it.
* **Any other GPIOs:** HSTX only works on GPIO 12..19, so the firmware uses PIO (programmable
  I/O) instead. The Waveshare RP2350-PiZero needs this.

#### DVI on HSTX (Pico 2 W)

The Pico 2 W has no video socket, so you have to add one. The tested part is the
[Adafruit DVI Sock for Pico](https://www.adafruit.com/product/5957), a small board with the HDMI
socket and the resistors on it. Wire it to these pins:

| Pico 2 W pin | GPIO | HDMI signal |
| ---          | ---  | ---         |
| 16           | 12   | D0+         |
| 17           | 13   | D0-         |
| 18           | GND  | GND         |
| 19           | 14   | CK+         |
| 20           | 15   | CK-         |
| 21           | 16   | D2+         |
| 22           | 17   | D2-         |
| 23           | GND  | GND         |
| 24           | 18   | D1+         |
| 25           | 19   | D1-         |

How it works: the game is drawn into a frame buffer in RAM. The CPU scales it to the screen line
by line, and DMA hands each line to HSTX, which encodes it and sends it out on the eight pins.
Vector games are drawn directly at 640x480, so their lines are sharp.

Input is a Bluetooth gamepad, tested with an 8BitDo SN30 Pro. For wired input, build with one of
these defines instead:

* `NUNCHUCK_INPUT`: Nunchuk on I2C, GPIO 20 (SDA) and 21 (SCL)
* `GALAGINO_CONTROLLER`: galagino controller on the same two pins
* `GPIO_BUTTONS`: buttons on GPIO 2..7

The default pins are in `source/src/boards/pico2w_dvi.h`. Override them in `config_local.h`.

The board has 4 MB flash. It can use WiFi to download games that are not in flash.

| Board                         | Env                    | Notes                                 |
| ---                           | ---                    | ---                                   |
| Raspberry Pi Pico 2 W + DVI   | `pico2w_dvi-local_bt`  | 72 games in flash                     |
| Raspberry Pi Pico 2 W + DVI   | `pico2w_dvi-max_bt`    | Most games in flash: 104              |
| Raspberry Pi Pico 2 W + DVI   | `pico2w_dvi-remote`    | 40 games in flash, the rest over WiFi |
| Adafruit Feather RP2350 + DVI | `feather_rp2350-local` | Untested. GPIO buttons, no radio      |

Envs are rows of `[envs]` in `source/firmware.toml`, as on the ESP32.

#### DVI on PIO (Waveshare RP2350-PiZero)

This board already has an HDMI socket, so there is no video wiring to do: plug in the cable. The
socket is connected to GPIO 32..39 through 200 Ω resistors:

| GPIO   | HDMI signal |
| ---    | ---         |
| 32, 33 | D2+, D2-    |
| 34, 35 | D1+, D1-    |
| 36, 37 | D0+, D0-    |
| 38, 39 | CK+, CK-    |

How it works: the CPU encodes each line with the TMDS encoder built into the RP2350. DMA then
feeds three PIO state machines, one per data lane, which send the bits out. A fourth one
generates the clock. Vector games are drawn at 256x288 and scaled up, so they look less sharp
than on the Pico 2 W.

Input is a Nunchuk on the 40-pin header: SDA on GPIO 2 (header pin 3), SCL on GPIO 3 (pin 5),
plus 3V3 and GND. The stick moves, Z is FIRE, C is coin/start. To use buttons instead, build with
`DEFINES="GPIO_BUTTONS"` and connect each button between its GPIO and ground (not tried on the
board yet):

| Button | left | right | up  | down | FIRE | START | COIN |
| ---    | ---  | ---   | --- | ---  | ---  | ---   | ---  |
| GPIO   | 5    | 6     | 13  | 26   | 16   | 17    | 27   |

A galagino controller can replace the Nunchuk on the same two pins (not tried on the board yet):
`DEFINES="GALAGINO_CONTROLLER GALAGINO_CONTROLLER_SDA=2 GALAGINO_CONTROLLER_SCL=3 GALAGINO_CONTROLLER_USE_I2C_PORT1"`

The default pins are in `source/src/boards/waveshare_rp2350_pizero.h`.

The board has 16 MB flash and no radio, so there is no built-in Bluetooth and no game download.

| Env                              | Notes              |
| ---                              | ---                |
| `waveshare_rp2350_pizero-local`  | 72 games in flash  |
| `waveshare_rp2350_pizero-full`   | All games in flash |

#### Screen rotation (portrait monitor)

Most games are upright pictures, so they fit a monitor turned into portrait much better. Both
HDMI variants can rotate the picture:

```
make build ENV=waveshare_rp2350_pizero-local DEFINES="DVI_ROTATE=90"
```

or `#define DVI_ROTATE 90` in `config_local.h`.

| `DVI_ROTATE` | Turn the monitor |
| ---          | ---              |
| 0 (default)  | not at all       |
| 90           | counterclockwise |
| 270          | clockwise        |

A 224x288 game then fills 448x576 of the 640x480 signal with square pixels, instead of 448x432
stretched sideways. Set the monitor to 4:3 or "keep aspect", else it stretches the picture.

The price: moving content can show a diagonal tear, games are at most 240 columns wide (as on
the ESP32), and vector games look less sharp on the Pico 2 W.

## Build and flash

### Tools and ROMs (both platforms)

The builds run on Linux and macOS (Windows: see [ESP32](#build-for-esp32)). All tools come from
[devbox](https://www.jetify.com/devbox), listed in `devbox.json`: Python, uv, the Arm compiler,
CMake, Ninja and picotool. uv runs the pinned PlatformIO and esptool, nothing to install.

1. Install devbox (`curl -fsSL https://get.jetify.com/devbox | bash`) and git.
2. Get the source and enter the shell (the first start downloads the tools):

   ```sh
   git clone https://github.com/jandelgado/galagino-max.git
   cd galagino-max
   devbox shell
   ```

   All commands below run in this shell. Without devbox install
   [uv](https://docs.astral.sh/uv/) and the platform tools listed in the chapters below.
3. Put the ROM zips and optional SID files into [romszip/](romszip/) (see [ROMs](#roms)).
4. Convert them:

   ```sh
   romconv/convert.sh            # every game
   romconv/convert.sh galaga dkong  # only these
   ```

   See [romconv/README.md](romconv/README.md). A build needs every game of its lists converted:
   remove games you have no ROMs for from `[games]` in `source/firmware.toml` (see
   [Game lists](#game-lists)). Rerun the conversion after editing `firmware.toml`.

### Build for ESP32

Toolchain: [PlatformIO](https://platformio.org/) 6.1.19, run by uv through `source/tools/pio`
(on the devbox `PATH` as `pio`). Only uv and make are needed. The first build downloads ESP-IDF
6.1 and the Xtensa compiler into `~/.platformio`; this takes a while. The firmware uses ESP-IDF,
no Arduino core; details in [source/BUILD.md](source/BUILD.md).

1. Pick the env for your board from the [ESP32 table](#esp32): `<board>-<mode>`.
2. Build, flash and open the serial monitor, from `source/`:

   ```sh
   cd source
   make envs                       # list envs
   make build ENV=fnk0103f-local   # build only
   make azdelivery-max             # build, upload, open the serial monitor
   ```

   `make` finds the board at `/dev/ttyUSB0` or `/dev/ttyACM0`; `DEVICE=1` takes the second
   one.
3. On Linux, upload needs access to the serial port: add yourself to the `dialout` group
   (`uucp` on Arch) and log in again. A board that does not enter upload mode on its own needs
   BOOT held while the upload starts.

Windows (untested): install uv, convert the ROMs with `romconv\convert.bat`, then build and
upload in `source\` with `tools\pio run -e <env> -t upload`.

### Build for RP2350

Toolchain: the Raspberry Pi [pico-sdk](https://github.com/raspberrypi/pico-sdk) 2.2.0 with
[FreeRTOS](https://github.com/FreeRTOS/FreeRTOS-Kernel) V11.3.2 and, for the Bluetooth pad,
[Bluepad32](https://github.com/ricardoquesada/bluepad32) 4.2.0. Built with CMake and Ninja by
`source/ports/rp2350/build.sh` (called by `make`), no PlatformIO. devbox has all build tools.
Without devbox install CMake 3.13 or newer, Ninja, `arm-none-eabi-gcc`, `picotool`, `uv` and
Python 3.11 or newer.

1. Get the SDKs once, into `sdks/` of the repository (git-ignored, about 500 MB):

   ```sh
   cd source
   make sdks
   ```

   SDKs elsewhere: set `PICO_SDK_PATH`, `FREERTOS_KERNEL_PATH` and `BLUEPAD32_PATH`, or link
   `sdks` to their directory.
2. Build, in `source/`:

   ```sh
   make build ENV=pico2w_dvi-local_bt   # build only
   make pico2w_dvi-local_bt             # build, upload with picotool, open the serial monitor
   ```

   PiZero: `ENV=waveshare_rp2350_pizero-full`, or `make waveshare_rp2350_pizero-full`.

   The image is `source/ports/rp2350/build/pico2w_dvi-local_bt/GALAGINOMAX_v1.0.0.uf2`.
   `GAMES=` replaces the env's games, `DEFINES=` adds defines, e.g.
   `make build ENV=pico2w_dvi-local_bt GAMES=galaga,dkong DEFINES="NUNCHUCK_INPUT"`.
3. Flash: `make pico2w_dvi-local_bt` uploads with picotool; it reboots a running Pico into
   BOOTSEL first (on Linux picotool needs its udev rules or root). Without picotool: hold BOOTSEL
   on the Pico while plugging in USB, a drive named `RP2350` appears, copy the `.uf2` file onto it.
4. Pico 2 W, pair the pad: the emulator scans for pads after boot. 8BitDo SN30 Pro: START+Y (Switch mode),
   then hold the pair button for 3 s. The pairing is stored in flash: next time the pad
   connects by itself. A = FIRE, SELECT = COIN, START = START, Home = menu.
5. Serial console (log, crashes): USB serial at `/dev/ttyACM0`, any terminal program.

Downloading games (`pico2w_dvi-remote`) works as on the ESP32, see
[Downloading ROMs](#downloading-roms).

## Configuration

### Game lists

A game is built in with an `ENABLE_<GAME>` define. `source/firmware.toml` groups the games in
lists (`[games]`), and each mode picks lists (`[modes]`); every env of `[envs]` names its mode:

| List                  | Games | Used by                                                       |
| ---                   | ---   | ---                                                           |
| `[games] core`        | 40    | All modes except `max` and `max_bt`. In `remote` these are the only games in flash |
| `[games] 4mb`         | 36    | `local` and `full`: with `core` they fit 4 MB flash. Downloaded in `remote` |
| `[games] 16mb`        | 76    | `full` only (16 MB flash). Downloaded in `remote`             |
| `[games] max`         | 112   | `max` only (ESP32). Overlaps the lists above, smallest games first |
| `[games] max_bt`      | 104   | `max_bt` only (Pico 2 W), as `max`                            |

Modes: `local` = core + 4mb (76 games, 4 MB). `max` = the max list (4 MB). `full` = core + 4mb +
16mb (16 MB). `local_bt` = local without `bublbobl`, `digdug2`, `baluba`, `esb` (72 games, Pico 2 W
and PiZero `local`: on the Pico the Bluetooth stack takes 406 KB of flash and RAM).
`max_bt` = the max_bt list (Pico 2 W, 4 MB).
`remote` = core in flash, 4mb + 16mb downloaded.

To change the set, edit the lists. `max` and `max_bt` hold as many games as fit: `romconv/dev/games_max.py`
picks them. ROM-convert only the games you enable. Games that are not
converted cannot be built in.

### Local settings

Keep personal settings out of `config.h`. Put them in `source/src/config_local.h`. The file is
git-ignored and included first by `config.h`, in ESP32 and RP2350 builds alike: keep pins of
one board out of it when you build for another. Precedence: build flags (`platformio.ini`,
`DEFINES=`), then `config_local.h`, then the board profile, then `config.h` defaults.

Example `config_local.h`:

```c
#define MASTER_ATTRACT_GAME_TIMEOUT  60000 * 2
#define DEBUG_TIMING_FPS_HUD      // show emulation FPS at the bottom of the screen
#define GALAGINO_WIFI_SSID   "my-ssid"
#define GALAGINO_WIFI_PASS   "my-password"
#define GALAGINO_ASSETS_URL  "http://192.168.1.2:8080"

#define LED_PIN           16
#define SND_RIGHT_CHANNEL         // audio on GPIO 25 instead of 26

// own pins: skip the default board profile
#define USE_PIO_CONFIG
#define TFT_CS            5
#define TFT_DC            32
// ... remaining TFT_* and BTN_* pins
```

### Defines

Set in `config_local.h` (`#define X`), `[options]` of `firmware.toml` (every device build),
`platformio.ini` (`-D X`) or `DEFINES="X"` of the RP2350 `build.sh`.

| Define                                | Default          | Effect                                                    |
| ---                                   | ---              | ---                                                       |
| `BOARD_<NAME>`                        | per env          | Board profile `source/src/boards/<name>.h`: pins, display |
| `BOARD_USBUP`                         | off              | Board mounted USB connector up: flips the display         |
| `USE_PIO_CONFIG`                      | off              | Skip the default board profile, pins come from you        |
| `TFT_ILI9341`, `TFT_ST7789`           | ST7789           | Display controller                                        |
| `TFT_VFLIP`                           | off              | Display upside down                                       |
| `TFT_INVERT`                          | off              | CYD clones that show inverted colors                      |
| `TFT_SPICLK`                          | 40000000         | SPI clock. 40 MHz gives 30 Hz display, 80 MHz 60 Hz       |
| `TFT_SPI_PORT`                        | 2                | SPI peripheral: 2 = SPI2, 3 = SPI3 (was `TFT_SPI_HOST`)   |
| `LED_PIN`, `LED_BRIGHTNESS`           | off, 50          | WS2812 stripe, brightness 0..255                          |
| `SND_RIGHT_CHANNEL`                   | off              | Audio on GPIO 25 instead of 26                            |
| `SND_DIFF`                            | off              | Differential audio on GPIO 25 and 26                      |
| `NUNCHUCK_INPUT`                      | off              | Nunchuk on I2C instead of the controller (board pins)     |
| `GALAGINO_CONTROLLER`                 | per board        | I2C controller with extra buttons                         |
| `AUDIO_VOLUME`                        | 3                | Start volume, 1 (loudest) .. 30; EXTRA + up/down changes it |
| `HAL_AUDIO_ESP_DAC`, `HAL_AUDIO_ES8311` | per board      | Audio output: built-in DAC, ES8311 codec (ESP32-S3)       |
| `MASTER_ATTRACT_MENU_TIMEOUT`         | 20000            | Idle time in menu before a game starts (ms)               |
| `MASTER_ATTRACT_GAME_TIMEOUT`         | 300000           | Time until an attract game ends (ms)                      |
| `MASTER_ATTRACT_MENU_SHOW_COUNTDOWN`  | on               | Countdown bar in the menu                                 |
| `MASTER_ATTRACT_MENU_COUNTDOWN_BAR_COLOR565` | `0x1234`  | Bar color, byte-swapped RGB565                            |
| `NO_DOWNLOADS_IN_ATTRACT`             | 1                | Remote builds: attract starts only cached games           |
| `SILENT_ATTRACT_MODE`                 | on in ini        | Demo sounds off                                           |
| `MENU_FLAT`, `MENU_CYLINDER`, `MENU_FOCUS`, `MENU_FOCUS_HALF` | per board | See [Menu styles](#menu-styles)          |
| `BOOT_SELFTEST`                       | on in ini        | Arcade style boot screen, about 5 s                       |
| `DEBUG_TIMING_FPS_HUD`                | on in ini        | Emulation frame rate at the bottom of the screen          |
| `DEBUG_TIMING`                        | off              | Per-frame timing on serial                                |
| `MARIO_SCROLL`, `MARIO_SCALE`, `MARIO_CROP` | scroll     | Mario Bros.: fit 256 columns into 240                     |
| `BUBLBOBL_SCALE`, `_CROP`, `_SCALE_BORDER` | scale       | Bubble Bobble: fit 256 columns                            |
| `SOLOMON_SCALE`, `SOLOMON_SCROLL`     | crop             | Solomon's Key: fit the screen                             |
| `HERO_SCALE_Y`, `HERO_NTSC_COLORS`    | off              | H.E.R.O.: fill 288 rows, NTSC colors                      |
| `STARWARS_INVERT_Y`                   | off              | Star Wars: invert stick Y axis                            |
| `GALAGINO_WIFI_SSID`, `_PASS`, `GALAGINO_ASSETS_URL` | none | Remote builds, see [Downloading ROMs](#downloading-roms) |

### Menu styles

Define at most one. Default: `MENU_CYLINDER` on `fnk0103f`, `MENU_FOCUS` where it
runs, else `MENU_FLAT`.

| Define            | Selected logo | Other logos      | Logos visible | Boards                                         |
| ---               | ---           | ---              | ---           | ---                                            |
| `MENU_FLAT`       | 1x            | 1x               | 3             | all                                            |
| `MENU_CYLINDER`   | 1x            | on a drum        | 3             | all                                            |
| `MENU_FOCUS`      | 2x            | 1x               | 3 + 2 halves  | HDMI over HSTX (Pico 2 W + DVI Sock, Feather)  |
| `MENU_FOCUS_HALF` | 1x            | half size        | 5             | all                                            |

With the last two, logos grow and shrink as they scroll. `MENU_FOCUS` draws 640x480 and does not
work with `DVI_ROTATE`; on HDMI the other styles are stretched to fill the screen.

### Controls

* Volume: hold coin, push the stick up or down.
* Back to menu: hold coin for 3 seconds.
* Per game buttons: see the [game list](#games).

## ROMs

### BYOROMs (Bring your own ROMs)

No ROMs and no copyrighted data are included in this repository. Bring your own ROM files.
Use dumps from machines you own. Zip names must match the names in the [game list](#games).
Some games need a parent or BIOS zip, or a C64 `.sid` file from the
[HVSC](https://hvsc.c64.org/). Put them all in [romszip/](romszip/).

### Downloading ROMs

galagino**max** supports downloading ROMs over WiFi on demand. This allows to build an image
with fewer games built-in, and have others (the big ones) downloaded on demand over WiFi from your
private server. Downloaded data stays in a flash cache (ESP32: 1 MB, Pico 2 W: the free flash,
~1.3 MB), until evicted (oldest first). Menu entries not cached yet show a little `NET` marker in
the lower right area of the game's logo. That way, a 4 MB board **can host all 152 games at
once**. Use a `*-remote` env to build images with that feature enabled.


1. Set WiFi and server in `config_local.h`:

   ```c
   #define GALAGINO_WIFI_SSID   "my-ssid"
   #define GALAGINO_WIFI_PASS   "my-password"
   #define GALAGINO_ASSETS_URL  "http://192.168.1.2:8080"  // IP or DNS name. Currently no https
   ```

2. Convert: `romconv/convert.sh` writes one bundle per downloadable game to
   `galagino-server/data/g/<hash>`. The firmware embeds the hashes, so rebuild it after each
   conversion.
3. Serve the bundles, for example with Python:

   ```sh
   python3 -m http.server 8080 --directory galagino-server/data
   ```

4. Flash a `*-remote` env in `source/`: `make azdelivery-remote`, `make pico2w_dvi-remote`.

## Adding new machines

1. Write a ROM converter in `romconv/romconv/games/<name>.py` and register it in `registry.py`.
2. Add the machine class in `source/src/machines/<name>/`, derived from `machineBase` or from a
   machine specific base of the same board family (e.g. `frogger` for `anteater`): memory map,
   rendering, video state snapshot, audio.
3. Add a `MCH_<NAME>` menu entry (`machineBase.h`, `menu.cpp`, `machines.h`) and a 224x96 logo in
   `logos/<name>.png`.
4. Add `<name>` to a `[games]` list of `source/firmware.toml`.
5. Put the ROM zip in [romszip/](romszip/), run `romconv/convert.sh <name>`, build, test on the
   device.
6. Add a row to the [game list](#games).

## Games

| Game                           | Marquee                       | Screenshot                     | Notes |
| ---                            | ---                           | ---                            | ---   |
| Pac-Man (pacman.zip)           | ![Pac-Man marquee](/logos/pacman.png)       | ![Pac-Man screenshot](/images/pacman.gif)       |       |
| Galaga (galaga.zip)            | ![Galaga marquee](/logos/galaga.png)       | ![Galaga screenshot](/images/galagino.gif)     |       |
| Dig Dug (digdug.zip)           | ![Dig Dug marquee](/logos/digdug.png)       | ![Dig Dug screenshot](/images/digdug.png)       |       |
| Frogger (frogger.zip)          | ![Frogger marquee](/logos/frogger.png)      | ![Frogger screenshot](/images/frogger.png)      |       |
| Donkey Kong (dkong.zip)        | ![Donkey Kong marquee](/logos/dkong.png)        | ![Donkey Kong screenshot](/images/dkong.gif)        |       |
| 1942 (1942.zip)                | ![1942 marquee](/logos/1942.png)         | ![1942 screenshot](/images/1942.png)         | L1-Fire R1-Loop |
| Lizard Wizard (lizwiz.zip)     | ![Lizard Wizard marquee](/logos/lizwiz.png)       | ![Lizard Wizard screenshot](/images/lizwiz.png)       |       |
| Eyes (eyes.zip)                | ![Eyes marquee](/logos/eyes.png)         | ![Eyes screenshot](/images/eyes.png)         |       |
| Mr. TNT (mrtnt.zip)            | ![Mr. TNT marquee](/logos/mrtnt.png)        | ![Mr. TNT screenshot](/images/mrtnt.png)        |       |
| The Glob (theglobp.zip)        | ![The Glob marquee](/logos/theglob.png)      | ![The Glob screenshot](/images/theglob.png)      |       |
| Crush Roller (crush.zip)       | ![Crush Roller marquee](/logos/crush.png)        | ![Crush Roller screenshot](/images/crush.png)        |       |
| Ant Eater (anteater.zip)       | ![Ant Eater marquee](/logos/anteater.png)     | ![Ant Eater screenshot](/images/anteater.png)     |       |
| Bombjack (bombjack.zip)        | ![Bombjack marquee](/logos/bombjack.png)     | ![Bombjack screenshot](/images/bombjack.png)     |       |
| Mr. Do! (mrdo.zip)             | ![Mr. Do! marquee](/logos/mrdo.png)         | ![Mr. Do! screenshot](/images/mrdo.png)         |       |
| Bagman (bagmanm2.zip)          | ![Bagman marquee](/logos/bagman.png)       | ![Bagman screenshot](/images/bagman.png)       |       |
| Pengo (pengo.zip)              | ![Pengo marquee](/logos/pengo.png)        | ![Pengo screenshot](/images/pengo.png)        | Both sets in pengo.zip work; the Japanese one (pengoj) plays "Popcorn" and is preferred |
| MsPacman (mspacmab.zip)        | ![MsPacman marquee](/logos/mspacman.png)     | ![MsPacman screenshot](/images/mspacman.png)     | Bootleg set, graphics from mspacman.zip. mspacmbe.zip (encrypted bootleg) works too: its dump has the speed-up hack built in |
| Galaxian (galaxian.zip)        | ![Galaxian marquee](/logos/galaxian.png)     | ![Galaxian screenshot](/images/galaxian.png)     |       |
| LadyBug (ladybug.zip)          | ![LadyBug marquee](/logos/ladybug.png)      | ![LadyBug screenshot](/images/ladybug.png)      |       |
| Space Invaders (invaders.zip)  | ![Space Invaders marquee](/logos/invaders.png)     | ![Space Invaders screenshot](/images/invaders.png)     |       |
| Time Pilot (timeplt.zip)       | ![Time Pilot marquee](/logos/timeplt.png)      | ![Time Pilot screenshot](/images/timeplt.png)      |       |
| Gyruss (gyruss.zip)            | ![Gyruss marquee](/logos/gyruss.png)       | ![Gyruss screenshot](/images/gyruss.png)       |       |
| Tutankham (tutankhm.zip)       | ![Tutankham marquee](/logos/tutankhm.png)     | ![Tutankham screenshot](/images/tutankham.png)    | ABXY=Fire START+COIN+L1+R1=Bomb |
| Donkey Kong Jr. (dkongjrj.zip) | ![Donkey Kong Jr. marquee](/logos/dkongjr.png)      | ![Donkey Kong Jr. screenshot](/images/dkongjr.png)      |       |
| Star Force (starforc.zip)      | ![Star Force marquee](/logos/starforce.png)    | ![Star Force screenshot](/images/starforce.png)    |       |
| Moon Cresta (mooncrst.zip)     | ![Moon Cresta marquee](/logos/mooncresta.png)   | ![Moon Cresta screenshot](/images/mooncresta.png)   |       |
| Jump Bug (jumpbug.zip)         | ![Jump Bug marquee](/logos/jumpbug.png)         | ![Jump Bug screenshot](/images/jumpbug.png)         | FIRE=shoot, up/down=bounce height |
| Scramble (scramble.zip)        | ![Scramble marquee](/logos/scramble.png)     | ![Scramble screenshot](/images/scramble.png)     | A+X=Fire B+Y+R1=Bomb |
| Super Cobra (scobra.zip)       | ![Super Cobra marquee](/logos/supercobra.png)   | ![Super Cobra screenshot](/images/supercobra.png)   |       |
| Donkey Kong 3 (dkong3.zip)     | ![Donkey Kong 3 marquee](/logos/dkong3.png)       | ![Donkey Kong 3 screenshot](/images/dkong3.png)       |       |
| Crazy Kong (ckong.zip)         | ![Crazy Kong marquee](/logos/ckong.png)         | ![Crazy Kong screenshot](/images/ckong.png)         | FIRE=jump |
| Pooyan (pooyan.zip)            | ![Pooyan marquee](/logos/pooyan.png)       | ![Pooyan screenshot](/images/pooyan.png)       |       |
| Phoenix (phoenix.zip)          | ![Phoenix marquee](/logos/phoenix.png)      | ![Phoenix screenshot](/images/phoenix.png)      |       |
| Burger Time (btime.zip)        | ![Burger Time marquee](/logos/burgertime.png)   | ![Burger Time screenshot](/images/burgertime.png)   |       |
| Xevious (xevious.zip)          | ![Xevious marquee](/logos/xevious.png)      | ![Xevious screenshot](/images/xevious.png)      |       |
| Bump 'n' Jump (bnj.zip)        | ![Bump 'n' Jump marquee](/logos/bnj.png)          | ![Bump 'n' Jump screenshot](/images/bnj.png)          |       |
| Mappy (mappy.zip)              | ![Mappy marquee](/logos/mappy.png)        | ![Mappy screenshot](/images/mappy.png)        |       |
| Gaplus (gaplus.zip)            | ![Gaplus marquee](/logos/gaplus.png)       | ![Gaplus screenshot](/images/gaplus.png)       | Audio samples: gaplus-samples.zip (MAME samples, see romszip/README.md) |
| Alibaba (alibaba.zip)          | ![Alibaba marquee](/logos/alibaba.png)      | ![Alibaba screenshot](/images/alibaba.png)      |       |
| Amidar (amidar.zip)            | ![Amidar marquee](/logos/amidar.png)       | ![Amidar screenshot](/images/amidar.png)       |       |
| Turtles (turtles.zip)          | ![Turtles marquee](/logos/turtles.png)      | ![Turtles screenshot](/images/turtles.png)      |       |
| Circus Charlie (circusc.zip)   | ![Circus Charlie marquee](/logos/circusc.png)      | ![Circus Charlie screenshot](/images/circusc.png)      |       |
| Roc'n Rope (rocnrope.zip)      | ![Roc'n Rope marquee](/logos/rocnrope.png)     | ![Roc'n Rope screenshot](/images/rocnrope.png)     |       |
| Tower of Druaga (todruaga.zip) | ![Tower of Druaga marquee](/logos/todruaga.png)     | ![Tower of Druaga screenshot](/images/todruaga.png)     |       |
| Van Van Car (vanvan.zip)       | ![Van Van Car marquee](/logos/vanvan.png)       | ![Van Van Car screenshot](/images/vanvan.png)       |       |
| Pinball Action (pbaction.zip)  | ![Pinball Action marquee](/logos/pbaction.png)     | ![Pinball Action screenshot](/images/pbaction.png)     |       |
| Fantasy Island (fantasyu.zip)  | ![Fantasy Island marquee](/logos/fantasy.png)      | ![Fantasy Island screenshot](/images/fantasy.png)      | Audio samples: fantasy-samples.zip (HBMAME samples, see romszip/README.md) |
| Nibbler (nibblerp.zip)         | ![Nibbler marquee](/logos/nibbler.png)      | ![Nibbler screenshot](/images/nibbler.png)      |       |
| Vanguard (vanguard.zip)        | ![Vanguard marquee](/logos/vanguard.png)     | ![Vanguard screenshot](/images/vanguard.png)     | Audio samples: vanguard-samples.zip (HBMAME samples, see romszip/README.md) |
| Scrambled Egg (scregg.zip)     | ![Scrambled Egg marquee](/logos/scregg.png)       | ![Scrambled Egg screenshot](/images/scregg.png)       | Broken             |
| Road Fighter (roadf2.zip)      | ![Road Fighter marquee](/logos/roadfighter.png)  | ![Road Fighter screenshot](/images/roadfighter.png) |  |
| Motorace USA (motorace.zip)    | ![Motorace USA marquee](/logos/motorace.png)     | ![Motorace USA screenshot](/images/motorace.png)     | Playfield cropped and scrolls horizontally, HUD stays fixed |
| Zaxxon (zaxxon.zip)            | ![Zaxxon marquee](/logos/zaxxon.png)       | ![Zaxxon screenshot](/images/zaxxon.webp)  | US Rev D. Audio samples: zaxxon-audio.zip |
| Centipede (centiped.zip)            | ![Centipede marquee](/logos/centipede.png)       | ![Centipede screenshot](/images/centipede.png) |  |
| Millipede (milliped.zip)            | ![Millipede marquee](/logos/milliped.png)        | ![Millipede screenshot](/images/millipede.png) |  |
| Asteroids (asteroid.zip)       | ![Asteroids marquee](/logos/asteroids.png)    | ![Asteroids screenshot](/images/asteroids.png) | START=hyperspace. FIRE confirms the high score initials |
| Asteroids Deluxe (astdelux.zip) | ![Asteroids Deluxe marquee](/logos/astdelux.png) | ![Asteroids Deluxe screenshot](/images/astdelux.png) | Rev 3. Left/right=rotate, UP=thrust, DOWN or B=shields (also confirms the high score initials), FIRE=fire |
| Baluba-louk no Densetsu (baluba.zip) | ![Baluba-louk no Densetsu marquee](/logos/baluba.png) | ![Baluba screenshot](/images/baluba.png)                         | Star Force board |
| Commando (commando.zip)        | ![Commando marquee](/logos/commando.png) | ![Commando screenshot](/images/commando.webp) | L1-Fire START+R1=Grenade. C64 SID music: romszip/Commando.sid (HVSC) |
| Lunar Lander (llander.zip)     | ![Lunar Lander marquee](/logos/llander.png) | ![Lunar Lander screenshot](/images/llander.png) | Rev 2. Up/down=thrust lever, FIRE=select mission/abort |
| The Pit (thepit.zip)           | ![The Pit marquee](/logos/thepit.png) | ![The Pit screenshot](/images/thepit.png) |  |
| Bubble Bobble (boblbobl.zip)   | ![Bubble Bobble marquee](/logos/bublbobl.png) | ![Bubble Bobble screenshot](/images/boblbobl.png) | Bootleg "Bobble Bobble", no MCU, needs parent bublbobl.zip. UP=jump. C64 SID music: romszip/Bubble_Bobble.sid (HVSC), effects recorded from MAME (samples/bublbobl_samples.zip) |
| Tetris (atetris.zip)           | ![Tetris marquee](/logos/atetris.png) | ![Tetris screenshot](/images/atetris.png) | Atari, set 1. FIRE=rotate. Screen dynamically scaled and cropped in game for best view: playfield cropped to the player 1 side, other screens scaled from 336 to 240 columns |
| Crystal Castles (ccastlesj.zip) | ![Crystal Castles marquee](/logos/ccastles.png) | ![Crystal Castles screenshot](/images/ccastles.png) | Joystick version, needs parent ccastles.zip. FIRE=jump |
| Battle Zone (bzone.zip)        | ![Battle Zone marquee](/logos/bzone.png) | ![Battle Zone screenshot](/images/bzone.png) | Rev 2. Up/down=both treads, left/right=spin, diagonals=one tread |
| Tempest (tempest.zip)         | ![Tempest marquee](/logos/tempest.png) | ![Tempest screenshot](/images/tempest.png) | Rev 3. Left/right=spinner, FIRE=fire, up/down=superzap |
| Space Duel (spacduel.zip)     | ![Space Duel marquee](/logos/spacduel.png) | ![Space Duel screenshot](/images/spacduel.png) | Version 2, 1 player. Left/right=rotate, UP=thrust, DOWN=shield, FIRE=fire. Up/down selects the game type before start |
| Berzerk (berzerk.zip)         | ![Berzerk marquee](/logos/berzerk.png) | ![Berzerk screenshot](/images/berzerk.png) | Revision RC31A, with working speech output. FIRE+stick=shoot in that direction. 256 columns shown in 240: 4 px black borders cropped, 8 column pairs merged so thin lasers stay visible |
| Gravitar (gravitar.zip)       | ![Gravitar marquee](/logos/gravitar.png) | ![Gravitar screenshot](/images/gravitar.png) | Version 3, 1 player. Left/right=rotate, UP=thrust, DOWN=shield/tractor beam, FIRE=fire |
| Marble Madness (marble.zip)   | ![Marble Madness marquee](/logos/marble.png) | ![Marble Madness screenshot](/images/marble.png) | Native remake: game logic rewritten in C++, graphics and levels from the ROM, needs BIOS atarisy1.zip. No 68010 emulation. The 240 px view scrolls horizontally over the 288 px wide playfield to follow the marble. Stick=trackball, FIRE held accelerates the ball. Effects run the arcade sound program. C64 SID music and jingle: download GAMES/M-R/Marble_Madness.sid from the HVSC (hvsc.c64.org) into romszip/ |
| Star Wars (starwars.zip)       | ![Star Wars marquee](/logos/starwars.png) | ![Star Wars screenshot](/images/starwars.webp) | Atari classic with early 3D vector graphics and working speech output. Set 1. Stick moves the yoke, position held on release. FIRE=trigger |
| Missile Command (missile.zip) | ![Missile Command marquee](/logos/missile.png) | ![Missile Command screenshot](/images/missile.png) | Rev 3. Stick moves the cursor. FIRE launches from the base under the cursor (screen thirds), or the nearest base with ammo if that one is empty. Controller L1/A/R1=left/center/right base |
| Moon Patrol (mpatrol.zip)     | ![Moon Patrol marquee](/logos/mpatrol.png) | ![Moon Patrol screenshot](/images/mpatrol.png) | UP=jump, FIRE=fire |
| Star Jacker (starjack.zip)    | ![Star Jacker marquee](/logos/starjack.png) | ![Star Jacker screenshot](/images/starjack.png) | Sega System 1. FIRE=laser, controller B=short-range shot |
| Regulus (regulus.zip)         | ![Regulus marquee](/logos/regulus.png) | ![Regulus screenshot](/images/regulus.png) | Sega System 1, unencrypted US set. FIRE=laser, START=bomb |
| Boulder Dash (cbdash.zip)     | ![Boulder Dash marquee](/logos/cbdash.png) | ![Boulder Dash screenshot](/images/cbdash.png) | Data East DECO Cassette version. Slow tape loader removed. Experimental smooth scrolling. C64 SID music: romszip/Boulder_Dash.sid (HVSC) |
| Up'n Down (upndown.zip)       | ![Up'n Down marquee](/logos/upndown.png) | ![Up'n Down screenshot](/images/upndown.png) | Sega System 1, unencrypted US set upndownu. FIRE=jump |
| Phozon (phozon.zip)           | ![Phozon marquee](/logos/phozon.png) | ![Phozon screenshot](/images/phozon.png) |  |
| Green Beret (gberet.zip)      | ![Green Beret marquee](/logos/gberet.png) | ![Green Beret screenshot](/images/gberet.png) | FIRE=knife, START=special weapon |
| H.E.R.O. (H.E.R.O..zip)       | ![H.E.R.O. marquee](/logos/hero.png) | ![H.E.R.O. screenshot](/images/hero.png) | Atari 2600 native remake: game logic rewritten in C++, levels and graphics from the Activision cartridge ROM (romszip/H.E.R.O..zip or H.E.R.O.-pal.bin). No 6502/TIA emulation. UP=fly, DOWN=dynamite, FIRE=laser |
| Ghosts'n Goblins (gng.zip)    | ![Ghosts'n Goblins marquee](/logos/gng.png) | ![Ghosts'n Goblins screenshot](/images/gng.webp) | FIRE=lance, START=jump. C64 SID music: romszip/Ghosts_n_Goblins.sid (HVSC) |
| Time Pilot '84 (tp84.zip)     | ![Time Pilot '84 marquee](/logos/tp84.png) | ![Time Pilot '84 screenshot](/images/tp84.png) | FIRE=fire, START=missile |
| Defender (defender.zip)       | ![Defender marquee](/logos/defender.png) | ![Defender screenshot](/images/defender.png) | Up/down=altitude, left/right=thrust (reverses first), FIRE=fire, START=smart bomb, START+left/right=hyperspace. 292 columns merged into 239 |
| Robotron: 2084 (robotron.zip) | ![Robotron: 2084 marquee](/logos/robotron.png) | ![Robotron: 2084 screenshot](/images/robotron.png) | Twin sticks on one stick: FIRE aims where the stick points and locks the aim while held. Controller X/B/A/Y fire up/right/down/left |
| Joust (joust.zip)             | ![Joust marquee](/logos/joust.png) | ![Joust screenshot](/images/joust.png) | 1 player. Left/right=run, FIRE=flap |
| Rafflesia (raflesia.zip)      | ![Rafflesia marquee](/logos/raflesia.png) | ![Rafflesia screenshot](/images/raflesia.png) | Sega System 1. FIRE=fire |
| SWAT (swat.zip)               | ![SWAT marquee](/logos/swat.png) | ![SWAT screenshot](/images/swat.png) | Sega System 1. FIRE=fire, START=bomb |
| Black Widow (bwidow.zip)      | ![Black Widow marquee](/logos/bwidow.png) | ![Black Widow screenshot](/images/bwidow.png) | Twin sticks on one stick: FIRE aims where the stick points and locks the aim while held. Controller X/B/A/Y fire up/right/down/left |
| 1943 (1943.zip)               | ![1943 marquee](/logos/1943.png) | ![1943 screenshot](/images/1943.webp) | Bootleg set 1943b (no MCU) from the merged 1943.zip. FIRE=fire, START=special attack |
| Dig Dug II (digdug2.zip)      | ![Dig Dug II marquee](/logos/digdug2.png) | ![Dig Dug II screenshot](/images/digdug2.png) | FIRE=pump, START=jackhammer |
| Gorf (gorf.zip)               | ![Gorf marquee](/logos/gorf.png) | ![Gorf screenshot](/images/gorf.png) | Votrax SC-01 speech, needs votrsc01.zip. 320 rows merged into 288. FIRE=fire |
| Solomon's Key (solomon.zip)   | ![Solomon's Key marquee](/logos/solomon.png) | ![Solomon's Key screenshot](/images/solomon.png) | FIRE=magic, START=fireball. 8 px cropped per side; build flag SOLOMON_SCALE drops every 16th column, SOLOMON_SCROLL moves the view with the player |
| Flicky (flicky.zip)           | ![Flicky marquee](/logos/flicky.png) | ![Flicky screenshot](/images/flicky.png) | Sega System 1, unencrypted set flickys2. FIRE=jump |
| Pitfall II (pitfall2u.zip)    | ![Pitfall II marquee](/logos/pitfall2.png) | ![Pitfall II screenshot](/images/pitfall2.png) | Sega System 1, unencrypted US set, needs parent pitfall2.zip. The view follows the player. FIRE=jump |
| Mister Viking (mrviking.zip)  | ![Mister Viking marquee](/logos/mrviking.png) | ![Mister Viking screenshot](/images/mrviking.png) | Sega System 1. FIRE=throw knife, START=weapon |
| I'm Sorry (imsorry.zip)       | ![I'm Sorry marquee](/logos/imsorry.png) | ![I'm Sorry screenshot](/images/imsorry.png) | Sega System 1. FIRE=button 1, START=button 2 |
| Wonder Boy (wboy.zip)         | ![Wonder Boy marquee](/logos/wboy.png) | ![Wonder Boy screenshot](/images/wboy.png) | Sega System 1, unencrypted set wboy2u. FIRE=jump, START=attack |
| 4-D Warriors (4dwarrio.zip)   | ![4-D Warriors marquee](/logos/fourdwarrio.png) | ![4-D Warriors screenshot](/images/fourdwarrio.png) | Sega System 1. FIRE=button 1, START=button 2 |
| Heavy Metal (hvymetal.zip)    | ![Heavy Metal marquee](/logos/hvymetal.png) | ![Heavy Metal screenshot](/images/hvymetal.png) | Sega System 1. FIRE=button 1, START=button 2 |
| Super Xevious (sxevious.zip)  | ![Super Xevious marquee](/logos/sxevious.png) | ![Super Xevious screenshot](/images/sxevious.png) | Needs xevious.zip |
| Mikie (mikie.zip)             | ![Mikie marquee](/logos/mikie.png) | ![Mikie screenshot](/images/mikie.png) | FIRE=button 1, START=button 2 |
| Vulgus (vulgus.zip)           | ![Vulgus marquee](/logos/vulgus.png) | ![Vulgus screenshot](/images/vulgus.png) | FIRE=shot, START=bomb |
| Cosmic Avenger (cavenger.zip) | ![Cosmic Avenger marquee](/logos/cavenger.png) | ![Cosmic Avenger screenshot](/images/cavenger.png) | FIRE=fire, START=bomb |
| Gardia (gardia.zip)           | ![Gardia marquee](/logos/gardia.png) | ![Gardia screenshot](/images/gardia.png) | Sega System 1. FIRE=button 1, START=button 2 |
| Pleiads (pleiads.zip)         | ![Pleiads marquee](/logos/pleiads.png) | ![Pleiads screenshot](/images/pleiads.png) | FIRE=fire |
| Arkanoid (arkanoid.zip)       | ![Arkanoid marquee](/logos/arkanoid.png) | ![Arkanoid screenshot](/images/arkanoid.png) | Game Corporation bootleg set arkangc (no MCU). Left/right=paddle, FIRE=launch/laser |
| Sinistar (sinistar.zip)       | ![Sinistar marquee](/logos/sinistar.png) | ![Sinistar screenshot](/images/sinistar.png) | Rev 3 upright. 49-way stick from the 8-way stick. FIRE=fire, START=sinibomb (EXTRA without COIN pin) |
| Bubbles (bubbles.zip)         | ![Bubbles marquee](/logos/bubbles.png) | ![Bubbles screenshot](/images/bubbles.png) | 8-way stick, no button |
| Yie Ar Kung-Fu (yiear.zip)    | ![Yie Ar Kung-Fu marquee](/logos/yiear.png) | ![Yie Ar Kung-Fu screenshot](/images/yiear.png) | VLM5030 speech. FIRE=punch, START=kick |
| Track & Field (trackfld.zip)  | ![Track & Field marquee](/logos/trackfld.png) | ![Track & Field screenshot](/images/trackfld.png) | VLM5030 speech. Left/right=run, FIRE=jump |
| Hyper Sports (hyperspt.zip)   | ![Hyper Sports marquee](/logos/hyperspt.png) | ![Hyper Sports screenshot](/images/hyperspt.png) | VLM5030 speech. Left/right=run, FIRE=action |
| Tron (tron.zip)               | ![Tron marquee](/logos/tron.png) | ![Tron screenshot](/images/tron.png) | Also needs midssio.zip. The aim dial turns toward the stick direction. FIRE=fire |
| Discs of Tron (dotron.zip)    | ![Discs of Tron marquee](/logos/dotron.png) | ![Discs of Tron screenshot](/images/dotron.png) | Also needs midssio.zip. Auto-aim at the opponent. FIRE=throw |
| Elevator Action (elevator.zip) | ![Elevator Action marquee](/logos/elevator.png) | ![Elevator Action screenshot](/images/elevator.png) | Bootleg set elevatorb (no MCU). FIRE=shoot, UP+FIRE=jump (controller B=jump) |
| Major Havoc (mhavoc.zip)      | ![Major Havoc marquee](/logos/mhavoc.png) | ![Major Havoc screenshot](/images/mhavoc.png) | Rev 3. Left/right=roller, FIRE=fire/jump, DOWN=shield (controller A=fire, B=shield). No start button: START presses FIRE. Small text enlarged |
| Satan's Hollow (shollow.zip)  | ![Satan's Hollow marquee](/logos/shollow.png) | ![Satan's Hollow screenshot](/images/shollow.png) | Also needs midssio.zip. FIRE=fire, UP/DOWN=shield (controller B=shield) |
| Motos (motos.zip)             | ![Motos marquee](/logos/motos.png) | ![Motos screenshot](/images/motos.png) | Dig Dug II board. FIRE=power, START=jump (controller B=jump) |
| Jungle Hunt (junglek.zip)     | ![Jungle Hunt marquee](/logos/jungleh.png) | ![Jungle Hunt screenshot](/images/jungleh.png) | Set jungleh (US) from junglek.zip, Taito SJ board without MCU. FIRE=jump/stab |
| Mega Zone (megazone.zip)      | ![Mega Zone marquee](/logos/megazone.png) | ![Mega Zone screenshot](/images/megazone.png) | FIRE=fire |
| Pandora's Palace (pandoras.zip) | ![Pandora's Palace marquee](/logos/pandoras.png) | ![Pandora's Palace screenshot](/images/pandoras.png) | FIRE=jump |
| Choplifter (choplift.zip)     | ![Choplifter marquee](/logos/choplift.png) | ![Choplifter screenshot](/images/choplift.png) | Set chopliftu (unprotected), Sega System 2. FIRE=shoot, START=turn (controller B=turn) |
| Toki no Senshi (Chrono Soldier) (tokisens.zip)      | ![Tokisens marquee](/logos/tokisens.png) | ![Tokisens screenshot](/images/tokisens.png) | FIRE=button 1, START=button 2 |
| Tapper (tapper.zip)           | ![Tapper marquee](/logos/tapper.png) | ![Tapper screenshot](/images/tapper.png) | Set "Tapper (Budweiser, set 1)", files tappg0.bin etc. Also needs midssio.zip. FIRE=fire |
| Mario Bros. (mario.zip)       | ![Mario Bros. marquee](/logos/mario.png) | ![Mario Bros. screenshot](/images/mario.png) | 256 columns shown in a 240 column window that pans after player 1 (`MARIO_SCROLL`, alternatives `MARIO_SCALE`, `MARIO_CROP` in config.h). FIRE or UP=jump |
| Mr. Do's Castle (docastle.zip) | ![Mr. Do's Castle marquee](/logos/docastle.png) | ![Mr. Do's Castle screenshot](/images/docastle.png) | FIRE=hammer |
| Super Zaxxon (szaxxon.zip)    | ![Super Zaxxon marquee](/logos/szaxxon.png) | ![Super Zaxxon screenshot](/images/szaxxon.png) | Same audio as Zaxxon, needs zaxxon-audio.zip. FIRE=fire |
| Contra (contra.zip)           | ![Contra marquee](/logos/contra.png) | ![Contra screenshot](/images/contra.webp) | Music and effects from the C64 port: needs Gryzor.sid (HVSC MUSICIANS/B/Brooke_Jason) in romszip/. FIRE=fire, START=jump (controller B=jump) |
| Mr. Goemon (mrgoemon.zip)     | ![Mr. Goemon marquee](/logos/mrgoemon.png) | ![Mr. Goemon screenshot](/images/mrgoemon.png) | Needs gberet.zip. FIRE=pipe, START=throw (controller B/L1/R1=throw) |
| Jail Break (jailbrek.zip)     | ![Jail Break marquee](/logos/jailbrek.png) | ![Jail Break screenshot](/images/jailbrek.png) | FIRE=shoot, START=weapon select (controller B/L1/R1=weapon select), 8 columns cropped left and right |
| Scooter Shooter (scotrsht.zip) | ![Scooter Shooter marquee](/logos/scotrsht.png) | ![Scooter Shooter screenshot](/images/scotrsht.png) | FIRE=shoot |
| Q\*bert (qbert.zip)           | ![Q*bert marquee](/logos/qbert.png) | ![Q*bert screenshot](/images/qbert.png) | US set 1. Also needs votrax-qbert.zip (speech). Stick turned 45 degrees: UP=up-right, RIGHT=down-right, DOWN=down-left, LEFT=up-left; diagonals map directly |
| Faster, Harder, More Challenging Q\*bert (sqbert.zip) | ![Faster Q*bert marquee](/logos/sqbert.png) | ![Faster Q*bert screenshot](/images/sqbert.png) | Prototype. Also needs votrax-qbert.zip (speech). Stick as Q\*bert |
| Krull (krull.zip)             | ![Krull marquee](/logos/krull.png) | ![Krull screenshot](/images/krull.png) | Twin sticks on one stick: stick=move, FIRE=throw the glaive where the stick points, held=direction locked (controller X/B/A/Y throw up/right/down/left) |
| Juno First (junofrst.zip)     | ![Juno First marquee](/logos/junofrst.png) | ![Juno First screenshot](/images/junofrst.png) | FIRE=fire, START=warp |
| Tylz (tylz.zip)               | ![Tylz marquee](/logos/tylz.png) | ![Tylz screenshot](/images/tylz.png) | Also needs votrax-qbert.zip (speech). FIRE=fire |
| Ikari Warriors (ikari.zip)    | ![Ikari Warriors marquee](/logos/ikari.png) | ![Ikari Warriors screenshot](/images/ikari.png) | Korean joystick bootleg ikarijpb from the merged ikari.zip: the player fires where he faces. FIRE=fire, START=grenade |
| T.N.K III (tnk3.zip)          | ![T.N.K III marquee](/logos/tnk3.png) | ![T.N.K III screenshot](/images/tnk3.png) | Korean joystick bootleg tnk3b from the merged tnk3.zip: the tank fires where it faces. FIRE=gun, START=cannon |
| HAL21 (hal21.zip)             | ![HAL21 marquee](/logos/hal21.png) | ![HAL21 screenshot](/images/hal21.png) | FIRE=shot, START=bomb |
| Alpine Ski (alpine.zip)      | ![Alpine Ski marquee](/logos/alpine.png) | ![Alpine Ski screenshot](/images/alpine.png) | Set 1, Taito SJ board without MCU. Left/right=steer, FIRE=fast |
| Pole Position (polepos.zip)  | ![Pole Position marquee](/logos/polepos.png) | ![Pole Position screenshot](/images/polepos.png) | World set. Also needs galaga.zip (54xx program). Left/right=steer, FIRE=gas, DOWN=brake (controller B too), UP=shift low/high (shown lower left), START=coin (starts the race) |
| Pole Position II (polepos2.zip) | ![Pole Position II marquee](/logos/polepos2.png) | ![Pole Position II screenshot](/images/polepos2.png) | Japan set (km/h). Also needs galaga.zip (54xx program). Controls as Pole Position |
| Gun.Smoke (gunsmoke.zip)      | ![Gun.Smoke marquee](/logos/gunsmoke.png) | ![Gun.Smoke screenshot](/images/gunsmoke.png) | World set. FIRE=shot forward, sideways while the stick points left or right (controller L1/R1 = left/right), START=coin and start |
| Vanguard II (vangrd2.zip)     | ![Vanguard II marquee](/logos/vangrd2.png) | ![Vanguard II screenshot](/images/vangrd2.png) | FIRE=button 1, START=button 2 |
| ASO (aso.zip)                 | ![ASO marquee](/logos/aso.png) | ![ASO screenshot](/images/aso.png) | ASO - Armored Scrum Object. FIRE=shot + missile, START=armor |
| Bosconian (bosco.zip)         | ![Bosconian marquee](/logos/bosconian.png) | ![Bosconian screenshot](/images/bosconian.png) | Version 5. Also needs namco50.zip (50xx MCU program) and galaga.zip (54xx program). 8-way stick, FIRE=fire, START=start. Playfield whole, radar and scores in a band below |
| Bio Attack (bioatack.zip)    | ![Bio Attack marquee](/logos/bioatack.png) | ![Bio Attack screenshot](/images/bioatack.png) | Taito SJ board without MCU. 8-way stick, FIRE=fire |
| The Empire Strikes Back (esb.zip) | ![The Empire Strikes Back marquee](/logos/esb.png) | ![The Empire Strikes Back screenshot](/images/esb.png) | Star Wars board with banked ROM. Stick moves the yoke, position held on release. FIRE=trigger |
| Space Cruiser (spacecr.zip) | ![Space Cruiser marquee](/logos/spacecr.png) | ![Space Cruiser screenshot](/images/spacecr.png) | Taito SJ board without MCU. Left/right=move, FIRE=fire, START=continue |
| Do! Run Run (dorunrun.zip)   | ![Do! Run Run marquee](/logos/dorunrun.png) | ![Do! Run Run screenshot](/images/dorunrun.png) | Mr. Do's Castle board. FIRE=power ball |
| Mr. Do's Wild Ride (dowild.zip) | ![Mr. Do's Wild Ride marquee](/logos/dowild.png) | ![Mr. Do's Wild Ride screenshot](/images/dowild.png) | Mr. Do's Castle board. FIRE or START=run faster |
| Jumping Jack (jjack.zip) | ![Jumping Jack marquee](/logos/jjack.png) | ![Jumping Jack screenshot](/images/jjack.png) | Mr. Do's Castle board. FIRE=jump |
| Space Invaders Part II (invadpt2.zip) | ![Space Invaders Part II marquee](/logos/invadpt2.png) | ![Space Invaders Part II screenshot](/images/invadpt2.png) | Space Invaders board with color. Name entry: left/right=letter, FIRE=select. Needs invaders.zip too |
