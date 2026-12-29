// SPDX-License-Identifier: GPL-2.0
/* AAudio needs an mmap-able fd in the HAL's file table, not a kernel fd. */
#include <linux/anon_inodes.h>
#include <linux/file.h>
#include <linux/mm.h>
#include <sound/soc.h>
#include "mtk-base-afe.h"
#include "mtk-afe-mmap.h"

struct mtk_ring {
	struct snd_dma_buffer dma;
	struct pid *owner;
};

static int ring_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct mtk_ring *ring = file->private_data;

	if (vma->vm_pgoff || vma->vm_end - vma->vm_start > ring->dma.bytes)
		return -EINVAL;
	return snd_dma_buffer_mmap(&ring->dma, vma);
}

static int ring_release(struct inode *inode, struct file *file)
{
	struct mtk_ring *ring = file->private_data;

	snd_dma_free_pages(&ring->dma);
	put_device(ring->dma.dev.dev);
	put_pid(ring->owner);
	kfree(ring);
	return 0;
}

static const struct file_operations ring_ops = {
	.owner = THIS_MODULE,
	.mmap = ring_mmap,
	.release = ring_release,
};

/* A file or mapping can outlive hw_free. Never reuse its pages for another PCM. */
int mtk_ring_setup(struct mtk_base_afe_memif *memif,
		   struct snd_pcm_substream *substream, struct device *dev)
{
	struct snd_pcm_runtime *runtime = substream->runtime;
	size_t bytes = runtime->dma_bytes;
	struct mtk_ring *ring;
	struct file *file;
	int ret;

	guard(mutex)(&memif->ring_lock);
	if (memif->ring_file)
		return -EBUSY;
	if (!memif->use_mmap_share_mem)
		return 0;
	ring = kzalloc(sizeof(*ring), GFP_KERNEL);
	if (!ring)
		return -ENOMEM;
	ret = snd_dma_alloc_pages(SNDRV_DMA_TYPE_DEV, dev, bytes, &ring->dma);
	if (ret) {
		kfree(ring);
		return ret;
	}

	file = anon_inode_getfile("[mt6768-pcm]", &ring_ops, ring, O_RDWR);
	if (IS_ERR(file)) {
		snd_dma_free_pages(&ring->dma);
		kfree(ring);
		return PTR_ERR(file);
	}
	get_device(dev);
	ring->owner = get_pid(task_tgid(current));
	memif->ring_file = file;
	memif->managed_dma = runtime->dma_buffer_p;
	snd_pcm_set_runtime_buffer(substream, &ring->dma);
	runtime->dma_bytes = bytes;
	return 0;
}

void mtk_ring_free(struct mtk_base_afe_memif *memif,
		   struct snd_pcm_substream *substream)
{
	guard(mutex)(&memif->ring_lock);
	if (!memif->ring_file)
		return;
	snd_pcm_set_runtime_buffer(substream, memif->managed_dma);
	memif->managed_dma = NULL;
	memif->dma_area = NULL;
	memif->dma_addr = 0;
	memif->dma_bytes = 0;
	fput(memif->ring_file);
	memif->ring_file = NULL;
}

int mtk_ring_fd(struct mtk_base_afe_memif *memif)
{
	struct mtk_ring *ring;
	int fd;

	guard(mutex)(&memif->ring_lock);
	if (!memif->ring_file)
		return -ENODATA;
	ring = memif->ring_file->private_data;
	if (ring->owner != task_tgid(current))
		return -EACCES;
	fd = get_unused_fd_flags(O_CLOEXEC);
	if (fd >= 0)
		fd_install(fd, get_file(memif->ring_file));
	return fd;
}
