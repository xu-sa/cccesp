#ifndef TOOLKIT_FILE_H
#define TOOLKIT_FILE_H

/* 注册 "Filemanager" 工具组到全局，返回 ClawOK/ClawError */
char toolkit_file_register(void);

/* 解析 profile 的 workspace 绝对路径（root/ID/workspace）并确保目录存在，
返回指向 file.c 统一静态缓冲的指针。供 scheduler 等模块定位 workspace 文件用。 */
char* file_workspace(void* pf);

/* 组合 workspace 下的路径：返回 workspace/name 的指针（统一静态缓冲）。 */
char* file_workspace_path(void* pf, const char* name);
#endif /* TOOLKIT_FILE_H */
