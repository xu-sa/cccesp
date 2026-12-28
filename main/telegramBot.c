#include "telegramBot.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <inttypes.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "nvs.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

// #include <ccoreAPI.h>
#include <ccoreUtils.h>
#include "scheduler.h"
#include "level.h"
/* ------------------------------------------------------------------ */
/* 配置                                                               */
/* ------------------------------------------------------------------ */
#include "sdkconfig.h"

#ifndef TELEGRAM_BOT_TOKEN
#ifdef CONFIG_TELEGRAM_BOT_TOKEN
#define TELEGRAM_BOT_TOKEN CONFIG_TELEGRAM_BOT_TOKEN
#else
#define TELEGRAM_BOT_TOKEN "123456"
#endif
#endif

#ifndef ClawBotToken
#ifdef CONFIG_CLAWBOT_REGISTER_TOKEN
#define ClawBotToken CONFIG_CLAWBOT_REGISTER_TOKEN
#else
#define ClawBotToken "123456642"
#endif
#endif

#define TG_API_HOST           "api.telegram.org"
#define TG_POLL_TIMEOUT_SEC   25      /* getUpdates 长轮询超时（秒，<=50） */
#define TG_HTTP_TIMEOUT_MS    30000   /* HTTP 超时（毫秒），须大于长轮询超时 */
#define TG_TASK_STACK         8192

/* 运行时凭证存 NVS 命名空间 "tgcfg"（优先于上面 Kconfig 默认值）。
 * 串口命令：`bot token <token>` / `bot password <pass>` 设置，`bot token` / `bot password` 查看。 */
#define TG_CFG_NS          "tgcfg"
#define TG_CFG_KEY_TOKEN   "bot_token"
#define TG_CFG_KEY_PASS    "reg_pass"
#define TG_TOKEN_MAX       128
#define TG_PASS_MAX        64

static char g_bot_token[TG_TOKEN_MAX] = TELEGRAM_BOT_TOKEN;
static char g_reg_token[TG_PASS_MAX]  = ClawBotToken;
static portMUX_TYPE tg_cfg_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile int g_tg_offset_reset = 0;

/* 文件系统布局：/claw/<chat_id>/<ProfileID>/，目前每用户一个 profile */
#define TG_ROOT_BASE   "/claw"
#define TG_PROFILE_ID  1
#define TG_PATH_MAX    256     /* 递归删除时拼接路径的缓冲区大小 */

static const char* TAG = "telegramBot";

/* ------------------------------------------------------------------ */
/* 凭证配置：NVS 持久化（命名空间 "tgcfg"）                            */
/* ------------------------------------------------------------------ */

static int tg_cred_valid(const char* s) {
    if (!s || !s[0]) return 0;
    for (const char* p = s; *p; p++) {
        if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') return 0;
    }
    return 1;
}

static void tg_cfg_store(char* dst, size_t cap, const char* src) {
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    portENTER_CRITICAL(&tg_cfg_mux);
    memcpy(dst, src, n);
    dst[n] = '\0';
    portEXIT_CRITICAL(&tg_cfg_mux);
}

static void tg_cfg_copy(const char* src, char* dst, size_t cap) {
    if (!dst || cap == 0) return;
    portENTER_CRITICAL(&tg_cfg_mux);
    size_t i = 0;
    for (; i + 1 < cap && src[i]; i++) dst[i] = src[i];
    dst[i] = '\0';
    portEXIT_CRITICAL(&tg_cfg_mux);
}

static esp_err_t tg_cfg_save(const char* key, const char* val) {
    nvs_handle_t h;
    esp_err_t e = nvs_open(TG_CFG_NS, NVS_READWRITE, &h);
    if (e != ESP_OK) return e;
    e = nvs_set_str(h, key, val);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e;
}

/* 从 NVS 加载凭证；没有记录时保留 Kconfig 默认值。 */
static void tg_config_load(void) {
    nvs_handle_t h;
    if (nvs_open(TG_CFG_NS, NVS_READONLY, &h) != ESP_OK) return;

    char buf[TG_TOKEN_MAX];
    size_t len = sizeof(buf);
    if (nvs_get_str(h, TG_CFG_KEY_TOKEN, buf, &len) == ESP_OK && buf[0])
        tg_cfg_store(g_bot_token, sizeof(g_bot_token), buf);

    char pbuf[TG_PASS_MAX];
    len = sizeof(pbuf);
    if (nvs_get_str(h, TG_CFG_KEY_PASS, pbuf, &len) == ESP_OK && pbuf[0])
        tg_cfg_store(g_reg_token, sizeof(g_reg_token), pbuf);

    nvs_close(h);
}

