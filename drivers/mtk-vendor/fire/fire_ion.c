// SPDX-License-Identifier: GPL-2.0
#include <linux/device.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <linux/dma-mapping.h>
#include <linux/fs.h>
#include <linux/idr.h>
#include <linux/ioctl.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/scatterlist.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

typedef int fire_ion_handle_t;

#define FIRE_ION_FLAG_CACHED		1
#define FIRE_ION_HEAP_SYSTEM		0
#define FIRE_ION_HEAP_MULTIMEDIA	10
#define FIRE_ION_HEAP_CAMERA		12

struct fire_ion_allocation_data {
	size_t len;
	size_t align;
	unsigned int heap_id_mask;
	unsigned int flags;
	fire_ion_handle_t handle;
};

struct fire_ion_fd_data {
	fire_ion_handle_t handle;
	int fd;
};

struct fire_ion_handle_data {
	fire_ion_handle_t handle;
};

struct fire_ion_custom_data {
	unsigned int cmd;
	unsigned long arg;
};

#define FIRE_MAX_HEAP_NAME 32
struct fire_ion_heap_data {
	char name[FIRE_MAX_HEAP_NAME];
	__u32 type;
	__u32 heap_id;
	__u32 reserved0;
	__u32 reserved1;
	__u32 reserved2;
};

struct fire_ion_heap_query {
	__u32 cnt;
	__u32 reserved0;
	__u64 heaps;
	__u32 reserved1;
	__u32 reserved2;
};

#define FIRE_ION_IOC_MAGIC	'I'
#define FIRE_ION_IOC_ALLOC	_IOWR(FIRE_ION_IOC_MAGIC, 0, struct fire_ion_allocation_data)
#define FIRE_ION_IOC_FREE	_IOWR(FIRE_ION_IOC_MAGIC, 1, struct fire_ion_handle_data)
#define FIRE_ION_IOC_MAP	_IOWR(FIRE_ION_IOC_MAGIC, 2, struct fire_ion_fd_data)
#define FIRE_ION_IOC_SHARE	_IOWR(FIRE_ION_IOC_MAGIC, 4, struct fire_ion_fd_data)
#define FIRE_ION_IOC_IMPORT	_IOWR(FIRE_ION_IOC_MAGIC, 5, struct fire_ion_fd_data)
#define FIRE_ION_IOC_CUSTOM	_IOWR(FIRE_ION_IOC_MAGIC, 6, struct fire_ion_custom_data)
#define FIRE_ION_IOC_SYNC	_IOWR(FIRE_ION_IOC_MAGIC, 7, struct fire_ion_fd_data)
#define FIRE_ION_IOC_HEAP_QUERY	_IOWR(FIRE_ION_IOC_MAGIC, 8, struct fire_ion_heap_query)

enum {
	FIRE_ION_CMD_SYSTEM = 0,
	FIRE_ION_CMD_MULTIMEDIA = 1,
	FIRE_ION_CMD_MULTIMEDIA_SEC = 2,
};

enum {
	FIRE_ION_MM_CONFIG_BUFFER = 0,
	FIRE_ION_MM_SET_DEBUG_INFO = 1,
	FIRE_ION_MM_GET_DEBUG_INFO = 2,
	FIRE_ION_MM_SET_SF_BUF_INFO = 3,
	FIRE_ION_MM_GET_SF_BUF_INFO = 4,
	FIRE_ION_MM_CONFIG_BUFFER_EXT = 5,
	FIRE_ION_MM_ACQ_CACHE_POOL = 6,
	FIRE_ION_MM_QRY_CACHE_POOL = 7,
	FIRE_ION_MM_GET_IOVA = 8,
	FIRE_ION_MM_GET_IOVA_EXT = 9,
};

enum {
	FIRE_ION_SYS_CACHE_SYNC = 0,
	FIRE_ION_SYS_GET_PHYS = 1,
	FIRE_ION_SYS_GET_CLIENT = 2,
	FIRE_ION_SYS_SET_HANDLE_BACKTRACE = 3,
	FIRE_ION_SYS_SET_CLIENT_NAME = 4,
	FIRE_ION_SYS_DMA_OP = 5,
};

struct fire_ion_sys_get_phys_param {
	u32 sys_cmd;
	u32 pad;
	union {
		int handle;
		void *kernel_handle;
	};
	unsigned long phy_addr;
	unsigned long len;
};

