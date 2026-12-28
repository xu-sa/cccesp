#ifndef TOOLKIT_SCHEDULER_H
#define TOOLKIT_SCHEDULER_H

/* 注册 "Scheduler" 工具组：开启后台线程 + 初始化线程锁 + 注册工具，
   返回 ClawOK/ClawError */
char toolkit_scheduler_register(void);

/* 到期/工具任务完成触发回调（由 telegramBot 注入）：
   把任务文本（或定时工具执行结果）作为 UserRound 投递给 LLM。
   传入的 text 为 CLAW_MALLOC/CLAW_STRDUP 分配的堆字符串，所有权随调用移交回调：
   回调负责将其作为事件 payload（由 CleanUp 释放），未能投递时需自行 CLAW_FREE。 */
typedef void (*sched_trigger_fn)(void* pf, char* text);
void scheduler_set_trigger(sched_trigger_fn fn);

/* 清空某 profile 的所有定时任务。若该 profile 仍有后台工具任务正在运行，
   则不做任何清理并直接返回 0（调用方据此提示用户稍后再试）；成功返回 1。 */
char scheduler_clear(void* pf);

#endif /* TOOLKIT_SCHEDULER_H */
