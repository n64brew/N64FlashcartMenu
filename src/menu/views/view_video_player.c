#include "views.h"
#include "../sound.h"
#include "../fmv.h"
#include "../actions.h"
#include "../lang.h"
#include <libdragon.h>
#include <mpeg1.h>
#include <string.h>
#include <stdio.h>

/* =========================
   常量定义（和音乐播放器完全一致）
========================= */

/** @brief 普通快进 / 快退秒数 */
#define SEEK_SECONDS        5

/** @brief 快速快进 / 快退秒数（按住加速键时） */
#define SEEK_SECONDS_FAST   60

/* =========================
   全局变量
========================= */
static fmv_control_t *video_ctrl = NULL;
static video_info_t video_info;
static float current_time = 0.0f;
static bool show_info = false;
static menu_t *current_menu = NULL;  // 用于在回调中访问菜单

/* =========================
   色彩空间汉化
========================= */
static const char *colorspace_name(yuv_colorspace_t *cs) {
    if (memcmp(cs, &YUV_BT601_TV, sizeof(yuv_colorspace_t)) == 0)
        return _T(STR_VIDEO_CS_BT601_TV);
    if (memcmp(cs, &YUV_BT601_FULL, sizeof(yuv_colorspace_t)) == 0)
        return _T(STR_VIDEO_CS_BT601_FULL);
    if (memcmp(cs, &YUV_BT709_TV, sizeof(yuv_colorspace_t)) == 0)
        return _T(STR_VIDEO_CS_BT709_TV);
    if (memcmp(cs, &YUV_BT709_FULL, sizeof(yuv_colorspace_t)) == 0)
        return _T(STR_VIDEO_CS_BT709_FULL);
    return _T(STR_VIDEO_CS_UNKNOWN);
}

/* =========================
   时间格式化（和音乐播放器完全一样）
========================= */
static void format_elapsed_duration(char *buffer, float elapsed) {
    strcpy(buffer, "");

    if (elapsed >= 3600) {
        sprintf(buffer + strlen(buffer), "%02ld:", (uint32_t)elapsed / 3600);
    }

    sprintf(buffer + strlen(buffer), "%02ld:%02ld",
        ((uint32_t)elapsed % 3600) / 60,
        (uint32_t)elapsed % 60);
}

/* =========================
   输入处理
========================= */
static void process(menu_t *menu) {
    if (!video_ctrl) return;

    /* B 键：退出 */
    if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        video_ctrl->stop(video_ctrl);
        menu->next_mode = MENU_MODE_BROWSER;
        return;
    }

    /* Z 键（Options）：显示信息 */
    static uint8_t cooldown = 0;
    if (cooldown > 0) {
        cooldown--;
    } else if (menu->actions.options) {
        show_info = !show_info;
        cooldown = 10;
    }

    /* ◀ / ▶：快退 / 快进 */
    if (menu->actions.go_left || menu->actions.go_right) {
        int seconds = menu->actions.go_fast ? SEEK_SECONDS_FAST : SEEK_SECONDS;
        float target = current_time + (menu->actions.go_left ? -seconds : seconds);

        if (target < 0) target = 0;
        video_ctrl->seek_time(video_ctrl, target, false);
    }
}

/* =========================
   FMV OSD 回调：每帧执行
========================= */
static void osd_callback(void *ctx, int frame_idx, float time_sec, fmv_control_t *ctrl) {
    // ✅ 这里必须更新动作系统
    actions_update(current_menu);

    video_ctrl = ctrl;
    current_time = time_sec;

    if (frame_idx == 0) {
        video_info = video_get_info(ctrl->video);
    }

    // ✅ 处理输入
    process(current_menu);

    // 显示视频信息
    if (show_info) {
        char time_str[64];
        format_elapsed_duration(time_str, current_time);

        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            _T(STR_VIDEO_INFO_TIME),
            time_str,
            video_info.width, video_info.height,
            video_info.framerate,
            colorspace_name(&video_info.colorspace)
        );
    }
}

/* =========================
   初始化
========================= */
#define VIDEO_MAX_WIDTH         320
#define VIDEO_MAX_HEIGHT        240
#define VIDEO_HEADER_SEARCH     65536

/* 从 MPEG-1 序列头读取宽高（不分配解码缓冲，避免大视频在 4MB 主机上 OOM） */
static bool read_mpeg1_size(const char *fn, int *w, int *h) {
    FILE *f = fopen(fn, "rb");
    if (!f) return false;

    uint8_t *buf = malloc(VIDEO_HEADER_SEARCH);
    size_t n = buf ? fread(buf, 1, VIDEO_HEADER_SEARCH, f) : 0;
    fclose(f);

    bool found = false;
    for (size_t i = 0; buf && !found && i + 7 <= n; i++) {
        if (buf[i] == 0x00 && buf[i+1] == 0x00 && buf[i+2] == 0x01 && buf[i+3] == 0xB3) {
            *w = (buf[i+4] << 4) | (buf[i+5] >> 4);
            *h = ((buf[i+5] & 0x0F) << 8) | buf[i+6];
            found = true;
        }
    }
    free(buf);
    return found;
}

static bool video_size_supported(int w, int h) {
    return w > 0 && h > 0
        && w <= VIDEO_MAX_WIDTH && h <= VIDEO_MAX_HEIGHT
        && (w % 32) == 0 && (h % 16) == 0;
}

void view_video_player_init(menu_t *menu) {
    static bool codec_registered = false;
    if (!codec_registered) {
        video_register_codec(&mpeg1_codec);
        codec_registered = true;
    }

    if (!menu->browser.entry) {
        menu->next_mode = MENU_MODE_BROWSER;
        return;
    }

    current_menu = menu;  // 保存菜单指针

    path_t *path = path_clone_push(
        menu->browser.directory,
        menu->browser.entry->name);

    int w = 0, h = 0;
    if (!read_mpeg1_size(path_get(path), &w, &h) || !video_size_supported(w, h)) {
        path_free(path);
        menu_show_error(menu, (char*)_T(STR_VIDEO_ERR_RESOLUTION));
        return;
    }

    // 播放视频（阻塞）
    video_ctrl = NULL;
    show_info = false;
    current_time = 0.0f;

    mixer_ch_stop(SOUND_MP3_PLAYER_CHANNEL);
    mixer_ch_stop(SOUND_BGM_CHANNEL);
    mixer_ch_set_vol(SOUND_MP3_PLAYER_CHANNEL, 1.0f, 1.0f);

    fmv_play(path_get(path), &(fmv_parms_t){
        .loop = false,
        .osd_callback = osd_callback,
        .audio_mixer_channel = SOUND_MP3_PLAYER_CHANNEL,
        .crt_margin = false,
        .disable_display_init = true,
    });

    path_free(path);

    video_ctrl = NULL;

    // 播放结束后自动返回
    menu->next_mode = MENU_MODE_BROWSER;
}

/* =========================
   视图主循环（空的，不会执行）
========================= */
void view_video_player_display(menu_t *menu, surface_t *display) {
    // 空函数
}