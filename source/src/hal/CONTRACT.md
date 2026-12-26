# HAL contract

Every name below exists in each backend directory (`esp/`, `host/`, `rp2350/`) with this
signature. Portable code includes only `hal/hal.h` (and `hal_attr.h`). Backend selection:
`HAL_ESP`, `HAL_RP2350` or `HAL_HOST`, defined by the build. All names are in `namespace hal`.

## Time (`time.h`, inline on ESP and host)
- `uint32_t millis()`, `uint32_t micros()`: wrap at 2^32, compare with unsigned differences.
- RP2350: out of line in rp2350/time.cpp, a function call each. Pico SDK headers must stay
  out of the HAL headers (their register macros collide with names in the machines).

## GPIO (`gpio.h`, inline)
- `void pinOutput(int pin, bool level)`
- `void pinInputPullup(int pin)`
- `void pinWrite(int pin, bool level)`
- `bool pinRead(int pin)`

## Tasks and sync (`rtos.h`)
- `VIDEO_CORE`, `EMULATION_CORE`: core of the main (video/audio) task and of the emulation task.
- `typedef ... TaskHandle`
- `TaskHandle taskSpawn(void (*fn)(void*), void *arg, const char *name, uint32_t stackBytes,
  uint32_t priority, int core)`: NULL on failure.
- `void taskExit()`: deletes the calling task.
- `void yield()`: lets a ready task of the same priority on this core run (busy tasks call it).
- `int coreId()` (host: always `EMULATION_CORE`), `void sleepMs(uint32_t ms)`: sleep yields for any ms > 0.
- `class Signal { void give(); bool take(uint32_t timeoutMs); void clear(); }`: latched
  event, several gives before a take count once. `WAIT_FOREVER` as timeout.
- `class CriticalSection`: RAII, one process-wide lock, safe across cores, keep sections short.

## Watchdog (`watchdog.h`)
- `void watchdogWatch(TaskHandle, uint32_t seconds)`: panics without feeds; call once per task.
- `void watchdogFeed()`, `void watchdogUnwatch(TaskHandle)`
- `void idleWatchdogEnable(int core, bool on)`

## LEDs (`led.h`)
- `class LedStrip { static void init(int pin, uint32_t count); static void show(const uint8_t *rgb,
  uint32_t count); }`: 3 bytes (r, g, b) per LED; the backend applies `LED_BRIGHTNESS`. Absent
  strip (no `LED_PIN`): both calls do nothing.
- `led_color.h` (not backend specific): `CRGB`, `fill_solid`, `nblend`, FastLED-compatible subset.

## Audio (`audio.h`, `audio_config.h`)
- `struct AudioConfig { uint32_t rate; uint32_t chunk; uint32_t buffers; }` (24000, 64, 4).
- `class AudioOut { static void init(const AudioConfig&); static bool write(const int16_t*);
  static void writeBlocking(const int16_t*); static void flushSilence(); static void pause();
  static void resume(); }`: signed 16 bit mono after volume. `init` ramps the output to idle level
  without a click; `write` takes one chunk if a buffer is free, else returns false (all or
  nothing); `flushSilence` fills every buffer. `pause` ramps the output to 0 V for long silent work
  (download, flash erase; the ESP DAC idle level carries supply noise), `resume` back to idle
  level; no-ops where idle level is 0 or digital.
- Backend by define (selected in hal/audio.h, set by the board profile; build defines, not API):
  HAL_AUDIO_ESP_DAC, HAL_AUDIO_ES8311 (I2S stream; Audio::init sets up the codec over I2c first),
  HAL_AUDIO_NULL, HAL_AUDIO_DVI (HDMI audio in the DVI stream, scanout clocked; DVI boards'
  default, HAL_AUDIO_NULL gives plain silent DVI). Combinations: config_check.h.

## Video (`video.h`, not in `hal.h`)
`hal::Video` is the backend class (`SpiTftVideo`, `DviVideo`, `NullVideo`). `DviVideo` serves
`HAL_VIDEO_DVI_HSTX` and `HAL_VIDEO_DVI_PIO` (RP2350-PiZero); the hardware half is
`hal::scanout` (`rp2350/dvi/scanout.h`), one implementation per build. Strips are
`renderWidth()` x 8 RGB565 pixels in the order the machines render them (SPI byte order).
- `MAX_WIDTH` (compile-time): widest strip, SPI TFT and null 240, DVI 256 (240 rotated,
  `DVI_ROTATE`). A property of the backend, not the platform. Machines read it as `hal::VIDEO_MAX_WIDTH` (`video_width.h`, no SDK
  headers); `main.cpp` asserts both agree.
