#include "file.h"
#include "common.h"
#include "level.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * 文件工具组：所有操作都被限制在 profile 的 workspace（root/ID/workspace）内。
 *   - root/ID 由 ClawCore 的部分指令创建，但不保证一直存在，这里兜底 mkdir；
 *   - 拒绝包含 ".." 的路径以及越过 workspace 的绝对路径，避免越权访问其他用户目录。
 */
#define CLW_PATH_MAX    256
#define CLW_PATH_BUF    (CLW_PATH_MAX + 64)   /* 内部完整路径缓冲（含余量） */
#define CLW_MAX_ENTRIES 64
#define CLW_MAX_WRITE   4096*3
#define CLW_MAX_EDIT    4096
#define CLW_MAX_LINES   256

/*
 * 统一的全局静态工作缓冲：所有临时路径 / 行表都放这里，禁止在函数栈上开大数组
 * （工具运行在 4KB 栈的事件循环线程上）。工具执行在 ClawShared 下由 ClawMutex4
 * 串行化，且同一工具内不重入，复用单份静态缓冲是安全的。
 */
static struct {
    char base[CLW_PATH_BUF];      /* root/ID 基路径 */
    char ws[CLW_PATH_BUF];        /* root/ID/workspace */
    char path[CLW_PATH_BUF];      /* 当前操作目标路径 */
    char path2[CLW_PATH_BUF];     /* move 的第二个路径 */
    char child[CLW_PATH_BUF];     /* list 子路径 */
    char join[CLW_PATH_BUF];      /* file_workspace_path 输出 */
    const char* lines[CLW_MAX_LINES];
    size_t lens[CLW_MAX_LINES];
} g_wb;

static const char* root_of(void* pf)
{
    claw_profile* p = (claw_profile*)pf;
    return (p && p->Root && p->Root[0]) ? p->Root : "/claw";
}

/* 安全拼接 dst = a + "/" + b（必要时截断，始终 NUL 结尾） */
static void clw_join(char* dst, unsigned int cap, const char* a, const char* b)
{
    size_t pos = 0;
    if (a) {
        size_t al = strlen(a);
        if (al > cap - 1) al = cap - 1;
        memcpy(dst, a, al);
        pos = al;
    }
    if (b && b[0] && pos < cap - 1) {
        dst[pos++] = '/';
        size_t bl = strlen(b);
        if (bl > cap - 1 - pos) bl = cap - 1 - pos;
        memcpy(dst + pos, b, bl);
        pos += bl;
    }
    dst[pos] = '\0';
}

/* 解析并确保 root/ID 与 root/ID/workspace 存在；结果写入统一静态缓冲 */
static void workspace_prepare(void* pf)
{
    const char* root = root_of(pf);
    unsigned int id = ((claw_profile*)pf) ? ((claw_profile*)pf)->ID : 0;

    snprintf(g_wb.base, sizeof(g_wb.base), "%s/%u", root, id);
    mkdir(g_wb.base, 0755);                  /* root/ID（兜底创建） */
    clw_join(g_wb.ws, sizeof(g_wb.ws), g_wb.base, "workspace");
    mkdir(g_wb.ws, 0755);                    /* root/ID/workspace */
}

/* 暴露给外部的 workspace 路径（指向统一静态缓冲） */
char* file_workspace(void* pf)
{
    workspace_prepare(pf);
    return g_wb.ws;
}

/* 暴露给外部的路径组成：返回 workspace/name（指向统一静态缓冲） */
char* file_workspace_path(void* pf, const char* name)
{
    workspace_prepare(pf);
    clw_join(g_wb.join, sizeof(g_wb.join), g_wb.ws, name);
    return g_wb.join;
}

