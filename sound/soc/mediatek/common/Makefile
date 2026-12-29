# SPDX-License-Identifier: GPL-2.0
# platform driver
snd-soc-mtk-common-y := mtk-dsp-sof-common.o mtk-soundcard-driver.o
snd-soc-mtk-common-y += mtk-dai-adda-common.o
ifneq ($(CONFIG_FIRE_MTK_SOUND),y)
snd-soc-mtk-common-y += mtk-afe-platform-driver.o mtk-afe-fe-dai.o
endif

obj-$(CONFIG_SND_SOC_MEDIATEK) += snd-soc-mtk-common.o

obj-$(CONFIG_SND_SOC_MTK_BTCVSD) += mtk-btcvsd.o