esp_err_t telegrambot_set_token(const char* token) {
    if (!tg_cred_valid(token)) return ESP_ERR_INVALID_ARG;
    if (strlen(token) >= TG_TOKEN_MAX) return ESP_ERR_INVALID_SIZE;
    esp_err_t e = tg_cfg_save(TG_CFG_KEY_TOKEN, token);
    if (e != ESP_OK) return e;
    tg_cfg_store(g_bot_token, sizeof(g_bot_token), token);
    /* 换 token 后旧 offset 可能跳过新 bot 的更新，下一轮 getUpdates 置 0。 */
    portENTER_CRITICAL(&tg_cfg_mux);
    g_tg_offset_reset = 1;
    portEXIT_CRITICAL(&tg_cfg_mux);
    ESP_LOGI(TAG, "telegram token updated (NVS)");
    return ESP_OK;
}

esp_err_t telegrambot_set_password(const char* password) {
    if (!tg_cred_valid(password)) return ESP_ERR_INVALID_ARG;
    if (strlen(password) >= TG_PASS_MAX) return ESP_ERR_INVALID_SIZE;
    esp_err_t e = tg_cfg_save(TG_CFG_KEY_PASS, password);
    if (e != ESP_OK) return e;
    tg_cfg_store(g_reg_token, sizeof(g_reg_token), password);
    ESP_LOGI(TAG, "registration password updated (NVS)");
    return ESP_OK;
}

int telegrambot_copy_token(char* out, size_t out_size) {
    if (!out || out_size == 0) return 0;
    tg_cfg_copy(g_bot_token, out, out_size);
    return out[0] != '\0';
}

int telegrambot_copy_password(char* out, size_t out_size) {
    if (!out || out_size == 0) return 0;
    tg_cfg_copy(g_reg_token, out, out_size);
    return out[0] != '\0';
}

/* 内置默认 profile 模板（api 需用 /profile set api <key> 配置） */
static const claw_profile s_template = {
    .llm.api = NULL,
    .llm.model = "deepseek-v4-flash",
    .llm.Provider = CLAW_PROVIDER_DEEPSEEK,
    .parameter.max_tokens = 8000,
    .parameter.stream = 0,
    .parameter.temperature = 0.9,
    .parameter.tool_choice = 1,
    .parameter.ReasoningEffort = 0,
    .parameter.top_p = 1,
    .parameter.MemoryPage = 5,
    .parameter.MaxMessage = 32,
    .ResourceOption=ClawShared
};

 
typedef struct tg_user {
    claw_profile* profile;      
    int64_t       chat_id;
    char          chatID[32];    
    char          root[64];//profile.root
    char          level;   // 权限等级 1..4，持久化在 root/acl
    struct tg_user* next;
} tg_user;

static tg_user*           TG_Users = NULL;
static SemaphoreHandle_t  TG_User_Mutex = NULL;
static SemaphoreHandle_t  response_Mutex = NULL;
static volatile char      RUN = 0;
static TaskHandle_t       BotLoop_t = NULL;
static char g_url[512]={0};
static char tmp[512]={0};
static char g_url2[256];

enum {
    TG_R_BADTOKEN = 0,
    TG_R_OK       = 1,
    TG_R_EXISTS   = 2,
    TG_R_NOTFOUND = 3,
    TG_R_FAIL     = 4,
    TG_R_BUSY     = 5,   /* 后台工具任务运行中，请用户稍后再试 */
};

typedef struct {
    char* data;
    int   len;
    int   cap;
} tg_http_buf;

//thread lock

static void tg_users_lock(void) {
    if (!TG_User_Mutex) TG_User_Mutex = xSemaphoreCreateMutex();
    if (TG_User_Mutex) xSemaphoreTake(TG_User_Mutex, portMAX_DELAY);
}
static void tg_users_unlock(void) {
    if (TG_User_Mutex) xSemaphoreGive(TG_User_Mutex);
}
static void tg_response_lock(void) {
    if (!response_Mutex) response_Mutex = xSemaphoreCreateMutex();
    if (response_Mutex) xSemaphoreTake(response_Mutex, portMAX_DELAY);
}
static void tg_response_unlock(void) {
    if (response_Mutex) xSemaphoreGive(response_Mutex);
}

//User management

/* 权限等级持久化：/claw/<chat_id>/acl，内容为十进制等级数字。
 * 用 POSIX open/read/write/close（不用 stdio 的 fprintf/fscanf），
 * 避免 stdio 格式化路径（_vfprintf_r/_svfprintf_r 各约 800 字节栈）
 * 叠加在 3.5KB 的主任务栈上导致栈溢出。 */
