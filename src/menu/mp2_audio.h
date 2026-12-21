#ifndef MP2_AUDIO_H__
#define MP2_AUDIO_H__

#include <stdbool.h>

typedef struct mp2_audio_s mp2_audio_t;

/** 打开 MPEG-PS(.mpg) 内嵌 MP2 音轨，失败返回 NULL。 */
mp2_audio_t *mp2_audio_open(const char *path);

/** 停止并释放音轨资源。 */
void mp2_audio_close(mp2_audio_t *audio);

/** 在指定混音通道开始播放内嵌 MP2。 */
void mp2_audio_start(mp2_audio_t *audio, int channel);

/** 停止播放（保留对象，可再次 start）。 */
void mp2_audio_stop(mp2_audio_t *audio);

#endif /* MP2_AUDIO_H__ */
