#include "level.h"
#include "telegramBot.h"

#include <stdio.h>
#include <string.h>
static const char* const s_level_toolkits[LEVEL_MAX][6] = {
    { NULL },                                                           /* 1: 无 */
    { "Filemanager", NULL },                                            /* 2 */
    { "Filemanager", "Scheduler", "WiFi", NULL },                               /* 3: 默认 */
    { "Filemanager", "Scheduler", "WiFi", "System", "Settings", NULL }, /* 4: 管理员 */
};

const char* const* level_toolkits(char level)
{
    if (level < LEVEL_MIN || level > LEVEL_MAX) return NULL;
    return s_level_toolkits[level - 1];
}

char level_tool_allow(void* pf, const char* toolkit,
                      char* output, unsigned int limit)
{
    const char* const* list = level_toolkits(telegrambot_level_of_profile(pf));
    if (list) {
        for (int i = 0; list[i]; i++)
            if (strcmp(list[i], toolkit) == 0) return 1;
    }
    if (output && limit)
        snprintf(output, limit, "Not Permitted, Contact Admin To Gain Access");
    return 0;
}
