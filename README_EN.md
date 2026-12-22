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
- **UART0 command line**: commands such as `help / echo / info / uptime / heap / reboot / wifi / bot`.
- **Peripheral drivers**: I2C / SPI / UART / ADC / LEDC, including GPIO, motors (servo/DC/stepper), sensors (BH1750 / BME280 / HC-SR04), OLED (SSD1306).

## Menuconfig Options

In `idf.py menuconfig`, the app-specific options are under **Component config → Main → ClawBot Configuration**.

| Option | Description |
| --- | --- |
| Telegram bot token | Bot token (maps to `TELEGRAM_BOT_TOKEN`) |
| ClawBot registration token | Registration token for `/new <token>` (maps to `ClawBotToken`) |
| Timezone (POSIX TZ string) | Timezone for `setenv("TZ", ...)` at startup, default `Europe/Warsaw` |

The rest (target chip, flash/partition table, PSRAM, etc.) use the standard ESP-IDF configuration items.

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
idf.py menuconfig   # optional: configure bot token, timezone, etc.
idf.py build
idf.py -p PORT flash
```

> Note: this repository targets the ESP32-S3-N16R8 (PSRAM is not enabled for now). If you use a different chip, provide a new partition table and specify it in menuconfig.
