# ESPclaw1 项目说明

ESP32-S3（ESP-IDF 5.5.2，目标 `esp32s3`）上的 LLM Agent 固件：通过 Telegram Bot 接收用户消息，交给本地 `Clawcore` 组件里的 LLM 引擎（默认 DeepSeek）处理，并由 LLM 调用一组工具（toolkit）操作设备；同时保留一个 UART 命令行终端（端口可通过 Kconfig `ClawBot Configuration -> Terminal UART` 选择，默认 UART0）。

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
5. 安装终端 UART 驱动（端口/波特率/引脚由 Kconfig `ClawBot Configuration -> Terminal UART` 选择，默认 UART0、115200、8N1；宏 `TERM_*` 在 `commandline.h` 中映射）。
6. `wifi_sta_auto()`：用 NVS 中保存的 WiFi 配置连接。
7. 向 ClawCore 全局注册 5 个工具组：System / Filemanager / WiFi / Settings / Scheduler（Background 已删除，不再注册）。
8. `scheduler_set_trigger(telegrambot_trigger)` 注入定时触发/工具任务完成通知回调。
9. `telegrambot_start()` 启动 Bot 轮询任务，然后进入 `terminal_loop()`（永不返回）。

每个工具函数入口都调用 `LEVEL_GUARD`（`toolkits/level.h`）做执行期权限校验；等级 1-4 可用的工具组硬编码在 `toolkits/level.c`。

### commandline.c / commandline.h — 命令行终端
基于轮询的简单行编辑器（支持退格、Ctrl+C、回车），命令表 `g_cmds`：
`help / echo / info / uptime / heap / clear / reboot / wifi <ap|sta [ssid pass]|off> / bot <start|stop|token [token]|password [pass]> / user <list|level <chat_id> <1-4>|reset <chat_id>> / ota <url>`。`bot token` / `bot password` 把 Telegram Bot Token 与注册口令写入 NVS（命名空间 `tgcfg`）并立即生效，留空参则打印当前值。`user` 命令管理用户权限等级（见 `toolkits/level.c`）：`user list` 列出所有用户、等级与可用工具组，`user level <chat_id> <1-4>` 设置等级并写入 `/claw/<chat_id>/acl`，`user reset <chat_id>` 恢复默认等级（3）。等级变更对运行中的 profile 立即生效（下一次工具调用即按新等级校验）。
输出直接用 `uart_write_bytes` 写终端 UART，提示符 `ClawBot> `。`info` 复用 `toolkits/system.c` 的 `system_info_text()`，输出与 System 工具组 `get_info` 一致：缓冲用 `malloc(2048)` 放在堆上，再经 `term_write_crlf()` 把 `\n` 转成 `\r\n` 输出。`ota` 命令会调用 `ota_start_url()` 创建后台任务，不阻塞终端；URL 默认只接受 `https://`，开启 `CONFIG_CLAWBOT_OTA_ALLOW_HTTP` 后才接受 `http://`。

### ota.c / ota.h — WiFi OTA
- `ota_url_allowed()`：始终允许 `https://`；仅当 `CONFIG_CLAWBOT_OTA_ALLOW_HTTP`（`main/Kconfig.projbuild`，默认关闭，并 `select ESP_HTTPS_OTA_ALLOW_HTTP`）时允许 `http://`，因此支持局域网 IP 直连（如 `http://192.168.1.100:8000/cccesp.bin`）。
- `ota_url_is_allowed()`、`ota_is_busy()` 对外公开；`s_ota_busy` 由 `portMUX_TYPE` 临界区保护的 `ota_claim()`/`ota_release()` 管理，命令行 `ota_start_url()` 与 `System.ota` 工具共用，防止并发 OTA。
- `ota_start_url()`：校验 URL、占位忙标志；`strdup` URL 后创建 `ota` 任务（栈 8KB、优先级 5），任务内调用 `ota_download_locked()`，结束后释放 busy 并自删。
- `ota_download(url, cancelled, msg, msg_size)`：阻塞执行 OTA 并写人类可读结果，供 System 工具组的 `ota` 工具直接调用（阻塞到下载结束）。
- 任务流程：检查 `WIFI_STA_DEF` 已拿到 IP → 配置 `esp_http_client_config_t`（15s 超时、keepalive、4K/512 缓冲；只有 `https://` 设置 `crt_bundle_attach`）→ `esp_https_ota_begin` → `esp_https_ota_get_img_desc` 并比较 `project_name`（必须为当前工程 `cccesp`）→ `esp_https_ota_perform` 循环并按 10% 打印进度 → 检查完整接收 → `esp_https_ota_finish` 切换启动分区。失败路径调用 `esp_https_ota_abort`（`finish` 之后不再 `abort`）。
- 注意：当前 `finish` 成功后不自动重启（原 `esp_restart()` 被注释），完成后需由用户/agent 重启；OTA 只更新 app 分区，`storage`/NVS 保留。首次烧录仍需串口写入 bootloader/分区表/`otadata`。回滚未开启；若后续启用 `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`，需在 `main.c` 启动自检通过后调用 `esp_ota_mark_app_valid_cancel_rollback()`。