static int tg_acl_path(const char* root, const char* suffix, char* path, size_t cap)
{
    size_t rl = strlen(root), sl = strlen(suffix);
    if (rl + sl + 1 > cap) return 0;
    memcpy(path, root, rl);
    memcpy(path + rl, suffix, sl + 1);
    return 1;
}

static char tg_acl_load(const char* root)
{
    char path[80];
    if (!tg_acl_path(root, "/acl", path, sizeof(path))) return LEVEL_DEFAULT;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return LEVEL_DEFAULT;
    char buf[8];
    int n = read(fd, buf, sizeof(buf));
    close(fd);
    if (n <= 0) return LEVEL_DEFAULT;
    int v = 0, digits = 0;
    int i = 0;
    while (i < n && (buf[i] == ' ' || buf[i] == '\t' || buf[i] == '\r' || buf[i] == '\n')) i++;
    for (; i < n; i++) {
        if (buf[i] < '0' || buf[i] > '9') break;
        v = v * 10 + (buf[i] - '0');
        if (++digits > 2) return LEVEL_DEFAULT;
    }
    if (digits == 0 || v < LEVEL_MIN || v > LEVEL_MAX) return LEVEL_DEFAULT;
    return (char)v;
}

static char tg_acl_save(const char* root, char level)
{
    char path[80], tmp[84], out[4];
    if (level < LEVEL_MIN || level > LEVEL_MAX) return 0;
    if (!tg_acl_path(root, "/acl", path, sizeof(path)) ||
        !tg_acl_path(root, "/acl.tmp", tmp, sizeof(tmp)))
        return 0;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return 0;
    out[0] = (char)('0' + level);
    out[1] = '\n';
    int w = write(fd, out, 2);
    if (close(fd) != 0 || w != 2) { unlink(tmp); return 0; }
    if (rename(tmp, path) != 0) { unlink(tmp); return 0; }
    return 1;
}

static tg_user* tg_user_alloc(int64_t chat_id) {
    tg_user* u = calloc(1, sizeof(*u));
    if (!u) return NULL;
    u->chat_id = chat_id;
    snprintf(u->chatID, sizeof(u->chatID), "%" PRId64, chat_id);
    snprintf(u->root, sizeof(u->root), TG_ROOT_BASE "/%" PRId64, chat_id);
    u->level = tg_acl_load(u->root);
    return u;
}

tg_user* find_user(int64_t chatID) {
    for (tg_user* u = TG_Users; u; u = u->next)
        if (u->chat_id == chatID) return u;
    return NULL;
}

static tg_user* find_user_by_profile(claw_profile* pf) {
    tg_users_lock();
    for (tg_user* u = TG_Users; u; u = u->next)
        if (u->profile == pf) { tg_users_unlock(); return u; }
    tg_users_unlock();
    return NULL;
}

char telegrambot_level_of_profile(void* pf)
{
    char level = 0;
    tg_users_lock();
    for (tg_user* u = TG_Users; u; u = u->next)
        if (u->profile == pf) { level = u->level; break; }
    tg_users_unlock();
    return level;
}

int telegrambot_set_level(int64_t chatID, char level)
{
    if (level < LEVEL_MIN || level > LEVEL_MAX) return -1;
    tg_users_lock();
    tg_user* u = NULL;
    for (tg_user* i = TG_Users; i; i = i->next)
        if (i->chat_id == chatID) { u = i; break; }
    if (!u) { tg_users_unlock(); return 0; }
    int ok = tg_acl_save(u->root, level);
    if (ok) u->level = level;
    tg_users_unlock();
    return ok ? 1 : -1;
}

int telegrambot_list_users(char* out, size_t out_size)
{
    if (!out || out_size == 0) return 0;
    out[0] = '\0';
    int n = 0;
    size_t used = 0;
    tg_users_lock();
    for (tg_user* u = TG_Users; u; u = u->next) {
        char tks[128];
        tks[0] = '\0';
        const char* const* list = level_toolkits(u->level);
        size_t tl = 0;
        for (int i = 0; list && list[i]; i++) {
            int w = snprintf(tks + tl, sizeof(tks) - tl, "%s%s",
                             tl ? ", " : "", list[i]);
            if (w < 0 || (size_t)w >= sizeof(tks) - tl) break;
            tl += (size_t)w;
        }
        if (!tks[0]) snprintf(tks, sizeof(tks), "(none)");
        int w = snprintf(out + used, out_size - used, "%s  level=%d  toolkits=%s\n",
                         u->chatID, (int)u->level, tks);
        if (w < 0 || (size_t)w >= out_size - used) break;
        used += (size_t)w;
        n++;
    }
    tg_users_unlock();
    return n;
}