- `void begin()`, `void setViewport(uint16_t width)` (224, 240 or an even width up to
  `MAX_WIDTH`, every frame),
  `void flip(char flipY, char flipX)`, `void flipReset(char flipY, char flipX)`
- `void setHalfRate(bool)`: the machine's preference, called every frame before `screenParts()`.
  DVI ignores it: every machine renders a full screen per scanout.
- `void setRowBlend(bool)`: the machine's preference, every frame. Backends that scale rows
  without blending (PIO DVI) blend them; no-op elsewhere.
- `uint8_t screenParts() const`: 1, or 2 when a screen takes two emulation frames.
- `void submit(const uint16_t *strip, uint32_t pixels)`: may block. A screen is 36 strips, then
  `endFrame()`: DVI drops strips past 36 until it.
- `void endFrame(uint8_t part, uint32_t frameStartUs)`: after the last strip of a part; returns
  when the next part may start (backend pacing: deadline sleep, or scanout position).
- `CANVAS_W`, `CANVAS_H` (compile-time): game pixels the output can show (SPI TFT and null
  240 x 320; DVI 640 x 480 at 1x, 320 x 320 at 2x, 240 x 320 rotated).
- `uint8_t stripIndex(uint8_t i) const`: strip to render as the i-th of a screen. Identity where
  the panel flips (SPI TFT); DVI scans top to bottom, so a flipY machine renders strip `35 - i`.
- `DVI_ROTATE` 90 / 270 (DVI): the backend turns the picture at scanout, strips and `flip()`
  stay as they are. No native mode.
- Native mode (HSTX DVI only, `HAL_VIDEO_NATIVE` from `video_width.h`; `hal::VIDEO_NATIVE_W` x
  `VIDEO_NATIVE_H` = 640 x 480): the HDMI raster at 1x, for vector games. `setNative(width)`
  (even, <= 640, centered; `setViewport` leaves the mode, both switch at a scanout pass), then per
  screen `NATIVE_STRIPS` (60) x (`uint16_t *nativeStrip()`, render 8 rows of `width` into it,
  `nativeSubmit()`), then `endFrame()` (returns at once). The strips race the beam in a ring of
  14 in the framebuffer memory; a strip not submitted in time shows black for that pass
  (`nativeMisses()` counts the lines). Flips are ignored: the machine maps them.

## System (`sys.h`)
- `struct SysInfo { chip, revision, cores, cpuMhz, flashBytes, sdkVersion }`, `void sysInfo(SysInfo&)`
- `struct MemInfo { free, largest, minFree }`, `MemInfo memInfo()` (internal RAM),
  `MemInfo memInfoData()` (byte addressable data RAM), `void memDump()`
- `void *allocSpare(uint32_t bytes)`: permanent buffer outside the main heap's largest region
  where the platform has one (ESP32: D/IRAM pool), `malloc` fallback, free with `free()`;
  `uint32_t random32()` (hardware random)
- `int consoleRead(char *buf, int len)`: console input, non-blocking, 0 when none; video core
  only (RP2350 USB). Host: `host::consoleType(text)` feeds it
- `void consoleInit()`, `void printPlatformInfo()`, `bool imageVerify(bool &supported)`,
  `bool resetWasPanic()`
- `void loadGameCode(uint8_t machineType)`: before a machine is created, after the previous one is
  gone. RP2350: copies the game's hot code to the RAM area all games share; elsewhere empty

## I2C (`i2c.h`)
- `class I2c { static bool init(int port, int sda, int scl, uint32_t hz); static uint32_t
  clockHz(int port); static bool probe(int port, uint8_t addr); static bool write(int port,
  uint8_t addr, const uint8_t*, uint32_t len); static uint32_t read(int port, uint8_t addr,
  uint8_t*, uint32_t len) /* bytes read */; static bool writeRead(...); }`
- `probe`: RP2350 reads one byte (its I2C block has no address-only transfer); a device with a
  read pointer advances it.

## Gamepad (`gamepad.h`, not in `hal.h`; `HAL_GAMEPAD_BT` builds, host and RP2350 only)
`GamepadState` (connected, dpad bits, stick x/y -512..511 with y negative
up, button bits) is defined in `gamepad.h` itself. Player 1's pad, further pads ignored.
- `class Gamepad { static void begin(); static void read(GamepadState &out); }`: `begin()` once
  at boot (radio up, pairing open); `read()` from any core, never blocks, a consistent copy.
