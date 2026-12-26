#ifndef TOOLKIT_COMMON_H
#define TOOLKIT_COMMON_H
 
#include <ccoreAPI.h>
const claw_toolparameter* claw_tool_param(const claw_toolparameter* p, unsigned int n, const char* name);
const char* claw_tool_param_str(const claw_toolparameter* p, unsigned int n, const char* name);
int claw_tool_param_int(const claw_toolparameter* p, unsigned int n, const char* name, int* out);
void claw_tool_cat(char* out, unsigned int limit, const char* fmt, ...);
void claw_tool_out_clear(char* out, unsigned int limit);

#endif /* TOOLKIT_COMMON_H */
