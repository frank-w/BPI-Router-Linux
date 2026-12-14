subdir-ccflags-y += -Werror -Wno-error=missing-prototypes \
	-I$(srctree)/drivers/misc/mediatek/include/mt-plat

#ifneq ($(filter "MT6620E3",$(CONFIG_MTK_COMBO_CHIP)),)
#	obj-y   +=  combo/
#endif
#ifneq ($(filter "MT6628",$(CONFIG_MTK_COMBO_CHIP)),)
#	subdir-ccflags-y += -D MT6628
#	subdir-ccflags-y += -D MERGE_INTERFACE_SUPPORT
#	obj-y   +=  combo/
#endif
#ifneq ($(filter "MT6630",$(CONFIG_MTK_COMBO_CHIP)),)
#	subdir-ccflags-y += -D MT6630
#ifneq ($(CONFIG_ARCH_MT2601),y)
#	subdir-ccflags-y += -D MERGE_INTERFACE_SUPPORT
#endif
#	obj-y   +=  combo/
#endif
ifneq ($(filter CONSYS_%,$(CONFIG_MTK_COMBO_CHIP)),)
	obj-y   +=  conn_soc/
endif

ifneq ($(filter CONSYS_7623,$(CONFIG_MTK_COMBO_CHIP)),)
# The 7623 WMT core is initialized by its WLAN/BT consumers.
else
obj-y   +=  common_detect/
endif
