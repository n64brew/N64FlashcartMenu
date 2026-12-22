/**
 * @file audio_player.c
 * @brief 支持 MP3 和 FLAC 的音频播放器
 * @ingroup ui_components
 *
 * 格式由文件扩展名检测。MP3 使用 minimp3，
 * FLAC 使用 dr_flac。
 */

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <libdragon.h>

#include "audio_player.h"
#include "id3_parser.h"
#include "sound.h"
#include "utils/fs.h"
#include "utils/utils.h"

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#include <minimp3/minimp3_ex.h>
#include <minimp3/minimp3.h>

#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO  /* 我们使用自己的文件 I/O 回调 */
#include <dr_libs/dr_flac.h>

#define SEEK_PREDECODE_FRAMES   (5)
#define FLAC_READ_FRAMES       (1152)  /* 每次 wave_read 迭代的采样数 */
#define MP3_BUFFER_SIZE_4MB     (64 * 1024)
#define MP3_BUFFER_SIZE_8MB     (256 * 1024)
#define FLAC_IO_BUFFER_SIZE_4MB (32 * 1024)
#define FLAC_IO_BUFFER_SIZE_8MB (128 * 1024)


typedef enum {
    AUDIO_FORMAT_MP3,
    AUDIO_FORMAT_FLAC,
} audio_format_t;

/** dr_flac I/O 回调的包装器。 */
typedef struct {
    FILE *f;
    id3_metadata_t *meta;
    int flags;  /* ID3_FLAG_* 控制封面图提取 */
} flac_io_t;

/** @brief 单曲目的文件与解码器状态。 */
typedef struct {
    bool loaded;
    audio_format_t format;

    /* 公共状态 */
    FILE *f;
    size_t file_size;
    volatile long file_pos;  /* 在 wave_read 中更新，由主线程读取 */
    int channels;
    int samplerate;
    int seek_predecode_frames;
    float duration;
    float bitrate;
    id3_metadata_t metadata;

    /* MP3 专用 */
    size_t data_start;
    uint8_t *buffer;
    size_t buffer_size;
    uint8_t *buffer_ptr;
    size_t buffer_left;
    mp3dec_t dec;
    mp3dec_frame_info_t info;

    /* FLAC 专用 */
    flac_io_t *flac_io;  /* 堆分配的；drflac 内部保存此指针 */
    drflac *flac;
    drflac_uint64 total_pcm_frames;
    volatile drflac_uint64 current_pcm_frame;
    int downsample;    /* 1 = 原始，2 = 减半，4 = 四分之一，以此类推 */
    int native_rate;   /* 降采样前的原始采样率 */
    char *filebuf;     /* FLAC 的 stdio 缓冲区，可减少 SD 卡往返次数 */
} audio_track_t;

/** @brief 播放器状态。 */
typedef struct {
    audio_track_t current;
    waveform_t wave;
    /* 复用解码缓冲区，避免每次 wave_read 都在栈上构造并初始化大数组。 */
    int16_t pcm_buf[MINIMP3_MAX_SAMPLES_PER_FRAME];
} mp3player_t;

static mp3player_t *p = NULL;


/* --- dr_flac I/O 与元数据回调 --- */

static size_t drflac_read_cb (void *userdata, void *buf, size_t bytes) {
    flac_io_t *io = (flac_io_t *)userdata;
    return fread(buf, 1, bytes, io->f);
}

static drflac_bool32 drflac_seek_cb (void *userdata, int offset, drflac_seek_origin origin) {
    flac_io_t *io = (flac_io_t *)userdata;
    int whence;
    switch (origin) {
        case DRFLAC_SEEK_SET: whence = SEEK_SET; break;
        case DRFLAC_SEEK_END: whence = SEEK_END; break;
        default:              whence = SEEK_CUR; break;
    }
    return fseek(io->f, offset, whence) == 0;
}