struct fire_ion_mm_get_iova_param {
	u32 mm_cmd;
	u32 pad;
	union {
		int handle;
		void *kernel_handle;
	};
	int module_id;
	unsigned int security;
	unsigned int coherent;
	unsigned int reserve_iova_start;
	unsigned int reserve_iova_end;
	unsigned long long phy_addr;
	unsigned long len;
};

struct fire_ion_mm_config_buffer_param {
	union {
		int handle;
		void *kernel_handle;
	};
	int module_id;
	unsigned int security;
	unsigned int coherent;
	unsigned int reserve_iova_start;
	unsigned int reserve_iova_end;
};

struct fire_ion_buf_entry {
	struct dma_buf *dmabuf;
	struct dma_buf_attachment *attach;
	struct sg_table *sgt;
	dma_addr_t iova;
	size_t len;
};

struct fire_ion_client {
	struct mutex lock;
	struct idr handles;
};

static struct device *isp_iommu_dev;

static struct device *fire_ion_get_isp_dev(void)
{
	static const char *const names[] = {
		"14000000.dispsys_config",
		"1400d000.disp_rdma0",
		"15021000.smi_larb2",
		"1a002000.smi_larb3",
	};
	int i;

	if (isp_iommu_dev)
		return isp_iommu_dev;

	for (i = 0; i < ARRAY_SIZE(names); i++) {
		struct device *dev = bus_find_device_by_name(&platform_bus_type, NULL, names[i]);
		if (dev && device_iommu_mapped(dev)) {
			pr_info("fire-ion: bound ISP IOMMU device %s\n", names[i]);
			isp_iommu_dev = dev;
			return isp_iommu_dev;
		}
	}
	for (i = 0; i < ARRAY_SIZE(names); i++) {
		struct device *dev = bus_find_device_by_name(&platform_bus_type, NULL, names[i]);
		if (dev) {
			pr_info("fire-ion: fallback ISP device %s\n", names[i]);
			isp_iommu_dev = dev;
			return isp_iommu_dev;
		}
	}
	return NULL;
}

static int fire_ion_map_iova(struct fire_ion_buf_entry *ent, u64 *out_iova, unsigned long *out_len)
{
	struct device *dev;

	if (!ent->iova) {
		dev = fire_ion_get_isp_dev();
		if (!dev)
			return -ENODEV;

		ent->attach = dma_buf_attach(ent->dmabuf, dev);
		if (IS_ERR(ent->attach)) {
			ent->attach = NULL;
			return -ENOMEM;
		}
		ent->sgt = dma_buf_map_attachment(ent->attach, DMA_BIDIRECTIONAL);
		if (IS_ERR(ent->sgt)) {
			dma_buf_detach(ent->dmabuf, ent->attach);
			ent->attach = NULL;
			ent->sgt = NULL;
			return -ENOMEM;
		}
		ent->iova = sg_dma_address(ent->sgt->sgl);
	}

	if (out_iova)
		*out_iova = ent->iova;
	if (out_len)
		*out_len = ent->len;
	return 0;
}

static void fire_ion_free_entry(struct fire_ion_buf_entry *ent)
{
	if (!ent)
		return;
	if (ent->sgt && ent->attach)
		dma_buf_unmap_attachment(ent->attach, ent->sgt, DMA_BIDIRECTIONAL);
	if (ent->attach)
		dma_buf_detach(ent->dmabuf, ent->attach);
	if (ent->dmabuf)
		dma_buf_put(ent->dmabuf);
	kfree(ent);
}

static int fire_ion_open(struct inode *inode, struct file *file)
{
	struct fire_ion_client *client = kzalloc(sizeof(*client), GFP_KERNEL);
	if (!client)
		return -ENOMEM;
	mutex_init(&client->lock);
	idr_init(&client->handles);
	file->private_data = client;
	return 0;
}

static int fire_ion_release(struct inode *inode, struct file *file)
{
	struct fire_ion_client *client = file->private_data;
	struct fire_ion_buf_entry *ent;
	int id;

	if (!client)
		return 0;
	mutex_lock(&client->lock);
	idr_for_each_entry(&client->handles, ent, id)
		fire_ion_free_entry(ent);
	idr_destroy(&client->handles);
	mutex_unlock(&client->lock);
	kfree(client);
	return 0;
}

static struct dma_heap *fire_ion_pick_heap(unsigned int mask, unsigned int flags)
{
	bool cached = !!(flags & FIRE_ION_FLAG_CACHED);
	struct dma_heap *heap = NULL;

