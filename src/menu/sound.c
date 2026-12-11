/**
 * @file sound.c
 * @brief Sound component implementation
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
static bool sound_suspended = false;
static bool sound_rom_sources_valid = true;
static const char *const bgm_track_paths[BGM_TRACK_CAPACITY] = {
    [BGM_TRACK_FLYING_DREAMS] = "rom:/menu/sounds/flying_dreams.wav64",
    [BGM_TRACK_WARM_WAVES] = "rom:/menu/sounds/warm_waves.wav64",
    [BGM_TRACK_BLUE_HORIZON] = "rom:/menu/sounds/blue_horizon.wav64",
    [BGM_TRACK_WHITE_STONES] = "rom:/menu/sounds/white_stones.wav64",
};

/**
 * @brief Reconfigure the sound system with the specified frequency.
 * 
 * @param frequency The audio frequency.
 */
static void sound_reconfigure (int frequency) {
    if ((frequency > 0) && (audio_get_frequency() != frequency)) {
        
        sound_deinit();

        audio_init(frequency, NUM_BUFFERS);
        mixer_init(NUM_CHANNELS);

        // Attempt to initialize wav64 compression level 1
        wav64_init_compression(1);

        // Ensure SFX channel can play standard 44.1 kHz effects even if the
        // global mixer/sample rate was reconfigured to a lower value for MP3.
        mixer_ch_set_limits(SOUND_SFX_CHANNEL, 16, DEFAULT_FREQUENCY, 0);

        // Initialize MP3/audioplayer mixer
        audioplayer_mixer_init();
        sound_initialized = true;

        if (sfx_enabled) {
            sound_init_sfx();
        }
        if (bgm_enabled) {
            sound_init_bgm();
            if (bgm_opened) {
                wav64_play(&bgm, SOUND_BGM_CHANNEL);
            }
        }
    }
}

/**
 * @brief Initialize the default sound system.
 */
void sound_init_default (void) {
    sound_reconfigure(DEFAULT_FREQUENCY);
}

/**
 * @brief Initialize the sound system for MP3 playback.
 */
void sound_init_audioplayer_playback (void) {
    // Temporarily disable BGM so it won't be restarted during audio reconfiguration.
    // BGM will be re-enabled when sound_init_default() is called on exit.
    bool bgm_was_enabled = bgm_enabled;
    bgm_enabled = false;
    mixer_ch_stop(SOUND_BGM_CHANNEL);
    sound_reconfigure(audioplayer_get_samplerate());
    bgm_enabled = bgm_was_enabled;
}

void sound_suspend_for_rom_load(void) {
    if (!sound_initialized || sound_suspended) return;
    mixer_close();
    audio_close();
    sound_suspended = true;
}

void sound_invalidate_rom_sources(void) {
    sound_rom_sources_valid = false;
}

void sound_resume_after_rom_load(void) {
    if (!sound_suspended || !sound_rom_sources_valid) return;

    audio_init(DEFAULT_FREQUENCY, NUM_BUFFERS);
    mixer_init(NUM_CHANNELS);
    wav64_init_compression(1);
    mixer_ch_set_limits(SOUND_SFX_CHANNEL, 16, DEFAULT_FREQUENCY, 0);
    audioplayer_mixer_init();
    sound_suspended = false;

    if (sfx_opened) mixer_ch_set_vol(SOUND_SFX_CHANNEL, 0.5f, 0.5f);
    if (bgm_opened) mixer_ch_set_vol(SOUND_BGM_CHANNEL, 0.1f, 0.1f);
    if (bgm_enabled && bgm_opened) wav64_play(&bgm, SOUND_BGM_CHANNEL);
}

/**
 * @brief Initialize the sound effects.
 */
void sound_init_sfx (void) {
    if (!sound_rom_sources_valid) return;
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
 * @brief Initialize the background music.
 */
void sound_init_bgm (void) {
    if (!sound_rom_sources_valid) return;
    wav64_open(&bgm, bgm_track_paths[bgm_track]);
    wav64_set_loop(&bgm, true);
    mixer_ch_set_vol(SOUND_BGM_CHANNEL, 0.1f, 0.1f);
    bgm_opened = true;
}

/**
 * @brief Select the background music track.
 *
 * Reopens the current track so the selection takes effect immediately.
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
    if (!bgm_opened || !sound_rom_sources_valid) {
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
 * @brief Enable or disable sound effects.
 * 
 * @param state True to enable, false to disable.
 */
void sound_use_sfx(bool state) {
    sfx_enabled = state;
}

/**
 * @brief Enable or disable background music.
 * 
 * @param state True to enable, false to disable.
 */
void sound_use_bgm(bool state) {
    bgm_enabled = state;
    if (!sound_rom_sources_valid) {
        return;
    }
    if (bgm_enabled) {
        wav64_play(&bgm, SOUND_BGM_CHANNEL);
    } else {
        mixer_ch_stop(SOUND_BGM_CHANNEL);
    }
}

/**
 * @brief Play a sound effect.
 * 
 * @param sfx The sound effect to play.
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
 * @brief Deinitialize the sound system.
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
        if (!sound_suspended) {
            mixer_close();
            audio_close();
        }
        sound_suspended = false;
        sound_initialized = false;
    }
}

/**
 * @brief Poll the sound system to process audio playback.
 */
void sound_poll (void) {
    if (sound_initialized && !sound_suspended) {
        
        // Check whether one audio buffer is ready, otherwise wait for next
        // frame to perform mixing.
        mixer_try_play();
    }
}
