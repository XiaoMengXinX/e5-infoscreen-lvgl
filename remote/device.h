#pragma once
#include <poll.h>
#include <stdbool.h>

bool remote_install(void);
void remote_init(void);
struct pollfd remote_poll(void);
void remote_dispatch(short events);
