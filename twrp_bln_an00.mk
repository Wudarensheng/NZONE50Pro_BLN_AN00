BLN_DEVICE_PATH := device/nzone/bln_an00

# Inherit from those products. Most specific first.
$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/base.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/gsi_keys.mk)

# Inherit from bln_an00 device
$(call inherit-product, $(BLN_DEVICE_PATH)/device.mk)

# Inherit common TWRP configuration
$(call inherit-product, vendor/twrp/config/common.mk)

# Recovery root overlay (fstab, twrp.flags, init rc files)
PRODUCT_COPY_FILES += \
    $(call find-copy-subdir-files,*,$(BLN_DEVICE_PATH)/recovery/root,recovery/root)

# Device identifier (must come after all inclusions)
PRODUCT_DEVICE := bln_an00
PRODUCT_NAME := twrp_bln_an00
PRODUCT_BRAND := NZONE
PRODUCT_MODEL := NZONE 50 Pro
PRODUCT_MANUFACTURER := NZONE
PRODUCT_RELEASE_NAME := bln_an00
