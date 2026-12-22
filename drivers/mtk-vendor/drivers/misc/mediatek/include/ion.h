#ifndef _MTK_COMPAT_ION_H
#define _MTK_COMPAT_ION_H
#include <linux/types.h>
#include <linux/dma-buf.h>
#include <linux/slab.h>
#include <linux/kernel.h>
struct ion_device { int dummy; };
struct ion_client { int dummy; };
struct ion_handle { struct dma_buf *dmabuf; void *va; size_t len; };
static struct ion_device *g_ion_device __maybe_unused = (void *)1;
static inline struct ion_client *ion_client_create(struct ion_device *dev, const char *name)
{
	struct ion_client *c = kzalloc(sizeof(*c), GFP_KERNEL);
	if (c) pr_info("fire-ion-compat: ion_client_create(%s)\n", name ? name : "?");
	return c;
}
static inline void ion_client_destroy(struct ion_client *client) { kfree(client); }
static inline struct ion_handle *ion_import_dma_buf_fd(struct ion_client *client, int fd)
{
	struct dma_buf *dmabuf; struct ion_handle *h;
	if (!client || fd < 0) return NULL;
	dmabuf = dma_buf_get(fd);
	if (IS_ERR(dmabuf)) return NULL;
	h = kzalloc(sizeof(*h), GFP_KERNEL);
	if (!h) { dma_buf_put(dmabuf); return NULL; }
	h->dmabuf = dmabuf; h->len = dmabuf->size;
	return h;
}
static inline void ion_free(struct ion_client *client, struct ion_handle *handle)
{
	if (!handle) return;
	if (handle->dmabuf) dma_buf_put(handle->dmabuf);
	kfree(handle);
}
static inline int ion_phys(struct ion_client *client, struct ion_handle *handle, unsigned long *addr, size_t *len) { return -EINVAL; }
#endif