static void tg_rm_rf(const char* path) {
    DIR* d = opendir(path);
    if (!d) {                       /* 不是目录：当文件删 */
        unlink(path);
        return;
    }
    struct dirent* e;
    char child[TG_PATH_MAX];
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        size_t plen = strlen(path), nlen = strlen(e->d_name);
        if (plen + 1 + nlen + 1 > sizeof(child)) continue;   /* 路径过长，跳过 */
        memcpy(child, path, plen);
        child[plen] = '/';
        memcpy(child + plen + 1, e->d_name, nlen + 1);
        tg_rm_rf(child);
    }
    closedir(d);
    rmdir(path);
}

static void tg_load_users(void) {
    DIR* d = opendir(TG_ROOT_BASE);
    if (!d) return;

    struct dirent* e;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;

        char* end = NULL;
        long long id = strtoll(e->d_name, &end, 10);
        if (end == e->d_name || *end != '\0' || id <= 0) continue;

        char path[64];
        snprintf(path, sizeof(path), TG_ROOT_BASE "/%lld", (long long)id);
        struct stat st;
        if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) continue;

        tg_user* u = tg_user_alloc((int64_t)id);
        if (u) {
            u->next = TG_Users;
            TG_Users = u;
            ESP_LOGI(TAG, "loaded user %s", u->chatID);
        }
    }
    closedir(d);
}

//commands


static char command_start(tg_user* user) {
    if (!user) return TG_R_FAIL;
    if (user->profile) return TG_R_EXISTS;   /* 已运行 */

    claw_profile* p = calloc(1, sizeof(*p));
    if (!p) return TG_R_FAIL;
    *p = s_template;
    p->Root = user->root;
    p->ID   = TG_PROFILE_ID;

    user->profile = p;
    // tg_enable_toolkits(p);
    // claw_profile_enable_toolkit(p, "System");
    claw_profile_enable_toolkit(p, "Filemanager");
    // claw_profile_enable_toolkit(p, "WiFi");
    // claw_profile_enable_toolkit(p, "Settings");
    claw_profile_enable_toolkit(p, "Scheduler");
    claw_profile_run(p, NULL, ClawShared);
    claw_util_file_load_profile(p,NULL,NULL,0);
    if (!p->state) {
        ESP_LOGW(TAG, "profile %s failed to start (Memory init failed?)", user->chatID);
        free(p);
        user->profile = NULL;
        return TG_R_FAIL;
    }
    ESP_LOGI(TAG, "profile for chat %s started (root %s)", user->chatID, user->root);
    return TG_R_OK;
}

static char command_stop(tg_user* user) {
    if (!user || !user->profile) return TG_R_NOTFOUND;
    claw_profile* pf = user->profile;
    /* 有后台工具任务仍在运行：直接返回忙，由调用方提示用户等待 */
    if (!scheduler_clear(pf)) return TG_R_BUSY;
    user->profile = NULL;  /* 先解除映射，后台完成通知不会再投递到即将销毁的 profile */
    claw_profile_stop(pf);
    free(pf);
    ESP_LOGI(TAG, "profile for chat %s stopped", user->chatID);
    return TG_R_OK;
}

static char command_new(const char* token, int64_t chatID) {
    char expected[TG_PASS_MAX];
    telegrambot_copy_password(expected, sizeof(expected));
    if (!token || !expected[0] || strcmp(token, expected) != 0) return TG_R_BADTOKEN;
    if (find_user(chatID)) return TG_R_EXISTS;

    /* 落盘用户记录目录，重启后可被扫描到 */
    char dir[64];
    snprintf(dir, sizeof(dir), TG_ROOT_BASE "/%" PRId64, chatID);
    mkdir(dir, 0755);

    tg_user* u = tg_user_alloc(chatID);
    if (!u) return TG_R_FAIL;
    tg_acl_save(u->root, u->level);      /* 首次注册落盘默认等级 */

    tg_users_lock();
    u->next = TG_Users;
    TG_Users = u;
    tg_users_unlock();
    ESP_LOGI(TAG, "new user %s registered", u->chatID);
    return TG_R_OK;
}

