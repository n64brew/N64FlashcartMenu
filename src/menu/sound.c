/**
 * @file sound.c
 * @brief 声音组件实现
 * @ingroup ui_components
 */

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <dir.h>
#include <libdragon.h>
#include "audio_player.h"
#include "path.h"
#include "sound.h"
#include "utils/fs.h"

#define DEFAULT_FREQUENCY   (44100)
#define NUM_BUFFERS         (4)
#define NUM_CHANNELS        (16)
#define BGM_VOLUME          (0.35f)

static wav64_t sfx_cursor, sfx_error, sfx_enter, sfx_exit, sfx_setting;

static bool sound_initialized = false;
static bool sfx_enabled = false;
static bool sound_suspended = false;
static bool sound_rom_sources_valid = true;
static bgm_mode_t bgm_mode = BGM_MODE_OFF;
static bool sfx_opened = false;

static const char *bgm_extensions[] = { "mp3", "flac", NULL };
static char *bgm_storage_prefix = NULL;
static char *bgm_path = NULL;
static bool bgm_loaded = false;
static bool bgm_suspended = false;

/**
 * @brief 使用指定频率重新配置声音系统。
 * 
 * @param frequency 音频频率。
 */
static void sound_reconfigure (int frequency) {
    if ((frequency > 0) && (audio_get_frequency() != frequency)) {
        
        sound_deinit();

        audio_init(frequency, NUM_BUFFERS);
        mixer_init(NUM_CHANNELS);

        // 尝试初始化 wav64 压缩级别 1
        wav64_init_compression(1);
        // 初始化 ULC（级别 2），以便加载编码为 ULC .wav64 的视频音轨
        wav64_init_compression(2);

        // 确保音效通道能播放标准的 44.1 kHz 音效，即使全局混音器/采样率
        // 已为 MP3 重新配置为更低的值。
        mixer_ch_set_limits(SOUND_SFX_CHANNEL, 16, DEFAULT_FREQUENCY, 0);

        // 初始化 MP3/audioplayer 混音器
        audioplayer_mixer_init();
        sound_initialized = true;

        if (sfx_enabled) {
            sound_init_sfx();
        }
    }
}

/**
 * @brief 初始化默认声音系统。
 */
void sound_init_default (void) {
    sound_reconfigure(DEFAULT_FREQUENCY);
}

/**
 * @brief 初始化用于 MP3 播放的声音系统。
 */
void sound_init_audioplayer_playback (void) {
    mixer_ch_stop(SOUND_BGM_CHANNEL);
    sound_reconfigure(audioplayer_get_samplerate());
}

void sound_suspend_for_rom_load(void) {
    if (!sound_initialized || sound_suspended) return;
    sound_bgm_suspend();
    if (sfx_opened) {
        wav64_close(&sfx_cursor);
        wav64_close(&sfx_exit);
        wav64_close(&sfx_setting);
        wav64_close(&sfx_enter);
        wav64_close(&sfx_error);
        sfx_opened = false;
    }
    mixer_close();
    audio_close();
    sound_suspended = true;
}

void sound_invalidate_rom_sources(void) {
    sound_rom_sources_valid = false;
}

void sound_resume_after_rom_load(void) {
    if (!sound_suspended) return;

    audio_init(DEFAULT_FREQUENCY, NUM_BUFFERS);
    mixer_init(NUM_CHANNELS);
    wav64_init_compression(1);
    wav64_init_compression(2);
    mixer_ch_set_limits(SOUND_SFX_CHANNEL, 16, DEFAULT_FREQUENCY, 0);
    audioplayer_mixer_init();
    sound_initialized = true;
    sound_suspended = false;
    sound_bgm_resume();
}

/**
 * @brief 初始化音效。
 */
void sound_init_sfx (void) {
    if (!sound_rom_sources_valid || !sound_initialized) return;
    mixer_ch_set_vol(SOUND_SFX_CHANNEL, 0.5f, 0.5f);
    wav64_open(&sfx_cursor, "rom:/menu/sounds/cursorsound.wav64");
    wav64_open(&sfx_exit, "rom:/menu/sounds/back.wav64");
    wav64_open(&sfx_setting, "rom:/menu/sounds/settings.wav64");
    wav64_open(&sfx_enter, "rom:/menu/sounds/enter.wav64");
    wav64_open(&sfx_error, "rom:/menu/sounds/error.wav64");
    sfx_enabled = true;
    sfx_opened = true;
}