static drflac_bool32 drflac_tell_cb (void *userdata, drflac_int64 *pCursor) {
    flac_io_t *io = (flac_io_t *)userdata;
    long pos = ftell(io->f);
    if (pos < 0) return DRFLAC_FALSE;
    *pCursor = (drflac_int64)pos;
    return DRFLAC_TRUE;
}


/* --- FLAC Vorbis 注释元数据解析 --- */

static void flac_parse_vorbis_comment (const char *comment, id3_metadata_t *meta) {
    if (strncasecmp(comment, "TITLE=", 6) == 0) {
        strncpy(meta->title, comment + 6, ID3_FIELD_MAX - 1);
        meta->title[ID3_FIELD_MAX - 1] = '\0';
    } else if (strncasecmp(comment, "ARTIST=", 7) == 0) {
        strncpy(meta->artist, comment + 7, ID3_FIELD_MAX - 1);
        meta->artist[ID3_FIELD_MAX - 1] = '\0';
    } else if (strncasecmp(comment, "ALBUM=", 6) == 0) {
        strncpy(meta->album, comment + 6, ID3_FIELD_MAX - 1);
        meta->album[ID3_FIELD_MAX - 1] = '\0';
    } else if (strncasecmp(comment, "DATE=", 5) == 0) {
        strncpy(meta->year, comment + 5, sizeof(meta->year) - 1);
        meta->year[4] = '\0';  /* 仅年份部分 */
    } else if (strncasecmp(comment, "TRACKNUMBER=", 12) == 0) {
        meta->track_number = atoi(comment + 12);
    }
}

static void flac_metadata_callback (void *userdata, drflac_metadata *metadata) {
    flac_io_t *io = (flac_io_t *)userdata;
    id3_metadata_t *meta = io->meta;

    if (metadata->type == DRFLAC_METADATA_BLOCK_TYPE_VORBIS_COMMENT) {
        drflac_vorbis_comment_iterator iter;
        drflac_init_vorbis_comment_iterator(&iter,
            metadata->data.vorbis_comment.commentCount,
            metadata->data.vorbis_comment.pComments);

        drflac_uint32 len;
        const char *comment;
        while ((comment = drflac_next_vorbis_comment(&iter, &len)) != NULL) {
            /* 复制到以空字符结尾的缓冲区，因为注释可能未终止 */
            char buf[ID3_FIELD_MAX + 32];
            size_t copy_len = (len < sizeof(buf) - 1) ? len : sizeof(buf) - 1;
            memcpy(buf, comment, copy_len);
            buf[copy_len] = '\0';
            flac_parse_vorbis_comment(buf, meta);
        }
        meta->has_metadata = (meta->title[0] || meta->artist[0] || meta->album[0]);
    }

    /* 提取嵌入的封面图（PICTURE 块，类型 3 = 正面封面） */
    if (metadata->type == DRFLAC_METADATA_BLOCK_TYPE_PICTURE &&
        (io->flags & ID3_FLAG_EXTRACT_ART) && !meta->has_cover_art) {
        drflac_uint32 pic_type = metadata->data.picture.type;
        drflac_uint32 pic_size = metadata->data.picture.pictureDataSize;
        const void  *pic_data = metadata->data.picture.pPictureData;

        /* 接受正面封面（3），或未找到正面封面时接受任意类型 */
        if (pic_data && pic_size > 0 &&
            (pic_type == DRFLAC_PICTURE_TYPE_COVER_FRONT || pic_type == DRFLAC_PICTURE_TYPE_OTHER)) {

            bool is_png = metadata->data.picture.mime &&
                          strstr(metadata->data.picture.mime, "png");

            /* 仅在空闲内存足够时分配（保留 20% 余量） */
            heap_stats_t heap;
            sys_get_heap_stats(&heap);
            size_t free_mem = (size_t)(heap.total - heap.used);
            if (pic_size > (size_t)(free_mem * 0.8f)) return;

            uint8_t *buf = malloc(pic_size);
            if (!buf) return;
            memcpy(buf, pic_data, pic_size);

            meta->has_cover_art = true;
            meta->cover_art_is_png = is_png;
            meta->cover_art_size = pic_size;
            meta->cover_art_data = buf;
        }
    }
}


