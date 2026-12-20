subdir-ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/cameraisp/cam_compat_inc
subdir-ccflags-y += -I$(DEVICE_MODULES_PATH)/include
subdir-ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/mmdvfs
subdir-ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/smi
subdir-ccflags-y += -Wno-macro-redefined -Wno-format -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include/mt-plat/mt6768/include
#
# Copyright (C) 2015 MediaTek Inc.
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License version 2 as
# published by the Free Software Foundation.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#

obj-y += dip/
obj-y += src/
#ifeq ($(CONFIG_MACH_MT6763),y)
#obj-y += owe/
#endif
obj-$(CONFIG_MTK_CAMERA_ISP_RSC_SUPPORT) += rsc/
obj-$(CONFIG_MTK_CAMERA_ISP_WPE_SUPPORT) += wpe/
obj-$(CONFIG_MTK_CAMERA_ISP_DPE_SUPPORT) += dpe/
#ifeq ($(CONFIG_MACH_MT6763),y)
#obj-y += tsf/
#endif
obj-$(CONFIG_MTK_CAMERA_ISP_MFB_SUPPORT) += mfb/
obj-$(CONFIG_MTK_CAMERA_ISP_FD_SUPPORT) += fdvt/
