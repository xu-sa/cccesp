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
- **WiFi OTA 升级**：基于 ESP-IDF `esp_https_ota`，通过 UART0 命令 `ota <url>` 下载固件并写入备用 OTA 分区；默认只允许 HTTPS，也可选开启 HTTP/IP 直连用于局域网测试。
- **固件服务器**：`script/ota_server.py` 提供简单的上位机 HTTP 固件托管、上传与清单服务。
- **UART0 命令行**：`help / echo / info / uptime / heap / clear / reboot / wifi / bot / ota` 等命令。
- **外设驱动**：I2C / SPI / UART / ADC / LEDC，含 GPIO、电机（舵机/直流/步进）、传感器（BH1750 / BME280 / HC-SR04）、OLED（SSD1306）。

## Menuconfig 配置项

`idf.py menuconfig` 中，本应用相关项位于 **Component config → Main → ClawBot Configuration**。

| 选项 | 说明 |
| --- | --- |
| Telegram bot token | Bot token（对应源码 `TELEGRAM_BOT_TOKEN`） |
| ClawBot registration token | `/new <token>` 注册口令（对应 `ClawBotToken`） |
| Timezone (POSIX TZ string) | 启动时 `setenv("TZ", ...)` 的时区，默认 `Europe/Warsaw` |
| Allow plain HTTP OTA downloads | 允许 `ota http://...`（仅建议局域网/测试用，会自动打开 `CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP`；默认关闭） |

其余（目标芯片、Flash/分区表、PSRAM 等）使用 ESP-IDF 标准配置项。

## OTA 固件升级

- 分区表 `partitions16MB.csv` 已包含 `otadata`、`ota_0`（4M）、`ota_1`（4M），`sdkconfig` 使用自定义分区表；当前固件约 1.15 MB，OTA 分区余量充足。
- 设备端实现在 `main/ota.c` / `main/ota.h`，使用 `esp_https_ota`：后台任务下载 → 校验镜像/项目名 → 写入当前未运行的 OTA 分区 → 切换启动分区并 `esp_restart()`。
- 串口触发：
  ```text
  ClawBot> wifi sta <ssid> <pass>      # 或使用已保存的 NVS WiFi 配置：wifi sta
  ClawBot> ota https://example.com/firmware/cccesp.bin
  ```
- 局域网 HTTP/IP 直连：开启 menuconfig 中的 `Allow plain HTTP OTA downloads`（`CONFIG_CLAWBOT_OTA_ALLOW_HTTP=y`），然后可执行：
  ```text
  ClawBot> ota http://192.168.1.100:8000/firmware/cccesp.bin
  ```
- 构建产物为 `build/cccesp.bin`（工程名 `cccesp`，版本在根 `CMakeLists.txt` 中设为 `1.0.0`）。OTA 会校验镜像里的 `project_name`，上传其他工程名（例如旧的 `build/ESPClaw1.bin`）会被拒绝。
- 回滚项 `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE` 当前未开启；如启用，新固件启动后需调用 `esp_ota_mark_app_valid_cancel_rollback()` 确认固件有效。首次烧录仍需通过串口写入 bootloader、分区表和 `otadata`，后续 OTA 只更新 app 分区，`storage`/NVS 数据保留。

### 上位机固件服务器

`script/ota_server.py` 是基于 Python 标准库的简单 HTTP 固件服务器（无需第三方依赖）：

```bash
source script/.venv/bin/activate
python script/ota_server.py          # 默认 0.0.0.0:8000，固件目录 script/firmware/
cp build/cccesp.bin script/firmware/cccesp.bin
```

接口包括 `/`（列表页）、`/api/firmwares`、`/latest.json`、`/firmware/<name>.bin` 以及 `PUT /api/upload/<name>.bin`。更详细用法见 [script/README.md](script/README.md)。脚本虚拟环境 `script/.venv/`、固件目录 `script/firmware/` 已加入 `.gitignore`。当前设备端 `ota` 命令只接收直链 URL，尚未接入 `/latest.json` 自动版本检查。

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
idf.py menuconfig   # 可选，配置 Bot token、时区、HTTP OTA 等
idf.py build        # 产物：build/cccesp.bin
idf.py -p PORT flash
```

> 注意：本仓库面向 ESP32-S3-N16R8（当前未启用 PSRAM）。使用其他芯片时请提供新的分区表并在 menuconfig 中指定。
