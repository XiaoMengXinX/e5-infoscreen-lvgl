#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_XRGB8888

#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB

/* Page flips pace the frames; a short period starts each one right after the last flip. */
#define LV_DEF_REFR_PERIOD 5
#define LV_USE_FLOAT 1

/* Lines break at spaces, not inside numbers such as "33.1°C". */
#define LV_TXT_BREAK_CHARS " ,;:-_)]}"

#define LV_USE_OS LV_OS_NONE
#define LV_DRAW_SW_DRAW_UNIT_CNT 1
#ifndef __wasm__
#define LV_USE_DRAW_SW_ASM LV_DRAW_SW_ASM_NEON
#endif
#define LV_DRAW_SW_CIRCLE_CACHE_SIZE 24

#define LV_DRAW_SW_SUPPORT_RGB565 0
#define LV_DRAW_SW_SUPPORT_RGB565_SWAPPED 0
#define LV_DRAW_SW_SUPPORT_RGB565A8 0
#define LV_DRAW_SW_SUPPORT_L8 0
#define LV_DRAW_SW_SUPPORT_AL88 0
#define LV_DRAW_SW_SUPPORT_I1 0
#define LV_DRAW_SW_SUPPORT_ARGB8888_PREMULTIPLIED 0

#ifdef __wasm__
#define LV_ASSERT_HANDLER __builtin_trap();
#define LV_USE_LOG 0
#else
#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1
#endif

#define LV_CACHE_DEF_SIZE (4 * 1024 * 1024)

#define LV_USE_SNAPSHOT 1
#ifndef __wasm__
#define LV_USE_FS_STDIO 1
#define LV_FS_STDIO_LETTER 'A'
#define LV_USE_LODEPNG 1
#endif
#ifdef E5_REMOTE
/* Transformed pictures require a fully decoded image on the device. */
#define LV_USE_LIBJPEG_TURBO 1
#else
#define LV_USE_TJPGD 1
#endif

#define LV_USE_CHART 0
#define LV_USE_CALENDAR 0
#define LV_USE_IMAGEBUTTON 0
#define LV_USE_KEYBOARD 1
#define LV_USE_MENU 0
#define LV_USE_ROLLER 0
#define LV_USE_SCALE 0
#define LV_USE_SPAN 0
#define LV_USE_SPINBOX 0
#define LV_USE_TABVIEW 0
#define LV_USE_TILEVIEW 0
#define LV_USE_WIN 0
#define LV_USE_LED 0
#define LV_USE_LIST 0
#define LV_USE_MSGBOX 0
#define LV_USE_ARCLABEL 0

#define LV_USE_THEME_DEFAULT 0
#define LV_USE_THEME_SIMPLE 0
#define LV_USE_THEME_MONO 0

#endif
