/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (c) 2015-2019, MICROTRUST Incorporated
 * All Rights Reserved.
 *
 */

#ifndef TEEI_FUNC_H
#define TEEI_FUNC_H

#include <teei_ioc.h>
#include <linux/sizes.h>

/* Xiaomi Goodix initialization passes 800128 bytes plus a 16-byte header. */
#ifdef CONFIG_GOODIX_FINGERPRINT
#define MICROTRUST_FP_SIZE	SZ_1M
#else
#define MICROTRUST_FP_SIZE	SZ_512K
#endif
#define FP_MAJOR		254
#define DEV_NAME		"teei_fp"

extern struct semaphore fp_api_lock;
extern wait_queue_head_t __fp_open_wq;
extern wait_queue_head_t __wait_spi_wq;
extern unsigned long teei_config_flag;


int send_fp_command(void *buffer, unsigned long size);
#endif /* end of TEEI_FUNC_H */