/* --- MP3 曲目辅助函数 --- */

static void mp3_reset_decoder (audio_track_t *t) {
    mp3dec_init(&t->dec);
    t->seek_predecode_frames = 0;
    t->buffer_ptr = t->buffer;
    t->buffer_left = 0;
}

static void mp3_fill_buffer (audio_track_t *t) {
    if (feof(t->f)) return;
    if (t->buffer_left >= ALIGN(MAX_FREE_FORMAT_FRAME_SIZE, FS_SECTOR_SIZE)) return;

    if ((t->buffer_ptr != t->buffer) && (t->buffer_left > 0)) {
        memmove(t->buffer, t->buffer_ptr, t->buffer_left);
    }
    t->buffer_ptr = t->buffer;

    t->buffer_left += fread(t->buffer + t->buffer_left, 1, t->buffer_size - t->buffer_left, t->f);
}

static void mp3_calculate_duration (audio_track_t *t, int samples) {
    uint32_t frames;
    int delay, padding;

    long data_size = (t->file_size - t->data_start);
    if (mp3dec_check_vbrtag((const uint8_t *)(t->buffer_ptr), t->info.frame_bytes, &frames, &delay, &padding) > 0) {
        if (t->info.hz > 0 && frames > 0 && samples > 0) {
            t->duration = (frames * samples) / (float)(t->info.hz);
            t->bitrate = (data_size * 8) / t->duration;
        }
    } else {
        t->bitrate = t->info.bitrate_kbps * 1000;
        if (t->bitrate > 0) {
            t->duration = data_size / (t->bitrate / 8);
        }
    }
}


/* --- 曲目加载/卸载 --- */

static audio_format_t detect_format (const char *path) {
    const char *ext = strrchr(path, '.');
    if (ext) {
        ext++;
        if (strcasecmp(ext, "flac") == 0) return AUDIO_FORMAT_FLAC;
    }
    return AUDIO_FORMAT_MP3;
}

static void track_unload (audio_track_t *t) {
    if (t->loaded) {
        t->loaded = false;
        if (t->format == AUDIO_FORMAT_FLAC) {
            if (t->flac) {
                drflac_close(t->flac);
                t->flac = NULL;
            }
            free(t->flac_io);
            t->flac_io = NULL;
            /* 启用 DR_FLAC_NO_STDIO 时，drflac_close 只释放其上下文。
             * 我们在下方自行关闭 FILE 句柄。 */
        }
        if (t->f) {
            fclose(t->f);
            t->f = NULL;
        }
    }
    free(t->buffer);
    t->buffer = NULL;
    t->buffer_size = 0;
    free(t->filebuf);
    t->filebuf = NULL;
    free(t->metadata.cover_art_data);
    t->metadata.cover_art_data = NULL;
}

static audioplayer_err_t track_load_mp3 (audio_track_t *t, int id3_flags) {
    id3_parse(t->f, t->file_size, &t->metadata, id3_flags);

    mp3_reset_decoder(t);

    while (!(feof(t->f) && t->buffer_left == 0)) {
        mp3_fill_buffer(t);

        if (ferror(t->f)) {
            fclose(t->f);
            t->f = NULL;
            return AUDIOPLAYER_ERR_IO;
        }

        size_t id3v2_skip = mp3dec_skip_id3v2((const uint8_t *)(t->buffer_ptr), t->buffer_left);
        if (id3v2_skip > 0) {
            if (fseek(t->f, (-t->buffer_left) + id3v2_skip, SEEK_CUR)) {
                fclose(t->f);
                t->f = NULL;
                return AUDIOPLAYER_ERR_IO;
            }
            mp3_reset_decoder(t);
            continue;
        }

        int samples = mp3dec_decode_frame(&t->dec, t->buffer_ptr, t->buffer_left, NULL, &t->info);
        if (samples > 0) {
            t->loaded = true;
            t->file_pos = ftell(t->f);
            t->data_start = t->file_pos - t->buffer_left + t->info.frame_offset;

            t->buffer_ptr += t->info.frame_offset;
            t->buffer_left -= t->info.frame_offset;

            t->channels = t->info.channels;
            t->samplerate = t->info.hz;
            mp3_calculate_duration(t, samples);

            return AUDIOPLAYER_OK;
        }

        t->buffer_ptr += t->info.frame_bytes;
        t->buffer_left -= t->info.frame_bytes;
    }

    fclose(t->f);
    t->f = NULL;
    return AUDIOPLAYER_ERR_INVALID_FILE;
}

