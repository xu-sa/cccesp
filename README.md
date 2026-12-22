# ESPClaw1

基于 ESP32-S3（ESP-IDF 5.5.2）的 LLM Agent 固件：通过 Telegram Bot 接收消息，交给本地 `Clawcore` 组件里的 LLM 引擎（默认 DeepSeek）处理，并调用一组工具（toolkit）操作设备；同时保留一个 UART0 命令行终端。

> English version: [README_EN.md](README_EN.md)

## 特点与功能

- **Telegram Bot 交互**：多用户、长轮询（getUpdates），每个用户一个隔离的 workspace（LittleFS 挂载于 `/claw`）。
- **本地 LLM 引擎**：ClawCore 框架，默认 DeepSeek provider，内置默认 profile 模板。
- **工具组（toolkit）**：
  - System —— 芯片/内存/uptime 等系统信息与重启
  - Filemanager —— workspace 内文件的读写/编辑/移动/删除
  - WiFi —— 状态查询与 AP 扫描
  - Settings —— 基于 NVS 的键值持久化
  - Scheduler —— 定时任务（一次性）
- **UART0 命令行**：`help / echo / info / uptime / heap / reboot / wifi / bot` 等命令。
- **外设驱动**：I2C / SPI / UART / ADC / LEDC，含 GPIO、电机（舵机/直流/步进）、传感器（BH1750 / BME280 / HC-SR04）、OLED（SSD1306）。

## Menuconfig 配置项

`idf.py menuconfig` 中，本应用相关项位于 **Component config → Main → ClawBot Configuration**。

| 选项 | 说明 |
| --- | --- |
| Telegram bot token | Bot token（对应源码 `TELEGRAM_BOT_TOKEN`） |
| ClawBot registration token | `/new <token>` 注册口令（对应 `ClawBotToken`） |
| Timezone (POSIX TZ string) | 启动时 `setenv("TZ", ...)` 的时区，默认 `Europe/Warsaw` |

其余（目标芯片、Flash/分区表、PSRAM 等）使用 ESP-IDF 标准配置项。

## 构建

先下载 [ClawCoreC](https://github.com/xu-sa/ClawCoreC)，将其 `src/` 和 `include/` 复制到 `components/Clawcore/`，然后：

```bash
idf.py menuconfig   # 可选，配置 Bot token、时区等
idf.py build
idf.py -p PORT flash
```

> 注意：本仓库面向 ESP32-S3-N16R8（当前未启用 PSRAM）。使用其他芯片时请提供新的分区表并在 menuconfig 中指定。
