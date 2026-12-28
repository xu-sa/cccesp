#ifndef TELEGRAMBOT_H
#define TELEGRAMBOT_H

#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"

/* 启动 Telegram 机器人（多用户）。返回 1 成功，0 失败（已在运行等）。 */
unsigned char telegrambot_start(void);

/* 停止机器人：poll 任务在下一轮退出并释放所有用户/profile 内存。 */
void telegrambot_stop(void);

/* scheduler 到期触发：把任务文本作为 UserRound 投递给对应 profile 的 LLM。
   text 为 PSRAM 堆字符串，所有权移交本函数（作为事件 payload 由 CleanUp / CLAW_FREE 释放）。 */
void telegrambot_trigger(void* pf, char* text);

/* 运行时配置（持久化在 NVS 命名空间 "tgcfg"）：启动时加载，未设置时回退到
 * Kconfig 默认值（CONFIG_TELEGRAM_BOT_TOKEN / CONFIG_CLAWBOT_REGISTER_TOKEN）。
 * 空串、含空白字符返回 ESP_ERR_INVALID_ARG；超长返回 ESP_ERR_INVALID_SIZE。 */
esp_err_t telegrambot_set_token(const char* token);
esp_err_t telegrambot_set_password(const char* password);

/* 线程安全地把当前 token / 注册口令复制到 out；返回 1 表示非空，0 表示空。 */
int telegrambot_copy_token(char* out, size_t out_size);
int telegrambot_copy_password(char* out, size_t out_size);

/*
 * 权限等级（1..4，见 toolkits/level.h）。
 * telegrambot_level_of_profile：按 profile 查询当前等级，0 表示未找到/未注册。
 * telegrambot_set_level：返回 1 成功、0 用户不存在、-1 非法等级或写盘失败。
 * telegrambot_list_users：把用户列表写入 out，返回用户数。
 */
char telegrambot_level_of_profile(void* pf);
int telegrambot_set_level(int64_t chat_id, char level);
int telegrambot_list_users(char* out, size_t out_size);

#endif