static audioplayer_err_t track_load_flac (audio_track_t *t, int id3_flags) {
    fseek(t->f, 0, SEEK_SET);

    /* 校验 FLAC 魔数字节 */
    uint8_t magic[4];
    if (fread(magic, 1, 4, t->f) != 4 || memcmp(magic, "fLaC", 4) != 0) {
        fclose(t->f);
        t->f = NULL;
        return AUDIOPLAYER_ERR_INVALID_FILE;
    }
    fseek(t->f, 0, SEEK_SET);

    /* 堆分配 I/O 包装器，因为 drflac 内部
     * 保存此指针。 */
    t->flac_io = malloc(sizeof(flac_io_t));
    if (!t->flac_io) {
        fclose(t->f);
        t->f = NULL;
        return AUDIOPLAYER_ERR_OUT_OF_MEM;
    }
    t->flac_io->f = t->f;
    t->flac_io->meta = &t->metadata;
    t->flac_io->flags = id3_flags;

    t->flac = drflac_open_with_metadata(drflac_read_cb, drflac_seek_cb,
                                         drflac_tell_cb, flac_metadata_callback,
                                         t->flac_io, NULL);
    if (!t->flac) {
        free(t->flac_io);
        t->flac_io = NULL;
        fclose(t->f);
        t->f = NULL;
        return AUDIOPLAYER_ERR_INVALID_FILE;
    }

    /* 拒绝不支持的声道数 */
    if (t->flac->channels > 2) {
        drflac_close(t->flac);
        t->flac = NULL;
        free(t->flac_io);
        t->flac_io = NULL;
        fclose(t->f);
        t->f = NULL;
        return AUDIOPLAYER_ERR_INVALID_FILE;
    }

    /* 降采样至最高 48kHz。更高的采样率要求每次混音器回调
     * 解码更多采样，CPU 无法可靠地及时生成。 */
    t->native_rate = t->flac->sampleRate;
    t->downsample = 1;
    while (t->native_rate / t->downsample > 48000 && t->downsample < 8) {
        t->downsample *= 2;
    }

    t->loaded = true;
    t->channels = t->flac->channels;
    t->samplerate = t->native_rate / t->downsample;
    t->total_pcm_frames = t->flac->totalPCMFrameCount;
    t->current_pcm_frame = 0;

    if (t->native_rate > 0 && t->total_pcm_frames > 0) {
        t->duration = (float)t->total_pcm_frames / (float)t->native_rate;
        t->bitrate = (t->file_size * 8.0f) / t->duration;
    }

    t->metadata.has_metadata = (t->metadata.title[0] || t->metadata.artist[0] || t->metadata.album[0]);

    return AUDIOPLAYER_OK;
}

