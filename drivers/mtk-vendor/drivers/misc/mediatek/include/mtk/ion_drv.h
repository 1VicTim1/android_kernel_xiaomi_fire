#ifndef _MTK_COMPAT_ION_H
#define _MTK_COMPAT_ION_H
#include <linux/types.h>
#include <linux/dma-buf.h>
struct ion_device;
struct ion_client;
struct ion_handle;
static struct ion_device *g_ion_device __maybe_unused;
static inline struct ion_client *ion_client_create(struct ion_device *dev, const char *name) { return NULL; }
static inline void ion_client_destroy(struct ion_client *client) { }
static inline struct ion_handle *ion_import_dma_buf_fd(struct ion_client *client, int fd) { return NULL; }
static inline void ion_free(struct ion_client *client, struct ion_handle *handle) { }
static inline int ion_phys(struct ion_client *client, struct ion_handle *handle, unsigned long *addr, size_t *len) { return -EINVAL; }
#endif
