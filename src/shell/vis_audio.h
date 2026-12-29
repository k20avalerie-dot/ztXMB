/* Optional PipeWire system-audio monitor capture for the Canyon visualizer. */
#ifndef ZRN_XMB_VIS_AUDIO_H
#define ZRN_XMB_VIS_AUDIO_H
#ifdef __cplusplus
extern "C" {
#endif

void vis_audio_start(void);
void vis_audio_stop(void);
/* Copies the most recent `count` mono-per-channel samples (left, right).
 * Fills with zeros if no capture stream is active. */
void vis_audio_read(float *left, float *right, int count);

#ifdef __cplusplus
}
#endif
#endif
