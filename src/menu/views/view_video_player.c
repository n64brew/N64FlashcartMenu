#include "views.h"
#include "../sound.h"
#include "../mp2_audio.h"
#include "../mpegps.h"
#include "../fmv.h"
#include "../actions.h"
#include "../gameinfo.h"
#include "../labels_db.h"
#include "../path.h"
#include <libdragon.h>
#include <mpeg1.h>
#include <h264.h>
#include <stdint.h>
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
static mp2_audio_t *embedded_audio = NULL;  // .mpg 内嵌 MP2 音轨

/* =========================
   色彩空间汉化
========================= */
static const char *colorspace_name(yuv_colorspace_t *cs) {
    if (memcmp(cs, &YUV_BT601_TV, sizeof(yuv_colorspace_t)) == 0)
        return "BT.601 电视标准";
    if (memcmp(cs, &YUV_BT601_FULL, sizeof(yuv_colorspace_t)) == 0)
        return "BT.601 全范围";
    if (memcmp(cs, &YUV_BT709_TV, sizeof(yuv_colorspace_t)) == 0)
        return "BT.709 电视标准";
    if (memcmp(cs, &YUV_BT709_FULL, sizeof(yuv_colorspace_t)) == 0)
        return "BT.709 全范围";
    return "未知格式";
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
            "\n\n\n\n 播放时间：\n  %s\n\n 视频分辨率：\n  %dx%d\n\n 视频帧率：\n  %.1f FPS\n\n 色彩空间：\n  %s",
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
#define VIDEO_MAX_WIDTH         352
#define VIDEO_MAX_HEIGHT        288
#define VIDEO_HEADER_SEARCH     65536

/*
 * libdragon 的 video_codec_t 结构不对外公开，但 video_open() 只按扩展名精确匹配
 * codec->extension。这里按内部布局镜像一份 codec 描述，给已有解码器注册大小写
 * 扩展名别名（MPEG-PS 由 mpegps.c 单独注册，直接解复用 MPEG-1 视频）。
 */
typedef struct video_codec_alias_s {
    const char *extension;
    video_t *(*open)(const char *fn, const video_parms_t *parms);
    void (*close)(video_t *v);
    int (*poll)(video_t *v);
    bool (*next_frame)(video_t *v);
    yuv_frame_t (*get_frame)(video_t *v);
    void (*rewind)(video_t *v);
    void (*seekfast)(video_t *v, int frame_idx, uint32_t offset);
    int (*seek)(video_t *v, int frame_idx);
    struct video_codec_alias_s *next_codec;
} video_codec_alias_t;

static const char *mpeg1_alias_extensions[] = {
    ".M1V", NULL
};

static const char *h264_alias_extensions[] = {
    ".H264", ".264", ".avc", ".AVC", NULL
};

static video_codec_alias_t mpeg1_codec_aliases[1];
static video_codec_alias_t h264_codec_aliases[4];

static void register_codec_alias(
    const video_codec_t *source, video_codec_alias_t *alias,
    const char *extension) {
    memcpy(alias, source, sizeof(*alias));
    alias->extension = extension;
    alias->next_codec = NULL;
    video_register_codec((video_codec_t *)alias);
}

static int video_extension_kind(const char *ext) {
    if (!ext) return 0;
    if (strcmp(ext, ".m1v") == 0 || strcmp(ext, ".M1V") == 0) {
        return 1;
    }
    if (strcmp(ext, ".h264") == 0 || strcmp(ext, ".H264") == 0) {
        return 2;
    }
    if (mpegps_is_extension(ext)) {
        return 1;
    }
    for (int i = 0; h264_alias_extensions[i] != NULL; i++) {
        if (strcmp(ext, h264_alias_extensions[i]) == 0) {
            return 2;
        }
    }
    return 0;
}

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

typedef struct {
    const uint8_t *data;
    size_t size_bits;
    size_t bit_pos;
} h264_bit_reader_t;

static bool h264_read_bits(h264_bit_reader_t *br, int count, uint32_t *value) {
    if (count < 0 || count > 32 ||
        br->bit_pos + (size_t)count > br->size_bits) {
        return false;
    }

    uint32_t result = 0;
    for (int i = 0; i < count; i++) {
        size_t byte_index = br->bit_pos >> 3;
        int bit_index = 7 - (int)(br->bit_pos & 7);
        result = (result << 1) |
            (uint32_t)((br->data[byte_index] >> bit_index) & 1);
        br->bit_pos++;
    }
    *value = result;
    return true;
}

static bool h264_read_ue(h264_bit_reader_t *br, uint32_t *value) {
    uint32_t bit = 0;
    int leading_zeros = 0;

    while (true) {
        if (!h264_read_bits(br, 1, &bit)) return false;
        if (bit) break;
        leading_zeros++;
        if (leading_zeros > 31) return false;
    }

    uint32_t suffix = 0;
    if (leading_zeros > 0 &&
        !h264_read_bits(br, leading_zeros, &suffix)) {
        return false;
    }

    uint64_t result = ((uint64_t)1 << leading_zeros) - 1 + suffix;
    if (result > UINT32_MAX) return false;
    *value = (uint32_t)result;
    return true;
}

/* 跳过有符号 Exp-Golomb（se）字段，位长与 ue 相同 */
static bool h264_skip_se(h264_bit_reader_t *br) {
    uint32_t ignored = 0;
    return h264_read_ue(br, &ignored);
}

static size_t h264_nal_to_rbsp(
    const uint8_t *src, size_t len, uint8_t *dst, size_t dst_cap) {
    size_t out = 0;
    int zeros = 0;

    for (size_t i = 0; i < len; i++) {
        uint8_t byte = src[i];
        if (zeros >= 2 && byte == 0x03) {
            zeros = 0;
            continue;
        }
        if (out < dst_cap) {
            dst[out++] = byte;
        }
        if (byte == 0) {
            zeros++;
        } else {
            zeros = 0;
        }
    }
    return out;
}

static bool h264_find_nal(
    const uint8_t *buf, size_t len, int target_type,
    uint8_t *dst, size_t dst_cap, size_t *rbsp_len) {
    size_t i = 0;

    while (i + 4 <= len) {
        if (buf[i] == 0x00 && buf[i + 1] == 0x00 && buf[i + 2] == 0x01) {
            size_t nal_header = i + 3;
            if (nal_header >= len) break;

            int type = buf[nal_header] & 0x1F;
            size_t nal_start = nal_header + 1;
            size_t nal_end = nal_start;

            while (nal_end + 2 < len) {
                if (buf[nal_end] == 0x00 && buf[nal_end + 1] == 0x00 &&
                    buf[nal_end + 2] == 0x01) {
                    break;
                }
                nal_end++;
            }
            if (nal_end + 2 >= len) {
                nal_end = len;
            }

            if (type == target_type) {
                *rbsp_len = h264_nal_to_rbsp(
                    buf + nal_start, nal_end - nal_start, dst, dst_cap);
                return *rbsp_len > 0;
            }
            i = nal_end;
        } else {
            i++;
        }
    }
    return false;
}

/* 从 H.264 SPS/PPS 读取显示尺寸并检查 libdragon 解码器兼容性（不分配解码缓冲） */
static bool read_h264_size(const char *fn, int *w, int *h) {
    FILE *f = fopen(fn, "rb");
    if (!f) return false;

    uint8_t *buf = malloc(VIDEO_HEADER_SEARCH);
    size_t n = buf ? fread(buf, 1, VIDEO_HEADER_SEARCH, f) : 0;
    fclose(f);

    uint8_t sps[512];
    uint8_t pps[512];
    size_t sps_len = 0;
    size_t pps_len = 0;
    bool ok = false;

    if (!buf || n < 4) goto done;
    if (!h264_find_nal(buf, n, 7, sps, sizeof(sps), &sps_len)) goto done;

    h264_bit_reader_t br = {
        .data = sps,
        .size_bits = sps_len * 8,
        .bit_pos = 0,
    };
    uint32_t profile_idc = 0;
    uint32_t value = 0;
    uint32_t width_mbs_m1 = 0;
    uint32_t height_map_units_m1 = 0;
    uint32_t frame_mbs_only = 0;
    uint32_t flag = 0;

    if (!h264_read_bits(&br, 8, &profile_idc)) goto done;
    /* libdragon 的 H.264 解码器只兼容 Baseline/Main（CAVLC） */
    if (profile_idc != 66 && profile_idc != 77) goto done;
    if (!h264_read_bits(&br, 8, &value)) goto done; /* constraint flags */
    if (!h264_read_bits(&br, 8, &value)) goto done; /* level_idc */
    if (!h264_read_ue(&br, &value)) goto done; /* sps_id */
    if (!h264_read_ue(&br, &value)) goto done; /* log2_max_frame_num_minus4 */
    if (!h264_read_ue(&br, &value)) goto done; /* pic_order_cnt_type */

    if (value == 0) {
        if (!h264_read_ue(&br, &value)) goto done;
    } else if (value == 1) {
        if (!h264_read_bits(&br, 1, &flag)) goto done;
        if (!h264_skip_se(&br) || !h264_skip_se(&br)) goto done;
        if (!h264_read_ue(&br, &value)) goto done;
        if (value > 255) goto done;
        for (uint32_t i = 0; i < value; i++) {
            if (!h264_skip_se(&br)) goto done;
        }
    } else if (value != 2) {
        goto done;
    }

    if (!h264_read_ue(&br, &value)) goto done; /* max_num_ref_frames */
    if (!h264_read_bits(&br, 1, &flag)) goto done; /* gaps_in_frame_num_value_allowed_flag */
    if (!h264_read_ue(&br, &width_mbs_m1)) goto done;
    if (!h264_read_ue(&br, &height_map_units_m1)) goto done;
    if (!h264_read_bits(&br, 1, &frame_mbs_only)) goto done;
    if (!frame_mbs_only) goto done; /* 不支持隔行视频 */

    if (width_mbs_m1 > 128 || height_map_units_m1 > 128) goto done;
    *w = (int)(width_mbs_m1 + 1) * 16;
    *h = (int)(height_map_units_m1 + 1) * 16;

    if (!h264_find_nal(buf, n, 8, pps, sizeof(pps), &pps_len)) goto done;
    h264_bit_reader_t pbr = {
        .data = pps,
        .size_bits = pps_len * 8,
        .bit_pos = 0,
    };
    if (!h264_read_ue(&pbr, &value)) goto done; /* pps_id */
    if (!h264_read_ue(&pbr, &value)) goto done; /* sps_id */
    if (!h264_read_bits(&pbr, 1, &value)) goto done;
    if (value != 0) goto done; /* entropy_coding_mode_flag 必须为 CAVLC */

    ok = true;

done:
    free(buf);
    return ok;
}

static bool video_size_supported(int w, int h) {
    return w > 0 && h > 0
        && w <= VIDEO_MAX_WIDTH && h <= VIDEO_MAX_HEIGHT
        && (w % 32) == 0 && (h % 16) == 0;
}

/*
 * 根据剩余堆内存选择视频预解码帧数：
 * - 8MB 扩展内存主机最高可预解码 8 帧，提升 352x288 等视频的流畅度；
 * - 4MB 主机保持保守，避免视频解码缓冲导致 OOM。
 */
static int choose_decode_ahead_pics(int w, int h, bool is_h264) {
    heap_stats_t heap;
    sys_get_heap_stats(&heap);
    size_t free_bytes = (heap.total > heap.used)
        ? (size_t)(heap.total - heap.used) : 0;
    size_t frame_bytes = (size_t)w * (size_t)h * 3 / 2;

    const size_t reserve = is_h264 ? (1024 * 1024) : (768 * 1024);
    const int max_pics = is_memory_expanded() ? 8 : 2;

    if (frame_bytes == 0 || free_bytes <= reserve) {
        return 1;
    }

    size_t avail = free_bytes - reserve;
    int pics = 1;

    if (is_h264) {
        /* H.264 的 DPB/输出缓冲开销较大，按约 2 帧/缓冲估算 */
        size_t per_pic = frame_bytes * 2;
        pics = (int)(avail / per_pic);
    } else {
        /* pl_mpeg 固定分配 3 个内部帧 + buffered_pics 个输出帧 */
        if (avail > frame_bytes * 3) {
            pics = (int)((avail - frame_bytes * 3) / frame_bytes);
        }
    }

    if (pics < 1) pics = 1;
    if (pics > max_pics) pics = max_pics;
    return pics;
}

void view_video_player_init(menu_t *menu) {
    embedded_audio = NULL;

    static bool codec_registered = false;
    if (!codec_registered) {
        video_register_codec(&mpeg1_codec);
        video_register_codec(&h264_codec);
        mpegps_register_codecs();

        for (int i = 0; i < (int)(sizeof(mpeg1_codec_aliases) / sizeof(mpeg1_codec_aliases[0])); i++) {
            register_codec_alias(&mpeg1_codec, &mpeg1_codec_aliases[i],
                mpeg1_alias_extensions[i]);
        }
        for (int i = 0; i < (int)(sizeof(h264_codec_aliases) / sizeof(h264_codec_aliases[0])); i++) {
            register_codec_alias(&h264_codec, &h264_codec_aliases[i],
                h264_alias_extensions[i]);
        }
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

    const char *ext = strrchr(path_get(path), '.');
    int kind = video_extension_kind(ext);
    bool is_h264 = kind == 2;
    if (kind == 0) {
        path_free(path);
        menu_show_error(menu, (char*)"不支持的视频扩展名：MPEG-1 请用 .m1v/.mpg/.mpeg/.dat/.dv64，H.264 请用 .h264/.264/.avc");
        return;
    }

    int w = 0, h = 0;
    bool size_ok = is_h264
        ? read_h264_size(path_get(path), &w, &h)
        : read_mpeg1_size(path_get(path), &w, &h);
    if (!size_ok || !video_size_supported(w, h)) {
        path_free(path);
        if (is_h264) {
            menu_show_error(menu, (char*)"H.264 视频规格不支持：需 352x288 以内、宽为 32 的倍数、高为 16 的倍数，且须为 Baseline/Main（无 CABAC）");
        } else {
            menu_show_error(menu, (char*)"视频规格不支持：需 352x288 以内，宽为 32 的倍数，高为 16 的倍数");
        }
        return;
    }

    /* 视频解码需要较大的连续堆空间：播放期间释放菜单常驻数据库缓存，播放后恢复。 */
    gameinfo_free();
    labels_db_free();

    /* MPEG-PS 容器优先播放内嵌 MP2 音轨；没有内嵌音轨时仍使用同名 .wav64 */
    embedded_audio = NULL;
    bool try_embedded_audio = ext && mpegps_is_extension(ext);
    if (try_embedded_audio) {
        embedded_audio = mp2_audio_open(path_get(path));
    }

    int decode_ahead_pics = choose_decode_ahead_pics(w, h, is_h264);

    // 播放视频（阻塞）
    video_ctrl = NULL;
    show_info = false;
    current_time = 0.0f;

    mixer_ch_stop(SOUND_MP3_PLAYER_CHANNEL);
    mixer_ch_stop(SOUND_BGM_CHANNEL);
    mixer_ch_set_vol(SOUND_MP3_PLAYER_CHANNEL, 1.0f, 1.0f);
    if (embedded_audio) {
        mp2_audio_start(embedded_audio, SOUND_MP3_PLAYER_CHANNEL);
    }

    fmv_play(path_get(path), &(fmv_parms_t){
        .loop = false,
        .osd_callback = osd_callback,
        .audio_mixer_channel = SOUND_MP3_PLAYER_CHANNEL,
        .crt_margin = false,
        .disable_display_init = true,
        .decode_ahead_pics = decode_ahead_pics,
        .disable_audio = embedded_audio != NULL,
    });

    if (embedded_audio) {
        mp2_audio_close(embedded_audio);
        embedded_audio = NULL;
    }

    path_free(path);

    video_ctrl = NULL;

    gameinfo_init();
    path_t *labels_path = path_init(menu->storage_prefix, "/menu/labels.db");
    if (labels_path) {
        labels_db_init(path_get(labels_path));
        path_free(labels_path);
    }

    // 播放结束后自动返回
    menu->next_mode = MENU_MODE_BROWSER;
}

/* =========================
   视图主循环（空的，不会执行）
========================= */
void view_video_player_display(menu_t *menu, surface_t *display) {
    // 空函数
}
