# SimpleFTPServer, avionix fork

Fork of [xreef/SimpleFTPServer](https://github.com/xreef/SimpleFTPServer), based on the upstream
release 3.0.5. Branch `avionix` is that release plus the commits below, one commit per problem. The
original README follows after the second horizontal rule, unchanged.

## Why this fork exists

1. **Fixes upstream did not take.** PR [#98](https://github.com/xreef/SimpleFTPServer/pull/98) was
   closed after two of its fixes went into 3.0.3 (the filename capture in `closeTransfer()` and the
   `readChar()` bounds check); the rest was not merged. PR
   [#100](https://github.com/xreef/SimpleFTPServer/pull/100) was closed after the short-write rewind
   went into 3.0.3; the aligned re-read was not adopted.
2. **Fixes that are incomplete in 3.0.5.** Each item under "Problems fixed" below fails in 3.0.5 as
   released. They were measured on an ESP32-S3 with an SD card (`STORAGE_SD_MMC`,
   `NETWORK_ESP32`), served over WiFi.
3. **A hook upstream declined.** PR [#97](https://github.com/xreef/SimpleFTPServer/pull/97) (a
   command hook and caller-driven transfers) was closed: the library keeps a minimal static RAM and
   flash footprint down to 8-bit AVR boards, and the maintainer pointed to a fork for ESP32
   applications. This fork keeps the hook; see "Command hook and custom transfers".

Tested: ESP32-S3, Arduino-ESP32, `STORAGE_SD_MMC`, `NETWORK_ESP32`. Not tested: every other
platform, network class and storage backend; AVR boards pay the hook's extra instance fields and a
listing line buffer (`FTP_LIST_LINE_SIZE` bytes per server instance).

## Problems fixed

| Problem in 3.0.5 | Fix |
| --- | --- |
| **No real file time in `MLSD`, `MLST` and `MDTM` on `STORAGE_SD_MMC`.** `MLSD` sends `Modify=19700101000000` for every entry, though `LIST` prints the real time. `getFileModTime()` returns true without writing the date and time, so `MLST` and `MDTM` format zeros as `19800000000000`, a month 00 and day 00 that RFC 3659 does not allow. | `MLSD` and `MLST` send `getLastWrite()` in UTC, and `MDTM` converts the same time. A time before 1980-01-01, which no FAT entry holds, leaves the `Modify` fact out of `MLSD` and `MLST` and answers `550` to `MDTM`. The comparison assumes `TZ` is UTC, because ESP-IDF builds `getLastWrite()` with `mktime()`. |
| **`EPSV` reply lost behind a router.** The `229 Entering Extended Passive Mode (|||port|)` line leaves in three `print()` calls. Behind a MikroTik access point the first segment, `229 Entering Extended Passive Mode (|||`, never reached the client, so the client never learned the data port and `LIST` timed out. Which device drops the segment was not isolated. | The reply is formatted into a buffer and sent in one write. |
| **A second transfer started during a transfer.** `dataConnect()` returns at once on an open data connection, so a second `RETR`, `LIST` or `STOR` overwrote the running transfer's file and directory, `PASV`, `EPSV` and `PORT` stopped its data socket, and its end was never reported. A client that closed the data connection and sent its next command at once got that reply out of order. | `RETR`, `LIST`, `NLST`, `MLSD`, `STOR`, `APPE`, `PASV`, `EPSV` and `PORT` answer `425 Transfer in progress` while a transfer runs. A transfer whose data connection is closed ends first, so its `226` or `426` precedes the next reply. |
| **Unaligned `RETR` reads.** After a short-write rewind or a `REST` the file offset is not a multiple of 4, and an unaligned read costs ESP32 `sdmmc_read_sectors()` a 512-byte DMA bounce buffer per sector. | The read lands at `buf + (offset & 3)`, so whole sectors are aligned. |
| **`FF_MAX_LFN` defined twice.** `FtpServer.h` and the framework's FatFs `ffconf.h` both define it. A translation unit that includes both fails under `-Werror`, and the later definition sizes the FTP path buffers. | The header takes FatFs's value when it is already defined, in either include order. |
| **A shut TCP window ended `RETR` and spoiled listings.** A zero-byte write is a transmit buffer that was short for a moment, not a departed peer, but `RETR` ended on it. A listing entry left in up to nine `print()` calls, so a window that shut mid-entry left half a line in the stream with the directory cursor already past it. | `RETR` keeps the unsent end of the block in `buf` and sends it first on the next round: no second blocking write, no card read per retry. A listing renders an entry once and resumes it. Their writes go through one function that moves the idle deadline. |
| **Nothing bounded a stalled `RETR` or listing.** Only `STOR` honoured `FTP_TRANSFER_STALL_TIMEOUT_MS`. The others ended at `FTP_TIME_OUT`, the idle bound of the command channel (five minutes by default), and a `NOOP` on the control connection restarted that bound. A transfer that ended after a long stall was followed by `530 Timeout` right after its `226`. | `RETR` and the listings end with `426` after `FTP_TRANSFER_STALL_TIMEOUT_MS` (10 s by default) without a byte sent, counted from the last byte, not from the last command. The idle clock restarts when a transfer ends. `FTP_TRANSFER_STALL_BOUNDS_ALL` is defined, so a program can check the library holds the bound. |
| **`226` for a truncated file.** `doRetrieve()` fell through to `closeTransfer()` when `file.read()` returned 0 or less, so a read error or an early end of file answered `226`. | The transfer aborts with `426` unless the whole file was sent. |
| **The application was not told that a transfer ended.** `closeTransfer()` sent `FTP_TRANSFER_STOP` only when time and bytes were both non-zero, and a dropped data connection sent no callback. A listing fired the callbacks too, with a closed file's name and no start to pair with. | `FTP_TRANSFER_STOP` and `FTP_TRANSFER_ERROR` fire once for every `RETR` and `STOR` end, and for nothing else. |
| **`end()` left a transfer open.** With the control socket already dead (WiFi dropped mid-`RETR`), `end()` reset the state without closing the file or telling the application. With a client, `FTP_DISCONNECT` fired twice. | `end()` aborts a live transfer when there is no client, and fires `FTP_DISCONNECT` once. |
| **No card size or free space on `STORAGE_SD_MMC`.** `capacity()` and `free()` return `true`, so `SITE FREE` answers `200 1 kB free of 1 kB capacity` and the `FTP_FREE_SPACE_CHANGE` callback carries 1. | Both return kB from `totalBytes()` and `usedBytes()`, which are 64-bit, so a card over 4 GiB does not wrap. `usedBytes()` calls `f_getfree()`; its time on a large card was not measured. |
| **A file of 2 GiB or more listed with a negative size.** Sizes went through `long`, 32 bits on Xtensa, and out through `%ld`: a 4 294 901 760 B file read `-65536` in `LIST`, `MLSD`, `MLST`, `SIZE` and the `150` reply. | They go through `unsigned long` and `%lu`. A client that reads the size to verify a copy now sees the file's length. |
| **`REST` at 2 GiB or more read the wrong bytes.** The offset went through `atol`, a signed 32-bit `long` on Xtensa, so every offset from 2 GiB read at one position: on a 4 294 901 760 B file, `REST 2147483648` and `REST 2147483649` each followed by `RETR` returned the same first 16 bytes, with the right length. A resume past 2 GiB wrote wrong data under the right size. | An offset of 2 GiB or more is refused with `501 REST offset must be below 2147483648 (2 GiB).` Read as unsigned, it reaches `fseek`, whose `long` offset and the VFS `lseek`'s `off_t` are both signed 32 bits: the transfer closed with no byte after `150`. A refused `REST` also clears an earlier one, so the next `RETR` starts at 0, and so does a `STOR`, an `APPE`, a custom transfer or a `RETR` answered `450` before it. A file of 2 GiB or more still downloads whole from the start, and so does a read that begins below 2 GiB and crosses it; only a restart at or past 2 GiB is refused. Not yet run with the `501` on a board. |

Behaviour changes to know before upgrading from 3.0.5: a second transfer is refused instead of
overwriting the first; a stalled `RETR` or listing ends after `FTP_TRANSFER_STALL_TIMEOUT_MS`, which
ends the session (the client logs in again); a zero-byte write is waited out up to that timeout
instead of ending the transfer. On `NETWORK_WiFiNINA` and `NETWORK_WiFiS3` this replaces the 3.0.5
retry of `data.write()` for up to 2000 ms and its `426` on a zero-byte write in `doRetrieve()`; the
replacement was not run on those boards.

## Command hook and custom transfers

`setCommandHandler()` installs a function that runs for every command before the built-in dispatch.
Through the `FtpResponse` it gets, the hook takes the command over
(`reply()`), changes which command runs (`rewriteCommand()`, which is not filtered again), or does
nothing and lets the built-in run. `beginCustomTransfer()` starts a data transfer the caller drives
one chunk per `handleFTP()` round, so the control channel stays responsive; `onEnd` runs exactly once
for every outcome, and the transfer ends at the stall timeout like `RETR`.

A sketch of the API, not built as a program:

```cpp
#include <SimpleFTPServer.h>

FtpServer ftp;

struct Counter { uint16_t next; };     // state of one custom transfer, owned by the sketch

// One chunk per round; must not block. >0 bytes sent, 0 socket full (retried next round),
// -1 done, < -1 error.
int sendChunk(void* ctx, Client& data) {
  Counter* c = static_cast<Counter*>(ctx);
  if (c->next == 1000) return -1;
  char line[24];
  int n = snprintf(line, sizeof line, "line %u\r\n", c->next);
  size_t taken = data.write(reinterpret_cast<const uint8_t*>(line), n);
  if (taken == 0) return 0;
  if (taken < static_cast<size_t>(n)) return -2;   // a real source keeps the unsent end, as RETR does
  c->next++;
  return n;
}

// Runs exactly once, on done, abort and lost connection. nullptr: the library answers 226 or 426.
const char* onEnd(void* ctx, CustomTransfer::TransferResult result) {
  delete static_cast<Counter*>(ctx);
  return nullptr;
}

const CustomTransfer kCounter = { "counter.txt", sendChunk, onEnd };   // name, sendChunk, onEnd

void onCommand(FtpResponse& res, const char* command, const char* parameter) {
  if (strcasecmp(command, "DELE") == 0) {
    res.reply("550 Read-only.");                       // handled: the built-in DELE is skipped
  } else if (strcasecmp(command, "XLATEST") == 0) {
    if (!res.isAuthenticated()) { res.reply("530 Please log in."); return; }
    res.rewriteCommand("RETR", "TEL00147.bin");        // the built-in RETR runs instead
  } else if (strcasecmp(command, "XCOUNT") == 0) {
    if (!res.isAuthenticated()) { res.reply("530 Please log in."); return; }
    Counter* c = new Counter{0};
    if (!res.beginCustomTransfer(&kCounter, c)) delete c;   // false: no data connection, no onEnd
  }                                                    // any other command: the built-in runs
}

void setup() {
  ftp.setCommandHandler(onCommand);
  ftp.begin("user", "pass");
}

void loop() { ftp.handleFTP(); }
```

`setAuthenticated()` lets a hook implement its own login (a token, an IP allow-list) that the rest
of the session honours. `beginCustomTransfer()` answers `425` while another transfer runs.

---

# SimpleFTPServer Library 3.0.5

![SimpleFTPServer Logo](resources/SimpleFTPServerLogo.png)

[![arduino-library-badge](https://www.ardu-badge.com/badge/SimpleFTPServer.svg?)](https://www.ardu-badge.com/SimpleFTPServer)
[![](https://img.shields.io/badge/Platform-Arduino%20%7C%20ArduinoSAMD%20%7C%20UNO%20R4%20WiFi%20%7C%20ESP32%20%7C%20ESP8266%20%7C%20RP2040%20%7C%20STM32-green.svg)]()
[![](https://img.shields.io/badge/License-MIT-lightgrey.svg)](LICENSE.md)

A lightweight Arduino/embedded library to expose a device filesystem over FTP, allowing uploads, downloads and remote file management from standard FTP clients (FileZilla, WinSCP, Explorer, etc.). This version supports a single FTP session.

**Author:** Renzo Mischianti
**Website:** [www.mischianti.org](https://www.mischianti.org/category/my-libraries/simple-ftp-server/)
**GitHub:** [xreef/SimpleFTPServer](https://github.com/xreef/SimpleFTPServer)

---

## 📚 Documentation & Tutorials
Complete tutorials and platform-specific guides by the author are available on mischianti.org.

### General Documentation
- 🌐 **[Simple FTP Server Library Home](https://www.mischianti.org/category/my-libraries/simple-ftp-server/)** - Main library page with articles and examples
- 📖 **[FTP server on ESP8266 and ESP32](https://www.mischianti.org/2020/02/08/ftp-server-on-esp8266-and-esp32)** - Getting started guide
- 📖 **[Simple FTP server library now with support for Wio Terminal and SD](https://www.mischianti.org/2021/07/01/simple-ftp-server-library-now-with-support-for-wio-terminal-and-sd/)**

---

## 📋 Table of Contents
- [Features](#-features)
- [Supported Platforms](#-supported-platforms)
- [Supported Network Interfaces](#-supported-network-interfaces)
- [Supported Storage Systems](#-supported-storage-systems)
- [Installation](#-installation)
- [Basic Usage](#-basic-usage)
- [Configuration](#-configuration)
- [Included Examples](#-included-examples)
- [Changelog](#-changelog)
- [License](#-license)
- [Contributing](#-contributing)
- [Support & Contact](#-support--contact)

## ✨ Features

- Expose device filesystem via a single FTP session (upload, download, delete, rename, list)
- Resume support (REST) and RFC-like commands (ALLO, STAT, SYST, HELP)
- Passive (`PASV`, `EPSV`) and active (`PORT`) data connections
- A second client (e.g. a FileZilla transfer connection) is accepted when the current session is idle (ESP32/ESP8266 WiFi, WiFiNINA, WiFiS3)
- UTF-8 filename support (configurable)
- Configurable buffers and timeouts via `FtpServerKey.h`
- Works with internal flash filesystems (SPIFFS, LittleFS, FFAT) and external SD (SD, SdFat)
- Small footprint and simple API: `begin()` and `handleFTP()`

## 🎯 Supported Platforms

| Platform | Filesystems | Notes |
|---|---|---|
| ESP32 | SPIFFS, LittleFS, FFAT, SD, SD_MMC | Full support, see examples |
| ESP8266 | SPIFFS, LittleFS, SD | Limited RAM vs ESP32 |
| RP2040 / Pico W | LittleFS, SD | See Pico W examples |
| STM32 | SdFat, SPI flash | Use SdFat examples |
| Arduino (AVR) | SD (8.3), SdFat | Mega 2560 + W5100/W5500 shield; use SdFat for better compatibility |
| Arduino SAMD (Nano 33 IoT, MKR WiFi 1010) | SD, SdFat | WiFiNINA (firmware >= 1.5.0), see `Arduino_WiFiNINA_SD` |
| Arduino UNO R4 WiFi | SD (8.3) | WiFiS3 + SPI microSD module (CS pin in `SD.begin()`) |
| Wio Terminal | SdFat, Seed SD, native FAT | See Wio examples |

> ⚠️ Note: Some older AVR boards (Uno/Mega) have limited RAM and may not support large transfers.

## 🌐 Supported Network Interfaces

- WiFi (ESP32, ESP8266, RP2040-W, WiFiNINA, WiFiS3 on Arduino UNO R4 WiFi)
- Ethernet (W5x00, W5500, ENC28J60, ESP32-ETH)
- Seeed RTL8720DN

## 💾 Supported Storage Systems

### Internal flash
- SPIFFS (ESP8266/ESP32)
- LittleFS (ESP8266/ESP32/RP2040)
- FFAT (ESP32)

### External storage
- SD (Arduino SD library)
- SdFat / SdFat2 (recommended)
- SD_MMC (ESP32)
- Adafruit_SPIFlash

## 📦 Installation

### Arduino IDE (Library Manager)
1. Open Arduino IDE
2. Sketch > Include Library > Manage Libraries
3. Search for "SimpleFTPServer" and install

### Manual installation
1. Copy the repository folder into your Arduino `libraries/` folder
2. Restart Arduino IDE

### PlatformIO
Add to `platformio.ini`:
```ini
lib_deps = xreef/SimpleFTPServer
```

## 🚀 Basic Usage

### Quick start (ESP32 example)

```cpp
#include <WiFi.h>
#include "SPIFFS.h"
#include <SimpleFTPServer.h>

const char* ssid = "YOUR_SSID";
const char* password = "YOUR_PASS";

FtpServer ftpSrv;

void setup(){
  Serial.begin(115200);
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();
  Serial.print("Connected. IP: ");
  Serial.println(WiFi.localIP());

  // Mount filesystem before starting FTP
  if (SPIFFS.begin(true)) {
      Serial.println("SPIFFS opened!");
      // username, password for ftp.
      ftpSrv.begin("esp32","esp32");
  }
}

void loop(){
  ftpSrv.handleFTP();
}
```

## ⚙️ Configuration

See `FtpServerKey.h` for config defines and defaults. Key settings:
- `FTP_BUF_SIZE` — transfer buffer size
- `FTP_TIME_OUT` — inactivity timeout (seconds)
- `FTP_AUTH_TIME_OUT` — authentication timeout (seconds)
- `FTP_DATA_CONNECT_TIMEOUT_MS` — max wait for the data connection, passive or active (default `5000`); `handleFTP()` blocks meanwhile, so keep it well below the client timeout (FileZilla: 20 s)
- `FTP_TRANSFER_STALL_TIMEOUT_MS` — an upload with no data for this time is aborted with `426` (default `10000`)
- `FTP_DATA_CLOSE_TIMEOUT_MS` — `NETWORK_W5100` only: max wait for the client to close the data connection at the end of a transfer before the Ethernet library resets it (default `5000`; with the library default of 1 s a slow client lost the end of the file)
- `FTP_IDLE_PREEMPT_MS` — ESP32/ESP8266 WiFi, WiFiNINA and WiFiS3: when another client is waiting and the logged-in session has been idle for this time, the idle session is closed and the new client accepted (default `1500`, `0` disables it)
- `FTP_SERVER_DEBUG` — enable debug messages (e.g. `-D FTP_SERVER_DEBUG` in `build_flags`)
- `DEBUG_PRINTER` — debug output stream (defaults to `Serial`)
- `UTF8_SUPPORT` — enable/disable UTF-8 support

### Passive and active mode

Prefer **passive mode** (the FileZilla default). In active mode (`PORT`) the board opens the data connection towards the PC, so the PC firewall must accept incoming connections for the FTP client on the network profile in use: on Windows a rule that allows FileZilla only on *Public* networks blocks it on a *Private* one, and every listing or transfer fails with `425 No data connection` after a few seconds.

With WiFiNINA (Arduino Nano 33 IoT, MKR WiFi 1010) the NINA module can close an active-mode data connection while the board is sending to a slower receiver: the server answers `426` and the transfer has to be repeated. Passive mode is not affected.

## 🧩 Included Examples

See the `examples/` folder for ready-to-use sketches for many platforms (ESP32, ESP8266, RP2040, STM32, Wio Terminal, Arduino). Adapt SSID, credentials and SD pins as needed.

## 📝 Changelog
- 2026-11-05 3.0.5
  - `NETWORK_WiFiNINA` and `NETWORK_WiFiS3`: throttle control-socket polling (`readChar()` / `client.connected()`) to 250 ms during active data transfers to avoid SPI/UART bus contention with the radio module
  - `NETWORK_WiFiNINA` and `NETWORK_WiFiS3`: add idle-session preemption (`FTP_IDLE_PREEMPT_MS`) via periodic `accept()` polling every 250 ms when the current session is idle
  - `doRetrieve()` on `NETWORK_WiFiNINA` and `NETWORK_WiFiS3`: retry `data.write()` for up to 2000 ms under TCP backpressure before aborting with `426`, skip redundant pre/post-write `data.connected()` queries and `delay(1)` on `WiFiS3`, and complete cleanly with `226` when `bytesTransfered >= fileSize(file)`
- 2026-10-23 3.0.4
  - Add `FTP_DATA_CONNECT_TIMEOUT_MS`, `FTP_TRANSFER_STALL_TIMEOUT_MS` and `FTP_IDLE_PREEMPT_MS` in `FtpServerKey.h`: waiting for the passive/active data connection no longer blocks `handleFTP()` beyond the FileZilla timeout (it was up to 60 s)
  - Non-blocking `doStore()`: a pause during an upload no longer ends it with `226` and a truncated file; an upload with no data for `FTP_TRANSFER_STALL_TIMEOUT_MS` is aborted with `426`
  - Idle-session preemption (ESP32/ESP8266 WiFi): a waiting client (e.g. a FileZilla transfer connection) is accepted when the logged-in session is idle, instead of waiting up to `FTP_TIME_OUT`
  - `readChar()` reads the whole available command line in one call
  - A failed `STOR` (`425`, e.g. active mode blocked by the PC firewall) no longer deletes or truncates the existing file
  - An interrupted download is reported with `426` instead of `226` in `doRetrieve()` (e.g. WiFiNINA in active mode)
  - A complete download is no longer reported with `426` when the client closes the data connection right after the last byte (e.g. curl)
  - `NETWORK_W5100`: downloads to slow clients no longer lose the end of the file (`EthernetClient::stop()` reset the connection after 1 s); new `FTP_DATA_CLOSE_TIMEOUT_MS`
  - Fix ESP32/ESP8266 + Ethernet (`W5100`, `ENC28J60`) build: `setNoDelay()` only with the ESP `WiFiClient`
  - Add `NETWORK_WiFiS3` (Arduino UNO R4 WiFi)
- 2026-10-17 3.0.3
  - Add RFC 2428 `EPSV` (Extended Passive Mode) command and `FEAT` announcement with `WiFiNINA` socket reuse guard (#99)
  - Fix partial TCP write rewind in `doRetrieve()` when `data.write()` writes fewer bytes than read from storage under TCP backpressure (#100)
  - Fix `FTP_TRANSFER_STOP` callback receiving an empty filename in `closeTransfer()` and prevent `readChar()` null-terminator overflow into `cwdName` (#98)
  - Fix `readChar()` replacing single quotes (`'`) with `/` in filenames instead of Windows backslashes (`\`) (#96)
  - Fix `WiFiClient::flush()` deprecation warnings on ESP32 Arduino Core 3.3.7+ by removing redundant calls after `stop()` and guarding with `#if defined(ESP8266)` (#94)
  - Fix `isDir()` leaking `this->file` handle and misidentifying regular files as directories on `STORAGE_SD`, `STORAGE_LITTLEFS`, `STORAGE_FFAT`, and `STORAGE_SD_MMC`; send `250 Deleted` before `FTP_FREE_SPACE_CHANGE` callback in `DELE` (#92)
  - Fix `APPE` (append) mode on ESP32 `STORAGE_SD` and `STORAGE_SD_MMC` in `openFile()` (`"a"` was overwritten with `"w"`) (#90)
  - Fix `getFileModTime()` on `STORAGE_SD` and ESP32 VFS (`MLST` command support across SD backends)
  - Fix RFC 3659 `MLSD` output format on `STORAGE_FFAT`, `STORAGE_LITTLEFS`, and `STORAGE_SEEED_SD`
  - Fix `WiFiNINA` (`NETWORK_WiFiNINA`) server socket exhaustion and `accept()`/`available()` handling on SAMD21 (Arduino Nano 33 IoT); add `Arduino_WiFiNINA_SD` and `ESP32_SD_SdFat2` examples
  - Avoid blocking `free()` FAT cluster scans on `FTP_CONNECT`/`FTP_DISCONNECT` and on `SdFat` when `MAINTAIN_FREE_CLUSTER_COUNT` is disabled (#93)
  - Decouple `#ifndef DEFAULT_STORAGE_TYPE_*` and `#ifndef DEFAULT_FTP_SERVER_NETWORK_TYPE_*` guards in `FtpServerKey.h` and update all library examples (#90, #91)
- 2025-11-28 3.0.2 
  - Fix #elif define (#88)
  - Fix on SPIFM getName
- 2025-11-22 3.0.1 Fix / Example:
  - Add example `ESP32_SD_WiFi` demonstrating SD (SPI) + WiFi usage with SimpleFTPServer.
  - Update ESP32 project example to initialize SD via SPI (SPI.begin() + SD.begin(CS)) and start the FTP server using the SD storage.
  - Minor linter-friendly renames for example callbacks and improved example comments.

- 2025-10-13 3.0.0 Fix: 
  - updated SdFat2 initialization for Arduino Mega; integrated W5500 initialization (example Arduino_Mega_W5500_SdFat2)
  - Fix READ WRITE APPEND problem
  - Fix ram usage
  - Set correct buffer size (Dynamic and Static)
  - Add FTP callbacks for connection events and file transfers; update data types for free space and transferred size
  - Improve file-open handling (ensure reads start at file beginning), increase passive data connection wait time, add robust FFat dir create/remove (fallback to /ffat and POSIX), add configurable minimum free-space check before uploads
  - Refactor FTP callback functions to use uint32_t for space parameters, improve serial output, and register callbacks for FTP events
  - Improve file-open handling (ensure reads start at file beginning), increase passive data connection wait time, add robust FFat dir create/remove (fallback to /ffat and POSIX), add configurable minimum free-space check before uploads
  - Refactor FTP callback functions to use uint32_t for space parameters, improve serial output, and register callbacks for FTP events
- 2025-02-11 2.1.11 Management of relative and absolute path in command prompt (./ ../ /)
- 2025-01-28 2.1.11 Fix REST and add ALLO, and STAT commands
- 2025-01-13 2.1.11 Add addictional LOG to prevent multiple user issues
- 2025-01-12 2.1.11 Add REST (resume) command
- 2025-01-11 2.1.10 Multiple minor fix and optimization
- 2024-09-16 2.1.9 Fix LittleFS filename size.
- 2024-07-16 2.1.8 Add SYST command.
- 2023-10-07 2.1.7 Fix ESP32 rename on SD (thanks @scuba-hacker) #44
- 2023-02-02 2.1.6 Fix esp8266 Ethernet (w5x00) issue and explain solution for ESP32 Ethernet (w5x00), add new Networks management
- 2023-01-13 2.1.5 Fix SPIFM external SPI Flash date management (add SPIFM esp32 example)
- 2022-09-21 2.1.4 Add support for Raspberry Pi Pico W and rp2040 boards, Fix SD card config
- 2022-09-20 2.1.3 Soft AP IP management, more disconnect event and SD_MCC
- 2022-05-21 2.1.2 Fix SD path (#19)
- 2022-05-21 2.1.1 Minor fix
- 2022-03-30 2.1.0 Add UTF8 support and enabled It by default (Thanks to @plaber)
- 2022-03-30 2.0.0 Complete support for STM32 with SD and SPI Flash minor bux fix and HELP command support
- 2022-03-17 1.3.0 Fix enc28j60 and w5500 support and restructuring for local settings
- 2022-02-25 1.2.1 Fix anonymous user begin and fix SPIFFS wrong display
- 2022-02-22 1.2.0 Add anonymous user and implement correct RFC (#9 now work correctly with File Explorer)
- 2022-02-01 1.1.1 Add workaround to start FTP server before connection, add end and setLocalIP method.

## 📄 License
MIT License — see `LICENSE.md` for details.

Copyright (c) 2017-2026 Renzo Mischianti

## 🤝 Contributing
Contributions are welcome! Fork the repo, create a feature branch, commit and submit a Pull Request. Please ensure examples build on target platforms before opening a PR.

## 📞 Support & Contact
- Website: https://www.mischianti.org/category/my-libraries/simple-ftp-server/
- GitHub Issues: https://github.com/xreef/SimpleFTPServer/issues
- Forum: https://mischianti.org/forums/forum/mischiantis-libraries/simple-ftp-server/
- Articles: https://mischianti.org/category/my-libraries/simple-ftp-server/
- 
## 👤 Author
**Renzo Mischianti**
Website: https://www.mischianti.org
Email: renzo.mischianti@gmail.com
GitHub: [@xreef](https://github.com/xreef)

---

⭐ If this library helped your project, please star the repository on GitHub!
