#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "app.h"
#include "camera_driver.h"
#include "camera_capture.h"
#include "child.h"
#include "clash_find.h"
#include "lpac.h"
#include "stk.h"
#include "ui.h"
#include "update.h"
#include "util.h"

int preview_system(const char *command) { return -1; }
void uci_get(const char *option, char *out, size_t size) { *out = 0; }
void screen_option(const char *name, char *out, size_t size) { *out = 0; }
bool screen_option_set(const char *name, const char *value) { return false; }
bool screen_option_clear(const char *name) { return false; }
void shared_option(const char *name, const char *plugin, const char *setting, char *out, size_t size) { *out = 0; }
void shared_option_set(const char *name, const char *plugin, const char *setting, const char *value) {}

static void unavailable(void)
{
    toast("%s", L("请在设备上使用", "Available on device"));
}

void camera_driver_device(char *value, size_t size)
{
    snprintf(value, size, "%s", getenv("PREVIEW_PROFILE"));
}

bool camera_driver_supported(void)
{
    const char *profile = getenv("PREVIEW_PROFILE");
    return !strcmp(profile, "lym10k") || !strcmp(profile, "t512n") || !strcmp(profile, "e5");
}

bool camera_driver_ready(void) { return app.remote && camera_driver_supported(); }
bool camera_driver_present(void) { return false; }
void camera_driver_commit(char *value, size_t size) { value[0] = 0; }
bool camera_driver_uninstall(void) { return false; }
void camera_driver_install(void (*progress)(const char *), void (*done)(bool)) { done(false); }
void camera_driver_cancel(void) {}
static unsigned preview_zoom = 100;
bool camera_capture_start(bool scan) { return camera_driver_ready(); }
void camera_capture_stop(void) {}
bool camera_capture_busy(void) { return false; }
void camera_capture_photo(void) { unavailable(); }
void camera_capture_set_zoom(unsigned zoom, unsigned x, unsigned y) { preview_zoom = zoom; }

bool camera_capture_update(uint32_t *pixels, struct camera_status *status)
{
    if (!pixels) return false;
    *status = (struct camera_status){.ready = true};
    /* Moving test pattern for zoom, cropping and the scan overlay. */
    const int w = CAMERA_PREVIEW_WIDTH, h = CAMERA_PREVIEW_HEIGHT;
    const uint32_t bars[] = {0xf3f3f3, 0xf8d94c, 0x55dacc, 0x48b871, 0xd066bd, 0xe65446, 0x466dbd};
    int sweep = lv_tick_get() / 8 % h;
    for (int y = 0; y < h; y++) {
        int py = (y - h / 2) * 100 / (int)preview_zoom + h / 2;
        for (int x = 0; x < w; x++) {
            int px = (x - w / 2) * 100 / (int)preview_zoom + w / 2;
            uint32_t color = bars[px * 7 / w];
            if (py > h * 3 / 4) color = (px * 255 / w) * 0x010101u;
            if (abs(py - sweep) < 3) color = 0x171717;
            pixels[y * w + x] = 0xff000000u | color;
        }
    }
    return true;
}

bool child_start(struct child *child, char *const argv[], void (*line)(const char *), void (*end)(int)) { return false; }
bool child_running(const struct child *child) { return false; }
void child_kill(struct child *child) {}
int clash_find(struct clash_core *cores, int max) { return 0; }
bool clash_process(int pid, double *memory, double *uptime) { return false; }
void record_prompt(void) { unavailable(); }
bool record_active(void) { return false; }
void record_stop(void) {}
void update_check(bool interactive) { if (interactive) unavailable(); }
void update_rollback(void) { unavailable(); }
bool update_backup_exists(void) { return false; }
bool update_auto_enabled(void) { return false; }
bool update_set_auto(bool on) { return false; }
void update_version_text(char *time, size_t len, char *commit, size_t size)
{
    snprintf(time, len, "macOS");
    snprintf(commit, size, "preview");
}

void stk_create(lv_obj_t *parent) { ui_note(parent, L("请在设备上使用", "Available on device")); }
bool stk_enabled(void) { return true; }
void stk_set_enabled(bool on) {}
void stk_clear_cache(void) {}
void stk_open(void) {}
void stk_close(void) {}
bool stk_key(const struct key_event *key) { return false; }
bool stk_back(void) { return false; }
void stk_suspend_for_modem_restart(void) {}
void stk_resume_after_modem_restart(void) {}

bool lpac_present(void) { return false; }
void lpac_set_interface(bool csim) {}
void lpac_set_backend(const char *mode) {}
void lpac_call(int card, const char *aid, char *const argv[], lpac_progress_fn progress, lpac_done_fn done)
{
    done(false, NULL, "Unavailable", NULL);
}
void lpac_probe_estk(int card, lpac_done_fn done) { done(false, NULL, "Unavailable", NULL); }
bool lpac_download_confirm(bool accept) { return false; }
void lpac_cancel(void) {}
void lpac_sim_refresh(int card, lpac_done_fn done) { done(false, NULL, "Unavailable", NULL); }
void lpac_stop(void) {}