	if (mask & (BIT(FIRE_ION_HEAP_MULTIMEDIA) | BIT(FIRE_ION_HEAP_CAMERA))) {
		heap = dma_heap_find(cached ? "mtk_mm" : "mtk_mm-uncached");
		if (!heap)
			heap = dma_heap_find("mtk_mm");
	}
	if (!heap) {
		heap = dma_heap_find(cached ? "system" : "system-uncached");
		if (!heap)
			heap = dma_heap_find("system");
	}
	return heap;
}

static long fire_ion_handle_custom(struct fire_ion_client *client, struct fire_ion_custom_data *cust)
{
	void __user *uarg = (void __user *)untagged_addr(cust->arg);
	u32 subcmd;

	if (get_user(subcmd, (u32 __user *)uarg))
		return -EFAULT;

	if (cust->cmd == FIRE_ION_CMD_MULTIMEDIA) {
		if (subcmd == FIRE_ION_MM_GET_IOVA || subcmd == FIRE_ION_MM_GET_IOVA_EXT) {
			struct fire_ion_mm_get_iova_param p;
			struct fire_ion_buf_entry *ent;
			u64 iova = 0;
			unsigned long len = 0;
			int ret;

			if (copy_from_user(&p, uarg, sizeof(p)))
				return -EFAULT;

			mutex_lock(&client->lock);
			ent = idr_find(&client->handles, p.handle);
			if (!ent) {
				mutex_unlock(&client->lock);
				return -EINVAL;
			}
			ret = fire_ion_map_iova(ent, &iova, &len);
			mutex_unlock(&client->lock);
			if (ret)
				return ret;

			p.phy_addr = iova;
			p.len = len;
			if (copy_to_user(uarg, &p, sizeof(p)))
				return -EFAULT;
			return 0;
		}
		return 0;
	}

	if (cust->cmd == FIRE_ION_CMD_SYSTEM) {
		if (subcmd == FIRE_ION_SYS_GET_PHYS) {
			struct fire_ion_sys_get_phys_param p;
			struct fire_ion_buf_entry *ent;
			u64 iova = 0;
			unsigned long len = 0;
			int ret;

			if (copy_from_user(&p, uarg, sizeof(p)))
				return -EFAULT;

			mutex_lock(&client->lock);
			ent = idr_find(&client->handles, p.handle);
			if (!ent) {
				mutex_unlock(&client->lock);
				return -EINVAL;
			}
			ret = fire_ion_map_iova(ent, &iova, &len);
			mutex_unlock(&client->lock);
			if (ret)
				return ret;

			p.phy_addr = (unsigned long)iova;
			p.len = len;
			if (copy_to_user(uarg, &p, sizeof(p)))
				return -EFAULT;
			return 0;
		}
		return 0;
	}

	return 0;
}


/* MTK camera-mem custom ioctls (used by libmtkcam_imem.so) */
struct fire_ion_custom_mm {
	__u32 handle;
	__u32 pad;
	__u64 iova;
	char name[64];
	__u8 flag;
	__u8 pad2[3];
	__u32 sec_handle;
};

#define FIRE_ION_IOC_MAP_PA    _IOWR(FIRE_ION_IOC_MAGIC, 0, struct fire_ion_custom_mm)
#define FIRE_ION_IOC_UNMAP_PA  _IOW(FIRE_ION_IOC_MAGIC, 1, struct fire_ion_custom_mm)
#define FIRE_ION_IOC_GET_PA    _IOWR(FIRE_ION_IOC_MAGIC, 2, struct fire_ion_custom_mm)

#include <linux/file.h>
struct fire_ion_new_alloc {
	__u64 len;
	__u32 heap_id_mask;
	__u32 flags;
	__u32 fd;
	__u32 unused;
};
#define FIRE_ION_IOC_NEW_ALLOC _IOWR(FIRE_ION_IOC_MAGIC, 0, struct fire_ion_new_alloc)

