/**
 * @file sound.c
 * @brief 声音组件实现
 * @ingroup ui_components
 */

#include <stdbool.h>
#include <libdragon.h>
#include "audio_player.h"
#include "sound.h"

#define DEFAULT_FREQUENCY   (44100)
#define NUM_BUFFERS         (4)
#define NUM_CHANNELS        (16)

static wav64_t sfx_cursor, sfx_error, sfx_enter, sfx_exit, sfx_setting, bgm;

static bool sound_initialized = false;
static bool sfx_enabled = false;
static bool bgm_enabled = false;
static bgm_track_t bgm_track = BGM_TRACK_FLYING_DREAMS;
static bool sfx_opened = false;
static bool bgm_opened = false;
static const char *const bgm_track_paths[BGM_TRACK_CAPACITY] = {
    [BGM_TRACK_FLYING_DREAMS] = "rom:/menu/sounds/flying_dreams.wav64",
    [BGM_TRACK_WARM_WAVES] = "rom:/menu/sounds/warm_waves.wav64",
    [BGM_TRACK_BLUE_HORIZON] = "rom:/menu/sounds/blue_horizon.wav64",
    [BGM_TRACK_WHITE_STONES] = "rom:/menu/sounds/white_stones.wav64",
};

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
        if (bgm_enabled) {
            sound_init_bgm();
            wav64_play(&bgm, SOUND_BGM_CHANNEL);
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
    // 临时禁用背景音乐，以免在音频重新配置期间被重启。
    // 退出时调用 sound_init_default() 会重新启用背景音乐。
    bool bgm_was_enabled = bgm_enabled;
    bgm_enabled = false;
    mixer_ch_stop(SOUND_BGM_CHANNEL);
    sound_reconfigure(audioplayer_get_samplerate());
    bgm_enabled = bgm_was_enabled;
}

/**
 * @brief 初始化音效。
 */
void sound_init_sfx (void) {
    mixer_ch_set_vol(SOUND_SFX_CHANNEL, 0.5f, 0.5f);
    wav64_open(&sfx_cursor, "rom:/menu/sounds/cursorsound.wav64");
    wav64_open(&sfx_exit, "rom:/menu/sounds/back.wav64");
    wav64_open(&sfx_setting, "rom:/menu/sounds/settings.wav64");
    wav64_open(&sfx_enter, "rom:/menu/sounds/enter.wav64");
    wav64_open(&sfx_error, "rom:/menu/sounds/error.wav64");
    sfx_enabled = true;
    sfx_opened = true;
}

/**
 * @brief 初始化背景音乐。
 */
void sound_init_bgm (void) {
    wav64_open(&bgm, bgm_track_paths[bgm_track]);
    wav64_set_loop(&bgm, true);
    mixer_ch_set_vol(SOUND_BGM_CHANNEL, 0.1f, 0.1f);
    bgm_opened = true;
}

/**
 * @brief 选择背景音乐曲目。
 *
 * 重新打开当前曲目，使选择立即生效。
 */
void sound_set_bgm_track(bgm_track_t track) {
    if ((unsigned int)track >= BGM_TRACK_AVAILABLE_COUNT) {
        debugf("[SOUND] Invalid background music track: %d\n", track);
        return;
    }
    if (bgm_track == track) {
        return;
    }

    bgm_track = track;
    if (!bgm_opened) {
        return;
    }

    mixer_ch_stop(SOUND_BGM_CHANNEL);
    wav64_close(&bgm);
    bgm_opened = false;
    sound_init_bgm();

    if (bgm_enabled) {
        wav64_play(&bgm, SOUND_BGM_CHANNEL);
    }
}

/**
 * @brief 启用或禁用音效。
 * 
 * @param state true 为启用，false 为禁用。
 */
void sound_use_sfx(bool state) {
    sfx_enabled = state;
}

/**
 * @brief 启用或禁用背景音乐。
 * 
 * @param state true 为启用，false 为禁用。
 */
void sound_use_bgm(bool state) {
    bgm_enabled = state;
    if (bgm_enabled) {
        wav64_play(&bgm, SOUND_BGM_CHANNEL);
    } else {
        mixer_ch_stop(SOUND_BGM_CHANNEL);
    }
}

/**
 * @brief 播放音效。
 * 
 * @param sfx 要播放的音效。
 */
void sound_play_effect(sound_effect_t sfx) {
    if(sfx_enabled) {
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
        if (bgm_opened) {
            wav64_close(&bgm);
            bgm_opened = false;
        }
        mixer_close();
        audio_close();
        sound_initialized = false;
    }
}

/**
 * @brief 轮询声音系统以处理音频播放。
 */
void sound_poll (void) {
    if (sound_initialized) {
        
        // 检查是否有一个音频缓冲区就绪，否则等待下一
        // 帧再进行混音。
        mixer_try_play();
    }
}
