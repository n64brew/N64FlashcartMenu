/**
 * @file view_rtc.c
 * @brief 实时时钟（RTC）设置界面
 */

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <libdragon.h>
#include <sys/time.h>
#include "../sound.h"
#include "../lang.h"
#include "views.h"

/* =========================
   宏定义
   ========================= */

#define MAX(a, b)           \
    ({ typeof(a) _a = a;    \
       typeof(b) _b = b;   \
       _a > _b ? _a : _b; })

#define MIN(a, b)           \
    ({ typeof(a) _a = a;    \
       typeof(b) _b = b;   \
       _a < _b ? _a : _b; })

#define CLAMP(x, min, max)  \
    (MIN(MAX((x), (min)), (max)))

#define WRAP(x, min, max)                  \
    ({ typeof(x) _x = x;                   \
       typeof(min) _min = min;             \
       typeof(max) _max = max;             \
       _x < _min ? _max : (_x > _max ? _min : _x); })

/* =========================
   常量定义
   ========================= */

#define YEAR_MIN 1996
#define YEAR_MAX 2095

/* =========================
   枚举与状态
   ========================= */

typedef enum {
    RTC_EDIT_YEAR,
    RTC_EDIT_MONTH,
    RTC_EDIT_DAY,
    RTC_EDIT_HOUR,
    RTC_EDIT_MIN,
    RTC_EDIT_SEC,
} rtc_field_t;

/** @brief 当前编辑的 RTC 时间 */
static struct tm rtc_tm = {0};

/** @brief 是否处于编辑模式 */
static bool is_editing_mode = false;

/** @brief 当前正在编辑的字段 */
static rtc_field_t editing_field_type = RTC_EDIT_YEAR;

/* =========================
   RTC 时间调整
   ========================= */

static void adjust_rtc_time(struct tm *t, int incr) {
    switch (editing_field_type) {
        case RTC_EDIT_YEAR:
            t->tm_year = WRAP(t->tm_year + incr,
                              YEAR_MIN - 1900,
                              YEAR_MAX - 1900);
            break;
        case RTC_EDIT_MONTH:
            t->tm_mon = WRAP(t->tm_mon + incr, 0, 11);
            break;
        case RTC_EDIT_DAY:
            t->tm_mday = WRAP(t->tm_mday + incr, 1, 31);
            break;
        case RTC_EDIT_HOUR:
            t->tm_hour = WRAP(t->tm_hour + incr, 0, 23);
            break;
        case RTC_EDIT_MIN:
            t->tm_min = WRAP(t->tm_min + incr, 0, 59);
            break;
        case RTC_EDIT_SEC:
            t->tm_sec = WRAP(t->tm_sec + incr, 0, 59);
            break;
    }

    /* 重新计算星期与年内天数 */
    time_t timestamp = mktime(t);
    *t = *gmtime(&timestamp);
}

/* =========================
   RTC 编辑控件绘制
   ========================= */

static void rtc_ui_component_editdatetime_draw(
    struct tm t, rtc_field_t selected_field) {

    char str_year[5];
    snprintf(str_year, sizeof(str_year), "%04d",
             CLAMP(t.tm_year + 1900, YEAR_MIN, YEAR_MAX));

    char str_month[3];
    snprintf(str_month, sizeof(str_month), "%02d",
             CLAMP(t.tm_mon + 1, 1, 12));

    char str_day[3];
    snprintf(str_day, sizeof(str_day), "%02d",
             CLAMP(t.tm_mday, 1, 31));

    char str_hour[3];
    snprintf(str_hour, sizeof(str_hour), "%02d",
             CLAMP(t.tm_hour, 0, 23));

    char str_min[3];
    snprintf(str_min, sizeof(str_min), "%02d",
             CLAMP(t.tm_min, 0, 59));

    char str_sec[3];
    snprintf(str_sec, sizeof(str_sec), "%02d",
             CLAMP(t.tm_sec, 0, 59));

    char str_dow[4];
    snprintf(str_dow, sizeof(str_dow), "%s",
             _T(STR_RTC_DAY_SUN + CLAMP(t.tm_wday, 0, 6)));

    ui_component_value_editor(
        (const char *[]){
            _T(STR_RTC_EDITOR_LABEL_YEAR),
            _T(STR_RTC_EDITOR_LABEL_MONTH),
            _T(STR_RTC_EDITOR_LABEL_DAY),
            _T(STR_RTC_EDITOR_LABEL_HOUR),
            _T(STR_RTC_EDITOR_LABEL_MIN),
            _T(STR_RTC_EDITOR_LABEL_SEC),
            _T(STR_RTC_EDITOR_LABEL_DOW),
        },
        (const char *[]){
            str_year, str_month, str_day,
            str_hour, str_min, str_sec, str_dow
        },
        7,
        selected_field,
        12.0f
    );
}

