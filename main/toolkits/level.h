#ifndef TOOLKIT_LEVEL_H
#define TOOLKIT_LEVEL_H

/*
 * 用户权限等级（四级）：
 *   1 - 无工具组（仅对话）
 *   2 - Filemanager
 *   3 - Filemanager + Scheduler（默认）
 *   4 - 全部工具组（Filemanager + Scheduler + System + WiFi + Settings）
 * 等级与工具组的对应关系硬编码在 level.c 的表中。
 */
#define LEVEL_MIN     1
#define LEVEL_MAX     4
#define LEVEL_DEFAULT 3

/* 返回某等级可用的工具组名列表（NULL 结尾）；非法等级返回 NULL */
const char* const* level_toolkits(char level);

/*
 * 工具函数执行前的权限检查：等级允许该工具组返回 1；
 * 否则把拒绝文本写入 output 并返回 0（调用方应直接 return）。
 * 所有工具函数入口使用 LEVEL_GUARD 宏调用。
 */
char level_tool_allow(void* pf, const char* toolkit,
                      char* output, unsigned int limit);

#define LEVEL_GUARD(pf, toolkit, output, limit) \
    do { if (!level_tool_allow((pf), (toolkit), (output), (limit))) return; } while (0)

#endif /* TOOLKIT_LEVEL_H */
