LOCAL_PATH := $(call my-dir)

ifeq ($(TARGET_DEVICE),bln_an00)
include $(call all-subdir-makefiles,$(LOCAL_PATH))
endif