static char command_delete(const char* token, int64_t chatID) {
    char expected[TG_PASS_MAX];
    telegrambot_copy_password(expected, sizeof(expected));
    if (!token || !expected[0] || strcmp(token, expected) != 0) return TG_R_BADTOKEN;

    tg_users_lock();
    tg_user* u = TG_Users;
    while (u && u->chat_id != chatID) u = u->next;
    tg_users_unlock();

    if (!u) return TG_R_NOTFOUND;

    /* 有后台工具任务仍在运行：不摘除用户、不删目录，返回忙让用户等待 */
    if (u->profile && !scheduler_clear(u->profile)) return TG_R_BUSY;

    tg_users_lock();
    tg_user** pp = &TG_Users;
    while (*pp && *pp != u) pp = &(*pp)->next;
    if (*pp) *pp = u->next;              /* 从链表中摘除 */
    tg_users_unlock();

    if (u->profile) {                    /* 先停 profile，再释放节点 */
        claw_profile_stop(u->profile);
        free(u->profile);
        u->profile = NULL;
    }

    char dir[64];
    snprintf(dir, sizeof(dir), TG_ROOT_BASE "/%" PRId64, chatID);
    tg_rm_rf(dir);                       /* 清除文件系统记录 */

    free(u);
    ESP_LOGI(TAG, "user %" PRId64 " deleted", chatID);
    return TG_R_OK;
}

// static void tg_http_append(tg_http_buf* b, const char* src, int n) {
    // if (n <= 0) return;
    // if (buf.len + n + 1 > buf.cap) {
    //     int ncap = buf.cap ? buf.cap : 512;
    //     while (ncap < buf.len + n + 1) ncap <<= 1;
    //     char* nd = realloc(buf.data, ncap);
    //     if (!nd) return;
    //     buf.data = nd;
    //     buf.cap = ncap;
    // }
    // memcpy(buf.data + buf.len, src, n);
    // buf.len += n;
    // buf.data[buf.len] = '\0';
// }

/* 估算 cJSON 字符串输出长度（含两侧引号与转义，与 cJSON print_string_ptr 规则一致） */
static size_t tg_json_str_len(const char* s) {
    size_t n = 2;   /* 两侧引号 */
    if (!s) return n;
    for (const unsigned char* p = (const unsigned char*)s; *p; p++) {
        switch (*p) {
            case '\"': case '\\': case '\b': case '\f':
            case '\n': case '\r': case '\t':
                n += 2; break;
            default:
                n += (*p < 0x20) ? 6 : 1; break;
        }
    }
    return n;
}

/* 写入 JSON 字符串（含两侧引号与转义，规则与 tg_json_str_len 一致） */
static char* tg_json_put_str(char* dst, const char* s) {
    static const char hex[] = "0123456789abcdef";
    *dst++ = '\"';
    if (s) {
        for (const unsigned char* p = (const unsigned char*)s; *p; p++) {
            unsigned char c = *p;
            switch (c) {
                case '\"': *dst++ = '\\'; *dst++ = '\"'; break;
                case '\\': *dst++ = '\\'; *dst++ = '\\'; break;
                case '\b': *dst++ = '\\'; *dst++ = 'b';  break;
                case '\f': *dst++ = '\\'; *dst++ = 'f';  break;
                case '\n': *dst++ = '\\'; *dst++ = 'n';  break;
                case '\r': *dst++ = '\\'; *dst++ = 'r';  break;
                case '\t': *dst++ = '\\'; *dst++ = 't';  break;
                default:
                    if (c < 0x20) {
                        *dst++ = '\\'; *dst++ = 'u';
                        *dst++ = '0';  *dst++ = '0';
                        *dst++ = hex[(c >> 4) & 0x0F];
                        *dst++ = hex[c & 0x0F];
                    } else {
                        *dst++ = (char)c;
                    }
                    break;
            }
        }
    }
    *dst++ = '\"';
    return dst;
}

/* 构造 sendMessage 请求体 {"chat_id":...,"text":...}：按估算长度一次分配 PSRAM 并
   直接写转义结果（不经 cJSON 树中转拷贝）；调用方用 CLAW_FREE 释放 */
static char* tg_msg_body(const char* chat_id, const char* text) {
    if (!chat_id) chat_id = "";
    if (!text) text = "";
    size_t cap = tg_json_str_len(chat_id) + tg_json_str_len(text) + 32;
    char* body = (char*)CLAW_MALLOC(cap);
    if (!body) return NULL;
    char* p = body;
    memcpy(p, "{\"chat_id\":", 11);
    p += 11;
    p = tg_json_put_str(p, chat_id);
    memcpy(p, ",\"text\":", 8);
    p += 8;
    p = tg_json_put_str(p, text);
    *p++ = '}';
    *p = '\0';
    return body;
}

