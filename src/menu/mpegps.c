/**
 * @file mpegps.c
 * @brief 直接播放 MPEG-PS(.mpg/.mpeg/.dat/.dv64) 视频
 *
 * 使用 libdragon 内置的 pl_mpeg MPEG-PS 解复用器和 MPEG-1 视频解码器，
 * 不进行格式转换。对不含 MPEG-PS 容器的裸流（例如改名为 .dat/.dv64 的
 * MPEG-1 基本流）自动回退到裸视频解码。
 */

#include <libdragon.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mpegps.h"

/* ---- libdragon 内置 pl_mpeg 的 API 声明（实现位于 libdragon.a） ---- */
typedef struct plm_buffer_t plm_buffer_t;
typedef struct plm_demux_t plm_demux_t;
typedef struct plm_video_t plm_video_t;

typedef void (*plm_buffer_load_callback)(plm_buffer_t *self, void *user);

#define PLM_PACKET_INVALID_TS (-1)
#define PLM_DEMUX_PACKET_VIDEO_1 0xE0

typedef struct {
    int type;
    double pts;
    size_t length;
    uint8_t *data;
} plm_packet_t;

typedef struct {
    unsigned int width;
    unsigned int height;
    uint8_t *data;
} plm_plane_t;

typedef struct {
    double time;
    unsigned int width;
    unsigned int height;
    plm_plane_t y;
    plm_plane_t cr;
    plm_plane_t cb;
} plm_frame_t;

plm_buffer_t *plm_buffer_create_with_file(FILE *fh, int close_when_done);
plm_buffer_t *plm_buffer_create_with_capacity(size_t capacity);
void plm_buffer_destroy(plm_buffer_t *self);
size_t plm_buffer_write(plm_buffer_t *self, uint8_t *bytes, size_t length);
void plm_buffer_signal_end(plm_buffer_t *self);
void plm_buffer_set_load_callback(plm_buffer_t *self,
    plm_buffer_load_callback fp, void *user);

plm_demux_t *plm_demux_create(plm_buffer_t *buffer, int destroy_when_done);
void plm_demux_destroy(plm_demux_t *self);
int plm_demux_has_headers(plm_demux_t *self);
int plm_demux_get_num_video_streams(plm_demux_t *self);
int plm_demux_has_ended(plm_demux_t *self);
void plm_demux_rewind(plm_demux_t *self);
plm_packet_t *plm_demux_decode(plm_demux_t *self);
plm_packet_t *plm_demux_seek(plm_demux_t *self, double time, int type,
    int force_intra);
double plm_demux_get_start_time(plm_demux_t *self, int type);

plm_video_t *plm_video_create_with_buffer(plm_buffer_t *buffer,
    int destroy_when_done);
void plm_video_destroy(plm_video_t *self);
int plm_video_has_header(plm_video_t *self);
double plm_video_get_framerate(plm_video_t *self);
int plm_video_get_width(plm_video_t *self);
int plm_video_get_height(plm_video_t *self);
double plm_video_get_aspect_ratio(plm_video_t *self);
void plm_video_set_buffered_pics(plm_video_t *self, int buffered_pics);
int plm_video_poll(plm_video_t *self);
void plm_video_release_output(plm_video_t *self, const plm_frame_t *frame);
void plm_video_set_time(plm_video_t *self, double time);
void plm_video_rewind(plm_video_t *self);
plm_frame_t *plm_video_decode(plm_video_t *self);

/* libdragon 的 video_t / video_codec_t 内部布局（与 video_internal.h 一致）。 */
typedef struct {
    video_info_t info;
    video_codec_t *codec;
    void *seektable;
} mpeg_video_t;

typedef struct mpeg_video_codec_s {
    const char *extension;
    video_t *(*open)(const char *fn, const video_parms_t *parms);
    void (*close)(video_t *v);
    int (*poll)(video_t *v);
    bool (*next_frame)(video_t *v);
    yuv_frame_t (*get_frame)(video_t *v);
    void (*rewind)(video_t *v);
    void (*seekfast)(video_t *v, int frame_idx, uint32_t offset);
    int (*seek)(video_t *v, int frame_idx);
    struct mpeg_video_codec_s *next_codec;
} mpeg_video_codec_t;

typedef struct {
    mpeg_video_t video;
    bool use_ps;
    bool video_eof;
    plm_demux_t *demux;
    plm_buffer_t *video_buf;
    plm_video_t *decoder;
    plm_frame_t *frame;
    int buffered_pics;
} mpegps_t;

static const char *const mpegps_extensions[] = {
    ".mpg", ".MPG", ".mpeg", ".MPEG",
    ".dat", ".DAT", ".dv64", ".DV64",
    NULL
};

