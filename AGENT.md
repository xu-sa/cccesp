# ESPclaw1 项目说明

ESP32-S3（ESP-IDF 5.5.2，目标 `esp32s3`）上的 LLM Agent 固件：通过 Telegram Bot 接收用户消息，交给本地 `Clawcore` 组件里的 LLM 引擎（默认 DeepSeek）处理，并由 LLM 调用一组工具（toolkit）操作设备；同时保留一个 UART0 命令行终端。

## 构建与结构

- 根 `CMakeLists.txt`：标准 ESP-IDF 工程，工程名 `cccesp`、版本 `1.0.0`，构建产物为 `build/cccesp.bin`（`build/ESPClaw1.bin` 是历史遗留文件，不要用于 OTA/发布）。
- `partitions16MB.csv`：16MB 分区表，包含 `otadata`、`ota_0`/`ota_1`（各 4M）、`storage`（LittleFS，挂载到 `/claw`）等；`sdkconfig` 使用该自定义分区表，`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE` 未开启。
- `main/idf_component.yml`：依赖本地组件 `components/Clawcore`（ClawCore LLM/工具/事件框架）、`components/sawifi`（WiFi STA/AP 封装）、`joltwallet/littlefs`。
- `managed_components/` 是组件管理器产物，不要手改。
- `sdkconfig`：已生成配置（注意其中包含 Telegram token 等宏定义）。

## main/ 目录（核心应用）

### main.c — 启动入口
`app_main()` 按顺序：
1. 创建默认事件循环；注册 LittleFS（`/claw` ← 分区 `storage`，失败则格式化）。
2. 初始化 NVS（页满/版本不符时擦除重试）。
3. `wifi_init_driver()`（sawifi）。
4. 配置时区 `Europe/Warsaw` 并启动 SNTP（`pool.ntp.org`）。
5. 安装 UART0 终端驱动（115200，8N1，引脚由 `commandline.h` 宏 `TERM_*` 指定）。
6. `wifi_sta_auto()`：用 NVS 中保存的 WiFi 配置连接。
7. 向 ClawCore 全局注册 5 个工具组：System / Filemanager / WiFi / Settings / Scheduler。
8. `scheduler_set_trigger(telegrambot_trigger)` 注入调度触发回调。
9. `telegrambot_start()` 启动 Bot 轮询任务，然后进入 `terminal_loop()`（永不返回）。

### commandline.c / commandline.h — UART0 命令行
基于轮询的简单行编辑器（支持退格、Ctrl+C、回车），命令表 `g_cmds`：
`help / echo / info / uptime / heap / clear / reboot / wifi <ap|sta [ssid pass]|off> / bot <start|stop> / ota <url>`。
输出直接用 `uart_write_bytes` 写 UART0，提示符 `ClawBot> `。`ota` 命令会调用 `ota_start_url()` 创建后台任务，不阻塞终端；URL 默认只接受 `https://`，开启 `CONFIG_CLAWBOT_OTA_ALLOW_HTTP` 后才接受 `http://`。

### ota.c / ota.h — WiFi OTA
- `ota_url_allowed()`：始终允许 `https://`；仅当 `CONFIG_CLAWBOT_OTA_ALLOW_HTTP`（`main/Kconfig`，默认关闭，并 `select ESP_HTTPS_OTA_ALLOW_HTTP`）时允许 `http://`，因此支持局域网 IP 直连（如 `http://192.168.1.100:8000/cccesp.bin`）。
- `ota_start_url()`：校验 URL，`s_ota_busy` 防并发；`strdup` URL 后创建 `ota` 任务（栈 8KB、优先级 5）。
- 任务流程：检查 `WIFI_STA_DEF` 已拿到 IP → 配置 `esp_http_client_config_t`（15s 超时、keepalive、4K/512 缓冲；只有 `https://` 设置 `crt_bundle_attach`）→ `esp_https_ota_begin` → `esp_https_ota_get_img_desc` 并比较 `project_name`（必须为当前工程 `cccesp`）→ `esp_https_ota_perform` 循环并按 10% 打印进度 → 检查完整接收 → `esp_https_ota_finish` 切换启动分区 → `esp_restart()`。失败路径调用 `esp_https_ota_abort`（`finish` 之后不再 `abort`）。
- 注意：`finish` 成功后 300ms 重启；OTA 只更新 app 分区，`storage`/NVS 保留。首次烧录仍需串口写入 bootloader/分区表/`otadata`。回滚未开启；若后续启用 `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`，需在 `main.c` 启动自检通过后调用 `esp_ota_mark_app_valid_cancel_rollback()`。
- 目前仅命令行触发，未注册为 ClawCore 工具组；如开放给 Telegram/LLM，需增加 URL 白名单/锁。