static audioplayer_err_t track_load (audio_track_t *t, char *path, int id3_flags) {
    track_unload(t);

    memset(t, 0, sizeof(*t));
    t->format = detect_format(path);

    if ((t->f = fopen(path, "rb")) == NULL) {
        return AUDIOPLAYER_ERR_IO;
    }

    /* FLAC 受益于缓冲 I/O，因为 dr_flac 在扫描寻址表时会进行
     * 多次小读取。MP3 自行管理读取缓冲区。
     * 8MB 扩展内存主机使用更大的缓冲区，减少 SD 卡往返次数。 */
    const bool expanded = is_memory_expanded();
    if (t->format == AUDIO_FORMAT_FLAC) {
        size_t flac_buf_size = expanded
            ? FLAC_IO_BUFFER_SIZE_8MB : FLAC_IO_BUFFER_SIZE_4MB;
        t->filebuf = malloc(flac_buf_size);
        if (t->filebuf) {
            setvbuf(t->f, t->filebuf, _IOFBF, flac_buf_size);
        }
    } else {
        t->buffer_size = expanded
            ? MP3_BUFFER_SIZE_8MB : MP3_BUFFER_SIZE_4MB;
        t->buffer = malloc(t->buffer_size);
        if (!t->buffer) {
            fclose(t->f);
            t->f = NULL;
            return AUDIOPLAYER_ERR_OUT_OF_MEM;
        }
        setbuf(t->f, NULL);
    }

    struct stat st;
    if (fstat(fileno(t->f), &st)) {
        fclose(t->f);
        t->f = NULL;
        return AUDIOPLAYER_ERR_IO;
    }
    t->file_size = st.st_size;

    if (t->format == AUDIO_FORMAT_FLAC) {
        return track_load_flac(t, id3_flags);
    } else {
        return track_load_mp3(t, id3_flags);
    }
}

static bool track_is_finished (audio_track_t *t) {
    if (!t->loaded) return false;
    if (t->format == AUDIO_FORMAT_FLAC) {
        return t->total_pcm_frames > 0
            && t->current_pcm_frame >= t->total_pcm_frames;
    }
    return feof(t->f) && (t->buffer_left == 0);
}


/* 用静音填充采样缓冲区（在曲目卸载或播完时使用） */
static void write_silence (samplebuffer_t *sbuf, int wlen, int channels) {
    short *out = (short *)(samplebuffer_append(sbuf, wlen));
    memset(out, 0, wlen * sizeof(short) * channels);
}

/* --- 波形读取回调 --- */

/* 先解码到缓存的栈缓冲区，再用 memcpy 复制到非缓存的
 * 采样缓冲区。在 VR4300 上直接写入非缓存 RDRAM 会明显更慢，
 * 因为每次存储都会绕过数据缓存。 */
