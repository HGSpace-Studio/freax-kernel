#ifndef FREAX_AUDIO_H
#define FREAX_AUDIO_H

#include <freax/types.h>
#include <uapi/freax/syscall.h>

int audio_init(void);
int hda_init(void);
int ac97_init(void);
int ac97_play(const void *buf, usize len, u32 rate);
int ac97_set_volume(int percent);
bool ac97_present(void);
void ac97_info(struct freax_audio_info *info);
int hda_play(const void *buf, usize len, u32 rate);
int hda_set_volume(int percent);
bool hda_present(void);
void hda_info(struct freax_audio_info *info);
int sb16_init(void);
int sb16_play(const void *buf, usize len, u32 rate);
int sb16_set_volume(int percent);
bool sb16_present(void);
void sb16_info(struct freax_audio_info *info);
int es1371_init(void);
int es1371_play(const void *buf, usize len, u32 rate);
int es1371_set_volume(int percent);
bool es1371_present(void);
void es1371_info(struct freax_audio_info *info);
usize sb16_proc_dump(char *buf, usize cap);
int pcspk_init(void);
void pcspk_play(u32 frequency);
void pcspk_stop(void);
bool audio_present(void);
int audio_play(const void *buf, usize len, u32 rate);
int audio_submit(void *buf, usize len, u32 rate);
int audio_drain(void);
int audio_flush(void);
int audio_set_volume(int percent);
void audio_info(struct freax_audio_info *info);

#endif
