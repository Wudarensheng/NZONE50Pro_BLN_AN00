# NZONE 50 Pro (BLN-AN00 / MT6833) 内核与 Recovery 移植

本仓库记录 **NZONE 50 Pro（型号 BLN-AN00，联发科 MT6833 / Dimensity 700，平台名 `mt6853`）**
的 4.19.191 内核移植与 TWRP recovery 移植。

原厂系统为 Android 11（SDK 30），原厂内核 4.14.186+（clang 11.0.1 / ThinLTO / CFI），
system / vendor / odm / hw_product / cust 位于 `super` 动态分区中，文件系统为
**EROFS（LZ4 0-padding + COMPACTED_2B 压缩，layout 3）**；无 A/B 槽位，启动链为
`boot.img`（仅内核 + MTK DTB table，`ramdisk_size=0`）+ 独立 `ramdisk.img`，
recovery 侧为 `recovery.img`（内核）+ `recovery_ramdisk.img`（约 30.6 MB ramdisk）。

## 分支说明

| 分支 | 内容 |
|---|---|
| `main` | 本说明文档 |
| `bln-4.19.191` | 4.19.191 内核源码移植（基于 Xiaomi `light-u-oss`，以 OPPO 4.14.186 内核作 MTK BSP 参考）+ GitHub Actions 构建 |
| `twrp` | TWRP recovery 移植：`device/nzone/bln_an00` 设备树、预编译 4.19.191 内核/DTB、打包脚本与 CI 构建 |

## 分支 `bln-4.19.191`：4.19.191 内核移植

- **基础源码**：`MiCode/Xiaomi_Kernel_OpenSource` 分支 `light-u-oss`，提交 `a40ceab89`（4.19.191）。
- **BSP 参考**：`zmf209/kernel_oppo` 分支 `main/4.14.186`，提交 `e77e0d1f`。
- **关键改动**：
  1. **EROFS**：从 OPPO 4.14 移植 `fs/erofs`（支持固定大小输出压缩与 `COMPACTED_2B`），
     替换旧的 `drivers/staging/erofs`；补齐 `EROFS_SUPER_MAGIC_V1`、
     `attach/detach_page_private` 的 4.19 兼容实现。
  2. **defconfig**：新增 `arch/arm64/configs/bln_an00_defconfig`，关闭 LTO/CFI、MODULE_SIG、
     Xiaomi MIHW/MILLET、FT8722/NT36672C 触控、legacy `MTK_FB`/`MTK_LCM`；
     启用 EROFS、binderfs、`DRM_MEDIATEK` 及 BLN 三个 DRM panel
     （nt35695B / td4330 / ft8756）。
  3. **DTS**：新增 `bln_an00.dts` + `bln_an00/cust.dtsi`，基于 4.19 `mt6833.dts` 基础 DTB，
     补齐原厂 `dtbo.img` 4 个 overlay 所需的 80 个 `__fixups__` 标签（27 个桩节点），
     并合入原厂 `firmware/android/{vbmeta,fstab}`。
  4. **编译修复**：修正 `teei/Makefile.include` 路径、全局加入 MTK ION 与 `ext_disp/mt6833`
     头文件路径；为 Xiaomi 专用符号提供 weak 兜底。
  5. **CI**：`.github/workflows/build-bln.yml`，clang 11 (6443078) + GCC 4.9，
     工具链与 ccache 缓存；产出 `Image.gz`、`bln_an00.dtb`、
     `boot_bln_an00.img`（header v2 + MTK DTB table），并在 CI 中用原厂 4 个 dtbo
     逐个 `fdtoverlay` 校验。
- **已验证**：Linux `4.19.191+` ARM64 Image；DTB 1024 节点、含全部 dtbo 标签与
  `/firmware/android/fstab`；`boot_bln_an00.img` 内嵌 DTB 与 `bln_an00.dtb` 一致；
  原厂 dtbo 叠加后可得到 `huawei_thp@10`、`bq25970@65` 等节点。
- 详细说明见该分支根目录 `README_BLN_PORT.md`。

## 分支 `twrp`：TWRP Recovery 移植

- 设备树：`device/nzone/bln_an00`（TWRP 12.1 minimal manifest）。
- 内核：复用本仓库 `bln-4.19.191` 移植出的 `Image.gz` 与 `bln_an00.dtb`。
- 分区/fstab 按 BLN-AN00 原厂布局：`super` 动态分区（system/vendor/odm/hw_product/cust，EROFS）、
  `userdata`（f2fs）、`cache`/`metadata`/`persist`/`nvdata` 等。
- 打包同时输出（GitHub Actions `twrp` 分支 workflow 已构建成功，run `51349128363`）：
  - `recovery_bln_an00.img`（34.6 MB）：合并式 recovery（内核 + TWRP ramdisk + DTBO table + MTK DTB table）
  - `recovery_ramdisk_bln_an00.img`（20.7 MB）：仅 ramdisk（header v0，对应原厂 `recovery_ramdisk` 分区）
  - `recovery_kernel_bln_an00.img`（14.0 MB）：仅内核 + 原厂 fstab ramdisk + DTBO/DTB table（对应原厂 `recovery` 分区）
- 推荐刷入方式与原厂布局一致：`recovery_kernel_bln_an00.img` → `recovery` 分区，
  `recovery_ramdisk_bln_an00.img` → `recovery_ramdisk` 分区。
- 已知缺口：原厂触控驱动 `huawei_thp` 未开源、4.19 树中缺失，触摸不可用；
  Huawei beanpod keymaster/gatekeeper 未打包，`/data` FBE 解密不可用。
- 详细说明与构建方式见 `twrp` 分支的 `README.md`。

## 已知限制

- Huawei/荣耀私有驱动不在开源参考树中：`huawei_thp` 触控、Huawei charger/battery、
  `LCD_KIT`（`kit_panel_common`）缺失；显示走标准 DRM panel 路径，触控/充电及对应 HAL 不可用。
- Mali 内核驱动为 r32p1，原厂用户态为 r25p0，可能版本不匹配。
- 原厂 vendor 的 4.14 模块（`fpsgo.ko` / `kheaders.ko` / `met.ko`）vermagic 不兼容 4.19，无法加载。
- 构建产物未做 AVB 签名，刷入需设备解锁并关闭校验或自行重签。
- 相机 `CUSTOM_KERNEL_IMGSENSOR=""`（原厂传感器驱动不在树中）。
- 尚未进行实机验证。