static char* tg_http_request(const char* url, esp_http_client_method_t method,
                             const char* body, int* out_code) {
    tg_http_buf buf = {0};
    if (out_code) *out_code = -1;

    esp_http_client_config_t cfg = {0};
    cfg.url               = url;
    cfg.method            = method;
    cfg.timeout_ms        = TG_HTTP_TIMEOUT_MS;
    cfg.buffer_size       = 512;
    cfg.buffer_size_tx    = 512;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return NULL;

    if (body) esp_http_client_set_header(client, "Content-Type", "application/json");

    esp_err_t err = esp_http_client_open(client, body ? (int)strlen(body) : 0);
    if (err == ESP_OK && body && body[0]) {
        int off = 0, n = (int)strlen(body);
        while (off < n) {
            int w = esp_http_client_write(client, body + off, n - off);
            if (w <= 0) break;
            off += w;
        }
    }
    if (err == ESP_OK && esp_http_client_fetch_headers(client) >= 0) {
        if (out_code) *out_code = esp_http_client_get_status_code(client);
        // char tmp[512];
        int r;
        while ((r = esp_http_client_read(client, tmp, sizeof(tmp))) > 0) {
            // tg_http_append(&buf, tmp, r);
            if (r <= 0) break;
            if (buf.len + r + 1 > buf.cap) {
                int ncap = buf.cap ? buf.cap : 512;
                while (ncap < buf.len + r + 1) ncap <<= 1;
                char* nd = CLAW_REALLOC(buf.data, ncap);
                if (!nd) break;
                buf.data = nd;
                buf.cap = ncap;
            }
            memcpy(buf.data + buf.len, tmp, r);
            buf.len += r;
            buf.data[buf.len] = '\0';
        }
    }

    esp_http_client_cleanup(client);
    return buf.data;
}

static int tg_send_message(int64_t chat_id, const char* text) {
    if (!text || !text[0]) return -1;

    char chat_id_str[32];
    snprintf(chat_id_str, sizeof(chat_id_str), "%" PRId64, chat_id);

    char* body = tg_msg_body(chat_id_str, text);
    if (!body) return -1;

    char tok[TG_TOKEN_MAX];
    telegrambot_copy_token(tok, sizeof(tok));
    snprintf(g_url2, sizeof(g_url2), "https://" TG_API_HOST "/bot%s/sendMessage",
             tok);

    int code = -1;
    char* resp = tg_http_request(g_url2, HTTP_METHOD_POST, body, &code);
    CLAW_FREE(body);
    if (code != 200) {
        ESP_LOGW(TAG, "sendMessage -> HTTP %d: %s", code, resp ? resp : "(no body)");
    }
    CLAW_FREE(resp);
    return code;
}

// static void tg_send_message(int64_t chat_id, const char* text) {
//     if (!text || !text[0]) return;
//     tg_response_lock();
//     tg_send_message(chat_id, text);

//     tg_response_unlock();
// }

static void tg_response(void* Whom, unsigned int ID, char* output) {
    (void)ID;
    tg_user* user = Whom;
    /* Nothing to deliver: do not touch the lock at all. */
    if (!user || !output || !output[0]) return;

    tg_response_lock();
    char tok[TG_TOKEN_MAX];
    telegrambot_copy_token(tok, sizeof(tok));
    snprintf(g_url2, sizeof(g_url2), "https://" TG_API_HOST "/bot%s/sendMessage",
             tok);

    int code = -1;
    char* resp = NULL;
    char* body = tg_msg_body(user->chatID, output);
    if (body) {
        resp = tg_http_request(g_url2, HTTP_METHOD_POST, body, &code);
        CLAW_FREE(body);
    }
    if (code != 200) {
        ESP_LOGW(TAG, "sendMessage -> HTTP %d: %s", code, resp ? resp : "(no body)");
    }
    CLAW_FREE(resp);
    tg_response_unlock();
}

static void tg_cleanup(void* evt_) {
    claw_event* evt = evt_;
    if (!evt) return;
    if (evt->payload)  CLAW_FREE(evt->payload);
    if (evt->Img)      CLAW_FREE(evt->Img);
    if (evt->UserName) CLAW_FREE(evt->UserName);
}

