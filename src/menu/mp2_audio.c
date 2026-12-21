/**
 * @file mp2_audio.c
 * @brief 从 MPEG-PS(.mpg) 中解复用并播放内嵌 MPEG-1 Layer II (MP2) 音轨
 *
 * 复用 libdragon 内置 pl_mpeg 的 demuxer/audio decoder 符号（已链接在
 * libdragon.a 中），但使用较小的流缓冲，避免 4MB 主机内存紧张。
 */

#include <libdragon.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mp2_audio.h"

/* ---- libdragon 内置 pl_mpeg 的低层 API 声明（仅声明，实现位于 libdragon.a） ---- */
typedef struct plm_buffer_t plm_buffer_t;
typedef struct plm_demux_t plm_demux_t;
typedef struct plm_audio_t plm_audio_t;
typedef void (*plm_buffer_load_callback)(plm_buffer_t *self, void *user);

typedef struct {
    int type;
    double pts;
    size_t length;
    uint8_t *data;
} plm_packet_t;

#define PLM_AUDIO_SAMPLES_PER_FRAME 1152

typedef struct {
    double time;
    unsigned int count;
    float interleaved[PLM_AUDIO_SAMPLES_PER_FRAME * 2];
} plm_samples_t;

plm_buffer_t *plm_buffer_create_with_capacity(size_t capacity);
void plm_buffer_destroy(plm_buffer_t *self);
size_t plm_buffer_write(plm_buffer_t *self, uint8_t *bytes, size_t length);
void plm_buffer_signal_end(plm_buffer_t *self);
void plm_buffer_set_load_callback(plm_buffer_t *self,
    plm_buffer_load_callback fp, void *user);
void plm_buffer_rewind(plm_buffer_t *self);

plm_demux_t *plm_demux_create(plm_buffer_t *buffer, int destroy_when_done);
void plm_demux_destroy(plm_demux_t *self);
int plm_demux_has_headers(plm_demux_t *self);
int plm_demux_get_num_audio_streams(plm_demux_t *self);
int plm_demux_has_ended(plm_demux_t *self);
void plm_demux_rewind(plm_demux_t *self);
plm_packet_t *plm_demux_decode(plm_demux_t *self);

plm_audio_t *plm_audio_create_with_buffer(plm_buffer_t *buffer, int destroy_when_done);
void plm_audio_destroy(plm_audio_t *self);
int plm_audio_get_samplerate(plm_audio_t *self);
plm_samples_t *plm_audio_decode(plm_audio_t *self);
void plm_audio_rewind(plm_audio_t *self);

#define MP2_FILE_BUFFER_SIZE_SMALL   (16 * 1024)
#define MP2_FILE_BUFFER_SIZE_LARGE   (32 * 1024)
#define MP2_AUDIO_BUFFER_SIZE_SMALL  (4 * 1024)
#define MP2_AUDIO_BUFFER_SIZE_LARGE  (8 * 1024)
#define MP2_AUDIO_PACKET_TYPE   0xC0 /* PES audio stream 0 */
#define MP2_IO_CHUNK_SIZE       (8192)

struct mp2_audio_s {
    FILE *file;
    bool file_eof;
    bool audio_eof;
    uint8_t io_buf[MP2_IO_CHUNK_SIZE];

    plm_demux_t *demux;
    plm_audio_t *audio_dec;

    waveform_t wave;
    int mixer_channel;
    bool started;

    int16_t pcm[PLM_AUDIO_SAMPLES_PER_FRAME * 2];
    int pcm_frames;
    int pcm_offset;
    uint32_t samplerate;
};

/* plm_buffer_signal_end() 在空缓冲上不能标记 EOF，追加一个填充字节确保结束标志生效 */
static void mp2_signal_end(plm_buffer_t *buf) {
    uint8_t marker = 0;
    plm_buffer_write(buf, &marker, 1);
    plm_buffer_signal_end(buf);
}

static void mp2_file_load_cb(plm_buffer_t *buf, void *user) {
    mp2_audio_t *audio = (mp2_audio_t *)user;
    if (audio->file_eof) {
        return;
    }

    size_t n = fread(audio->io_buf, 1, sizeof(audio->io_buf), audio->file);
    if (n > 0) {
        plm_buffer_write(buf, audio->io_buf, n);
    } else {
        audio->file_eof = true;
        mp2_signal_end(buf);
    }
}

static void mp2_audio_load_cb(plm_buffer_t *buf, void *user) {
    mp2_audio_t *audio = (mp2_audio_t *)user;

    if (audio->audio_eof) {
        return;
    }

    if (plm_demux_has_ended(audio->demux)) {
        mp2_signal_end(buf);
        audio->audio_eof = true;
        return;
    }

    plm_packet_t *packet;
    while ((packet = plm_demux_decode(audio->demux)) != NULL) {
        if (packet->type == MP2_AUDIO_PACKET_TYPE && packet->length > 0) {
            plm_buffer_write(buf, packet->data, packet->length);
            return;
        }
    }

    if (plm_demux_has_ended(audio->demux)) {
        mp2_signal_end(buf);
        audio->audio_eof = true;
    }
}

static void mp2_rewind(mp2_audio_t *audio) {
    if (audio->file) {
        fseek(audio->file, 0, SEEK_SET);
    }
    audio->file_eof = false;
    audio->audio_eof = false;
    if (audio->demux) {
        plm_demux_rewind(audio->demux);
    }
    if (audio->audio_dec) {
        plm_audio_rewind(audio->audio_dec);
    }
    audio->pcm_frames = 0;
    audio->pcm_offset = 0;
}