/* =========================
   输入处理
   ========================= */

static void process(menu_t *menu) {
    /* 非编辑模式下按 B 返回 */
    if (menu->actions.back && !is_editing_mode) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    }
    /* 非编辑模式下按 A 进入编辑 */
    else if (menu->actions.enter &&
             !is_editing_mode &&
             menu->current_time >= 0) {

        rtc_tm = *gmtime(&menu->current_time);
        is_editing_mode = true;
    }

    /* 编辑模式 */
    if (is_editing_mode) {
        if (menu->actions.go_left) {
            editing_field_type =
                (editing_field_type <= RTC_EDIT_YEAR)
                    ? RTC_EDIT_SEC
                    : editing_field_type - 1;
        } else if (menu->actions.go_right) {
            editing_field_type =
                (editing_field_type >= RTC_EDIT_SEC)
                    ? RTC_EDIT_YEAR
                    : editing_field_type + 1;
        } else if (menu->actions.go_up) {
            adjust_rtc_time(&rtc_tm, +1);
        } else if (menu->actions.go_down) {
            adjust_rtc_time(&rtc_tm, -1);
        } else if (menu->actions.options) { /* R 键：保存 */
            if (rtc_get_source() == RTC_SOURCE_JOYBUS &&
                rtc_is_source_available(RTC_SOURCE_JOYBUS)) {

                struct timeval new_time = {
                    .tv_sec = mktime(&rtc_tm)
                };

                if (settimeofday(&new_time, NULL) != 0) {
                    menu_show_error(menu, _T(STR_RTC_ERR_SET_FAILED));
                }
            } else {
                menu_show_error(menu, _T(STR_RTC_ERR_NOT_WRITABLE));
            }
            is_editing_mode = false;
        } else if (menu->actions.back) { /* B 键：取消 */
            is_editing_mode = false;
        }
    }
}

/* =========================
   界面绘制
   ========================= */

static void draw(menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();
    ui_components_layout_draw();

    if (!is_editing_mode) {
        if (menu->current_time >= 0) {
            /* 先用 snprintf 把时间拼成纯字符串，避免翻译文本内嵌 %s 问题 */
            char time_line[128];
            snprintf(time_line, sizeof(time_line),
                     "%s\n", format_datetime(&menu->current_time));

            ui_components_main_text_draw(
                STL_DEFAULT,
                ALIGN_CENTER, VALIGN_TOP,
                "%s\n\n%s\n\n%s",
                _T(STR_RTC_TITLE),
                _T(STR_RTC_INSTRUCTION),
                time_line
            );

            ui_components_actions_bar_text_draw(
                STL_DEFAULT,
                ALIGN_LEFT, VALIGN_TOP,
                "%s",
                _T(STR_RTC_ACT_ADJUST)
            );
        } else {
            ui_components_main_text_draw(
                STL_DEFAULT,
                ALIGN_CENTER, VALIGN_TOP,
                "%s\n\n%s\n\n%s%s\n",
                _T(STR_RTC_TITLE),
                _T(STR_RTC_UNSUPPORTED),
                _T(STR_RTC_CURRENT_TIME),
                _T(STR_RTC_UNKNOWN)
            );

            ui_components_actions_bar_text_draw(
                STL_DEFAULT,
                ALIGN_LEFT, VALIGN_TOP,
                "%s",
                _T(STR_RTC_ACT_BACK_ONLY)
            );
        }
    } else {
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_RIGHT, VALIGN_TOP,
            "%s",
            _T(STR_RTC_EDIT_ACT_ADJUST)
        );

        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "%s",
            _T(STR_RTC_EDIT_ACT_SAVE)
        );
    }

    if (is_editing_mode) {
        rtc_ui_component_editdatetime_draw(
            rtc_tm, editing_field_type);
    }

    rdpq_detach_show();
}

/* =========================
   视图生命周期
   ========================= */

void view_rtc_init(menu_t *menu) {
    /* 从硬件 RTC 同步时间 */
    rtc_set_source(rtc_get_source());
    is_editing_mode = false;
    editing_field_type = RTC_EDIT_YEAR;
}

void view_rtc_display(menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);
}