void telegrambot_trigger(void* pf_, char* text) {
    claw_profile* pf = (claw_profile*)pf_;
    if (!text) return;
    if (!pf || !text[0]) { CLAW_FREE(text); return; }
    tg_user* user = find_user_by_profile(pf);
    if (!user || user->profile != pf) { CLAW_FREE(text); return; }

    claw_event evt = {0};
    evt.type            = claw_event_UserRound;
    evt.Whom            = user;
    evt.payload         = text;   /* 接管所有权：由事件 CleanUp 的 CLAW_FREE 释放 */
    evt.ChannelResponse = tg_response;
    evt.CleanUp         = tg_cleanup;
    if (claw_profile_PostEvent(pf, &evt) != ClawOK)tg_cleanup(&evt);
}

static void telegramBot_main(void* arg) {
    (void)arg;
    int64_t offset = 0;

    while (RUN) {
        if (g_tg_offset_reset) {
            portENTER_CRITICAL(&tg_cfg_mux);
            offset = 0;
            g_tg_offset_reset = 0;
            portEXIT_CRITICAL(&tg_cfg_mux);
        }

        char tok[TG_TOKEN_MAX];
        telegrambot_copy_token(tok, sizeof(tok));
        snprintf(g_url, sizeof(g_url),
                 "https://" TG_API_HOST "/bot%s/getUpdates?timeout=%d&offset=%" PRId64,
                 tok, TG_POLL_TIMEOUT_SEC, offset);

        int code = -1;
        char* body = tg_http_request(g_url, HTTP_METHOD_GET, NULL, &code);
        if (code != 200 || !body) {
            ESP_LOGW(TAG, "getUpdates failed: HTTP %d", code);
            CLAW_FREE(body);
            vTaskDelay(pdMS_TO_TICKS(1000*10));
            continue;
        }

        cJSON* root = cJSON_Parse(body);
        CLAW_FREE(body);
        if (!root) {
            ESP_LOGE(TAG, "failed to parse getUpdates response");
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        cJSON* ok = cJSON_GetObjectItem(root, "ok");
        if (cJSON_IsTrue(ok)) {
            cJSON* results = cJSON_GetObjectItem(root, "result");
            cJSON* upd = NULL;
            cJSON_ArrayForEach(upd, results) {
                char* msg = NULL;
                const char* username = NULL;
                int64_t chatID = 0;
                tg_user* user = NULL;
                claw_event_type evt_type = claw_event_UserRound;

                /* 解析本条 update */
                {
                    cJSON* update_id = cJSON_GetObjectItem(upd, "update_id");
                    if (cJSON_IsNumber(update_id))
                        offset = (int64_t)update_id->valuedouble + 1;

                    cJSON* m = cJSON_GetObjectItem(upd, "message");
                    if (!cJSON_IsObject(m)) continue;

                    cJSON* text = cJSON_GetObjectItem(m, "text");
                    if (!cJSON_IsString(text) || !text->valuestring || !text->valuestring[0])
                        continue;
                    msg = text->valuestring;

                    cJSON* chat = cJSON_GetObjectItem(m, "chat");
                    cJSON* cid = cJSON_IsObject(chat) ? cJSON_GetObjectItem(chat, "id") : NULL;
                    chatID = cJSON_IsNumber(cid) ? (int64_t)cid->valuedouble : 0;
                    if (!chatID) continue;

                    cJSON* from = cJSON_GetObjectItem(m, "from");
                    cJSON* uname = cJSON_IsObject(from) ? cJSON_GetObjectItem(from, "username") : NULL;
                    username = (cJSON_IsString(uname) && uname->valuestring)
                                   ? uname->valuestring : NULL;

                    user = find_user(chatID);
                }

                if (msg[0] == '/') {
                    /* 拆出命令(cmd)与参数(token) */
                    // {
                        char cmd[32];
                        char token[64];
                        const char* sp = strchr(msg, ' ');
                        size_t cn = sp ? (size_t)(sp - msg) : strlen(msg);
                        if (cn >= sizeof(cmd)) cn = sizeof(cmd) - 1;
                        memcpy(cmd, msg, cn);
                        cmd[cn] = '\0';

                        token[0] = '\0';
                        if (sp) {
                            const char* t = sp + 1;
                            while (*t == ' ') t++;
                            size_t tn = strlen(t);
                            while (tn && (t[tn-1] == ' ' || t[tn-1] == '\r' ||
                                          t[tn-1] == '\n' || t[tn-1] == '\t')) tn--;
                            if (tn >= sizeof(token)) tn = sizeof(token) - 1;
                            memcpy(token, t, tn);
                            token[tn] = '\0';
                        }

                        if (!user) {
                            /* 未注册：只认 /new 与 /delete */
                            if (!strcmp(cmd, "/new")) {
                                char r = command_new(token, chatID);
                                if (r == TG_R_OK)          tg_send_message(chatID, "Succeed registering, send /start to start conversation。");
                                else if (r == TG_R_EXISTS) tg_send_message(chatID, "You are registered already");
                                else if (r == TG_R_FAIL)   tg_send_message(chatID, "Failed to register");
                                else                       tg_send_message(chatID, "False Access Token");
                            } else if (!strcmp(cmd, "/delete")) {
                                char r = command_delete(token, chatID);
                                if (r == TG_R_OK)            tg_send_message(chatID, "Unregistered user");
                                else if (r == TG_R_BUSY)     tg_send_message(chatID, "Background task is running, please wait and try again later");
                                else if (r == TG_R_NOTFOUND) tg_send_message(chatID, "You are not registered");
                                else                         tg_send_message(chatID, "False Access Token");
                            } else {
                                tg_send_message(chatID, "You are not registered. please use /new <token> to register。");
                            }
                            goto clean;
                        }

                        if (!strcmp(cmd, "/start")) {
                            char r = command_start(user);
                            if (r == TG_R_OK)          tg_send_message(chatID, "Chatbot is connected");
                            else if (r == TG_R_EXISTS) tg_send_message(chatID, "Chatbot is running");
                            else                       tg_send_message(chatID, "Failed to connect to chatbot (OOM)");
                            goto clean;
                        }
                        if (!strcmp(cmd, "/stop")) {
                            char r = command_stop(user);
                            if (r == TG_R_OK)            tg_send_message(chatID, "Chatbot stopped");
                            else if (r == TG_R_BUSY)     tg_send_message(chatID, "Background task is running, please wait and try again later");
                            else if (r == TG_R_NOTFOUND) tg_send_message(chatID, "Chatbot not online");
                            goto clean;
                        }

                        evt_type = claw_event_UserCommand;
                        goto dispatch;
                    // }
                }

dispatch:
                if (!user || !user->profile) goto clean;
                {
                    claw_event evt = {0};
                    evt.type            = evt_type;
                    evt.Whom            = user;
                    evt.payload         = CLAW_STRDUP(msg);
                    evt.UserName        = username ? CLAW_STRDUP(username) : NULL;
                    evt.Img             = NULL;
                    evt.ChannelResponse = tg_response;
                    evt.CleanUp         = tg_cleanup;
                    if (!evt.payload || claw_profile_PostEvent(user->profile, &evt) != ClawOK) {
                        if (evt.payload) ESP_LOGW(TAG, "PostEvent failed for chat %s", user->chatID);
                        tg_cleanup(&evt);
                    }
                }

clean:
                ;
            }
        }

        cJSON_Delete(root);
    }

    tg_users_lock();
    tg_user* u = TG_Users;
    while (u) {
        tg_user* n = u->next;
        if (u->profile) {
            /* 退出清理无用户可通知：等待后台工具任务结束后再释放 profile */
            while (!scheduler_clear(u->profile)) {
                ESP_LOGI(TAG, "waiting for background task of chat %s", u->chatID);
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            claw_profile_stop(u->profile);
            free(u->profile);
        }
        free(u);
        u = n;
    }
    TG_Users = NULL;
    tg_users_unlock();

    ESP_LOGI(TAG, "bot stopped");
    BotLoop_t = NULL;
    vTaskDelete(NULL);
}

unsigned char telegrambot_start(void) {
    if (RUN || BotLoop_t) return 0;

    tg_config_load();

    char tok[TG_TOKEN_MAX];
    if (!telegrambot_copy_token(tok, sizeof(tok)) ||
        strcmp(tok, "123456") == 0 || strcmp(tok, "DEFAULT-TOKEN") == 0) {
        ESP_LOGW(TAG, "Telegram bot token not set (serial: bot token <token>)");
    }
    char pass[TG_PASS_MAX];
    if (!telegrambot_copy_password(pass, sizeof(pass)) ||
        strcmp(pass, "123456642") == 0) {
        ESP_LOGW(TAG, "registration password is default (serial: bot password <pass>)");
    }

    tg_load_users();

    RUN = 1;
    if (xTaskCreate(telegramBot_main, "tg_bot", TG_TASK_STACK, NULL, 5, &BotLoop_t) != pdPASS) {
        RUN = 0;
        ESP_LOGE(TAG, "failed to create tg_bot task");
        return 0;
    }
    ESP_LOGI(TAG, "Telegram bot started (root %s)", TG_ROOT_BASE);
    return 1;
}

void telegrambot_stop(void) {
    RUN = 0;
}
