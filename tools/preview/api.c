#include <stdio.h>
#include <stdlib.h>

#include "api.h"
#include "lvgl.h"

static cJSON *responses;

void api_init(void)
{
    FILE *file = fopen("responses.json", "rb");
    if (!file) {
        perror("responses.json");
        exit(1);
    }
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    rewind(file);
    char *data = malloc(size + 1);
    if (!data || fread(data, 1, size, file) != (size_t)size)
        exit(1);
    fclose(file);
    data[size] = 0;
    responses = cJSON_Parse(data);
    free(data);
    if (!cJSON_IsObject(responses))
        exit(1);
}

struct reply {
    const cJSON *data;
    api_cb json;
    api_text_cb text;
    void *ctx;
};

static void deliver(void *arg)
{
    struct reply *reply = arg;
    if (reply->text) {
        const char *value = cJSON_GetStringValue(reply->data);
        reply->text(value ? 200 : 404, value, reply->ctx);
    } else {
        cJSON *body = cJSON_Duplicate(reply->data, true);
        reply->json(body ? 200 : 404, body, reply->ctx);
        cJSON_Delete(body);
    }
    free(reply);
}

static void request(const char *path, cJSON *body, api_cb json, api_text_cb text, void *ctx)
{
    cJSON_Delete(body);
    if (!json && !text)
        return;
    struct reply *reply = malloc(sizeof *reply);
    *reply = (struct reply){cJSON_GetObjectItemCaseSensitive(responses, path), json, text, ctx};
    lv_async_call(deliver, reply);
}

void api_get(const char *path, api_cb cb, void *ctx)
{
    request(path, NULL, cb, NULL, ctx);
}

void api_get_text(const char *path, api_text_cb cb, void *ctx)
{
    request(path, NULL, NULL, cb, ctx);
}

void api_http(const char *host, int port, const char *method, const char *path, const char *token,
              cJSON *body, api_cb cb, void *ctx)
{
    char key[512];
    snprintf(key, sizeof key, "%s %s", method, path);
    request(key, body, cb, NULL, ctx);
}

void api_post(const char *path, cJSON *body, api_cb cb, void *ctx)
{
    api_http(NULL, 0, "POST", path, NULL, body, cb, ctx);
}

void api_ubus(const char *object, const char *method, cJSON *args, api_cb cb, void *ctx)
{
    api_http(NULL, 0, object, method, NULL, args, cb, ctx);
}

void api_call_events(api_event_cb cb)
{
    cJSON *event = cJSON_GetObjectItemCaseSensitive(responses, "/plugins/phone/live");
    if (event)
        cb(event);
}
