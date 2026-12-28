#pragma once
#include "app.h"

struct key_event remote_key(const char *name, bool down);
int remote_number(const char *text, int max);
bool remote_read(int fd, int width, int height);
void remote_release(void);
