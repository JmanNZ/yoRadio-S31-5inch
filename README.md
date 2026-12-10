# yoRadio for the 5" ESP32-S31 board (Guition JC8048F550C_I)

Internet radio for the **Guition JC8048F550C_I**: ESP32-S31, 5" 800x480 touch screen, built-in speakers.
It plays through the onboard speakers **or straight to a Bluetooth speaker** with no extra hardware, because the
ESP32-S31 has Classic Bluetooth.

Based on [yoRadio-Fusion](https://github.com/SimZs/yoRadio-Fusion), which is based on
[yoRadio](https://github.com/e2002/yoradio). All credit for the radio itself goes to those projects. This
repository adds the port to the ESP32-S31 board, a few new features, and fixes for bugs found in the original code
(listed below; most of them also affect other yoRadio builds).

![Player screen with album cover, playing over Bluetooth](docs/Pic-1.jpg)

## Features

Everything from yoRadio-Fusion (web interface, 4 screen layouts, weather, VU meters, MQTT, ...), plus:

- **800x480 display driver** for the board's RGB panel, with all four layouts scaled up, bigger fonts, a bigger
  clock and bigger weather icons.
- **Onboard audio**: ES8389 codec and the two built-in amplifiers.
- **Touch** (GT911).
- **Bluetooth audio (A2DP) built in**: scan, connect and disconnect from the screen (tap the badge at the top right)
  or from the web page (Settings > bluetooth). It reconnects to the last speaker by itself. The onboard speakers are
  muted while a Bluetooth speaker plays.
- **Album covers**: the cover of the current song is looked up online and shown on the player screen. Tap it for a
  full-height cover with the station and song name; tap again to close. Swipe left or right on it to change the
  volume. Can be switched off in Settings > screen > Album art.

  ![Full-height album cover](docs/Pic-2.jpg)
- **Modern look** (new in v1.1): a picture background with glass panels, a bottom button bar
  (previous / play-stop / next / station list) and a cleaner player screen. The old swipe / long-press station
  selector is gone; the station list replaces it.
- **Station logos** (new in v1.1): looked up automatically on [radio-browser.info](https://www.radio-browser.info)
  and shown in the station badge, in the station list and (large) on the full-screen cover. Logos are cached on an
  SD card. Missing or wrong logo? In the web interface's playlist editor click the logo to upload your own picture
  (PNG or JPG), or ↺ to look it up again.
- **SD card** (new in v1.1): any FAT32 card in the board's slot is used as the logo and cover cache (SPI mode;
  the board's SD-MMC mode hangs in this Arduino core). Without a card, logos are kept in memory only.
- **Full-screen station list**: tap the station number (top left) or the list button. Big buttons, 14 stations per
  page, arrows or a swipe to turn pages, tap a station to play it.

  ![Station list](docs/Pic-3.jpg)
- **Health page** for troubleshooting: `http://<radio-ip>/get?health=1` (firmware build, memory, stalls, SD card,
  recent events) and `http://<radio-ip>/get?bt=1` (Bluetooth status and buffer counters).
- **Screenshots**: `curl http://<radio-ip>:8081/ -o screen.bmp` saves what the screen shows
  (`tools/screenshot.sh` converts it to PNG).
- After a web firmware update the radio carries on playing by itself.

![Bluetooth screen](docs/Pic-4.jpg)

## Install the ready-made firmware

Download the files from the [Releases](../../releases) page.

### First install (new board)

You need [esptool](https://github.com/espressif/esptool) with ESP32-S31 support (tested with esptool 5.6.0:
`pip install esptool`). Unzip `yoRadio-S31-5inch-full-flash.zip`, connect the board by USB and run
(replace `COM5` with your port, e.g. `/dev/ttyUSB0` on Linux):

```
python -m esptool --chip esp32s31 -p COM5 erase-flash
python -m esptool --chip esp32s31 -p COM5 write-flash 0x0 yoRadio-S31-5inch-full-flash.bin
```

Use a **5 V / 2 A** power supply. A PC USB port can't supply enough at higher volume and the board resets.

### Setting up WiFi

After the first install the radio starts its own WiFi network **`yoRadioAP`**, password **`12345987`**.
Connect to it, open `http://192.168.4.1` and enter your WiFi name and password. The radio restarts and shows its IP
address on the screen; open that address in a browser to get the web interface.

An example station list is included; replace it with your own in the web interface's playlist editor.

### Updating

Web interface > Settings > system > **Firmware**, choose `yoRadio-S31-5inch-update.bin`. Your settings and stations
are kept.

## Build it yourself

1. Install [VS Code](https://code.visualstudio.com/) with the [PlatformIO](https://platformio.org/) extension
   (PlatformIO Core 6.2.0 or newer).
2. Clone this repository and open the folder in VS Code.
3. Optional, for MQTT / Home Assistant: copy `mqttoptions.h.example` to `mqttoptions.h` and enter your broker.
   `mqttoptions.h` is in `.gitignore` so your login can't be committed by accident.
4. Build the firmware and the web pages:
   ```
   pio run
   pio run -t buildfs
   ```
   The first build takes a long time: PlatformIO recompiles the ESP32-S31 Arduino core with Classic Bluetooth,
   A2DP and bigger network buffers (settings in `s31_sdkconfig.txt`). This changes the shared core in your
   PlatformIO folder, so another ESP32-S31 project without the same `custom_sdkconfig` makes PlatformIO reinstall
   it (and switching back rebuilds it again).
5. Flash. This board only boots when the image header says **DIO / 40 MHz**, so merge the files with esptool:
   ```
   cd .pio/build/yoradio-s31-jc8048f550
   python -m esptool --chip esp32s31 merge-bin -o full-flash.bin --flash-mode dio --flash-freq 40m --flash-size 16MB \
     0x2000 bootloader.bin 0x8000 partitions.bin 0xe000 <PlatformIO folder>/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin \
     0x10000 firmware.bin 0xc90000 spiffs.bin
   python -m esptool --chip esp32s31 -p COM5 write-flash 0x0 full-flash.bin
   ```
   After that, `firmware.bin` can be installed from the web interface (Settings > system > Firmware), or pushed
   from the command line with `tools/ota_push.sh <radio-ip>` (expects the file as
   `yoRadio-S31-5inch-OTA-firmware.bin` in the project folder).

Board settings live in `myoptions.h` (display, touch, Bluetooth, album art) and `platformio.ini`.
Platform: [pioarduino](https://github.com/pioarduino/platform-espressif32) 61.04.00 (Arduino core 4.0.0,
ESP-IDF 6.1.1).

## Bugs fixed in the original code

These were found while getting this board stable. Most are in yoRadio / yoRadio-Fusion itself, so other boards can
have them too.

| Problem | Cause | Fix |
|---|---|---|
| Some stations made the radio crash and boot-loop (seen with all connectmedia.hu streams) | The radio asked for `Icy-MetaData: 2`, and together with a `Range` header some servers put the song titles in the wrong place, which damaged the audio. The decoder then asked for a reconnect, and the audio task called `connecttohost()` while the main loop was still reading the same connection: null pointer crash. | Header removed (64 stations checked with and without it). The audio task now only *asks* for a reconnect or stop; `Audio::loop()` does it. |
| MP3 "invalid frame" counter never reset properly | `invalid_frame.start` started out `true`, and the 3-second window comparison was reversed | Both fixed in `mp3_decoder.cpp` |
| Watchdog reboots and freezes while the web page loads; speaker stutter on page reload | The web server task looked files up in SPIFFS for every request (0.1-0.4 s each on a big partition) and blocked its CPU core for over 5 seconds | Web files are loaded into PSRAM at boot and served from there, with ETag so browsers only re-download changed files (`src/core/webcache.*`) |
| Crash after changing the layout or VU settings a few times | Every layout or VU setting change rebuilt the whole screen and never freed the old one, until internal RAM ran out | Old widgets are now deleted (`Display::_destroyWidgets_detached()`, `Page::collect()/release()`) |
| Several web requests at once could exhaust internal RAM and hang the radio | Larger allocations all came from internal RAM | Allocations over 1 KB go to PSRAM |
| Web firmware update fails until a reboot after one interrupted upload | The interrupted update stayed "running" | Leftover update is aborted when a new one starts |
| VU peak markers stuck at full | A peak-fall setting of 0 froze them | 0 is treated as 1 |
| VU meters slow / speed depends on the frame rate | Smoothing was applied per frame | Smoothing is time based |
| Display slow (20 fps) | Off-screen buffers in PSRAM were filled column by column | Filled row by row (30 fps with Bluetooth running) |
| Phantom touches | GT911 driver trusted garbage after an I2C error | Reads are checked |
| Signal-strength icons never appeared | The icon glyphs aren't in the font used | Shown as text (`RSSI_DIGIT`) |
| Settings > bluetooth tab polling bug (from yoRadio-Fusion's web page) | | Fixed in `script.js` |

Bluetooth-specific fixes in the vendored [ESP32-A2DP](https://github.com/pschatzmann/ESP32-A2DP) library
(`lib/ESP32-A2DP`): connection events lost outside the "connecting" state, endless discovery after reconnect
attempts ran out, and a few smaller ones.

## Hardware notes

- Display: 800x480 RGB565, backlight GPIO17. Touch: GT911 on I2C SDA 2 / SCL 3 (passive mode).
- Audio: ES8389 at I2C address 0x10 (7-bit), I2S BCLK 54 / WS 47 / DOUT 56, amplifier enable GPIO42.
- SD card slot in SPI mode: CLK 24, MOSI 25, MISO 20, CS 23. The RTC is not used (the clock is set over the
  internet).

## What was left out

To keep this repository small, it only contains what this board uses. Drivers for other displays, touch chips and
the VS1053 decoder, SD card playback, RTC, DLNA, BME280, LED strip, and the screen languages other than English were
removed. For another board or language, use [yoRadio-Fusion](https://github.com/SimZs/yoRadio-Fusion).
MQTT is kept (optional, see above).

## License

GPL-3.0, like yoRadio (see [LICENSE](LICENSE)). The libraries in `lib/` and `src/` keep their own licenses.
