/* SPDX-License-Identifier: GPL-2.0 */
#ifndef MTK_AFE_MMAP_H
#define MTK_AFE_MMAP_H

struct mtk_base_afe_memif;
int mtk_ring_setup(struct mtk_base_afe_memif *memif,
		   struct snd_pcm_substream *substream, struct device *dev);
void mtk_ring_free(struct mtk_base_afe_memif *memif,
		   struct snd_pcm_substream *substream);
int mtk_ring_fd(struct mtk_base_afe_memif *memif);
#endif
