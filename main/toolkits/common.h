#ifndef TOOLKIT_COMMON_H
#define TOOLKIT_COMMON_H

/*
 * 各工具组共用的参数/输出辅助函数。
 * 框架把 JSON 参数解析后传入 claw_toolparameter 数组：
 *   - 字符串值放在 valuestring（valueint 为 0）
 *   - 数字值放在 valueint（valuestring 为 NULL）
 * 因此"是否是字符串"以 valuestring 是否为 NULL 判断，两者互斥。
 */
#include <ccoreAPI.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 按名字查找工具参数，找不到返回 NULL */
static inline const claw_toolparameter* claw_tool_param(
        const claw_toolparameter* p, unsigned int n, const char* name)
{
    for (unsigned int i = 0; i < n; i++)
        if (p[i].Name && strcmp(p[i].Name, name) == 0)
            return &p[i];
    return NULL;
}

/* 取字符串参数；缺失或非字符串返回 NULL */
static inline const char* claw_tool_param_str(
        const claw_toolparameter* p, unsigned int n, const char* name)
{
    const claw_toolparameter* q = claw_tool_param(p, n, name);
    return (q && q->valuestring) ? q->valuestring : NULL;
}

/* 取整数参数（数字或数字字符串均可），成功返回 1 并写入 *out */
static inline int claw_tool_param_int(
        const claw_toolparameter* p, unsigned int n, const char* name, int* out)
{
    const claw_toolparameter* q = claw_tool_param(p, n, name);
    if (!q) return 0;
    if (q->valuestring) {
        *out = atoi(q->valuestring);
    } else {
        *out = q->valueint;
    }
    return 1;
}

/* 向输出缓冲追加内容，始终 NUL 结尾，超限自动截断（保守，不会越界） */
static inline void claw_tool_cat(char* out, unsigned int limit, const char* fmt, ...)
{
    size_t len = strlen(out);
    if (len >= limit) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(out + len, limit - len, fmt, ap);
    va_end(ap);
}

/* 每次工具执行前清空输出缓冲。ClawShared 模式下 output 是复用的静态
 * 缓冲（ToolOutPut），若工具用 claw_tool_cat() 追加而前一次结果未清理，
 * 本次输出就会拼在上一次工具结果后面，干扰 LLM 的判断。 */
static inline void claw_tool_out_clear(char* out, unsigned int limit)
{
    if (out && limit) out[0] = '\0';
}

#endif /* TOOLKIT_COMMON_H */