static void mp3player_wave_read (void *ctx, samplebuffer_t *sbuf, int wpos, int wlen, bool seeking) {
    audio_track_t *t = &p->current;

    if (!t->loaded) {
        write_silence(sbuf, wlen, p->wave.channels);
        return;
    }

    if (t->format == AUDIO_FORMAT_FLAC) {
        if (!t->flac) {
            write_silence(sbuf, wlen, p->wave.channels);
            return;
        }

        /* 复用播放器的解码缓冲区。降采样时，我们减少输出的
         * 帧数，使原始读取（输出 * 降采样倍数）能放入缓冲区。 */
        int16_t *pcm_buf = p->pcm_buf;  /* 最多 2 个声道 */
        int max_output = FLAC_READ_FRAMES / t->downsample;
        if (max_output < 1) max_output = 1;

        while (wlen > 0) {
            int to_read = (wlen < max_output) ? wlen : max_output;
            int raw_read = to_read * t->downsample;
            drflac_uint64 frames_read = drflac_read_pcm_frames_s16(t->flac, raw_read, pcm_buf);

            if (frames_read > 0) {
                int out_frames = frames_read / t->downsample;
                if (out_frames < 1) {
                    /* 没有足够的帧可产生输出，跳过 */
                    t->current_pcm_frame += frames_read;
                    continue;
                }
                short *out = (short *)(samplebuffer_append(sbuf, out_frames));

                if (t->downsample == 1) {
                    memcpy(out, pcm_buf, out_frames * t->channels * sizeof(int16_t));
                } else {
                    /* 抽取：每第 N 帧取一帧。使用指针步进
                     * 而非逐采样乘法，以减少 ALU 运算。 */
                    int stride = t->downsample * t->channels;
                    int16_t *src = pcm_buf;
                    if (t->channels == 2) {
                        for (int i = 0; i < out_frames; i++) {
                            out[0] = src[0];
                            out[1] = src[1];
                            out += 2;
                            src += stride;
                        }
                    } else {
                        for (int i = 0; i < out_frames; i++) {
                            *out++ = *src;
                            src += stride;
                        }
                    }
                }

                t->current_pcm_frame += frames_read;
                wlen -= out_frames;
            } else {
                /* FLAC 曲目已播完——用静音填充剩余部分。 */
                write_silence(sbuf, wlen, t->channels);
                wlen = 0;
            }
        }
        return;
    }

    /* MP3 解码路径 */
    if (!t->f) {
        write_silence(sbuf, wlen, p->wave.channels);
        return;
    }

    int16_t *pcm_buf = p->pcm_buf;

    while (wlen > 0) {
        mp3_fill_buffer(t);
        t->file_pos = ftell(t->f);

        int samples = mp3dec_decode_frame(&t->dec, t->buffer_ptr, t->buffer_left, pcm_buf, &t->info);

        if (samples > 0) {
            int pcm_bytes = samples * t->info.channels * sizeof(int16_t);
            short *out = (short *)(samplebuffer_append(sbuf, samples));
            memcpy(out, pcm_buf, pcm_bytes);

            if (t->seek_predecode_frames > 0) {
                t->seek_predecode_frames -= 1;
                memset(out, 0, pcm_bytes);
            }

            wlen -= samples;
        }

        t->buffer_ptr += t->info.frame_bytes;
        t->buffer_left -= t->info.frame_bytes;

        if (t->info.frame_bytes == 0) {
            /* MP3 曲目已播完——用静音填充剩余部分。 */
            short *out = (short *)(samplebuffer_append(sbuf, wlen));
            memset(out, 0, wlen * sizeof(short) * t->channels);
            wlen = 0;
        }
    }
}


/* --- 公共 API --- */

void audioplayer_mixer_init (void) {
    mixer_ch_set_limits(SOUND_MP3_PLAYER_CHANNEL, 16, 48000, 0);
}

audioplayer_err_t audioplayer_init (void) {
    p = calloc(1, sizeof(mp3player_t));
    if (p == NULL) return AUDIOPLAYER_ERR_OUT_OF_MEM;

    p->wave = (waveform_t) {
        .name = "mp3player",
        .bits = 16,
        .channels = 2,
        .frequency = 44100,
        .len = WAVEFORM_MAX_LEN - 1,
        .loop_len = WAVEFORM_MAX_LEN - 1,
        .append_units = MINIMP3_MAX_SAMPLES_PER_FRAME / 2,
        .read = mp3player_wave_read,
        .ctx = p,
    };

    return AUDIOPLAYER_OK;
}

void audioplayer_deinit (void) {
    if (!p) return;
    audioplayer_unload();
    free(p);
    p = NULL;
}

audioplayer_err_t audioplayer_load_ex (char *path, bool extract_cover_art) {
    if (!p) return AUDIOPLAYER_ERR_OUT_OF_MEM;
    if (p->current.loaded) {
        audioplayer_stop();
        track_unload(&p->current);
    }

    audioplayer_err_t err = track_load(&p->current, path,
                                       extract_cover_art ? ID3_FLAG_EXTRACT_ART : 0);
    if (err != AUDIOPLAYER_OK) return err;

    p->wave.channels = p->current.channels;
    p->wave.frequency = p->current.samplerate;

    return AUDIOPLAYER_OK;
}

audioplayer_err_t audioplayer_load (char *path) {
    return audioplayer_load_ex(path, true);
}