/* 把用户给的相对/绝对路径解析成 workspace 内的绝对路径；合法返回 1 */
static int resolve_path(void* pf, const char* in, char* out, unsigned int size)
{
    workspace_prepare(pf);
    const char* base = g_wb.ws;
    size_t bl = strlen(base);

    if (!in || !in[0]) {
        snprintf(out, size, "%s", base);
        return 1;
    }
    if (strstr(in, ".."))   /* 保守：任何 ".." 一律拒绝 */
        return 0;

    if (in[0] == '/') {
        /* 绝对路径必须落在 workspace 前缀内，且下一字符是 '/' 或结尾 */
        if (strncmp(in, base, bl) != 0)
            return 0;
        if (in[bl] != '\0' && in[bl] != '/')
            return 0;
        snprintf(out, size, "%s", in);
    } else {
        snprintf(out, size, "%s/%s", base, in);
    }
    return 1;
}

/* ------------------------------------------------------------------ */

static void claw_file_list(void* pf, claw_toolparameter* inputs,
                           unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "Filemanager", output, limit);
    claw_tool_out_clear(output, limit);
    const char* path = claw_tool_param_str(inputs, size, "path");
    if (!resolve_path(pf, path, g_wb.path, sizeof(g_wb.path))) {
        snprintf(output, limit, "path escapes workspace");
        return;
    }

    DIR* d = opendir(g_wb.path);
    if (!d) {
        snprintf(output, limit, "cannot open directory: %s", g_wb.path);
        return;
    }

    int count = 0;
    struct dirent* e;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;

        size_t flen = strlen(g_wb.path), nlen = strlen(e->d_name);
        if (flen + 1 + nlen + 1 > sizeof(g_wb.child))
            continue;                       /* 路径过长，跳过 */
        memcpy(g_wb.child, g_wb.path, flen);
        g_wb.child[flen] = '/';
        memcpy(g_wb.child + flen + 1, e->d_name, nlen + 1);
        struct stat st = {0};
        if (stat(g_wb.child, &st) == 0 && S_ISDIR(st.st_mode))
            claw_tool_cat(output, limit, "%s/\n", e->d_name);
        else
            claw_tool_cat(output, limit, "%s (%ld B)\n", e->d_name, (long)st.st_size);

        if (++count >= CLW_MAX_ENTRIES) {
            claw_tool_cat(output, limit, "... (truncated)\n");
            break;
        }
    }
    closedir(d);
    if (count == 0)
        snprintf(output, limit, "empty directory");
}

static void claw_file_read(void* pf, claw_toolparameter* inputs,
                           unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "Filemanager", output, limit);
    claw_tool_out_clear(output, limit);
    const char* path = claw_tool_param_str(inputs, size, "path");
    if (!path) {
        snprintf(output, limit, "missing 'path'");
        return;
    }
    if (!resolve_path(pf, path, g_wb.path, sizeof(g_wb.path))) {
        snprintf(output, limit, "path escapes workspace");
        return;
    }

    FILE* f = fopen(g_wb.path, "r");
    if (!f) {
        snprintf(output, limit, "cannot open: %s", g_wb.path);
        return;
    }
    size_t got = fread(output, 1, limit - 1, f);
    output[got] = '\0';
    if (got == 0 && ferror(f))
        snprintf(output, limit, "read error");
    fclose(f);
}

static void claw_file_write(void* pf, claw_toolparameter* inputs,
                            unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "Filemanager", output, limit);
    claw_tool_out_clear(output, limit);
    const char* path = claw_tool_param_str(inputs, size, "path");
    if (!path) {
        snprintf(output, limit, "missing 'path'");
        return;
    }
    const char* content = claw_tool_param_str(inputs, size, "content");

    if (!resolve_path(pf, path, g_wb.path, sizeof(g_wb.path))) {
        snprintf(output, limit, "path escapes workspace");
        return;
    }

    FILE* f = fopen(g_wb.path, "w");
    if (!f) {
        snprintf(output, limit, "cannot create: %s", g_wb.path);
        return;
    }
    if (content) {
        size_t n = strlen(content);
        if (n > CLW_MAX_WRITE)
            n = CLW_MAX_WRITE;
        size_t w = fwrite(content, 1, n, f);
        fclose(f);
        if (w != n)
            snprintf(output, limit, "write error");
        else
            snprintf(output, limit, "wrote %u bytes to %s", (unsigned)w, path);
    } else {
        fclose(f);
        snprintf(output, limit, "created %s", path);
    }
}

