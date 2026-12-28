#include <SDL3/SDL.h>
#include "app.h"
#include "drm.h"
#include "input.h"
#include "window.h"

static void keyboard(const SDL_KeyboardEvent *event)
{
    struct key_event key = {.down = event->down, .repeat = event->repeat};
    switch (event->key) {
    case SDLK_UP: key.kind = KEY_KIND_UP; break;
    case SDLK_DOWN: key.kind = KEY_KIND_DOWN; break;
    case SDLK_LEFT: key.kind = KEY_KIND_LEFT; break;
    case SDLK_RIGHT: key.kind = KEY_KIND_RIGHT; break;
    case SDLK_RETURN:
    case SDLK_KP_ENTER: key.kind = KEY_KIND_OK; break;
    case SDLK_ESCAPE:
    case SDLK_BACKSPACE: key.kind = KEY_KIND_BACK; break;
    case SDLK_TAB: key.kind = KEY_KIND_MENU; break;
    case SDLK_SPACE: key.kind = KEY_KIND_POWER; break;
    case SDLK_C: key.kind = KEY_KIND_CALL; break;
    case SDLK_H: key.kind = KEY_KIND_HOTSPOT; break;
    default:
        if (event->key < SDLK_0 || event->key > SDLK_9)
            return;
        key.kind = KEY_KIND_CHAR;
        key.ch = (char)event->key;
        if (event->mod & SDL_KMOD_SHIFT) {
            if (key.ch == '8') key.ch = '*';
            if (key.ch == '3') key.ch = '#';
        }
    }
    input_local_key(&key);
}

int run_window(int width, int height, const char *output, int fd)
{
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    SDL_Texture *texture = NULL;
    if (!SDL_Init(SDL_INIT_VIDEO) ||
        !SDL_CreateWindowAndRenderer("E5 LVGL", width * 3 / 2, height * 3 / 2,
                                     SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY, &window, &renderer) ||
        !SDL_SetRenderLogicalPresentation(renderer, width, height, SDL_LOGICAL_PRESENTATION_LETTERBOX))
        goto error;
    if (fd < 0) SDL_RaiseWindow(window);
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, width, height);
    if (!texture)
        goto error;
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
    uint64_t last = SDL_GetTicks();
    uint32_t frame = 0;
    bool pressed = false, redraw = true, blank = false;
    while (true) {
        if (fd < 0) {
            uint64_t now = SDL_GetTicks();
            lv_tick_inc((uint32_t)(now - last));
            last = now;
        }
        uint32_t wait = lv_timer_handler();
        if (frame != drm_display_frames()) {
            frame = drm_display_frames();
            uint32_t pitch;
            const uint8_t *pixels = drm_display_front(&pitch);
            if (!SDL_UpdateTexture(texture, NULL, pixels, pitch))
                goto error;
            redraw = true;
        }
        if (pressed && app.panel_blank) {
            input_pointer(0, 0, false);
            pressed = false;
        }
        if (redraw || blank != app.panel_blank) {
            blank = app.panel_blank;
            SDL_RenderClear(renderer);
            if (!blank)
                SDL_RenderTexture(renderer, texture, NULL, NULL);
            SDL_RenderPresent(renderer);
            redraw = false;
        }
        SDL_Event event;
        if (fd >= 0) {
            /* Wake on socket readiness and pump SDL at least once per display period. */
            wait = lv_timer_get_time_to_next();
            if (!remote_wait(fd, width, height, LV_MIN(wait, (uint32_t)drm_display_period()))) break;
            if (!SDL_PollEvent(&event)) continue;
        } else if (!SDL_WaitEventTimeout(&event, (int)LV_MIN(wait, 100u))) {
            continue;
        }
        do {
            switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                goto done;
            case SDL_EVENT_WINDOW_EXPOSED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                redraw = true;
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (blank && event.button.down) break;
                if (event.button.button == SDL_BUTTON_RIGHT) {
                    input_local_key(&(struct key_event){.kind = KEY_KIND_BACK, .down = event.button.down});
                } else if (event.button.button == SDL_BUTTON_LEFT && (pressed || event.button.down)) {
                    SDL_ConvertEventToRenderCoordinates(renderer, &event);
                    if (event.button.down && (event.button.x < 0 || event.button.x >= width ||
                                               event.button.y < 0 || event.button.y >= height))
                        break;
                    pressed = event.button.down;
                    input_pointer(event.button.x, event.button.y, pressed);
                }
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (pressed) {
                    SDL_ConvertEventToRenderCoordinates(renderer, &event);
                    input_pointer(event.motion.x, event.motion.y, true);
                }
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                if (pressed)
                    input_pointer(0, 0, false);
                pressed = false;
                break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
                if (event.key.mod & SDL_KMOD_GUI) {
                    if (event.key.key == SDLK_S && event.key.down && !event.key.repeat)
                        toast("%s", drm_display_save(output) ? L("截图已保存", "Screenshot saved") :
                                                              L("截图失败", "Screenshot failed"));
                } else {
                    keyboard(&event.key);
                }
                break;
            }
        } while (SDL_PollEvent(&event));
    }
done:
    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
error:
    SDL_Log("%s", SDL_GetError());
    SDL_Quit();
    return 1;
}