### telegramBot.c / telegramBot.h — Telegram Bot（多用户）
- 常量/配置：Telegram Bot Token（`TELEGRAM_BOT_TOKEN`）与注册口令（`ClawBotToken`）运行时可改，优先从 NVS 命名空间 `tgcfg` 的 `bot_token` / `reg_pass` 加载；NVS 无记录时回退到 Kconfig 默认值（`CONFIG_TELEGRAM_BOT_TOKEN` / `CONFIG_CLAWBOT_REGISTER_TOKEN`）。通过串口 `bot token <token>` / `bot password <pass>` 设置并持久化，`telegrambot_set_token()` / `telegrambot_set_password()` 立即更新内存值（换 token 后 poll 下一轮重置 offset）。`TG_API_HOST=api.telegram.org`，长轮询 `getUpdates` 超时 25s，HTTP 超时 30s，任务栈 8KB。
- 内置默认 profile 模板 `s_template`：DeepSeek provider，`deepseek-v4-flash`，max_tokens 8000，temperature 0.9，`MaxMessage=32`（保证一轮工具链不被中途清理），`MemoryPage=5`，`ResourceOption=ClawShared`，**`llm.api` 为空**，需通过 ClawCore 的 `/profile set api <key>` 指令配置。
- 用户表 `TG_Users`：单向链表 `tg_user{profile, chat_id, chatID, root, level}`，受 `TG_User_Mutex` 保护；`root = "/claw/<chat_id>"`，profile 的 `Root` 指向它，profile ID 固定为 1，workspace 实际为 `/claw/<chat_id>/1/workspace`。`level` 为 1-4 权限等级，持久化在 `/claw/<chat_id>/acl`（缺失或非法时按默认 3）；`/new` 注册时落盘默认等级，`/delete` 递归删目录时一并清除。
- 启动时 `tg_load_users()` 扫描 `/claw` 下以数字命名的目录恢复用户（profile 需再 `/start` 懒创建），同时从 `acl` 文件加载等级。
- Telegram 命令：
  - 未注册用户：`/new <token>`（写入 token 校验后建目录并加入链表）、`/delete <token>`（有后台工具任务运行则返回忙并提示用户等待、不摘除用户；否则停 profile、清调度任务、递归删目录）。
  - 已注册用户：`/start` 创建并启动 profile（启用 `Filemanager`、`Scheduler` 工具组，并投递 `/profile load` 用户指令事件，其余工具组启用在代码中已注释掉）、`/stop` 先 `scheduler_clear`，若仍有运行中工具线程则返回忙并提示用户等待（不停止 profile），否则停止释放 profile。`/toolkit` 命令正常运行（可自助 `on/off` 工具组），但实际执行工具时仍按用户等级校验。
  - 其它文本：普通消息 → `claw_event_UserRound`，以 `/` 开头的其他命令 → `claw_event_UserCommand`，均通过 `claw_profile_PostEvent` 投递，`ChannelResponse = tg_response`（调用 `sendMessage` 回复），`CleanUp = tg_cleanup` 释放事件字段。
