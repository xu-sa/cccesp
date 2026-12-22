#ifndef TELEGRAMBOT_H
#define TELEGRAMBOT_H

#include <stdint.h>

/* 启动 Telegram 机器人（多用户）。返回 1 成功，0 失败（已在运行等）。 */
unsigned char telegrambot_start(void);

/* 停止机器人：poll 任务在下一轮退出并释放所有用户/profile 内存。 */
void telegrambot_stop(void);

/* scheduler 到期触发：把任务文本作为 SystemRound 投递给对应 profile 的 LLM */
void telegrambot_trigger(void* pf, const char* text);

#endif
