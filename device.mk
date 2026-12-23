DEVICE_PATH := device/nzone/bln_an00

# Android 12.1 / API 31 (TWRP minimal manifest twrp-12.1)
PRODUCT_SHIPPING_API_LEVEL := 31
PRODUCT_TARGET_VNDK_VERSION := 31

# Dynamic partitions
PRODUCT_USE_DYNAMIC_PARTITIONS := true

# Soong namespaces
PRODUCT_SOONG_NAMESPACES += $(DEVICE_PATH)

# Extra packages needed in recovery
PRODUCT_PACKAGES += \
    libion