static bool mp2_decode_next_frame(mp2_audio_t *audio) {
    if (!audio->audio_dec) return false;

    for (int tries = 0; tries < 32; tries++) {
        plm_samples_t *samples = plm_audio_decode(audio->audio_dec);
        if (samples) {
            unsigned int count = samples->count;
            if (count > PLM_AUDIO_SAMPLES_PER_FRAME) {
                count = PLM_AUDIO_SAMPLES_PER_FRAME;
            }
            if (count == 0) continue;

            for (unsigned int i = 0; i < count * 2; i++) {
                float f = samples->interleaved[i];
                if (f > 1.0f) f = 1.0f;
                else if (f < -1.0f) f = -1.0f;
                audio->pcm[i] = (int16_t)(f * 32767.0f);
            }
            audio->pcm_frames = (int)count;
            audio->pcm_offset = 0;
            return true;
        }
        if (!audio->demux || plm_demux_has_ended(audio->demux)) {
            return false;
        }
    }
    return false;
}

static void mp2_wave_read(void *ctx, samplebuffer_t *sbuf,
    int wpos, int wlen, bool seeking) {
    mp2_audio_t *audio = (mp2_audio_t *)ctx;
    (void)wpos;

    if (seeking) {
        mp2_rewind(audio);
    }

    while (wlen > 0) {
        if (audio->pcm_offset >= audio->pcm_frames) {
            if (!mp2_decode_next_frame(audio)) {
                int16_t *out = (int16_t *)samplebuffer_append(sbuf, wlen);
                memset(out, 0, (size_t)wlen * 2 * sizeof(int16_t));
                return;
            }
        }

        int available = audio->pcm_frames - audio->pcm_offset;
        int take = (wlen < available) ? wlen : available;
        int16_t *out = (int16_t *)samplebuffer_append(sbuf, take);
        memcpy(out, &audio->pcm[audio->pcm_offset * 2],
            (size_t)take * 2 * sizeof(int16_t));
        audio->pcm_offset += take;
        wlen -= take;
    }
}

mp2_audio_t *mp2_audio_open(const char *path) {
    if (!path) return NULL;

    mp2_audio_t *audio = calloc(1, sizeof(*audio));
    if (!audio) return NULL;

    audio->file = fopen(path, "rb");
    if (!audio->file) {
        free(audio);
        return NULL;
    }

    /* 8MB 主机使用更大的流缓冲，减少 SD 卡读写次数 */
    const bool expanded = is_memory_expanded();
    size_t file_buffer_size = expanded
        ? MP2_FILE_BUFFER_SIZE_LARGE : MP2_FILE_BUFFER_SIZE_SMALL;
    size_t audio_buffer_size = expanded
        ? MP2_AUDIO_BUFFER_SIZE_LARGE : MP2_AUDIO_BUFFER_SIZE_SMALL;

    plm_buffer_t *file_buf = plm_buffer_create_with_capacity(file_buffer_size);
    if (!file_buf) goto fail;
    plm_buffer_set_load_callback(file_buf, mp2_file_load_cb, audio);
    audio->demux = plm_demux_create(file_buf, 1);
    if (!audio->demux) {
        plm_buffer_destroy(file_buf);
        goto fail;
    }

    if (!plm_demux_has_headers(audio->demux) ||
        plm_demux_get_num_audio_streams(audio->demux) <= 0) {
        goto fail;
    }

    plm_buffer_t *audio_buf = plm_buffer_create_with_capacity(audio_buffer_size);
    if (!audio_buf) goto fail;
    plm_buffer_set_load_callback(audio_buf, mp2_audio_load_cb, audio);
    audio->audio_dec = plm_audio_create_with_buffer(audio_buf, 1);
    if (!audio->audio_dec) {
        plm_buffer_destroy(audio_buf);
        goto fail;
    }

    int samplerate = plm_audio_get_samplerate(audio->audio_dec);
    if (samplerate <= 0) goto fail;
    audio->samplerate = (uint32_t)samplerate;

    audio->wave = (waveform_t){
        .name = "mp2",
        .bits = 16,
        .channels = 2,
        .frequency = (float)audio->samplerate,
        .len = WAVEFORM_UNKNOWN_LEN,
        .loop_len = 0,
        .append_units = PLM_AUDIO_SAMPLES_PER_FRAME,
        .read = mp2_wave_read,
        .ctx = audio,
    };

    return audio;

fail:
    if (audio->audio_dec) {
        plm_audio_destroy(audio->audio_dec);
    }
    if (audio->demux) {
        plm_demux_destroy(audio->demux);
    }
    if (audio->file) {
        fclose(audio->file);
    }
    free(audio);
    return NULL;
}

void mp2_audio_start(mp2_audio_t *audio, int channel) {
    if (!audio || audio->started) return;
    audio->mixer_channel = channel;
    audio->started = true;
    mixer_ch_play(channel, &audio->wave);
    mixer_ch_set_vol(channel, 1.0f, 1.0f);
}

void mp2_audio_stop(mp2_audio_t *audio) {
    if (!audio || !audio->started) return;
    audio->started = false;
    mixer_ch_stop(audio->mixer_channel);
}

void mp2_audio_close(mp2_audio_t *audio) {
    if (!audio) return;
    mp2_audio_stop(audio);
    if (audio->audio_dec) {
        plm_audio_destroy(audio->audio_dec);
    }
    if (audio->demux) {
        plm_demux_destroy(audio->demux);
    }
    if (audio->file) {
        fclose(audio->file);
    }
    free(audio);
}
