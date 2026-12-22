#ifndef TOOLKIT_SCHEDULER_H
#define TOOLKIT_SCHEDULER_H

/* 注册 "Scheduler" 工具组：开启后台线程 + 初始化线程锁 + 注册工具，
   返回 ClawOK/ClawError */
char toolkit_scheduler_register(void);

/* 到期触发回调（由 telegramBot 注入：把任务文本作为 SystemRound 投递给 LLM） */
typedef void (*sched_trigger_fn)(void* pf, const char* task_text);
void scheduler_set_trigger(sched_trigger_fn fn);

/* 清空某 profile 的所有任务（/stop、/delete 时调用，避免悬空 profile 指针） */
void scheduler_clear(void* pf);

#endif /* TOOLKIT_SCHEDULER_H */