static void claw_file_delete(void* pf, claw_toolparameter* inputs,
                             unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "Filemanager", output, limit);
    claw_tool_out_clear(output, limit);
    const char* path = claw_tool_param_str(inputs, size, "path");
    if (!path || !path[0] || !strcmp(path, ".")) {
        snprintf(output, limit, "refusing to delete workspace root");
        return;
    }
    if (!resolve_path(pf, path, g_wb.path, sizeof(g_wb.path))) {
        snprintf(output, limit, "path escapes workspace");
        return;
    }

    struct stat st;
    if (stat(g_wb.path, &st) != 0) {
        snprintf(output, limit, "not found: %s", path);
        return;
    }
    int r = S_ISDIR(st.st_mode) ? rmdir(g_wb.path) : remove(g_wb.path);
    if (r == 0)
        snprintf(output, limit, "deleted %s", path);
    else
        snprintf(output, limit, "delete failed (directory not empty?)");
}

static void claw_file_move(void* pf, claw_toolparameter* inputs,
                           unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "Filemanager", output, limit);
    claw_tool_out_clear(output, limit);
    const char* from = claw_tool_param_str(inputs, size, "from");
    const char* to = claw_tool_param_str(inputs, size, "to");
    if (!from || !to) {
        snprintf(output, limit, "missing 'from' or 'to'");
        return;
    }
    if (!resolve_path(pf, from, g_wb.path, sizeof(g_wb.path)) ||
        !resolve_path(pf, to, g_wb.path2, sizeof(g_wb.path2))) {
        snprintf(output, limit, "path escapes workspace");
        return;
    }
    if (rename(g_wb.path, g_wb.path2) == 0)
        snprintf(output, limit, "moved %s -> %s", from, to);
    else
        snprintf(output, limit, "move failed");
}

/* ------------------------------------------------------------------ */
/* 行级编辑：op = read | insert | replace | delete                      */
/* 行号 1-based；from 默认 1，to 默认最后一行                            */
/* ------------------------------------------------------------------ */

/* 把 buf 按行切分，返回行数；lines[i] 指向第 i 行首，lens[i] 为其长度（不含 \n）
 * truncated 非 NULL 时，若因行数超过 max 未能切完则置 1 */
static int split_lines(char* buf, size_t len,
                       const char** lines, size_t* lens, int max, int* truncated)
{
    int n = 0;
    size_t i = 0;
    if (truncated) *truncated = 0;
    while (i < len) {
        if (n >= max) {
            if (truncated) *truncated = 1;
            break;
        }
        lines[n] = buf + i;
        size_t j = i;
        while (j < len && buf[j] != '\n') j++;
        lens[n] = j - i;
        n++;
        i = (j < len) ? j + 1 : len + 1;
    }
    return n;
}

/* 追加写入第 a..b 行（含，1-based），返回写入字节数 */
static size_t emit_lines(char* out, size_t cap,
                         const char** lines, const size_t* lens, int a, int b)
{
    size_t pos = 0;
    if (!out || !lines || !lens || a < 1 || b < a) return 0;
    if (b > CLW_MAX_LINES) b = CLW_MAX_LINES;  /* 防御：行号越界 */
    for (int i = a; i <= b; i++) {
        size_t need = lens[i - 1] + 1;
        if (need >= cap - pos) break;
        memcpy(out + pos, lines[i - 1], lens[i - 1]);
        pos += lens[i - 1];
        out[pos++] = '\n';
    }
    return pos;
}