#define MPEGPS_EXTENSION_COUNT 8u

static mpeg_video_codec_t mpegps_codecs[MPEGPS_EXTENSION_COUNT];
static bool mpegps_registered = false;

static void mpegps_end_buffer(plm_buffer_t *buf) {
    /* 空缓冲区直接 signal_end 不会让 plm_buffer 标记 EOF，追加一个填充字节。 */
    uint8_t marker = 0;
    plm_buffer_write(buf, &marker, 1);
    plm_buffer_signal_end(buf);
}

static void mpegps_video_load_cb(plm_buffer_t *buf, void *user) {
    mpegps_t *s = (mpegps_t *)user;
    if (s->video_eof) return;

    for (;;) {
        plm_packet_t *packet = plm_demux_decode(s->demux);
        if (!packet) break;
        if ((packet->type == PLM_DEMUX_PACKET_VIDEO_1) && packet->length > 0) {
            plm_buffer_write(buf, packet->data, packet->length);
            return;
        }
    }

    if (plm_demux_has_ended(s->demux)) {
        s->video_eof = true;
        mpegps_end_buffer(buf);
    }
}

static void mpegps_release_frame(mpegps_t *s) {
    if (s->frame) {
        plm_video_release_output(s->decoder, s->frame);
        s->frame = NULL;
    }
}

static void mpegps_free(mpegps_t *s) {
    if (!s) return;
    if (s->decoder) {
        mpegps_release_frame(s);
        plm_video_destroy(s->decoder);
    }
    if (s->demux) {
        plm_demux_destroy(s->demux);
    }
    free(s);
}

static bool mpegps_has_start_code(const uint8_t *buf, size_t len,
    uint8_t code, size_t *pos) {
    for (size_t i = 0; i + 4 <= len; i++) {
        if (buf[i] == 0x00 && buf[i + 1] == 0x00 &&
            buf[i + 2] == 0x01 && buf[i + 3] == code) {
            if (pos) *pos = i;
            return true;
        }
    }
    return false;
}

static bool mpegps_detect_ps(FILE *f, bool ext_hint) {
    uint8_t *buf = malloc(65536);
    if (!buf) return ext_hint;

    fseek(f, 0, SEEK_SET);
    size_t n = fread(buf, 1, 65536, f);
    fseek(f, 0, SEEK_SET);

    size_t pack_pos = 0, seq_pos = 0;
    bool has_pack = mpegps_has_start_code(buf, n, 0xBA, &pack_pos);
    bool has_seq = mpegps_has_start_code(buf, n, 0xB3, &seq_pos);
    free(buf);

    if (!has_pack) return false;
    if (!has_seq) return has_pack;
    if (ext_hint) return true;
    return pack_pos < seq_pos;
}

static video_t *mpegps_open(const char *fn, const video_parms_t *parms) {
    if (!fn) return NULL;

    FILE *f = fopen(fn, "rb");
    if (!f) return NULL;

    const char *ext = strrchr(fn, '.');
    bool ext_hint = false;
    if (ext) {
        ext_hint = (strcmp(ext, ".mpg") == 0 || strcmp(ext, ".MPG") == 0 ||
                    strcmp(ext, ".mpeg") == 0 || strcmp(ext, ".MPEG") == 0);
    }

    bool use_ps = mpegps_detect_ps(f, ext_hint);

    mpegps_t *s = calloc(1, sizeof(*s));
    if (!s) {
        fclose(f);
        return NULL;
    }
    s->use_ps = use_ps;
    s->buffered_pics = (parms && parms->buffered_pics > 0)
        ? parms->buffered_pics : 1;

    fseek(f, 0, SEEK_SET);
    plm_buffer_t *file_buf = plm_buffer_create_with_file(f, 1);
    if (!file_buf) {
        fclose(f);
        free(s);
        return NULL;
    }

    if (use_ps) {
        s->demux = plm_demux_create(file_buf, 1);
        if (!s->demux ||
            !plm_demux_has_headers(s->demux) ||
            plm_demux_get_num_video_streams(s->demux) <= 0) {
            mpegps_free(s);
            return NULL;
        }

        /* 8MB 主机使用更大的视频包缓冲，减少 SD 读取次数。 */
        size_t video_buf_size = is_memory_expanded() ? (32 * 1024) : (16 * 1024);
        s->video_buf = plm_buffer_create_with_capacity(video_buf_size);
        if (!s->video_buf) {
            mpegps_free(s);
            return NULL;
        }
        plm_buffer_set_load_callback(s->video_buf, mpegps_video_load_cb, s);
        s->decoder = plm_video_create_with_buffer(s->video_buf, 1);
    } else {
        s->decoder = plm_video_create_with_buffer(file_buf, 1);
    }

    if (!s->decoder) {
        mpegps_free(s);
        return NULL;
    }

    plm_video_set_buffered_pics(s->decoder, s->buffered_pics);

    if (!plm_video_has_header(s->decoder)) {
        mpegps_free(s);
        return NULL;
    }

    s->video.info.width = plm_video_get_width(s->decoder);
    s->video.info.height = plm_video_get_height(s->decoder);
    s->video.info.framerate = plm_video_get_framerate(s->decoder);
    s->video.info.aspect_ratio = (float)plm_video_get_aspect_ratio(s->decoder);
    s->video.info.colorspace = YUV_BT601_TV;

    return (video_t *)&s->video;
}

