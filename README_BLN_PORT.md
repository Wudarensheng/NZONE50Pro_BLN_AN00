# BLN-AN00 (MT6833) 4.19.191 内核移植

## 来源

| 角色 | 仓库 | 提交 |
|---|---|---|
| 基础内核源码 (4.19.191) | `MiCode/Xiaomi_Kernel_OpenSource` 分支 `light-u-oss` | `a40ceab89` |
| MTK BSP 参考 (4.14.186) | `zmf209/kernel_oppo` 分支 `main/4.14.186` | `e77e0d1f` |
| 目标设备基线 | `boot.img` / `dtbo.img` / `super.img` 原厂提取 | `boot.img` sha256 `2cb8f2ad…` |

目标设备：BLN-AN00（MT6833，平台名 `mt6853`），原厂内核 4.14.186，
system/vendor 为带 LZ4 0-padding 压缩的 EROFS（layout 3 / COMPACTED_2B），
原厂使用 DRM_MEDIATEK + DRM panel，不启用 `CONFIG_MTK_FB` / `CONFIG_MTK_LCM`。

## 移植改动

1. **EROFS**：从 OPPO 4.14 BSP 移植 `fs/erofs`（支持固定大小输出压缩、
   `COMPACTED_2B`），替换 Xiaomi 树中旧的 `drivers/staging/erofs`；
   补充 4.19 缺失的 `EROFS_SUPER_MAGIC_V1` 与 `attach/detach_page_private` 兼容实现。
2. **defconfig**：新增 `arch/arm64/configs/bln_an00_defconfig`（基于 `light_defconfig`，
   按 BLN 原厂配置调整：关闭 LTO/CFI、MODULE_SIG、Xiaomi MIHW/MILLET/FT8722/NT36672C 触控，
   启用 EROFS、binderfs、BLN 三个 DRM panel：nt35695B / td4330 / ft8756）。
3. **DTS**：新增 `arch/arm64/boot/dts/mediatek/bln_an00.dts` 与 `bln_an00/cust.dtsi`：
   - 基于 4.19 `mt6833.dts` 基础 DTB + 板级 overlay；
   - 补齐原厂 `dtbo.img` 4 个 overlay 所需的 80 个 `__fixups__` 标签（27 个桩节点）；
   - 合入原厂 `firmware/android/{vbmeta,fstab}` 节点；
   - CI 中用原厂 4 个 dtbo 逐个 `fdtoverlay` 验证，叠加后可得到
     `huawei_thp@10`、`bq25970@65`、`firmware/android/fstab` 等节点。
4. **构建修复**：
   - 修复 `teei/Makefile.include` 路径（`drivers/misc/mediatek/teei` → `drivers/tee/teei`）；
   - 全局加入 MTK ION 头文件路径（`drivers/staging/android/mtk_ion{,/mtk}`）与 `ext_disp/mt6833`；
   - 为 Xiaomi 专用符号 `is_fts_fisrt_esd`、`ov02b1b_read_otp_info`、`sc202cs_read_otp_info` 提供 weak 兜底。
5. **CI / 打包**：
   - `.github/workflows/build-bln.yml`：clang 11 (6443078) + GCC 4.9，构建 `Image.gz`、DTB、校验 dtbo 叠加、
     用 `scripts/bln_pack_boot.py` 生成 header v2 + MTK DTB table 的 `boot_bln_an00.img`；
   - 工具链与 ccache 均做 Actions cache。

6. **显示（BLN ILI7807S + 背光/偏压 IC）**：
   - 新增 `drivers/gpu/drm/panel/panel-bln-ili7807-vdo.c`：ILI7807S 1080x2388
     3-lane CPHY VDO 面板，60/90Hz 双模式，on/off 初始化序列取自原厂 dtbo
     （`lcd_kit_bln_201_208_6p7` 为默认，`202_210_6p7` 可通过 `bln,variant` 或
     `panel-bln-ili7807-vdo.variant=1` 切换；LK 写入 DT 的 `lcd_panel_type` 会优先采用）。
   - 背光/偏压 IC（KTZ8864 / LM36274 / RT4831，I2C6@0x11，hw_en GPIO136）由面板驱动
     直接控制：上电写偏压/背光配置（VSP/VSN 5.5V），亮度经
     `leds-mtk-disp` → `DSI_SET_BL` → `set_backlight_cmdq` 写 11-bit 亮度寄存器。
   - DTS：`dsi0` 替换为 `panel@0`（`bln,ili7807,vdo`），`mipi_tx_config0` 切到
     `mediatek,mt6873-mipi-tx-cphy`；兼容原厂 dtbo 叠加（`kit_panel_common` /
     空 `reg` 占位属性）。

## 构建产物

CI 通过 run：`51325144273`（提交 `d75a7455`），artifact `bln-an00-4.19.191`：

- `Image.gz` / `Image`：Linux 4.19.191+，clang 11.0.1 + LLD，ARM64 Image
- `bln_an00.dtb`：192451 B，1024 节点，含 `/firmware/android/fstab` 与全部 dtbo 标签
- `boot_bln_an00.img`：13,563,904 B（kernel gzip + MTK DTB table，无 AVB footer）

## 已知限制（未实机验证）

- **显示**：已用自写 panel 驱动替代原占位面板（见「移植改动 6」），TWRP 亮度走
  `/sys/class/leds/lcd-backlight/brightness`（`leds-mtk-disp`）。
- **Huawei 私有驱动缺失**：`huawei_thp` 触控、Huawei charger/battery 等不在两份
  开源参考树中，触控/充电/HAL 相关功能暂不可用。
- **Mali GPU**：树中为 r32p1，原厂用户态为 r25p0，可能存在版本不匹配。
- **vendor 4.14 模块**（fpsgo.ko / kheaders.ko / met.ko）vermagic 不兼容 4.19，无法加载；
  已关闭 MODULE_SIG_FORCE 以便后续自编模块。
- **AVB**：`boot_bln_an00.img` 未做 AVB 签名，需要设备解锁并关闭校验或自行重签。
- 相机 `CUSTOM_KERNEL_IMGSENSOR=""`（原厂传感器驱动不在树中）。
- 未连接实机，尚未验证能否通过 first-stage init / 进入系统。