### telegramBot.c / telegramBot.h — Telegram Bot（多用户）
- 常量：`TELEGRAM_BOT_TOKEN`（当前硬编码在源码里）、`ClawBotToken`（注册口令，默认 `123456642`）、`TG_API_HOST=api.telegram.org`，长轮询 `getUpdates` 超时 25s，HTTP 超时 30s，任务栈 8KB。
- 内置默认 profile 模板 `s_template`：DeepSeek provider，`deepseek-v4-flash`，max_tokens 8000，temperature 0.9，`MaxMessage=32`（保证一轮工具链不被中途清理），`MemoryPage=5`，`ResourceOption=ClawShared`，**`llm.api` 为空**，需通过 ClawCore 的 `/profile set api <key>` 指令配置。
- 用户表 `TG_Users`：单向链表 `tg_user{profile, chat_id, chatID, root}`，受 `TG_User_Mutex` 保护；`root = "/claw/<chat_id>"`，profile 的 `Root` 指向它，profile ID 固定为 1，workspace 实际为 `/claw/<chat_id>/1/workspace`。
- 启动时 `tg_load_users()` 扫描 `/claw` 下以数字命名的目录恢复用户（profile 需再 `/start` 懒创建）。
- Telegram 命令：
  - 未注册用户：`/new <token>`（写入 token 校验后建目录并加入链表）、`/delete <token>`（停 profile、清调度任务、递归删目录）。
  - 已注册用户：`/start` 创建并启动 profile（启用 `Filemanager`、`Scheduler` 工具组，并投递 `/profile load` 用户指令事件，其余工具组启用在代码中已注释掉）、`/stop` 清调度任务并停止释放 profile。
  - 其它文本：普通消息 → `claw_event_UserRound`，以 `/` 开头的其他命令 → `claw_event_UserCommand`，均通过 `claw_profile_PostEvent` 投递，`ChannelResponse = tg_response`（调用 `sendMessage` 回复），`CleanUp = tg_cleanup` 释放事件字段。
- `telegrambot_start()` 创建 `tg_bot` 任务（优先级 5）；`telegrambot_stop()` 仅置 `RUN=0`，任务在本轮结束时停所有 profile、释放用户表并自删。
- `telegrambot_trigger(pf, text)`：scheduler 到期回调，按 profile 指针找用户并把任务文本作为 `UserRound` 投递。
- 通信为手写 HTTPS：`tg_http_request()` 用 `esp_http_client` + `esp_crt_bundle`，响应读入动态缓冲；`tg_send_message()` / `tg_response()` 通过 cJSON 构造请求体，后者受 `response_Mutex` 串行化（多任务同时回复时避免复用共享缓冲冲突）。
- 已知注意点：token 明文在源文件；`g_url/g_url2/tmp` 为共享静态缓冲，调用方须注意并发；`find_user()` 未加锁（设计上只在 poll 任务里遍历）。

### toolkits/common.h — 工具组公共辅助
ClawCore 把 JSON 参数解析为 `claw_toolparameter[]`（字符串在 `valuestring`，数字在 `valueint`，互斥）。提供：
`claw_tool_param()` / `claw_tool_param_str()` / `claw_tool_param_int()` 取参，
`claw_tool_cat()` 安全追加输出，`claw_tool_out_clear()` 每次执行前清空共享输出缓冲（`ClawShared` 下 output 是复用静态缓冲，不清空会拼到上次结果后面）。

