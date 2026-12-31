# SPDX-License-Identifier: GPL-2.0
LINUXINCLUDE := -I$(DEVICE_MODULES_PATH)/include $(LINUXINCLUDE)
ccflags-y += -DCONFIG_MTK_TINYSYS_SCP_CM4_SUPPORT=1 -DCONFIG_MTK_TINYSYS_SCP_SUPPORT=1
SCP_VERSION := v01
SCP_VERSION_PATH := ./$(SCP_VERSION)

obj-y += scp.o
scp-y += scp_feature_table.o scp_awake.o
scp-y += scp_dvfs.o

scp-y += $(SCP_VERSION_PATH)/scp_helper.o
scp-y += $(SCP_VERSION_PATH)/scp_excep.o
scp-y += $(SCP_VERSION_PATH)/scp_ipi.o
scp-y += $(SCP_VERSION_PATH)/scp_irq.o
scp-y += $(SCP_VERSION_PATH)/scp_logger.o
scp-y += $(SCP_VERSION_PATH)/scp_l1c.o
scp-y += $(SCP_VERSION_PATH)/scp_scpctl.o

ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/scp/include

ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/scp/cm4/


ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include/

ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/devfreq/
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include/mt-plat/
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include/spm/
ccflags-y += -I$(DEVICE_MODULES_PATH)/include/linux/mfd/mt6358/