void audioplayer_unload (void) {
    if (!p) return;
    audioplayer_stop();
    track_unload(&p->current);
}

audioplayer_err_t audioplayer_process (void) {
    if (!p || !p->current.loaded) return AUDIOPLAYER_OK;

    if (p->current.format == AUDIO_FORMAT_MP3 && p->current.f && ferror(p->current.f)) {
        audioplayer_unload();
        return AUDIOPLAYER_ERR_IO;
    }

    if (audioplayer_is_finished()) {
        audioplayer_stop();
    }

    return AUDIOPLAYER_OK;
}

bool audioplayer_is_playing (void) {
    return mixer_ch_playing(SOUND_MP3_PLAYER_CHANNEL);
}

bool audioplayer_is_finished (void) {
    if (!p || !p->current.loaded) return false;
    return track_is_finished(&p->current);
}

audioplayer_err_t audioplayer_play (void) {
    if (!p) return AUDIOPLAYER_ERR_OUT_OF_MEM;
    if (!p->current.loaded) return AUDIOPLAYER_ERR_NO_FILE;

    if (!audioplayer_is_playing()) {
        if (track_is_finished(&p->current)) {
            /* 从头开始重新播放 */
            if (p->current.format == AUDIO_FORMAT_FLAC) {
                drflac_seek_to_pcm_frame(p->current.flac, 0);
                p->current.current_pcm_frame = 0;
            } else {
                if (fseek(p->current.f, p->current.data_start, SEEK_SET)) {
                    return AUDIOPLAYER_ERR_IO;
                }
                mp3_reset_decoder(&p->current);
            }
        }
        mixer_ch_play(SOUND_MP3_PLAYER_CHANNEL, &p->wave);
    }
    return AUDIOPLAYER_OK;
}

void audioplayer_stop (void) {
    if (audioplayer_is_playing()) {
        mixer_ch_stop(SOUND_MP3_PLAYER_CHANNEL);
    }
}

audioplayer_err_t audioplayer_toggle (void) {
    if (!p) return AUDIOPLAYER_ERR_OUT_OF_MEM;
    if (audioplayer_is_playing()) {
        audioplayer_stop();
    } else {
        return audioplayer_play();
    }
    return AUDIOPLAYER_OK;
}

void audioplayer_mute (bool mute) {
    float volume = mute ? 0.0f : 1.0f;
    mixer_ch_set_vol(SOUND_MP3_PLAYER_CHANNEL, volume, volume);
}