### toolkits/system.c — "System" 工具组
工具：`get_info`（芯片/核数/IDF 版本/uptime/heap/PSRAM）、`uptime`、`heap`、`reboot`（用 300ms 的 esp_timer 延迟重启，保证工具输出先回送给 LLM）。
`gpio_write`/`gpio_read` 及 `SAFE_PINS` 白名单已实现但被注释掉，未启用。

### toolkits/file.c — "Filemanager" 工具组
所有操作限制在 `profile.Root/<ID>/workspace` 内：`resolve_path()` 拒绝含 `..` 的路径，绝对路径必须以 workspace 为前缀；`workspace_prepare()` 兜底 `mkdir`。
- 使用单份全局静态工作缓冲 `g_wb`（路径、行表），避免在事件循环 4KB 栈上开大数组；工具在 `ClawShared` 下由 ClawCore 互斥串行化。
- 工具：`list`（最多 64 项）、`read`、`write`（内容上限 `CLW_MAX_WRITE`=12KB）、`edit`（行级 read/insert/replace/delete，1-based 行号，上限 `CLW_MAX_EDIT`=4096 字节 / `CLW_MAX_LINES`=256 行；写操作遇到截断会报错而不是损坏文件）、`delete`（拒绝删 workspace 根，目录需为空）、`move`。
- 对外导出 `file_workspace()` 与 `file_workspace_path(pf, name)` 供 scheduler 等模块定位 workspace 文件。

### toolkits/settings.c — "Settings" 工具组
把键值对持久化到 NVS 命名空间 `"clawbot"`，key ≤ 15 字符、value ≤ 255 字符。工具：`nvs_get`、`nvs_set`、`nvs_list`（最多 64 个）、`nvs_del`。

### toolkits/wifi.c — "WiFi" 工具组
工具：`wifi_status`（模式/SSID/RSSI/IP/mask/gw）、`scan_ap`（需 STA 或 AP+STA 模式，最多列 16 个 AP，堆上分配扫描结果）。WiFi 底层驱动和连接逻辑在 `components/sawifi`。

### toolkits/scheduler.c — "Scheduler" 工具组
- `toolkit_scheduler_register()` 启动后台任务 `sched`（栈 4KB，优先级 5，每 10 秒 tick 一次）。
- 全局静态任务表 `s_tasks[32]`，每项 `{profile, interval, task[128], active}`，用互斥锁保护；一次性任务，interval 每 tick 递减，<=0 时置 inactive 并调用注入的 `s_trigger(pf, text)`。
- 触发回调由 telegramBot 注入（`telegrambot_trigger`），scheduler 本身不依赖 bot。
- 工具：`sched_add(delay_seconds, task)`、`sched_list`（按 profile 过滤、编号）、`sched_cancel(index)`、`sched_load`（从 `workspace/scheduler.json` 读取 `{tasks:[{delay_seconds,task}]}`，去重、超量跳过）。
- `scheduler_clear(pf)` 在 `/stop`、`/delete` 时清掉该 profile 的任务，避免悬空 profile 指针。

## main/driver/ — 外设驱动与 MCU 控制器初始化

