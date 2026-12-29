# SPDX-License-Identifier: GPL-2.0

ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/elliptic
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/scp/include

obj-$(CONFIG_MTK_ELLIPTIC_USND_PROXIMITY) += elliptic-ultrasound.o
elliptic-ultrasound-y := elliptic.o elliptic_mixer_controls.o elliptic_sysfs.o
elliptic-ultrasound-y += io_modules/mtk/elliptic_data_mtk_io.o