- 权限查询/管理接口：`telegrambot_level_of_profile(pf)`（按 profile 查等级，0=未找到）、`telegrambot_set_level(chat_id, level)`（1 成功/0 用户不存在/-1 非法或写盘失败）、`telegrambot_list_users(out, size)`（供串口 `user list`）。
- `telegrambot_start()` 创建 `tg_bot` 任务（优先级 5）；`telegrambot_stop()` 仅置 `RUN=0`，任务在本轮结束时停所有 profile、释放用户表并自删。
- `telegrambot_trigger(pf, text)`：scheduler 定时触发/工具任务完成通知共用回调，按 profile 指针找用户（校验 `user->profile == pf`）并把文本作为 `UserRound` 投递。`text` 为 PSRAM 堆字符串（`CLAW_MALLOC`/`CLAW_STRDUP` 分配），**所有权随调用移交**：直接作为 `evt.payload` 由 `tg_cleanup` 的 `CLAW_FREE` 释放，未能投递（profile/用户不匹配、`PostEvent` 失败等）时自行 `CLAW_FREE`。
- 通信为手写 HTTPS：`tg_http_request()` 用 `esp_http_client` + `esp_crt_bundle`，响应读入 PSRAM 动态缓冲（`CLAW_REALLOC`/`CLAW_FREE`）；`tg_send_message()` / `tg_response()` 通过 `tg_msg_body()` 构造 `{"chat_id","text"}` 请求体——先用 `tg_json_str_len()` 估算转义长度，再用 `CLAW_MALLOC` 在 PSRAM 分配缓冲并通过 `tg_json_put_str()` 一次转义写入（不经 cJSON 树中转，无内部堆大字符串拷贝；`CLAW_FREE` 释放）；事件 `payload`/`UserName` 由 `CLAW_STRDUP()`（ESP32+CONFIG_SPIRAM 下随 `CLAW_MALLOC` 走 PSRAM）复制，`tg_cleanup()` 用 `CLAW_FREE` 释放；后者受 `response_Mutex` 串行化（多任务同时回复时避免复用共享缓冲冲突）。
- 已知注意点：token 明文在源文件；`g_url/g_url2/tmp` 为共享静态缓冲，调用方须注意并发；`find_user()` 未加锁（设计上只在 poll 任务里遍历）。

### toolkits/level.c / level.h — 权限等级与工具执行校验
- 四级权限（`LEVEL_MIN=1`、`LEVEL_MAX=4`、`LEVEL_DEFAULT=3`），可用工具组硬编码在 `level.c` 的 `s_level_toolkits` 表：1=无；2=`Filemanager`；3=`Filemanager`+`Scheduler`（默认）；4=全部（`Filemanager`+`Scheduler`+`System`+`WiFi`+`Settings`）。
- 因为 ClawCore（外部符号链接组件）不修改，权限校验放在 main 层每个工具函数入口：`LEVEL_GUARD(pf, "工具组名", output, limit)` → `level_tool_allow()`（`level.c`）→ 按 `telegrambot_level_of_profile(pf)` 查等级并核对工具组表。拒绝时写入 `Not Permitted, Contact Admin To Gain Access` 并直接返回；允许时继续原有 `claw_tool_out_clear()` 与工具逻辑。
- 新增工具函数时别忘了在第一行加 `LEVEL_GUARD(pf, "<工具组名>", output, limit);`。
- 等级变更即时生效：每次工具调用都实时读取内存中的 `tg_user.level`；`/toolkit on` 让 LLM 看到工具但调用仍会被等级拒绝（权限不受 `/toolkit` 影响）。

### toolkits/common.h — 工具组公共辅助
ClawCore 把 JSON 参数解析为 `claw_toolparameter[]`（字符串在 `valuestring`，数字在 `valueint`，互斥）。提供：
`claw_tool_param()` / `claw_tool_param_str()` / `claw_tool_param_int()` 取参，
`claw_tool_cat()` 安全追加输出，`claw_tool_out_clear()` 每次执行前清空共享输出缓冲（`ClawShared` 下 output 是复用静态缓冲，不清空会拼到上次结果后面）。

### toolkits/system.c — "System" 工具组
工具：`get_info`（芯片/核数/IDF 版本、当前运行 app 的 `project_name`/`version`、编译日期时间与编译时 IDF 版本（`esp_app_get_description()`）、运行分区 label/地址/大小（`esp_ota_get_running_partition()`）、uptime，以及 `internal ram`/`psram` 各自的 free/largest/total 字节数；无 PSRAM 时输出 `psram: none`；文本由导出的 `system_info_text()` 生成，串口 `info` 命令复用同一段文本）、`local_time`（返回本地日期时间与星期、配置时区 `CONFIG_CLAWBOT_TIMEZONE` 与 epoch；SNTP 未同步时返回 `time not synced yet`）、`reboot`（用 300ms 的 esp_timer 延迟重启，保证工具输出先回送给 LLM）、`ota_switch`（仅切换下一次启动分区，不重启）、`ota`（阻塞调用 `ota_download()` 同步完成下载并返回结果；工具描述中提醒 agent 禁止直接运行该工具；并发 OTA 由 `ota_claim()` 互斥）。

