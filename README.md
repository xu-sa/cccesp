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

## 外设驱动配置与开发状态

### 配置方式

- 所有 MCU 外设控制器（I2C / SPI / UART / ADC / LEDC）的引脚与参数集中在 `main/driver/board_config.h`，换板子只改这一个文件；每个控制器都有 `BOARD_*_ENABLE` 开关（编译期宏，不走 menuconfig）。
- 启动时 `periph_init()` 按该配置初始化各个控制器，并检查引脚冲突（重复占用同一 GPIO 会报错）；设备驱动通过 `periph_i2c_bus()` / `periph_spi_host()` / `periph_uart_port()` / `periph_adc_unit()` 获取共享总线句柄。
- 设备实例参数（传感器 I2C 地址、电机 PWM 通道、GPIO 引脚等）由上层初始化代码通过配置结构体传入驱动；LEDC timer 由 `pwm.c` 统一配置（SERVO 50Hz / 14bit、MOTOR 20kHz / 10bit），驱动不自行调用 `ledc_timer_config`。
- 约定：驱动不创建后台任务、不分配大块堆内存；外设 UART 只用 UART1/2（UART0 留给命令行终端）；默认避开 Flash/PSRAM、USB 和 strapping 引脚。

### 开发状态
*开发中*
- **驱动层已实现（同步 API + `esp_err_t`）**：总线封装（I2C / SPI / UART）；GPIO 输入/输出；PWM；电机（舵机、直流、step/dir 步进、4 相步进）；传感器（模拟输入、BH1750、BME280、HC-SR04）；显示（SSD1306 + 6x12 字体）。
- **应用层尚未接入**：上述驱动目前只提供 C API，尚未接入 toolkits / LLM 工具（`main/toolkits` 中暂无调用）。
- **暂未支持**：DHT / DS18B20 等微秒级时序传感器。

## 构建

先下载 [ClawCoreC](https://github.com/xu-sa/ClawCoreC)，将其 `src/` 和 `include/` 复制到 `components/Clawcore/`，然后：

```bash
idf.py menuconfig   # 可选，配置 Bot token、时区等
idf.py build
idf.py -p PORT flash
```

> 注意：本仓库面向 ESP32-S3-N16R8（当前未启用 PSRAM）。使用其他芯片时请提供新的分区表并在 menuconfig 中指定。