- Host: host::setGamepad(state) scripts the state (tests).

## Flash region (`flash_region.h`, not in `hal.h`; ESP, RP2350 remote builds and host)
`class FlashRegion`, erased bytes read 0xFF, a write only clears bits. Host: RAM fake, extra
size argument. RP2350: the flash after the image, label ignored; erase and write park the
emulation core in RAM (the DVI scanout IRQ keeps running).
- `explicit FlashRegion(const char *label)`, `uint32_t size() const` (0: no region)
- `bool erase(uint32_t offset, uint32_t length)` (4 KB aligned)
- `bool write(uint32_t offset, const uint8_t *data, uint32_t length)`
- `const uint8_t *map()` (whole region, nullptr on failure), `void unmap()`

## WiFi (`wifi.h`, not in `hal.h`; ESP, RP2350 remote builds and host)
`namespace Wifi`, station mode for the game loader. One implementation (`wifi.cpp`): join
policy and HTTP over BSD sockets (lwIP on the devices). ESP: remote builds only
(`-Wl,--wrap=free`). RP2350: Pico 2 W CYW43 + lwIP, static memory, the heap argument unused.
Host: no radio; native tests include `wifi.cpp` with a fake `WifiRadio` (`test/test_wifi`).
- `HEAP_BYTES`: driver memory the caller passes to `begin()`.
- `typedef bool (*Receive)(void *ctx, const uint8_t *data, uint32_t length)`: false stops.
- `bool begin(const char *ssid, const char *pass, uint8_t *heap, uint32_t heapBytes)`: starts
  the driver, joins the remembered AP if any, returns at once. The heap belongs to the driver
  until `down()` returns.
- `bool up(uint32_t timeoutMs)`: waits for an IP, at most `timeoutMs` after `begin()`. Nothing
  remembered or a failed join: scans, joins the strongest AP of the SSID, then the next.
- `bool get(const char *url, uint8_t *buf, uint32_t bufBytes, Receive receive, void *ctx)`:
  `http://host[:port]/path`, received bytes to `receive`. False: request not sent.
- `void down()`: always after `begin()`; aborts if driver memory is left in the heap. The
  joined AP stays remembered (RAM, until reboot).

`namespace WifiRadio` (`wifi_radio.h`): the backend's radio, called only by `wifi.cpp`.
- `struct Ap { bssid[6]; channel; rssi; }`, `enum class Link { JOINING, UP, FAILED }`.
- `bool start(uint8_t *heap, uint32_t heapBytes)`: driver on, station mode, country
  (`GALAGINO_WIFI_COUNTRY`), no connect.
- `uint32_t scan(const char *ssid, Ap *out, uint32_t max)`: blocking, all channels, this SSID
  only, one entry per BSSID (`addAp`), unsorted. Never while joined or joining.
- `bool join(const char *ssid, const char *pass, const Ap &ap)`: this BSSID, async; result via
  `link()`. `FAILED` stays until the next `join()`.
- `void stop()`: leave, driver off.

## Entry (`entry.h`, not a backend)
- the application defines `galagino_setup()` and `galagino_loop()`; the entry backend calls them.

## Attributes (`hal_attr.h`)
- `HAL_FAST_CODE`, `HAL_FAST_DATA`, `HAL_RETAINED` (survives a reset), `PROGMEM` (empty)
- `HAL_HOT_CODE`: RAM where both cores share one flash cache (RP2350), flash elsewhere (ESP32:
  no IRAM cost). For code hot on one core that the other core's flash misses would evict.
  `HAL_HOT_DATA`: its const tables, placed the same way.
- RP2350: both attributes in a machine source mean the RAM area all games share (`loadGameCode`).
  Code outside the machine's group must not refer to such a function; the build checks it.
- RP2350 and host: no retained RAM yet, the retained attribute is empty there, so such a variable
  is zeroed at boot like any other.

Host-only test hooks (not part of the contract): `host::setMicros(uint64_t)`, `host::advanceMicros(uint64_t)`,
`host::setPinLevel(int, bool)`, `host::ledCount()`, `host::ledFrame()`, `host::setAudioCapacity(uint32_t)`,
`host::setAudioHook(...)`, `host::audioWrites()`.
