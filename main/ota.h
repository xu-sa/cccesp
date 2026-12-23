#ifndef CLAWOTAH
#define CLAWOTAH
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

esp_err_t ota_start_url(const char *url);

/*
 * 将下一次启动分区设置为当前运行的另一个 OTA 固件分区（不重启）。
 * 不做 project_name/version 等固件判断；目标分区需能被 IDF 校验为有效 app 镜像。
 */
esp_err_t ota_switch_boot_partition(void);

/* 供后台任务工具组等复用 */
bool ota_url_is_allowed(const char *url);
bool ota_is_busy(void);

/*
 * 阻塞执行一次 OTA 下载/写入（调用者应处于独立任务中）。
 * cancelled 为可选的协作式取消标志（非 NULL 时在下载循环中检查）；
 * msg/msg_size 用于返回人类可读的结果/失败原因（可为 NULL）。
 */
esp_err_t ota_download(const char *url, volatile const char *cancelled,
                       char *msg, size_t msg_size);

#endif