static void sound_bgm_copy_name(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    strncpy(dst, src, cap - 1);
    dst[cap - 1] = '\0';
}

/**
 * @brief 选择背景音乐目录中的下一首文件（按文件名字母顺序，播完最后一首回到第一首）。
 *
 * @param current_name 当前文件名；NULL 或空表示选择第一首。
 * @return 新文件的完整路径（由调用方 free），目录中没有音频时返回 NULL。
 */
static char *sound_bgm_pick_file(const char *current_name) {
    if (!bgm_storage_prefix || !bgm_storage_prefix[0]) {
        return NULL;
    }

    path_t *dir = path_init(bgm_storage_prefix, MENU_BGM_DIRECTORY);
    char first[256] = {0};
    char next[256] = {0};
    dir_t info;
    int result = dir_findfirst(path_get(dir), &info);
    while (result == 0) {
        if (info.d_type != DT_DIR) {
            const char *ext = file_get_extension(info.d_name);
            if (ext && file_has_extensions_ex(ext, bgm_extensions)) {
                if (!first[0] || strcasecmp(info.d_name, first) < 0) {
                    sound_bgm_copy_name(first, sizeof(first), info.d_name);
                }
                if (current_name && current_name[0] &&
                    strcasecmp(info.d_name, current_name) > 0 &&
                    (!next[0] || strcasecmp(info.d_name, next) < 0)) {
                    sound_bgm_copy_name(next, sizeof(next), info.d_name);
                }
            }
        }
        result = dir_findnext(path_get(dir), &info);
    }

    const char *chosen = next[0] ? next : first;
    char *result_path = NULL;
    if (chosen[0]) {
        path_push(dir, (char *)chosen);
        result_path = strdup(path_get(dir));
    }
    path_free(dir);
    return result_path;
}

static char *sound_bgm_first_file(void) {
    return sound_bgm_pick_file(NULL);
}

static void sound_bgm_unload(void);
static bool sound_bgm_start(void);

static bool sound_bgm_start_next(void) {
    const char *current = bgm_path;
    if (current) {
        const char *slash = strrchr(current, '/');
        if (slash && slash[1]) current = slash + 1;
    }

    char *next = sound_bgm_pick_file(current);
    if (!next) return false;

    sound_bgm_unload();
    free(bgm_path);
    bgm_path = next;
    return sound_bgm_start();
}

static void sound_bgm_unload (void) {
    if (bgm_loaded) {
        audioplayer_stop();
        audioplayer_unload();
        audioplayer_deinit();
        bgm_loaded = false;
    }
}

static bool sound_bgm_start (void) {
    if (bgm_mode == BGM_MODE_OFF || bgm_suspended) {
        return false;
    }
    if ((!bgm_path || !bgm_path[0]) && bgm_mode == BGM_MODE_LOOP_ALL) {
        free(bgm_path);
        bgm_path = sound_bgm_first_file();
    }
    if (!bgm_path || !bgm_path[0]) {
        return false;
    }
    if (bgm_loaded) {
        if (!audioplayer_is_playing()) {
            if (audioplayer_play() != AUDIOPLAYER_OK) {
                return false;
            }
            mixer_ch_set_vol(SOUND_MP3_PLAYER_CHANNEL, BGM_VOLUME, BGM_VOLUME);
        }
        return true;
    }

    if (audioplayer_init() != AUDIOPLAYER_OK) {
        return false;
    }
    if (audioplayer_load_ex(bgm_path, false) != AUDIOPLAYER_OK) {
        audioplayer_deinit();
        return false;
    }
    sound_init_audioplayer_playback();
    audioplayer_mute(false);
    if (audioplayer_play() != AUDIOPLAYER_OK) {
        audioplayer_deinit();
        return false;
    }
    mixer_ch_set_vol(SOUND_MP3_PLAYER_CHANNEL, BGM_VOLUME, BGM_VOLUME);
    bgm_loaded = true;
    return true;
}

