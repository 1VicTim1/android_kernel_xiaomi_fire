#include <sound/soc.h>
#include <linux/export.h>
#include <linux/align.h>
#include <linux/types.h>
unsigned int mt_get_ckgen_freq(unsigned int id) { return 26000; }
EXPORT_SYMBOL_GPL(mt_get_ckgen_freq);
int mtk_get_mmap_dl_buffer(void) { return 0; }
int mtk_get_mmap_ul_buffer(void) { return 0; }
int mtk_get_mmap_dl_fd(void) { return -1; }
int mtk_get_mmap_ul_fd(void) { return -1; }
#include <linux/types.h>
unsigned int word_size_align(unsigned int size) { return ALIGN(size, 64); }
int mtk_afe_pcm_open(struct snd_soc_component *component, struct snd_pcm_substream *substream) { return 0; }
void mtk_afe_pcm_free(struct snd_soc_component *component, struct snd_pcm *pcm) { }
u64 ccu_get_timestamp(void) { return 0; }