### toolkits/file.c — "Filemanager" 工具组
所有操作限制在 `profile.Root/<ID>/workspace` 内：`resolve_path()` 拒绝含 `..` 的路径，绝对路径必须以 workspace 为前缀；`workspace_prepare()` 兜底 `mkdir`。
- 使用单份全局静态工作缓冲 `g_wb`（路径、行表），避免在事件循环 4KB 栈上开大数组；工具在 `ClawShared` 下由 ClawCore 互斥串行化。
- 工具：`list`（最多 64 项）、`read`、`write`（内容上限 `CLW_MAX_WRITE`=12KB）、`edit`（行级 read/insert/replace/delete，1-based 行号，上限 `CLW_MAX_EDIT`=4096 字节 / `CLW_MAX_LINES`=256 行；写操作遇到截断会报错而不是损坏文件）、`delete`（拒绝删 workspace 根，目录需为空）、`move`。
- 对外导出 `file_workspace()` 与 `file_workspace_path(pf, name)` 供 scheduler 等模块定位 workspace 文件。

### toolkits/settings.c — "Settings" 工具组
把键值对持久化到 NVS 命名空间 `"clawbot"`，key ≤ 15 字符、value ≤ 255 字符。工具：`nvs_get`、`nvs_set`、`nvs_list`（最多 64 个）、`nvs_del`。

### toolkits/wifi.c — "WiFi" 工具组
工具：`wifi_status`（模式/SSID/RSSI/IP/mask/gw）、`scan_ap`（需 STA 或 AP+STA 模式，最多列 16 个 AP，堆上分配扫描结果）。WiFi 底层驱动和连接逻辑在 `components/sawifi`。

### toolkits/scheduler.c — "Scheduler" 工具组（定时任务 + 到期工具执行）
- `toolkit_scheduler_register()` 启动后台任务 `sched`（栈 4KB，优先级 5，每 10 秒 tick 一次）并初始化任务表互斥锁。
- 任务表 `s_store->tasks[32]` 在启动时通过 ClawCore 的 PSRAM 分配宏 `CLAW_CALLOC` 动态分配（`CONFIG_SPIRAM` 下走 `heap_caps_calloc(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)`，无 PSRAM 时为普通 `calloc`），避免约 28KB 静态 `.bss` 占用内部 RAM；每项 `{profile, interval, period, task[512], tool[64], args[256], active, running}`，用互斥锁保护。`interval` 每 tick 递减，<=0 时触发；`period <= 0` 为单次延时任务（触发后置 inactive），`period > 0` 为循环任务（触发后 `interval` 重置为 `period`，直到 `sched_cancel` 或 `scheduler_clear`）。周期精度为 `SCHED_TICK_SEC`（10 秒），小于 10 秒的 period 会被提升到 10 秒；循环任务可省略 `delay_seconds`，此时首次触发延时等于 `period`。
- 两种任务模式：
  - 文本模式（`tool` 为空）：锁内用 `CLAW_STRDUP(t->task)` 生成独立 PSRAM 副本，解锁后把所有权通过 `s_trigger(pf, text)` 交给回调（不再经 `trigger_text` 共享缓冲二次拷贝；LLM 收到一条 UserRound）。回调为空或分配失败时释放/跳过。
  - 工具模式（`tool` 非空）：到点置 `running=1`，创建独立线程 `sched_tool_thread`（栈 6KB/优先级 5），线程参数直接是任务槽位地址 `&s_store->tasks[i]`（不拷贝 `sched_run_t`，`running=1` 期间槽位不会被复用，也没有 ClawMutex4 加锁）；线程用 `claw_tool_find(pf, tool)` 定位当前 profile 已启用的 `claw_tool`，`claw_util_parseparam()` 将 `args`（JSON 对象字符串）解析为 `claw_toolparameter[7]`；先分配单块 `CLAW_MALLOC(SCHED_HDR_MAX + 7KB)` PSRAM 缓冲并把头部 `"[Scheduled tool finished] <task> (<tool>)\n"` 直接写在开头，工具函数（入口自带 `LEVEL_GUARD` 权限检查）直接写到头部之后的最终位置，输出按 2048 字节/UTF-8 边界截断后把**整块缓冲所有权交给 `s_trigger`**（不再 memmove、不再二次 `CLAW_STRDUP`，由事件 CleanUp `CLAW_FREE`）；OOM 分支用 `CLAW_STRDUP` 小字符串通知。**通知完成后才清 `running`**，然后自删线程。
  - 循环工具任务若上一次仍在运行（`running=1`）则跳过本次触发；任务槽位仅在 `!active && !running` 时复用；`sched_cancel` 对正在运行的工具有 running 提示并拒绝取消。
  - 工具未在当前 profile 已启用的工具组中找到时，通知文本为 `tool not found or not enabled: <tool>`；`args` 非 JSON 对象时通知 `invalid 'args' JSON object`。
