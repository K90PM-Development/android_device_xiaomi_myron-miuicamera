#
# Copyright (C) 2023 The LineageOS Project
#
# SPDX-License-Identifier: Apache-2.0
#

# Inherit from the proprietary version
$(call inherit-product, vendor/xiaomi/myron-miuicamera/myron-miuicamera-vendor.mk)

# Camera
$(call soong_config_set_bool,camera,override_format_from_reserved,true)

# Hypsys_system
PRODUCT_PACKAGES += \
    vendor.xiaomi.hardware.misys-service

# Leica filter pipelines & camera overrides
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/camera/camxoverridesettings.txt:$(TARGET_COPY_OUT_ODM)/etc/camera/camxoverridesettings.txt \
    $(LOCAL_PATH)/configs/camera/xiaomi/dualbokehpreview.json:$(TARGET_COPY_OUT_ODM)/etc/camera/xiaomi/dualbokehpreview.json \
    $(LOCAL_PATH)/configs/camera/xiaomi/dualbokehsnapshot.json:$(TARGET_COPY_OUT_ODM)/etc/camera/xiaomi/dualbokehsnapshot.json \
    $(LOCAL_PATH)/configs/camera/xiaomi/leicasnapshot.json:$(TARGET_COPY_OUT_ODM)/etc/camera/xiaomi/leicasnapshot.json \
    $(LOCAL_PATH)/configs/camera/xiaomi/manualpreview.json:$(TARGET_COPY_OUT_ODM)/etc/camera/xiaomi/manualpreview.json \
    $(LOCAL_PATH)/configs/camera/xiaomi/manualsnapshot.json:$(TARGET_COPY_OUT_ODM)/etc/camera/xiaomi/manualsnapshot.json \
    $(LOCAL_PATH)/configs/camera/xiaomi/mivivendorstreamconfig.json:$(TARGET_COPY_OUT_ODM)/etc/camera/xiaomi/mivivendorstreamconfig.json \
    $(LOCAL_PATH)/configs/camera/xiaomi/satburstsnapshot.json:$(TARGET_COPY_OUT_ODM)/etc/camera/xiaomi/satburstsnapshot.json \
    $(LOCAL_PATH)/configs/camera/xiaomi/satpreview.json:$(TARGET_COPY_OUT_ODM)/etc/camera/xiaomi/satpreview.json \
    $(LOCAL_PATH)/configs/camera/xiaomi/satsnapshot.json:$(TARGET_COPY_OUT_ODM)/etc/camera/xiaomi/satsnapshot.json

# Watermark region
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/init.miuicamera.rc:$(TARGET_COPY_OUT_SYSTEM_EXT)/etc/init/init.miuicamera.rc

# Public libraries
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/public.libraries-xiaomi.txt:$(TARGET_COPY_OUT_SYSTEM)/etc/public.libraries-xiaomi.txt

# Priv-app permission
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/privapp-permissions-miuicamera.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/privapp-permissions-miuicamera.xml

# Soong namespaces
PRODUCT_SOONG_NAMESPACES += \
    $(LOCAL_PATH)

# Sysconfig
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/miuicamera-hiddenapi-package-allowlist.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/sysconfig/miuicamera-hiddenapi-package-allowlist.xml
