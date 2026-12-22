# ESPClaw1

An ESP32-S3 (ESP-IDF 5.5.2) LLM agent firmware: receives messages via a Telegram Bot, processes them with the local LLM engine in the `Clawcore` component (DeepSeek by default), and operates the device through a set of tools (toolkit); it also keeps a UART0 command-line terminal.

> 中文版 / Chinese version: [README.md](README.md)

## Features

- **Telegram Bot interaction**: multi-user, long polling (getUpdates), each user gets an isolated workspace (LittleFS mounted at `/claw`).
- **Local LLM engine**: ClawCore framework, DeepSeek provider by default, with a built-in default profile template.
- **Toolkits**:
  - System —— chip info, memory, uptime, reboot
  - Filemanager —— read, write, edit, move, delete files in the workspace
  - WiFi —— status query and AP scan
  - Settings —— NVS-backed key-value persistence
  - Scheduler —— scheduled one-shot tasks
- **WiFi OTA upgrade**: based on ESP-IDF `esp_https_ota`; the UART0 command `ota <url>` downloads firmware into the passive OTA partition. HTTPS only by default, with an optional HTTP/IP direct-connect mode for LAN testing.
- **Firmware server**: `script/ota_server.py` is a simple host-side HTTP server for firmware hosting, upload and manifests.
- **UART0 command line**: commands such as `help / echo / info / uptime / heap / clear / reboot / wifi / bot / ota`.
- **Peripheral drivers**: I2C / SPI / UART / ADC / LEDC, including GPIO, motors (servo/DC/stepper), sensors (BH1750 / BME280 / HC-SR04), OLED (SSD1306).

## Menuconfig Options

In `idf.py menuconfig`, the app-specific options are under **Component config → Main → ClawBot Configuration**.

| Option | Description |
| --- | --- |
| Telegram bot token | Bot token (maps to `TELEGRAM_BOT_TOKEN`) |
| ClawBot registration token | Registration token for `/new <token>` (maps to `ClawBotToken`) |
| Timezone (POSIX TZ string) | Timezone for `setenv("TZ", ...)` at startup, default `Europe/Warsaw` |
| Allow plain HTTP OTA downloads | Allows `ota http://...` (LAN/testing only; selects `CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP`; disabled by default) |

The rest (target chip, flash/partition table, PSRAM, etc.) use the standard ESP-IDF configuration items.

## OTA Firmware Upgrade

- `partitions16MB.csv` already contains `otadata`, `ota_0` (4M) and `ota_1` (4M), and `sdkconfig` uses this custom partition table; the current firmware is about 1.15 MB, leaving plenty of OTA partition space.
- Device-side implementation is in `main/ota.c` / `main/ota.h`, using `esp_https_ota`: a background task downloads the image, verifies the image/project name, writes it to the passive OTA partition, switches the boot partition and calls `esp_restart()`.
- Trigger from UART0:
  ```text
  ClawBot> wifi sta <ssid> <pass>      # or use saved NVS config: wifi sta
  ClawBot> ota https://example.com/firmware/cccesp.bin
  ```
- LAN HTTP / direct IP: enable `Allow plain HTTP OTA downloads` in menuconfig (`CONFIG_CLAWBOT_OTA_ALLOW_HTTP=y`), then:
  ```text
  ClawBot> ota http://192.168.1.100:8000/firmware/cccesp.bin
  ```
- Build output is `build/cccesp.bin` (project name `cccesp`, version `1.0.0` in the root `CMakeLists.txt`). OTA checks the image's `project_name`, so binaries from another project (e.g. the stale `build/ESPClaw1.bin`) are rejected.
- App rollback (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`) is currently disabled; if enabled, the new firmware should call `esp_ota_mark_app_valid_cancel_rollback()` after a successful boot. The first flash still needs bootloader, partition table and `otadata` over serial; later OTA updates only touch the app partition and preserve `storage`/NVS data.

### Host-side Firmware Server

`script/ota_server.py` is a simple HTTP firmware server using only the Python standard library (no third-party dependencies):

```bash
source script/.venv/bin/activate
python script/ota_server.py          # default 0.0.0.0:8000, firmware dir script/firmware/
cp build/cccesp.bin script/firmware/cccesp.bin
```

Endpoints: `/` (index page), `/api/firmwares`, `/latest.json`, `/firmware/<name>.bin` and `PUT /api/upload/<name>.bin`. See [script/README.md](script/README.md) for details. The virtualenv `script/.venv/` and firmware directory `script/firmware/` are in `.gitignore`. The device-side `ota` command currently accepts a direct URL only; `/latest.json` automatic version checking is not wired up yet.

## Peripheral Driver Configuration & Status

### Configuration

- Pin assignments and parameters for all MCU peripheral controllers (I2C / SPI / UART / ADC / LEDC) live in `main/driver/board_config.h`; to port to another board, only edit this file. Each controller has a `BOARD_*_ENABLE` switch (compile-time macros, not menuconfig).
- At startup `periph_init()` initializes the controllers from this config and checks for pin conflicts (double-claiming a GPIO is an error); device drivers get shared bus handles via `periph_i2c_bus()` / `periph_spi_host()` / `periph_uart_port()` / `periph_adc_unit()`.
- Per-device parameters (sensor I2C address, motor PWM channel, GPIO pin, etc.) are passed in by upper-layer init code through config structs. LEDC timers are configured centrally in `pwm.c` (SERVO 50Hz / 14bit, MOTOR 20kHz / 10bit); drivers never call `ledc_timer_config` themselves.
- Conventions: drivers never create background tasks or allocate large heap buffers; peripheral UART uses only UART1/2 (UART0 is reserved for the CLI terminal); Flash/PSRAM, USB and strapping pins are avoided by default.

### Development Status
*Under Development*
- **Implemented (driver layer, synchronous API + `esp_err_t`)**: bus wrappers (I2C / SPI / UART); GPIO input/output; PWM; motors (servo, DC, step/dir stepper, 4-phase stepper); sensors (analog input, BH1750, BME280, HC-SR04); display (SSD1306 + 6x12 font).
- **Not yet exposed to the app layer**: the drivers above only provide C APIs and are not wired into toolkits / LLM tools yet (`main/toolkits` makes no calls;).
- **Not supported yet**: microsecond-timing sensors such as DHT / DS18B20.

## Build

First download [ClawCoreC](https://github.com/xu-sa/ClawCoreC), copy its `src/` and `include/` into `components/Clawcore/`, then:

```bash
idf.py menuconfig   # optional: configure bot token, timezone, HTTP OTA, etc.
idf.py build        # output: build/cccesp.bin
idf.py -p PORT flash
```

> Note: this repository targets the ESP32-S3-N16R8 (PSRAM is not enabled for now). If you use a different chip, provide a new partition table and specify it in menuconfig.