- 工具：`sched_add(delay_seconds, period_seconds, task, tool?, args?)`（`period_seconds` 可选，>0 即循环任务，兼容 `period` 字段名；`tool` 可选，指定则到期直接执行该工具，`args` 为 JSON 对象字符串）、`sched_list`（按 profile 过滤、编号，循环任务显示 `[every P s, next in N s]`，工具任务附带 `[tool: ... args: ...]`）、`sched_cancel(index)`、`sched_load`（从 `workspace/scheduler.json` 读取 `{tasks:[{delay_seconds,task,period,tool?,args?}]}`，文件内容缓冲用 `CLAW_MALLOC(2048)` PSRAM 临时分配并在 `cJSON_Parse` 后立即 `CLAW_FREE`；`args` 可为 JSON 对象或字符串，`period`/`period_seconds` 可选，>0 为循环任务；task 文本/period/tool/args 全同视为重复跳过，超量跳过）。
- `scheduler_clear(pf)` 返回 `char`：若该 profile 仍有 `running=1` 的后台工具任务，**不做清理直接返回 0**（`/stop`、`/delete` 据此返回 `TG_R_BUSY` 并提示用户稍后再试，不停止/不删除 profile）；无后台任务时取消该 profile 的所有定时任务并返回 1。bot 退出清理路径循环调用 `scheduler_clear`（100ms 间隔）直至成功后再释放 profile。原 `background.c` 的后台任务设施已全部删除，无 `bg_*` 槽位。

## main/driver/ — 外设驱动与 MCU 控制器初始化

- `board_config.h`：板级硬件配置映射层，具体选项来自 Kconfig `Toolkit -> Board Configuration` 子菜单；`Board BUS pin configuration` 选择 `Default mode`（内置默认引脚）或 `Custom BUS pins`（可单独开关并配置 I2C/SPI/UART 的端口、引脚与参数，以及 ADC unit 与 PWM timer 频率/分辨率）。
- `periph_init.c`：`app_main` 中调用一次 `periph_init()`，初始化 I2C/SPI/UART/ADC/LEDC 控制器并检查控制器引脚冲突；`periph_i2c_bus()` / `periph_spi_host()` / `periph_uart_port()` / `periph_adc_unit()` 供设备驱动获取共享句柄。
- `bus_i2c.c` / `bus_spi.c` / `bus_uart.c`：总线薄封装；I2C 单次事务超时 50ms，`i2c_bus_probe()` 用于探测从设备。
- `pwm.c`：LEDC timer 统一配置（SERVO 50Hz/14bit、MOTOR 20kHz/10bit）和 channel 占用检查，驱动不自行调用 `ledc_timer_config`。
- 设备驱动（静态句柄、同步 API、统一 `esp_err_t`）：
  - `gpio/gpio_out.c`、`gpio/gpio_in.c`
  - `motor/motor_servo.c`、`motor_dc.c`、`stepper_stepdir.c`、`stepper_4phase.c`
  - `sensor/analog_in.c`、`sensor_bh1750.c`、`sensor_bme280.c`、`sensor_hcsr04.c`
  - `display/ssd1306.c` + `font6x12.c`
- 约定：驱动不创建后台任务、不分配大块堆内存；`ssd1306_t` 内含 1KB 帧缓冲，需由调用方静态/全局持有；DHT/DS18B20 等微秒级时序传感器暂未加入；外设 UART 使用 UART1/2 并避开终端所选端口（Kconfig 自动互斥；默认模式下终端占用 UART1 时外设会自动改用 UART2 或禁用）。