/* 追加写入 text（保证以 \n 结尾），返回写入字节数 */
static size_t emit_text(char* out, size_t cap, const char* text)
{
    if (!out || !text || cap < 2) return 0;   /* 无空间：避免 cap-2 下溢 */
    size_t pos = 0;
    size_t tlen = strlen(text);
    if (tlen > cap - 2) tlen = cap - 2;
    memcpy(out, text, tlen);
    pos = tlen;
    if (pos == 0 || out[pos - 1] != '\n')
        out[pos++] = '\n';
    return pos;
}

static void claw_file_edit(void* pf, claw_toolparameter* inputs,
                           unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "Filemanager", output, limit);
    claw_tool_out_clear(output, limit);
    const char* path = claw_tool_param_str(inputs, size, "path");
    const char* op = claw_tool_param_str(inputs, size, "op");
    if (!path || !op) {
        snprintf(output, limit, "missing 'path' or 'op'");
        return;
    }
    if (!resolve_path(pf, path, g_wb.path, sizeof(g_wb.path))) {
        snprintf(output, limit, "path escapes workspace");
        return;
    }

    /* 读取整个文件（限制大小） */
    FILE* f = fopen(g_wb.path, "r");
    if (!f) {
        snprintf(output, limit, "cannot open: %s", g_wb.path);
        return;
    }
    char* buf = calloc(1, CLW_MAX_EDIT);
    if (!buf) {
        fclose(f);
        snprintf(output, limit, "out of memory");
        return;
    }
    size_t len = fread(buf, 1, CLW_MAX_EDIT - 1, f);
    int file_cut = (fgetc(f) != EOF);   /* 文件比编辑缓冲上限更长 */
    fclose(f);

    const char** lines = g_wb.lines;
    size_t* lens = g_wb.lens;
    int line_cut = 0;
    int n = split_lines(buf, len, lines, lens, CLW_MAX_LINES, &line_cut);

    int from = 1, to = n;
    claw_tool_param_int(inputs, size, "from", &from);
    claw_tool_param_int(inputs, size, "to", &to);
    if (from < 1) from = 1;
    if (from > n + 1) from = n + 1;   /* 防止 from 越界读 lines/lens */
    if (to < from) to = from;
    if (to > n) to = n;

    if (strcmp(op, "read") == 0) {
        for (int i = from; i <= to; i++)
            claw_tool_cat(output, limit, "%d|%.*s\n", i, (int)lens[i - 1], lines[i - 1]);
        if (file_cut || line_cut)
            claw_tool_cat(output, limit, "... (truncated: file has more content)\n");
        free(buf);
        return;
    }

    /* 写操作必须能读到完整文件，否则回写会把未读到的内容截掉。
     * 明确报错而不是悄悄损坏文件（之前会导致 Agent 反复重试 edit）。 */
    if (file_cut || line_cut) {
        free(buf);
        snprintf(output, limit,
                 "file too large for edit (max %d bytes / %d lines); use write to replace it",
                 CLW_MAX_EDIT - 1, CLW_MAX_LINES);
        return;
    }

    /* insert/replace/delete：构造新内容 */
    const char* text = claw_tool_param_str(inputs, size, "text");
    char* nb = calloc(1, CLW_MAX_EDIT);
    if (!nb) {
        free(buf);
        snprintf(output, limit, "out of memory");
        return;
    }
    size_t pos = 0;

    if (strcmp(op, "insert") == 0) {
        pos += emit_lines(nb + pos, CLW_MAX_EDIT - pos, lines, lens, 1, from - 1);
        if (text) pos += emit_text(nb + pos, CLW_MAX_EDIT - pos, text);
        pos += emit_lines(nb + pos, CLW_MAX_EDIT - pos, lines, lens, from, n);
    } else if (strcmp(op, "replace") == 0) {
        if (!text) {
            free(buf); free(nb);
            snprintf(output, limit, "'replace' requires 'text'");
            return;
        }
        pos += emit_lines(nb + pos, CLW_MAX_EDIT - pos, lines, lens, 1, from - 1);
        pos += emit_text(nb + pos, CLW_MAX_EDIT - pos, text);
        pos += emit_lines(nb + pos, CLW_MAX_EDIT - pos, lines, lens, to + 1, n);
    } else if (strcmp(op, "delete") == 0) {
        pos += emit_lines(nb + pos, CLW_MAX_EDIT - pos, lines, lens, 1, from - 1);
        pos += emit_lines(nb + pos, CLW_MAX_EDIT - pos, lines, lens, to + 1, n);
    } else {
        free(buf); free(nb);
        snprintf(output, limit, "unknown op: %s", op);
        return;
    }
    free(buf);

    f = fopen(g_wb.path, "w");
    if (!f) {
        free(nb);
        snprintf(output, limit, "cannot write: %s", g_wb.path);
        return;
    }
    fwrite(nb, 1, pos, f);
    fclose(f);
    free(nb);
    snprintf(output, limit, "%s done on %s", op, path);
}

