#include "common.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const claw_toolparameter* claw_tool_param(
        const claw_toolparameter* p, unsigned int n, const char* name)
{
    for (unsigned int i = 0; i < n; i++)
        if (p[i].Name && strcmp(p[i].Name, name) == 0)
            return &p[i];
    return NULL;
}

const char* claw_tool_param_str(
        const claw_toolparameter* p, unsigned int n, const char* name)
{
    const claw_toolparameter* q = claw_tool_param(p, n, name);
    return (q && q->valuestring) ? q->valuestring : NULL;
}

int claw_tool_param_int(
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

void claw_tool_cat(char* out, unsigned int limit, const char* fmt, ...)
{
    size_t len = strlen(out);
    if (len >= limit) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(out + len, limit - len, fmt, ap);
    va_end(ap);
}

void claw_tool_out_clear(char* out, unsigned int limit)
{
    if (out && limit) out[0] = '\0';
}