audioplayer_err_t audioplayer_seek (int seconds) {
    if (!p) return AUDIOPLAYER_ERR_OUT_OF_MEM;
    if (!p->current.loaded) return AUDIOPLAYER_ERR_NO_FILE;

    if (p->current.format == AUDIO_FORMAT_FLAC) {
        /* 在 FLAC 寻址期间停止混音器，防止 wave_read 与 seek
         * 同时访问 SD 卡（单总线，I/O 冲突）。 */
        bool was_playing = audioplayer_is_playing();
        if (was_playing) mixer_ch_stop(SOUND_MP3_PLAYER_CHANNEL);

        drflac_int64 frame_offset = (drflac_int64)seconds * p->current.native_rate;
        drflac_int64 target = (drflac_int64)p->current.current_pcm_frame + frame_offset;
        if (target < 0) target = 0;
        if (target > (drflac_int64)p->current.total_pcm_frames) {
            target = p->current.total_pcm_frames;
        }
        if (!drflac_seek_to_pcm_frame(p->current.flac, (drflac_uint64)target)) {
            if (was_playing) mixer_ch_play(SOUND_MP3_PLAYER_CHANNEL, &p->wave);
            return AUDIOPLAYER_ERR_IO;
        }
        p->current.current_pcm_frame = (drflac_uint64)target;
        if (was_playing) mixer_ch_play(SOUND_MP3_PLAYER_CHANNEL, &p->wave);
        return AUDIOPLAYER_OK;
    }

    /* MP3 寻址——停止混音器，防止在我们修改文件句柄和
     * 缓冲区状态时 wave_read 使用它们。 */
    bool was_playing = audioplayer_is_playing();
    if (was_playing) mixer_ch_stop(SOUND_MP3_PLAYER_CHANNEL);

    long bytes_to_move = (long)((p->current.bitrate * seconds) / 8);
    if (bytes_to_move == 0) {
        if (was_playing) mixer_ch_play(SOUND_MP3_PLAYER_CHANNEL, &p->wave);
        return AUDIOPLAYER_OK;
    }

    long position = (ftell(p->current.f) - p->current.buffer_left + bytes_to_move);
    if (position < (long)(p->current.data_start)) {
        position = p->current.data_start;
    }
    if (position > (long)(p->current.file_size)) {
        position = p->current.file_size;
    }

    if (fseek(p->current.f, position, SEEK_SET)) {
        if (was_playing) mixer_ch_play(SOUND_MP3_PLAYER_CHANNEL, &p->wave);
        return AUDIOPLAYER_ERR_IO;
    }

    mp3_reset_decoder(&p->current);
    mp3_fill_buffer(&p->current);
    p->current.file_pos = ftell(p->current.f);

    if (ferror(p->current.f)) {
        if (was_playing) mixer_ch_play(SOUND_MP3_PLAYER_CHANNEL, &p->wave);
        return AUDIOPLAYER_ERR_IO;
    }

    p->current.seek_predecode_frames = (position == p->current.data_start) ? 0 : SEEK_PREDECODE_FRAMES;

    if (was_playing) mixer_ch_play(SOUND_MP3_PLAYER_CHANNEL, &p->wave);
    return AUDIOPLAYER_OK;
}

float audioplayer_get_duration (void) {
    if (!p || !p->current.loaded) return 0.0f;
    return p->current.duration;
}

float audioplayer_get_bitrate (void) {
    if (!p || !p->current.loaded) return 0.0f;
    return p->current.bitrate;
}

int audioplayer_get_samplerate (void) {
    if (!p || !p->current.loaded) return 0;
    return p->current.samplerate;
}

int audioplayer_get_native_samplerate (void) {
    if (!p || !p->current.loaded) return 0;
    if (p->current.format == AUDIO_FORMAT_FLAC && p->current.native_rate > 0) {
        return p->current.native_rate;
    }
    return p->current.samplerate;
}

float audioplayer_get_progress (void) {
    if (!p || !p->current.loaded) return 0.0f;

    float progress;

    if (p->current.format == AUDIO_FORMAT_FLAC) {
        if (p->current.total_pcm_frames == 0) return 0.0f;
        progress = (float)p->current.current_pcm_frame / (float)p->current.total_pcm_frames;
    } else {
        long data_size = p->current.file_size - p->current.data_start;
        if (data_size <= 0) return 0.0f;
        long data_consumed = p->current.file_pos - p->current.buffer_left;
        long data_position = (data_consumed > p->current.data_start) ? (data_consumed - p->current.data_start) : 0;
        progress = data_position / (float)(data_size);
    }

    if (progress < 0.0f) progress = 0.0f;
    if (progress > 1.0f) progress = 1.0f;
    return progress;
}

const id3_metadata_t *audioplayer_get_metadata (void) {
    static const id3_metadata_t empty = {0};
    if (!p || !p->current.loaded) return &empty;
    return &p->current.metadata;
}

uint8_t *audioplayer_take_cover_art (size_t *size_out) {
    if (!p || !p->current.loaded || !p->current.metadata.cover_art_data) {
        if (size_out) *size_out = 0;
        return NULL;
    }
    uint8_t *buf = p->current.metadata.cover_art_data;
    if (size_out) *size_out = p->current.metadata.cover_art_size;
    p->current.metadata.cover_art_data = NULL;
    return buf;
}
