#pragma once

#include <stdbool.h>
#include <stdint.h>

int run_window(int width, int height, const char *output, int fd);
bool remote_wait(int fd, int width, int height, uint32_t wait);
