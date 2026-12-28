#ifndef TOOLKIT_SYSTEM_H
#define TOOLKIT_SYSTEM_H

/* 注册 "System" 工具组到全局，返回 ClawOK/ClawError */
char toolkit_system_register(void);

/* 把 System.get_info 的系统信息写入 out（格式与工具输出一致，"\n" 分行），
   返回写入的字符数（不含结尾 NUL）。供串口 `info` 命令复用，不涉及 profile/权限校验。 */
unsigned int system_info_text(char* out, unsigned int limit);

#endif /* TOOLKIT_SYSTEM_H */
