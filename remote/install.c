#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include "device.h"

struct asset {
    const char *path;
    size_t size, packed;
    const unsigned char *data;
};

static const struct asset files[] = {
#include "remote_files.h"
};

/* Only write changed files to the overlay. Publish each file with rename so
 * uhttpd never serves a partially written module during an online update. */
static bool install(const struct asset *file)
{
    unsigned long n = file->size;
    unsigned char *data = malloc(n);
    if (!data || uncompress(data, &n, file->data, file->packed) != Z_OK || n != file->size) {
        free(data);
        return false;
    }
    FILE *old = fopen(file->path, "rb");
    if (old) {
        unsigned char buf[4096];
        size_t offset = 0;
        while (offset < n) {
            size_t count = fread(buf, 1, sizeof buf, old);
            if (!count || count > n - offset || memcmp(buf, data + offset, count)) break;
            offset += count;
        }
        bool same = offset == n && fgetc(old) == EOF && !ferror(old);
        fclose(old);
        if (same) {
            free(data);
            return true;
        }
    }

    char tmp[PATH_MAX];
    snprintf(tmp, sizeof tmp, "%s.XXXXXX", file->path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        if (mkdir(tmp, 0755) && errno != EEXIST) {
            free(data);
            return false;
        }
        *p = '/';
    }
    int fd = mkstemp(tmp);
    bool ok = fd >= 0 && write(fd, data, n) == (ssize_t)n && !fchmod(fd, 0644);
    free(data);
    if (fd < 0) return false;
    if (close(fd) || !ok || rename(tmp, file->path)) {
        unlink(tmp);
        return false;
    }
    return true;
}

bool remote_install(void)
{
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        if (!install(&files[i])) {
            fprintf(stderr, "Cannot install %s\n", files[i].path);
            return false;
        }
    }
    return true;
}
