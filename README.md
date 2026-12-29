# Pi64 v3
Pi64 is a Commodore 64 emulator developed for the Raspberry Pi Pico (RP2040) using the Arduino IDE environment.
The project integrates support for the ILI9341 SPI display, game loading from SD card (or internal flash) — **.prg programs, .crt cartridges and .d64 disk images** — PS/2 keyboard input and SID audio output through **I2S (MAX98357A)** or **PWM (PAM8403)**, selectable from the configuration file.

# 🚀 Features
  -  Core: Emulation of 6502 (6510) CPU, CIA1/2 (with TOD clock and timer IRQ/NMI scheduled at the exact cycle), VIC-II (all 8 display modes, sprites, smooth scroll, bad lines) and SID.
  -  Display: ILI9341 320×240 SPI support, DMA strip-based video output.
  -  Storage: Loading .prg files, .sid files, **.crt cartridges** and **.d64 disk images** from the same games browser, with .jpg previews from MicroSD or LittleFS.
  -  Audio: SID output on **I2S** (MAX98357A) **or PWM** (low-pass filter + PAM8403), chosen with one line in `config_v2.h`, with three quality levels (FULL / BALANCED / FAST) and PolyBLEP anti-aliasing.
  -  Input: Single joystick with a switch for C64 port 1/2, PS/2 keyboard (+ 64-key virtual keyboard), **selectable keyboard layout (Italian / US)**.
  -  Disks: **D64 images** — launched directly from the games browser with automatic `LOAD`+`RUN`, or mounted in BASIC mode with the pop-up menu (FIRE + SKIP) and used as with a real 1541 (read-only).
  -  Cartridges: **.crt support** (Normal 8K/16K/Ultimax, Ocean, C64 Game System, Magic Desk, EasyFlash) with ROM banks cached in the Pico's internal flash.
  -  OSD: on-screen messages (joystick port, disk mounted/ejected, ...) shown in the bottom band of the screen.