static long fire_ion_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct fire_ion_client *client = file->private_data;

	switch (cmd) {
	case FIRE_ION_IOC_ALLOC: {
		struct fire_ion_allocation_data data;
		struct fire_ion_buf_entry *ent;
		struct dma_heap *heap;
		struct dma_buf *dmabuf;
		size_t len;
		int id;

		if (copy_from_user(&data, (void __user *)arg, sizeof(data)))
			return -EFAULT;

		len = PAGE_ALIGN(data.len ? data.len : PAGE_SIZE);
		heap = fire_ion_pick_heap(data.heap_id_mask, data.flags);
		if (!heap)
			return -ENODEV;

		dmabuf = dma_heap_buffer_alloc(heap, len, O_RDWR | O_CLOEXEC, 0);
		dma_heap_put(heap);
		if (IS_ERR(dmabuf))
			return PTR_ERR(dmabuf);

		ent = kzalloc(sizeof(*ent), GFP_KERNEL);
		if (!ent) {
			dma_buf_put(dmabuf);
			return -ENOMEM;
		}
		ent->dmabuf = dmabuf;
		ent->len = len;

		mutex_lock(&client->lock);
		id = idr_alloc(&client->handles, ent, 1, 0, GFP_KERNEL);
		mutex_unlock(&client->lock);
		if (id < 0) {
			fire_ion_free_entry(ent);
			return id;
		}

		data.handle = id;
		if (copy_to_user((void __user *)arg, &data, sizeof(data)))
			return -EFAULT;
		return 0;
	}

	case FIRE_ION_IOC_NEW_ALLOC: {
		struct fire_ion_new_alloc d;
		struct dma_heap *heap;
		struct dma_buf *db;
		int fd;

		if (copy_from_user(&d, (void __user *)arg, sizeof(d)))
			return -EFAULT;
		heap = fire_ion_pick_heap(d.heap_id_mask, d.flags);
		if (!heap)
			return -ENODEV;
		db = dma_heap_buffer_alloc(heap, PAGE_ALIGN(d.len ? d.len : PAGE_SIZE),
					   O_RDWR | O_CLOEXEC, 0);
		dma_heap_put(heap);
		if (IS_ERR(db))
			return PTR_ERR(db);
		fd = get_unused_fd_flags(O_CLOEXEC);
		if (fd < 0) {
			dma_buf_put(db);
			return fd;
		}
		d.fd = fd;
		if (copy_to_user((void __user *)arg, &d, sizeof(d))) {
			put_unused_fd(fd);
			dma_buf_put(db);
			return -EFAULT;
		}
		fd_install(fd, db->file);
		return 0;
	}

	case FIRE_ION_IOC_MAP_PA:
	case FIRE_ION_IOC_GET_PA: {
		struct fire_ion_custom_mm m;
		struct fire_ion_buf_entry *ent;
		u64 iova = 0;
		unsigned long mlen = 0;
		int ret, id;

		if (copy_from_user(&m, (void __user *)arg, sizeof(m)))
			return -EFAULT;
		mutex_lock(&client->lock);
		ent = idr_find(&client->handles, m.handle);
		if (!ent) {
			/* AOSP_ion mode: "handle" is a dma-buf fd */
			struct dma_buf *db = dma_buf_get(m.handle);

			if (IS_ERR(db)) {
				mutex_unlock(&client->lock);
				return -EINVAL;
			}
			ent = kzalloc(sizeof(*ent), GFP_KERNEL);
			if (!ent) {
				dma_buf_put(db);
				mutex_unlock(&client->lock);
				return -ENOMEM;
			}
			ent->dmabuf = db;
			ent->len = db->size;
			id = idr_alloc(&client->handles, ent, 1, 0, GFP_KERNEL);
			if (id < 0) {
				fire_ion_free_entry(ent);
				mutex_unlock(&client->lock);
				return id;
			}
		}
		ret = fire_ion_map_iova(ent, &iova, &mlen);
		mutex_unlock(&client->lock);
		if (ret)
			return ret;
		m.iova = iova;
		if (copy_to_user((void __user *)arg, &m, sizeof(m)))
			return -EFAULT;
		return 0;
	}

	case FIRE_ION_IOC_UNMAP_PA:
		return 0;

	case FIRE_ION_IOC_FREE: {	/* fire_ion_cam_legacy */
		__u32 ver = 1;

		if (strcmp(current->group_leader->comm, "camerahalserver") ||
		    (file->f_mode & FMODE_WRITE))
			return -ENOTTY;	/* non-legacy: everyone else + imem's O_RDWR fd */
		if (copy_to_user((void __user *)arg, &ver, sizeof(ver)))
			return -EFAULT;
		return 0;		/* legacy for the camera HAL */
	}

	case FIRE_ION_IOC_SHARE:
	case FIRE_ION_IOC_MAP: {
		struct fire_ion_fd_data data;
		struct fire_ion_buf_entry *ent;
		struct dma_buf *dmabuf;
		int fd;

		if (copy_from_user(&data, (void __user *)arg, sizeof(data)))
			return -EFAULT;

		mutex_lock(&client->lock);
		ent = idr_find(&client->handles, data.handle);
		if (!ent) {
			mutex_unlock(&client->lock);
			return -EINVAL;
		}
		dmabuf = ent->dmabuf;
		get_dma_buf(dmabuf);
		mutex_unlock(&client->lock);

		fd = dma_buf_fd(dmabuf, O_RDWR | O_CLOEXEC);
		if (fd < 0) {
			dma_buf_put(dmabuf);
			return fd;
		}
		data.fd = fd;
		if (copy_to_user((void __user *)arg, &data, sizeof(data)))
			return -EFAULT;
		return 0;
	}

	case FIRE_ION_IOC_IMPORT: {
		struct fire_ion_fd_data data;
		struct fire_ion_buf_entry *ent;
		struct dma_buf *dmabuf;
		int id;

		if (copy_from_user(&data, (void __user *)arg, sizeof(data)))
			return -EFAULT;

		dmabuf = dma_buf_get(data.fd);
		if (IS_ERR(dmabuf))
			return PTR_ERR(dmabuf);

		ent = kzalloc(sizeof(*ent), GFP_KERNEL);
		if (!ent) {
			dma_buf_put(dmabuf);
			return -ENOMEM;
		}
		ent->dmabuf = dmabuf;
		ent->len = dmabuf->size;

		mutex_lock(&client->lock);
		id = idr_alloc(&client->handles, ent, 1, 0, GFP_KERNEL);
		mutex_unlock(&client->lock);
		if (id < 0) {
			fire_ion_free_entry(ent);
			return id;
		}

		data.handle = id;
		if (copy_to_user((void __user *)arg, &data, sizeof(data)))
			return -EFAULT;
		return 0;
	}

	case FIRE_ION_IOC_SYNC:
		return 0;

	case FIRE_ION_IOC_CUSTOM: {
		struct fire_ion_custom_data cust;

		if (copy_from_user(&cust, (void __user *)arg, sizeof(cust)))
			return -EFAULT;
		return fire_ion_handle_custom(client, &cust);
	}

	case FIRE_ION_IOC_HEAP_QUERY: {
		struct fire_ion_heap_query q;
		struct fire_ion_heap_data heaps[4] = {
			{ .name = "ion_system_heap", .type = 0, .heap_id = FIRE_ION_HEAP_SYSTEM },
			{ .name = "mtk_ion_mm_heap", .type = 5, .heap_id = FIRE_ION_HEAP_MULTIMEDIA },
			{ .name = "mtk_mm-uncached", .type = 5, .heap_id = FIRE_ION_HEAP_CAMERA },
			{ .name = "ion_mm_heap", .type = 5, .heap_id = FIRE_ION_HEAP_MULTIMEDIA },
		};

		if (copy_from_user(&q, (void __user *)arg, sizeof(q)))
			return -EFAULT;

		if (q.heaps && q.cnt) {
			u32 n = min_t(u32, q.cnt, ARRAY_SIZE(heaps));

			if (copy_to_user((void __user *)(uintptr_t)q.heaps, heaps,
					 n * sizeof(heaps[0])))
				return -EFAULT;
		}
		q.cnt = ARRAY_SIZE(heaps);
		if (copy_to_user((void __user *)arg, &q, sizeof(q)))
			return -EFAULT;
		return 0;
	}

	default:
		return -ENOTTY;
	}
}

static long fire_ion_ioctl_dbg(struct file *f, unsigned int cmd, unsigned long arg)
{
	long r = fire_ion_ioctl(f, cmd, arg);

	if (cmd != 0xc0044901 && strncmp(current->comm, "NDK Media", 9))
		pr_info("fire_ion: %s cmd=0x%x nr=%u size=%u ret=%ld\n",
			current->comm, cmd, _IOC_NR(cmd), _IOC_SIZE(cmd), r);
	return r;
}

static const struct file_operations fire_ion_fops = {
	.owner = THIS_MODULE,
	.open = fire_ion_open,
	.release = fire_ion_release,
	.unlocked_ioctl = fire_ion_ioctl_dbg,
};

static struct miscdevice fire_cammem_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "camera-mem",
	.fops = &fire_ion_fops,
	.mode = 0666,
};

static struct miscdevice fire_ion_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "ion",
	.fops = &fire_ion_fops,
};

static int __init fire_ion_init(void)
{
	int ret = misc_register(&fire_ion_misc);
	misc_register(&fire_cammem_misc);

	if (!ret)
		pr_info("fire-ion: registered /dev/ion compatibility shim\n");
	return ret;
}

device_initcall(fire_ion_init);
MODULE_LICENSE("GPL");