/* ------------------------------------------------------------------ */

static const claw_tool tools[] = {
    {
        .name = "list",
        .description = "List entries of a directory under the user workspace",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"path\":{\"type\":\"string\",\"description\":\"Directory path relative to the workspace (empty = root)\"}},"
                      "\"required\":[]}",
        .tool = claw_file_list,
    },
    {
        .name = "read",
        .description = "Read the full content of a text file under the user workspace ",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"path\":{\"type\":\"string\",\"description\":\"File path relative to the workspace\"}},"
                      "\"required\":[\"path\"]}",
        .tool = claw_file_read,
    },
    {
        .name = "write",
        .description = "Create or overwrite a file under the user workspace with the given content (capped by CLW_MAX_WRITE , by default 12KB)",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"path\":{\"type\":\"string\",\"description\":\"File path relative to the workspace\"},"
                      "\"content\":{\"type\":\"string\",\"description\":\"File content\"}},"
                      "\"required\":[\"path\"]}",
        .tool = claw_file_write,
    },
    {
        .name = "edit",
        .description = "Line-level edit: op=read returns lines [from..to]; insert adds text before 'from'; replace substitutes lines [from..to] with text; delete removes lines [from..to]. Line numbers are 1-based; 'text' may contain (operation capped by CLW_MAX_EDIT and CLW_MAX_LINES) \\n.",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"path\":{\"type\":\"string\",\"description\":\"File path relative to the workspace\"},"
                      "\"op\":{\"type\":\"string\",\"enum\":[\"read\",\"insert\",\"replace\",\"delete\"]},"
                      "\"from\":{\"type\":\"integer\",\"description\":\"1-based start line (default 1)\"},"
                      "\"to\":{\"type\":\"integer\",\"description\":\"1-based end line (default last line)\"},"
                      "\"text\":{\"type\":\"string\",\"description\":\"Text to insert/replace (may contain \\n)\"}},"
                      "\"required\":[\"path\",\"op\"]}",
        .tool = claw_file_edit,
    },
    {
        .name = "delete",
        .description = "Delete a file or an empty directory under the user workspace",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"path\":{\"type\":\"string\",\"description\":\"Path relative to the workspace\"}},"
                      "\"required\":[\"path\"]}",
        .tool = claw_file_delete,
    },
    {
        .name = "move",
        .description = "Rename or move a file/directory within the user workspace",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"from\":{\"type\":\"string\",\"description\":\"Source path relative to the workspace\"},"
                      "\"to\":{\"type\":\"string\",\"description\":\"Destination path relative to the workspace\"}},"
                      "\"required\":[\"from\",\"to\"]}",
        .tool = claw_file_move,
    },
};

static const claw_toolkit tk = {
    .count = sizeof(tools) / sizeof(tools[0]),
    .name = "Filemanager",
    .tools = tools,
};

char toolkit_file_register(void)
{
    return claw_toolkit_register(&tk);
}