void sound_set_bgm_file (const char *storage_prefix, const char *filename) {
    sound_bgm_unload();
    free(bgm_storage_prefix);
    bgm_storage_prefix = storage_prefix ? strdup(storage_prefix) : NULL;
    free(bgm_path);
    bgm_path = NULL;

    if (filename && filename[0]) {
        path_t *p = path_init(storage_prefix, MENU_BGM_DIRECTORY);
        path_push(p, (char *)filename);
        bgm_path = strdup(path_get(p));
        path_free(p);
    }

    if (bgm_mode != BGM_MODE_OFF && !bgm_suspended) {
        sound_bgm_start();
    }
}

void sound_bgm_suspend (void) {
    if (bgm_suspended) {
        return;
    }
    bgm_suspended = true;
    sound_bgm_unload();
}

void sound_bgm_resume (void) {
    if (!bgm_suspended) {
        return;
    }
    bgm_suspended = false;
    sound_bgm_start();
}

void sound_bgm_shutdown (void) {
    sound_bgm_unload();
}

bool sound_bgm_is_active (void) {
    return bgm_loaded && bgm_mode != BGM_MODE_OFF && !bgm_suspended;
}

/**
 * @brief 启用或禁用音效。
 * 
 * @param state true 为启用，false 为禁用。
 */
void sound_use_sfx(bool state) {
    sfx_enabled = state;
    if (state && sound_initialized && !sfx_opened) {
        sound_init_sfx();
    }
}

/**
 * @brief 设置背景音乐播放模式。
 *
 * @param mode 关闭、循环单首或循环全部。
 */
void sound_use_bgm(bgm_mode_t mode) {
    bgm_mode = mode;
    if (bgm_mode != BGM_MODE_OFF) {
        if (!bgm_suspended && !bgm_loaded) {
            sound_bgm_start();
        }
    } else {
        sound_bgm_unload();
    }
}

/**
 * @brief 播放音效。
 * 
 * @param sfx 要播放的音效。
 */
void sound_play_effect(sound_effect_t sfx) {
    if(sfx_enabled && sfx_opened && sound_rom_sources_valid && !sound_suspended) {
        switch (sfx) {
            case SFX_CURSOR:
                wav64_play(&sfx_cursor, SOUND_SFX_CHANNEL);
                break;
            case SFX_EXIT:
                wav64_play(&sfx_exit, SOUND_SFX_CHANNEL);
                break;
            case SFX_SETTING:
                wav64_play(&sfx_setting, SOUND_SFX_CHANNEL);
                break;
            case SFX_ENTER:
                wav64_play(&sfx_enter, SOUND_SFX_CHANNEL);
                break;
            case SFX_ERROR:
                wav64_play(&sfx_error, SOUND_SFX_CHANNEL);
                break;
            default:
                break;
        } 
    }
}

/**
 * @brief 反初始化声音系统。
 */
void sound_deinit (void) {
    if (sound_initialized) {
        if (sfx_opened) {
            wav64_close(&sfx_cursor);
            wav64_close(&sfx_exit);
            wav64_close(&sfx_setting);
            wav64_close(&sfx_enter);
            wav64_close(&sfx_error);
            sfx_opened = false;
        }
        if (!sound_suspended) {
            mixer_close();
            audio_close();
        }
        sound_suspended = false;
        sound_initialized = false;
    }
}

/**
 * @brief 轮询声音系统以处理音频播放。
 */
void sound_poll (void) {
    if (sound_initialized) {
        if (bgm_loaded && bgm_mode != BGM_MODE_OFF && !bgm_suspended) {
            if (audioplayer_process() != AUDIOPLAYER_OK) {
                sound_bgm_unload();
            } else if (!audioplayer_is_playing()) {
                bool ok = false;
                if (bgm_mode == BGM_MODE_LOOP_ALL) {
                    ok = sound_bgm_start_next();
                } else if (audioplayer_play() == AUDIOPLAYER_OK) {
                    mixer_ch_set_vol(SOUND_MP3_PLAYER_CHANNEL, BGM_VOLUME, BGM_VOLUME);
                    ok = true;
                }
                if (!ok) {
                    sound_bgm_unload();
                }
            }
        }

        // 检查是否有一个音频缓冲区就绪，否则等待下一
        // 帧再进行混音。
        mixer_try_play();
    }
}