# ✨ What's new (not yet in the previous README)
  - **Cartridge support (.crt)** — see [Cartridges](#-cartridges-crt).
  - **D64 disks from the games browser** with autostart — see [D64 disks](#-d64-disks-in-basic-mode).
  - **CIA-accurate interrupts**: the CPU runs exactly to the cycle a CIA timer underflows (IRQ of CIA1 / NMI of CIA2) and the emulation slice keeps its carry, so a PAL frame is a whole 19656 cycles again and raster splits driven by CIA timers no longer drift.
  - **SID refinements**: register writes are queued together with their emulated cycle and applied at the exact sample; PolyBLEP anti-aliasing for saw/pulse/hard-sync (`SID_POLYBLEP`); 6581-style DC offset (`SID_DIGI_DC`) so digitized samples played through the volume register `$D418` become audible; DAC table pre-scaled in RAM; three quality levels (the SID player uses FULL, games BALANCED, `QUALITY_FAST` is available for very heavy titles).
  - **PS/2 keyboard rework**: the keyboard shares the GPIO IRQ with the buttons (raw handler, no re-init after start), scancodes are applied inside the emulation loop with a minimum press duration guaranteed in emulated time, the PS/2 matrix no longer clashes with the virtual keyboard, and diagnostic counters (frame errors, glitches, overflows, dropped events) are printed together with the statistics.
  - **Selectable keyboard layout**: `KB_LAYOUT` = `PS2_LAYOUT_IT` (default) or `PS2_LAYOUT_US`, so punctuation keys match an Italian or a US/UK keyboard.
  - **Full virtual keyboard**: 4 rows × 16 columns = 64 keys (all the essential C64 keys).
  - **On-screen messages**: joystick port switch, disk mounted/ejected, mount failures are displayed for a few seconds in the bottom-left band.
  - **Games browser improvements**: list sorted alphabetically (up to 200 entries), long file names supported (64 characters, needed for .crt), accepts `.prg`, `.crt` and `.d64` in the same list.
  - **Volume row with percentage**: the menu shows `< VOLUME 70% >` and the level is saved to flash 1.5 s after the last change (also saved when you select another item).

# ✨ What's new in v2
  - **Dual core architecture**: core 0 runs the emulation (CPU, CIA, VIC raster lines), core 1 runs video presentation, virtual keyboard, on-screen messages and SID synthesis (`SID_ON_CORE1`, default 1).
  - **Audio-locked timing**: the audio DMA ring (driven by the Pico crystal) is the master clock. The emulator sleeps when it is ahead of the audio and, if the ring runs almost empty, the SID keeps generating samples ("audio first") so pitch stays correct and there are no underruns. Thresholds are expressed in milliseconds, so changing `SID_SAMPLE_RATE` requires no other tuning.
  - **Selectable audio output** (I2S or PWM) sharing the same buffering, pacing and SID player code.
  - **Volume control in the main menu** (works with both I2S and PWM, remembered after power-off).
  - **D64 disk support in BASIC mode** with a virtual 1541 (device 8) and a pop-up disk menu; see [D64 disks](#-d64-disks-in-basic-mode).
  - **Frame skip** (`FRAMESKIP_MIN` / `FRAMESKIP_MAX`) driven by the cost of presenting a frame and by audio lateness.
  - **Double-buffered 4-bit framebuffer** with handshake between the cores; a frame is dropped instead of blocking the emulation if video is still busy.
  - **Faster video path**: palette lookup table and DMA pipeline in 10-line strips (`VIDEO_STRIP_H`).
  - **Single joystick** with a push button to switch between C64 port 1 and port 2 (default port 2). An on-screen message shows the active port.
  - **More accurate VIC-II raster IRQ**: auto-ACK window is one full frame by default (`VIC_IRQ_AUTOACK_LINES`), fixing lost IRQs with long handlers.
  - **SID optimizations**: integer filter coefficients, DAC table pre-scaled in RAM, time-critical functions placed in RAM (`HOT`).
  - **Overclock at 300 MHz** with core voltage 1.30 V (was 276 MHz).
  - **Serial statistics** every 250 frames (`PROFILE_STATS`): load, slice time, audio fill, frame skip, dropped frames, guardrail hits.

# 🖼️ Screenshots

| | | |
|---|---|---|
| ![Main menu](images/01_menu.jpg) | ![BASIC](images/02_basic.jpg) | ![Game browser](images/03_gamebrowser.jpg) |
| *Main menu* | *BASIC* | *Games browser* |
| ![Game](images/04_game.jpg) | ![SID player](images/05_sidplayer.jpg) | ![Project](images/06_project.jpg) |
| *In game* | *SID player* | *The project* |

# 🛠️ Hardware Requirements
To build the project, you will need the following components:

 - Microcontroller: Raspberry Pi Pico (RP2040).
 - Display: 2.8" ILI9341 SPI (320×240) with integrated SD reader.
 - Audio (choose one):
    - **PWM**: low-pass RC filter + PAM8403 amplifier (mono) + 3W / 4–8Ω speaker.
    - **I2S**: MAX98357A amplifier module + 3W / 4–8Ω speaker.
 - Input:
    - PS/2 connector for Commodore 64 keyboard (or PC keyboard via adapter).
    - 1× directional joystick board with 5‑way switch + extra buttons.
    - 1× push button to switch the joystick port (1 ↔ 2).

# 🔌 Wiring
The Raspberry Pi Pico is the core of the system. Below are the connections, divided by module.

## 1. ILI9341 Display & SD Card

| Component | Module Pin | Pico Pin (GPIO) | Note |
|----------|-------------|------------------|------|
| Display  | VCC         | VSYS             | Powered directly from Pico |
|          | GND         | GND              | |
|          | SDO (MISO)  | GP16             | |
|          | LED         | 3V3              | |
|          | SCK         | GP18             | |
|          | SDI (MOSI)  | GP19             | |
|          | DC          | GP21             | |
|          | RESET       | GP20             | |
|          | CS          | GP17             | |
| SD Card  | SD_CS       | GP13             | |
|          | SD_SCK      | GP10             | |
|          | SD_MOSI     | GP11             | |
|          | SD_MISO     | GP12             | |

## 2. Audio

Select the output in `config_v2.h`:

```cpp
#define AUDIO_OUTPUT   AUDIO_OUT_I2S   // MAX98357A (default)
//#define AUDIO_OUTPUT AUDIO_OUT_PWM   // PWM + RC filter -> PAM8403
```

The two options use different pins, so only one needs to be wired.

### 2a. PWM + filter + PAM8403

Audio is generated via PWM on pin **GP26** (`PWM_AUDIO_PIN`), 11-bit resolution (`PWM_AUDIO_BITS`), carrier ≈ 146 kHz at 300 MHz. Samples are sent by DMA, so the PWM output is not affected by what the CPU is doing.<br/>
The signal passes through a passive low‑pass filter before entering the PAM8403 amplifier.<br/>
**Audio Filter Schematic**<br/>
1. PWM signal (GP26) → 1.5kΩ resistor
2. From the other end of the resistor:
    - 22nF capacitor to GND
    - 10µF capacitor to PAM8403 input
    - alternatively a two-stage filter can be used, as shown below:

                       R1 = 3.3 kΩ          R2 = 1 kΩ
          IN_PWM ----[ R1 ]----o----[ R2 ]----o----> IN PAM8403
                        V1     |      Vout    |
                             [ C1 ]         [ C2 ]
                             15 nF          47 nF
                               |              |
                              GND            GND
      Note: This cascade configuration is effective for converting a PWM signal into a clean analog (PAM) voltage for the input of the PAM8403 amplifier, while attenuating the high frequencies of the PWM carrier.
3. PAM8403 must be powered from an external 5V supply with a common GND shared with the Pico.

Volume: use the **VOLUME** entry of the main menu. `PWM_GAIN_Q8` in `config_v2.h` (256 = full scale, default 77 ≈ 0.3) is the gain at the default menu level (70%); 100% is about twice that (≈ 0.6). If the sound is distorted at your amplifier, lower `PWM_GAIN_Q8`.

### 2b. I2S + MAX98357A

| MAX98357A | Pico Pin (GPIO) | Note |
|-----------|------------------|------|
| DIN       | GP28             | `I2S_DIN_PIN` |
| BCLK      | GP26             | `I2S_BCLK_PIN` |
| LRC       | GP27             | always BCLK + 1 (set by the library) |
| VIN / GND | 5V (dedicated) / GND | common GND with the Pico |

Left and right channels are identical, so the module can stay in (L+R)/2 mode (check your breakout's SD pin).<br/>
Volume: use the **VOLUME** entry of the main menu. `I2S_GAIN_Q8` in `config_v2.h` (256 = 1.0, default 90) is the gain at the default menu level (70%); 100% is about twice that (≈ 0.7).

## 3. PS/2 Keyboard & System Buttons

The PS/2 keyboard is powered at 3.3V directly from the Pico.

| Device   | Function   | Pico Pin (GPIO) | Note |
|----------|------------|------------------|-----|
| Keyboard | PS2 DATA   | GP14 ||
|          | PS2 CLOCK  | GP15 ||
| Buttons  | SKIP       | GP8  |extra mapped to the joystick; in BASIC: FIRE + SKIP opens the disk menu|
|          | REBOOT     | GP1  |extra mapped to the joystick|
|          | KB TOGGLE  | GP7  |extra mapped to the joystick|
|          | JOY PORT   | GP22 |switch joystick between C64 port 1 and 2|

All buttons use internal pull‑ups and close the contact to GND.

Punctuation keys depend on the configured keyboard layout (`KB_LAYOUT` in `configs.h`): `PS2_LAYOUT_IT` (default) maps an Italian keyboard (à → `:`, ù → `=`, ò → `;`, è → `@`, ...), `PS2_LAYOUT_US` maps a US/UK one (`'` → `:`, `=` → `=`, `;` → `;`, `[` → `@`, ...).

## 4. Joystick

The joystick uses internal pull‑up resistors. Each button closes the contact to GND.

| Joystick GPIO | Function |
|---------------|----------|
| GP2           | UP |
| GP3           | DOWN |
| GP4           | LEFT |
| GP5           | RIGHT |
| GP6           | FIRE |

Directional board buttons are also mapped to SKIP, REBOOT, and KB TOGGLE.<br/>
The joystick is connected to **C64 port 2** at start (`JOY_PORT_DEFAULT`). Press the JOY PORT button (GP22) to switch to port 1 and back; an on-screen message shows the active port.

## 5. GPIO summary

| GPIO | Use | GPIO | Use |
|------|-----|------|-----|
| GP0  | free | GP14 | PS/2 DATA |
| GP1  | REBOOT | GP15 | PS/2 CLOCK |
| GP2–GP6 | Joystick | GP16–GP21 | Display |
| GP7  | KB TOGGLE | GP22 | JOY PORT switch |
| GP8  | SKIP | GP26 | PWM audio **or** I2S BCLK |
| GP9  | free | GP27 | I2S LRC (free with PWM) |
| GP10–GP13 | SD card | GP28 | I2S DIN (free with PWM) |

# 📝 Technical Notes

- Power:<br/>
    Pico powered via USB.<br/>
    Display uses VSYS (5V required for SD reader).<br/>
    PS/2 keyboard must support 3.3V, otherwise use voltage dividers.<br/>
    Audio amplifier requires dedicated 5V to avoid noise.<br/>

- Audio:<br/>
    With PWM, filter cutoff ≈ 4.8kHz (low for SID, but reduces ticks/noise).<br/>
    Default sample rate is 22050 Hz (`SID_SAMPLE_RATE` in `configs.h`); 31250 and 44100 are supported but cost more CPU.<br/>
    Audio buffer thresholds are in milliseconds in `config_v2.h` (`AUDIO_TARGET_FRAMES`, `AUDIO_LOW_FRAMES`, `AUDIO_CRIT_FRAMES`).<br/>

- SID:<br/>
    PolyBLEP anti-aliasing can be switched off with `SID_POLYBLEP 0` (a few comparisons per sample saved).<br/>
    `SID_DIGI_DC` (default 16384) is the mixer DC offset that makes `$D418`-volume digitized samples audible, like on the 6581; lower it (e.g. 8192) if digi play too loud.<br/>

- Cartridges:<br/>
    .crt ROM banks are stored in the Pico's internal flash, in the free space between the end of the sketch and the start of the file system. Big cartridges (EasyFlash, 1 MB) therefore need that space to be available; the banks of the last selected cartridge are kept, so selecting the same cart again does not rewrite the flash (faster, less wear).<br/>

- Keyboard:<br/>
    Scancodes are decoded by a raw GPIO handler that coexists with the system buttons and applied inside the emulation loop; the minimum key-press duration is guaranteed in emulated (C64) time even when the emulation slows down.<br/>

- TFT_eSPI Configuration:<br/>
    Replace User_Setup.h with:<br/>
        - Driver: ILI9341<br/>
        - SPI Frequency: 80MHz<br/>
        - DMA: Enabled<br/>

If you notice graphical glitches, reduce SPI frequency to 40–50MHz.

# 📂 Software Setup

The project is developed for Arduino IDE using the RP2040 core (arduino-pico, tested with 6.3.2).<br/>
## Required Libraries

Make sure you have installed:<br/>
    - TFT_eSPI (configured for ILI9341 on Pico)<br/>
    - TJpg_Decoder (for game previews)<br/>
    - SD and LittleFS (included in the arduino-pico core)<br/>

The audio libraries (I2S, AudioBufferManager) are also part of the core. `cpu.h` includes `cia1.h` / `cia2.h` in lowercase: on Linux, where file names are case-sensitive, create links or rename the includes.

## SD Card Structure

The emulator looks for files inside the /Pi64 directory.<br/>
Organize your SD card like this:<br/>

        Pi64/
        ├─ audio/
        │   ├─ commando.sid
        │   └─ noImage.jpg
        ├─ disk/
        │   ├─ mydisk.d64
        │   └─ othergame.d64
        └─ games/
            ├─ pacman.prg
            ├─ pacman.jpg
            ├─ zaxxon.crt
            ├─ zaxxon.jpg
            ├─ multiload.d64
            └─ noImage.jpg

Images must be 200x150px jpg no progressive format. Each file can have its own preview (`<name>.jpg` next to `<name>.prg`/`.crt`/`.d64`); when the preview is missing, `noImage.jpg` is shown instead. All three types appear together in the games list, sorted alphabetically.

## Using LittleFS Instead of a Physical SD Card

Instead of using a physical SD card, you can store the entire Pi64 folder directly inside the Pico’s onboard flash memory.<br/>
To do this, use the LittleFS Upload Tool for Arduino IDE, which uploads the contents of your local /data folder into the Pico’s flash filesystem.<br/>
Official documentation:<br/>
Arduino-Pico LittleFS guide:<br/>
https://arduino-pico.readthedocs.io/en/latest/filesystems.html<br/>
LittleFS Upload Tool (arduino-littlefs-upload):<br/>
https://github.com/earlephilhower/arduino-littlefs-upload<br/>

# 🎮 Usage

1. **Startup**: On boot, the main menu appears with the Pi64 logo.<br/>
2. **Navigation**: Use the joystick to move between options:<br/>
    **START BASIC**: Launches the standard BASIC interpreter.<br/>
    **GAMES BROWSER**: Opens the file browser to load a .prg, .crt or .d64 from SD/LittleFS.<br/>
    **SID PLAYER**: Opens the audio browser to load and play a .sid file.<br/>
    **VOLUME**: select it and press joystick **LEFT / RIGHT** to lower / raise the volume (0–100% in 10% steps, 0 = mute; the row shows the current percentage). FIRE does nothing on this row. The level is saved to flash ~1.5 s after the last change.<br/>
3. **Games Browser**: Scroll through the game list (sorted alphabetically) with the joystick and press Fire to load the selected file — `.prg`, `.crt` and `.d64` are all accepted:
    - **.prg**: loaded into RAM and started with `RUN`.
    - **.crt**: banks are written to flash, then the C64 resets and the KERNAL boots the cartridge ("LOADING CRT..." while it loads; on error a message is shown and the Pico restarts).
    - **.d64**: the disk is mounted on device 8 and the game starts on its own (see [D64 disks](#-d64-disks-in-basic-mode)).<br/>
4. **SID Browser**: Scroll through audio files; press Fire to load the selected .sid. The player screen shows title, author, release year and "Song x of y". In the player, LEFT / RIGHT change song (with wrap-around), REBOOT exits.<br/>
5. **In game**: JOY PORT switches the joystick port (message on screen), KB TOGGLE shows/hides the virtual keyboard (the joystick then drives the keyboard), SKIP types the intro-skip key sequence, REBOOT restarts the Pico.<br/>

The **SKIP** sequence types, one key at a time: `N`, `Y`, `1`, `SPACE`, `RETURN`, `F1`, `F3`, `F7`, `F5`, `H`, `RUN/STOP` — enough to get through the most common intro/protector screens. It is disabled in BASIC (where SKIP opens the disk menu instead).

# 💾 D64 disks in BASIC mode

Put your `.d64` images in `/Pi64/disk/` (SD card, or LittleFS if no SD is present), choose **START BASIC** from the main menu and, once the `READY.` prompt is there:

1. Press **FIRE + SKIP** together (hold SKIP first, then FIRE, so the joystick does not type anything into the BASIC line).
2. A pop-up lists the `.d64` files (sorted by name). **UP/DOWN** to choose, **FIRE** to mount, **LEFT** or **SKIP** to cancel. The first row, `[ EJECT DISK ]`, removes the disk. The mounted disk is marked with `*`. Mounting is confirmed with an on-screen message (`DISK: <name>` / `DISK EJECTED`).
3. Use the disk as device 8:

```
LOAD "$",8              (then LIST: directory, with BLOCKS FREE)
LOAD "$:A*",8           (directory filtered by a pattern)
LOAD "GAME",8           (then RUN)
LOAD "GAME",8,1         (loads at the address stored in the file, e.g. machine code)
LOAD "*",8              (first file of the disk)
LOAD "G?ME",8           (? = one character, * = the rest of the name)
VERIFY "GAME",8
OPEN 15,8,15 : INPUT#15,A,B$,C,D : PRINT A;B$ : CLOSE 15     (drive error channel, in a program)
OPEN 2,8,3,"DATA,S,R"  : INPUT#2,A$ : CLOSE 2                 (sequential files, in a program)
```

The BASIC messages (`SEARCHING FOR`, `LOADING`, `?FILE NOT FOUND`, `?DEVICE NOT PRESENT`) are the ones from the original KERNAL.
A disk can be changed at any time from the same menu. With no disk mounted, any access to device 8 gives `?DEVICE NOT PRESENT ERROR`.

## D64 games directly from the browser

A `.d64` chosen in the **GAMES BROWSER** starts without typing anything:

1. The disk is mounted on device 8 and the KERNAL serial traps are armed.
2. As soon as the emulator sees the C64 waiting at `READY.`, it types `LOAD"*",8,1` (abbreviated, so the whole line fits the 10-key buffer) and then `RUN`. The check is made only when the KERNAL editor is really waiting for input, so it does not interfere with other boots.
3. The virtual drive stays mounted while the game runs, so **multi-load games** that read more files from disk through the KERNAL keep working.

In this mode the FIRE + SKIP pop-up menu is not available (it stays a BASIC-mode feature), but the disk is usable exactly as in BASIC: same KERNAL traps, same read-only 1541.

**How it works.** The emulator does not simulate the IEC bus bit by bit. The CPU intercepts the eight KERNAL serial routines (LISTEN, TALK, SECOND, TKSA, CIOUT, ACPTR, UNLSN, UNTLK) and hands them to a virtual 1541 (`D64Drive`), so the original ROM handles LOAD, OPEN, INPUT#, GET#, error messages and so on. The traps work only when `DISK_ENABLE` is on. Disk sectors are read from the card on demand, only on core 0; the pop-up menu (core 1) asks for mount/eject through a small mailbox and keeps serving the audio while waiting.

**Limits**
 - Read-only: `SAVE` and writing to the disk are refused (`SAVE` gives `?DEVICE NOT PRESENT ERROR`, the error channel reports `26,WRITE PROTECT ON`).
 - Only the KERNAL serial routines are emulated: programs with their own fast loaders or custom drive code do not work from the disk.
 - Not supported: REL files, direct access (`#`, `B-R`, `M-R`...), 1541 DOS commands other than `I`/`UI`/`UJ`.
 - Image sizes accepted: 35, 40 and 42 tracks, with or without error bytes (174848, 175531, 196608, 197376, 205312 and 206114 bytes). Up to 3 channels (files) can be open at the same time.
 - File names are matched byte by byte as PETSCII: type them in the default (upper case) mode.
 - While the BASIC pop-up menu is open the C64 keeps running, but the picture is not updated.

In BASIC the SKIP button no longer starts the "skip intro" key sequence (it is still active in games).

# 🕹️ Cartridges (.crt)

Cartridge images can be selected in the **GAMES BROWSER** like any other file.

**Supported types** (CRT header, chip packets with ROM or EEPROM):
 - `0` — Normal cartridge, 8K (`$8000`), 16K (`$8000`+`$A000`) and **Ultimax** (boot vectors taken from the cartridge ROM);
 - `5` — Ocean (bank register in `$DE00`);
 - `15` — C64 Game System (CGS);
 - `19` — Magic Desk (bank register in `$DE00`);
 - `32` — EasyFlash (bank in `$DE00`, EXROM/GAME control in `$DE02`, 256-byte RAM at `$DF00`).

Up to **128 banks of 8 KB** (1 MB, i.e. a full EasyFlash) are supported (`CART_MAX_BANKS`).

**How to use**: just pick the `.crt` in the browser. The message `LOADING CRT...` is shown while the ROM banks are written into the Pico's internal flash; if the file is not a valid CRT an error message appears and the Pico restarts.

**How it works.** The ROM banks are stored once in the free flash space between the end of the sketch and the start of the file system, sector-aligned; if the same cartridge is selected again, banks are not rewritten (faster start, no flash wear). The cartridge is inserted **before** the C64 reset: the `EXROM`/`GAME` lines from the header drive the PLA memory map, and bank switching happens through the I/O registers at `$DE00`–`$DFFF` (writes that change the lines rebuild the memory map). The KERNAL then boots the cartridge normally, exactly like on real hardware.

**Limits**
 - Banked types with special hardware not in the list above are not emulated.
 - Nothing is saved back: EasyFlash EEPROM writes are not persistent (the `$DF00` RAM is volatile, in emulator RAM).
 - With a cartridge active, the flash between the sketch and the file system must be big enough for the whole image (EasyFlash = 1 MB).

# ⚙️ Configuration

Main options in `configs.h` and `config_v2.h`:

| Option | Default | Meaning |
|--------|---------|---------|
| `PICO_CLOCK_KHZ` | 300000 | System clock (overclock) |
| `AUDIO_OUTPUT` | `AUDIO_OUT_I2S` | Audio output: `AUDIO_OUT_I2S` or `AUDIO_OUT_PWM` |
| `PWM_AUDIO_PIN` / `PWM_AUDIO_BITS` / `PWM_GAIN_Q8` | 26 / 11 / 77 | PWM pin, resolution, volume |
| `I2S_DIN_PIN` / `I2S_BCLK_PIN` / `I2S_GAIN_Q8` | 28 / 26 / 90 | I2S pins and volume |
| `SID_SAMPLE_RATE` | 22050 | SID sample rate |
| `SID_ON_CORE1` | 1 | SID synthesis on core 1 (0 = core 0) |
| `SID_POLYBLEP` | 1 | PolyBLEP anti-aliasing for saw/pulse/hard-sync |
| `SID_DIGI_DC` | 16384 | Mixer DC offset (6581-style) that makes `$D418` digi audible |
| `KB_LAYOUT` | `PS2_LAYOUT_IT` | PS/2 keyboard layout (`PS2_LAYOUT_IT` or `PS2_LAYOUT_US`) |
| `FRAMESKIP_MIN` / `FRAMESKIP_MAX` | 0 / 4 | Skipped frames between two presented frames |
| `FRAMESKIP_SKIP_PIXELS` | 0 | 1 = skip pixel rendering in non-presented frames |
| `VIC_IRQ_AUTOACK_LINES` | 312 | Raster IRQ auto-ACK window (2–3 = legacy behaviour) |
| `JOY_PORT_DEFAULT` | 2 | C64 joystick port at start |
| `PROFILE_STATS` | 0 | Statistics on the serial port every 250 frames (1 = on) |
| `AUDIO_VOLUME_STEPS` / `AUDIO_VOLUME_DEFAULT` | 10 / 7 | Volume levels in the menu (0 = mute) / level at first boot. At the default level the gain equals `I2S_GAIN_Q8` / `PWM_GAIN_Q8`; the curve is quadratic |
| `DISK_ENABLE` | 1 | D64 support (0 = no menu, no disk service) |
| `DISK_DEVICE` | 8 | Device number of the virtual drive |
| `DISK_DIR` | `/Pi64/disk` | Folder scanned for `.d64` files |
| `DISK_MAX_FILES` / `DISK_NAME_LEN` | 32 / 48 | Files listed in the menu / maximum file name length |

# ⚡ Performance & Overclock

To achieve acceptable emulation speed, the Raspberry Pi Pico is pushed beyond its factory specifications.<br/>
In configs.h:<br/>

            #define PICO_CLOCK_KHZ 300000 // Overclock to 300MHz

At start the core voltage is raised to 1.30 V. If your board is unstable, lower the clock (276000 was the value used by the first version).<br/>
This frequency allows:<br/>
    - SPI bus at 80MHz for the display<br/>
    - Real‑time processing of 6502 CPU cycles and SID audio<br/>

With `PROFILE_STATS 1`, the serial monitor (115200 baud) shows a line like:<br/>

            [emu] 22050Hz sid=..% load=..% slice avg=..us max=..us fill=.. skip=.. present=..us drop=.. guard=.. filler=..

followed by SID queue and keyboard diagnostics:

            [sid] coda=.. overflow=..
            [kbd] edge=.. byte=.. err=.. glitch=.. ovf=.. coda=.. persi=..

`fill` is the audio ring level, `skip` the current frame skip, `guard`/`filler` count the times the audio guardrail had to intervene (if they keep growing, the emulator is too slow for that game: lower the sample rate or raise `FRAMESKIP_MAX`). The `[kbd]` counters report PS/2 frame errors, glitches, overflows and dropped events: useful to debug a flaky keyboard wiring.

# ⚠️ Disclaimer

This project is provided “as is”, for hobby and experimental use.<br/>
Overclock: May reduce microcontroller lifespan or cause thermal instability.<br/>
Hardware: The author is not responsible for damage to components (Pico, display, speaker), overheating, or malfunctions caused by incorrect wiring or use of the provided software.<br/>
Risks: Any hardware or software modification is performed at the user’s own risk.

# 📜 License & Credits

**Author**: Ivan Vettori *ivanvddr*<br/>
**License**: GNU GPL v3.0<br/>
