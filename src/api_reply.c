#include "api.h"

bool api_read_ok(int status, const cJSON *reply)
{
    if (status < 200 || status >= 300 || !reply)
        return false;
    return !(cJSON_GetArraySize(reply) == 1 && cJSON_GetObjectItem(reply, "error"));
}

bool api_reply_ok(const cJSON *reply)
{
    const cJSON *ok = cJSON_GetObjectItem(reply, "ok");
    return cJSON_IsTrue(ok) || (cJSON_IsNumber(ok) && ok->valuedouble != 0);
}