static void mpegps_close(video_t *v) {
    mpegps_free((mpegps_t *)v);
}

static int mpegps_poll(video_t *v) {
    mpegps_t *s = (mpegps_t *)v;
    if (s->buffered_pics <= 0) return 0;
    return plm_video_poll(s->decoder) ? 1 : 0;
}

static bool mpegps_next_frame(video_t *v) {
    mpegps_t *s = (mpegps_t *)v;
    mpegps_release_frame(s);
    s->frame = plm_video_decode(s->decoder);
    return s->frame != NULL;
}

static yuv_frame_t mpegps_get_frame(video_t *v) {
    mpegps_t *s = (mpegps_t *)v;
    plm_frame_t *frame = s->frame;
    surface_t yp = surface_make_linear(frame->y.data, FMT_I8,
        frame->width, frame->height);
    surface_t cbp = surface_make_linear(frame->cb.data, FMT_I8,
        frame->width / 2, frame->height / 2);
    surface_t crp = surface_make_linear(frame->cr.data, FMT_I8,
        frame->width / 2, frame->height / 2);
    return (yuv_frame_t){ .y = yp, .u = cbp, .v = crp };
}

static void mpegps_rewind(video_t *v) {
    mpegps_t *s = (mpegps_t *)v;
    mpegps_release_frame(s);
    plm_video_rewind(s->decoder);
    if (s->demux) {
        plm_demux_rewind(s->demux);
    }
    s->video_eof = false;
}

static int mpegps_seek(video_t *v, int frame_idx) {
    mpegps_t *s = (mpegps_t *)v;
    if (!s->demux) return -1;

    double fps = s->video.info.framerate;
    if (fps <= 0.0 || frame_idx < 0) return -1;

    double start_time = plm_demux_get_start_time(s->demux,
        PLM_DEMUX_PACKET_VIDEO_1);
    if (start_time == PLM_PACKET_INVALID_TS) return -1;

    double target_time = (double)frame_idx / fps;
    plm_packet_t *packet = plm_demux_seek(s->demux, target_time,
        PLM_DEMUX_PACKET_VIDEO_1, 1);
    if (!packet) return -1;

    mpegps_release_frame(s);
    plm_video_rewind(s->decoder);
    s->video_eof = false;

    double rel_time = packet->pts - start_time;
    if (rel_time < 0.0) rel_time = 0.0;
    plm_video_set_time(s->decoder, rel_time);
    plm_buffer_write(s->video_buf, packet->data, packet->length);

    int actual = (int)(rel_time * fps + 0.5);
    return actual < 0 ? 0 : actual;
}

bool mpegps_is_extension(const char *ext) {
    if (!ext) return false;
    for (size_t i = 0; mpegps_extensions[i] != NULL; i++) {
        if (strcmp(ext, mpegps_extensions[i]) == 0) return true;
    }
    return false;
}

void mpegps_register_codecs(void) {
    if (mpegps_registered) return;
    for (size_t i = 0; i < MPEGPS_EXTENSION_COUNT; i++) {
        memset(&mpegps_codecs[i], 0, sizeof(mpegps_codecs[i]));
        mpegps_codecs[i].extension = mpegps_extensions[i];
        mpegps_codecs[i].open = mpegps_open;
        mpegps_codecs[i].close = mpegps_close;
        mpegps_codecs[i].poll = mpegps_poll;
        mpegps_codecs[i].next_frame = mpegps_next_frame;
        mpegps_codecs[i].get_frame = mpegps_get_frame;
        mpegps_codecs[i].rewind = mpegps_rewind;
        mpegps_codecs[i].seek = mpegps_seek;
        video_register_codec((video_codec_t *)&mpegps_codecs[i]);
    }
    mpegps_registered = true;
}
