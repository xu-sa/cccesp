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

## Build

First download [ClawCoreC](https://github.com/xu-sa/ClawCoreC), copy its `src/` and `include/` into `components/Clawcore/`, then:

```bash
idf.py menuconfig   # optional: configure bot token, timezone, etc.
idf.py build
idf.py -p PORT flash
```

> Note: this repository targets the ESP32-S3-N16R8 (PSRAM is not enabled for now). If you use a different chip, provide a new partition table and specify it in menuconfig.