- `board_config.h`：板级唯一硬件配置（I2C/SPI/UART 引脚与参数、ADC unit、LEDC timer 槽位频率）。
- `periph_init.c`：`app_main` 中调用一次 `periph_init()`，初始化 I2C/SPI/UART/ADC/LEDC 控制器并检查控制器引脚冲突；`periph_i2c_bus()` / `periph_spi_host()` / `periph_uart_port()` / `periph_adc_unit()` 供设备驱动获取共享句柄。
- `bus_i2c.c` / `bus_spi.c` / `bus_uart.c`：总线薄封装；I2C 单次事务超时 50ms，`i2c_bus_probe()` 用于探测从设备。
- `pwm.c`：LEDC timer 统一配置（SERVO 50Hz/14bit、MOTOR 20kHz/10bit）和 channel 占用检查，驱动不自行调用 `ledc_timer_config`。
- 设备驱动（静态句柄、同步 API、统一 `esp_err_t`）：
  - `gpio/gpio_out.c`、`gpio/gpio_in.c`
  - `motor/motor_servo.c`、`motor_dc.c`、`stepper_stepdir.c`、`stepper_4phase.c`
  - `sensor/analog_in.c`、`sensor_bh1750.c`、`sensor_bme280.c`、`sensor_hcsr04.c`
  - `display/ssd1306.c` + `font6x12.c`
- 约定：驱动不创建后台任务、不分配大块堆内存；`ssd1306_t` 内含 1KB 帧缓冲，需由调用方静态/全局持有；DHT/DS18B20 等微秒级时序传感器暂未加入；外设 UART 只用 UART1/2，UART0 留给终端。

## main/Kconfig — 应用配置项

除 Telegram token、注册口令、时区外，新增 `CONFIG_CLAWBOT_OTA_ALLOW_HTTP`（"Allow plain HTTP OTA downloads"，默认 `n`）：启用后 `select ESP_HTTPS_OTA_ALLOW_HTTP`，允许 `ota http://...`，仅用于可信局域网/测试；正式使用保持关闭走 HTTPS。

## script/ — 上位机固件服务器

- `script/ota_server.py`：仅用 Python 标准库的 `ThreadingHTTPServer`，默认监听 `0.0.0.0:8000`，固件目录默认 `script/firmware/`（`--dir` 可改），`--token` 可为上传附加 `X-Upload-Token` 校验。
- 接口：`GET /`（固件列表页）、`GET /api/firmwares`、`GET /latest.json`（最新固件 project/version/size/sha256/url）、`GET /firmware/<name>.bin`、`PUT|POST /api/upload/<name>.bin`（原始二进制 body）。上传会校验 ESP app image magic + app desc magic，并解析 `project`/`version`/`idf_version`；拒绝路径穿越和非法文件名。
- `script/.venv/` 已创建并加入根 `.gitignore`（同时忽略 `__pycache__/`、`*.pyc`、`script/firmware/`）。`script/README.md` 有启动/上传/设备端命令说明。
- 当前设备端 `ota` 只接受直链 URL，尚未接入 `/latest.json` 自动版本检查。

## 关键约定与坑

- 每个工具执行前先 `claw_tool_out_clear()`；追加用 `claw_tool_cat()`，不要依赖栈上大数组。
- 用户隔离依赖 `profile.Root`/`ID`；workspace 相对路径与 `file_workspace_path()` 都基于它。
- profile 的 `Root` 指向 `tg_user.root`（链表节点内缓冲），节点生命周期必须长于 profile。
- 停止/删除 profile 前必须先 `scheduler_clear(pf)`，否则调度任务持有悬空指针。
- `/start` 时需先启用想开放的工具组；目前实际只启用了 `Filemanager` 与 `Scheduler`（System/WiFi/Settings 已注册但未在 profile 中启用）。
- Telegram bot token 硬编码在 `telegramBot.c`，建议通过 `-D` 或 sdkconfig/环境注入。
- 时区硬编码为 `Europe/Warsaw`。
- OTA 默认只走 HTTPS；局域网 HTTP/IP 直连需开启 `CONFIG_CLAWBOT_OTA_ALLOW_HTTP`。服务器下发的 `.bin` 必须来自当前工程 `cccesp`（`project_name` 校验），且有 `otadata`/`ota_0`/`ota_1` 分区表；`build/cccesp.bin` 才是有效产物。
- 设备端 `s_ota_busy` 为非原子 `volatile bool`，目前只由 UART0 命令调用；多入口触发时需加锁；HTTP OTA 无传输安全，仅限可信局域网。