## main/Kconfig.projbuild — 应用配置项

该文件以组件 `main` 的 `Kconfig.projbuild` 形式被 ESP-IDF 收集，其顶层菜单 `ClawBot Configuration` 与 `Toolkit` 直接显示在 `menuconfig` 的根菜单下（与 `Component config` 等并列），而不是嵌套在 `Component config` 内。

除时区外，还有 Telegram token 与注册口令（仅作为 NVS 未设置时的出厂默认值，运行期可用串口 `bot token` / `bot password` 覆盖）以及 `CONFIG_CLAWBOT_OTA_ALLOW_HTTP`（"Allow plain HTTP OTA downloads"，默认 `n`）：启用后 `select ESP_HTTPS_OTA_ALLOW_HTTP`，允许 `ota http://...`，仅用于可信局域网/测试；正式使用保持关闭走 HTTPS。

## script/ — 上位机固件服务器

- `script/ota_server.py`：仅用 Python 标准库的 `ThreadingHTTPServer`，默认监听 `0.0.0.0:8000`，固件目录默认 `script/firmware/`（`--dir` 可改），`--token` 可为上传附加 `X-Upload-Token` 校验。
- 接口：`GET /`（固件列表页）、`GET /api/firmwares`、`GET /latest.json`（最新固件 project/version/size/sha256/url）、`GET /firmware/<name>.bin`、`PUT|POST /api/upload/<name>.bin`（原始二进制 body）。上传会校验 ESP app image magic + app desc magic，并解析 `project`/`version`/`idf_version`；拒绝路径穿越和非法文件名。
- `script/.venv/` 已创建并加入根 `.gitignore`（同时忽略 `__pycache__/`、`*.pyc`、`script/firmware/`）。`script/README.md` 有启动/上传/设备端命令说明。
- 当前设备端 `ota` 只接受直链 URL，尚未接入 `/latest.json` 自动版本检查。

## 关键约定与坑

- 每个工具执行前先 `claw_tool_out_clear()`；追加用 `claw_tool_cat()`，不要依赖栈上大数组。
- 用户隔离依赖 `profile.Root`/`ID`；workspace 相对路径与 `file_workspace_path()` 都基于它。
- profile 的 `Root` 指向 `tg_user.root`（链表节点内缓冲），节点生命周期必须长于 profile。
- 停止/删除 profile 前必须先 `scheduler_clear(pf)`（返回 0 表示仍有后台工具任务在运行，需提示用户等待而不是释放 profile），否则工具线程持有悬空指针；`/stop` 中先置 `user->profile = NULL` 再 `claw_profile_stop()/free()`，避免完成通知投递到已释放 profile。
- `/start` 时启用 `Filemanager`、`Scheduler`（System/WiFi/Settings 已注册但未在 profile 中启用，用户 `/toolkit on` 可自行启用，但工具执行仍受 `level.c` 等级校验）。
- 每个工具函数入口必须加 `LEVEL_GUARD(pf, "<工具组名>", output, limit);`；权限拒绝文本固定为 `Not Permitted, Contact Admin To Gain Access`；新增/调整等级到工具组的映射只改 `toolkits/level.c` 的 `s_level_toolkits` 表。
- Telegram bot token / 注册口令默认取 Kconfig，运行期以 NVS（`tgcfg` 命名空间）优先，用串口 `bot token <token>` / `bot password <pass>` 修改，无需重新编译。
- 时区硬编码为 `Europe/Warsaw`。
- OTA 默认只走 HTTPS；局域网 HTTP/IP 直连需开启 `CONFIG_CLAWBOT_OTA_ALLOW_HTTP`。服务器下发的 `.bin` 必须来自当前工程 `cccesp`（`project_name` 校验），且有 `otadata`/`ota_0`/`ota_1` 分区表；`build/cccesp.bin` 才是有效产物。
- OTA 忙标志 `s_ota_busy` 已用 `portMUX_TYPE` 临界区保护，命令行 `ota_start_url()` 与 `System.ota`（阻塞 `ota_download()`）共用同一互斥，进行中返回 "OTA already in progress"。HTTP OTA 无传输安全，仅限可信局域网。
