#ifndef TOOLKIT_BACKGROUND_H
#define TOOLKIT_BACKGROUND_H

/*
 * 后台任务工具组。
 * 全局静态任务表保存当前运行中的后台任务（归属 profile、描述、TaskHandle），
 * 任务函数返回后自动释放槽位，并通过注入的触发回调把结果发给 ClawCore。
 * 触发回调与传输层解耦：由 telegramBot 注入（telegrambot_trigger）。
 */

/* 注册 "Background" 工具组，返回 ClawOK/ClawError */
char toolkit_background_register(void);

/* 任务完成回调：把结果文本作为一次对话轮次投递给对应 profile 的 LLM */
typedef void (*bg_trigger_fn)(void* pf, const char* text);
void background_set_trigger(bg_trigger_fn fn);

/*
 * 后台任务函数：
 *   - arg 是 background_start() 传入的指针，任务结束后由 wrapper 负责 free；
 *   - cancelled 指向任务私有取消标志，任务应协作式检查（可为 NULL）；
 *   - 返回 malloc 的结果文本（wrapper 负责释放），返回 NULL 时使用默认 "done"。
 */
typedef char* (*bg_job_fn)(void* arg, volatile char* cancelled);

/*
 * 通用后台任务启动接口（供未来新增任务类型复用）。
 * pf 为任务归属 profile；desc 为展示/通知用描述；
 * stack_size/priority 为 FreeRTOS 任务参数（stack 过小时会使用下限）。
 * 成功返回任务编号（>0），失败返回 0。
 */
int background_start(void* pf, const char* desc, bg_job_fn job, void* arg,
                     unsigned int stack_size, unsigned int priority);

/* 清空某 profile 的后台任务（/stop、/delete 时调用，避免悬空 profile 指针） */
void background_clear(void* pf);

#endif /* TOOLKIT_BACKGROUND_H */
