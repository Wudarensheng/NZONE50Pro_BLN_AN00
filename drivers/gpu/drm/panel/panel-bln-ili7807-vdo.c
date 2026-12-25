// SPDX-License-Identifier: GPL-2.0
/*
 * BLN-AN00 (NZONE 50 Pro, MT6833) panel driver
 *
 * ILI7807S 1080x2388 3-lane CPHY VDO panel, with external
 * backlight/bias IC (KTZ8864 / LM36274 / RT4831 @ I2C 0x11).
 *
 * Panel init sequences and bias/backlight register values are taken from
 * the stock dtbo (lcd_kit_bln_201_208_6p7 / lcd_kit_bln_202_210_6p7 and
 * the ktz8864/lm36274/rt4831 nodes).
 */

#include <linux/backlight.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/slab.h>

#include <drm/drmP.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_panel.h>

#include <video/mipi_display.h>
#include <video/of_videomode.h>
#include <video/videomode.h>

#include "../mediatek/mtk_panel_ext.h"
#include "../mediatek/mtk_log.h"
#include "../mediatek/mtk_drm_graphics_base.h"

#define BLN_BL_ADDR		0x11
#define BLN_BL_DEFAULT_LEVEL	0x3ff

/* bias / backlight IC registers */
#define BLN_REG_BL_CONFIG_1	0x02
#define BLN_REG_BL_CONFIG_2	0x03
#define BLN_REG_BL_LSB		0x04
#define BLN_REG_BL_MSB		0x05
#define BLN_REG_AUTO_FREQ_LOW	0x06
#define BLN_REG_AUTO_FREQ_HIGH	0x07
#define BLN_REG_BL_ENABLE	0x08
#define BLN_REG_BIAS_CONFIG_1	0x09
#define BLN_REG_BIAS_CONFIG_2	0x0a
#define BLN_REG_BIAS_CONFIG_3	0x0b
#define BLN_REG_LCM_BOOST	0x0c
#define BLN_REG_VPOS		0x0d
#define BLN_REG_VNEG		0x0e
#define BLN_REG_BL_OPTION_1	0x10
#define BLN_REG_BL_OPTION_2	0x11
#define BLN_REG_RT_HIDDEN_F0	0xf0
#define BLN_REG_RT_HIDDEN_B1	0xb1

#define BLN_MASK_BL_LSB		0x07

/* dimming state machine (mirrors vendor ktz8864_dync_dimming_config) */
#define BLN_DIM_ON		0
#define BLN_DIM_OFF		1
#define BLN_DIM_CONFIGURED	2

struct bln_cmd {
	u8 dtype;
	u8 dlen;
	u8 data[8];
	u16 wait;
	u8 waittype;	/* 0: us, 1: ms */
};

struct bln_reg_val {
	u8 reg;
	u8 val;
};

/* ------------------------------------------------------------------ */
/* panel init sequences (decoded from stock dtbo)                      */
/* ------------------------------------------------------------------ */

static const struct bln_cmd bln_on_cmds_201[] = {
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x06 }, 0, 0 },
	{ 0x15, 2, { 0x3e, 0xe2 }, 0, 0 },
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x08 }, 0, 0 },
	{ 0x29, 3, { 0xfd, 0x00, 0x9f }, 0, 0 },
	{ 0x15, 2, { 0xe1, 0xe1 }, 0, 0 },
	{ 0x29, 3, { 0xfd, 0x00, 0x00 }, 0, 0 },
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x07 }, 0, 0 },
	{ 0x15, 2, { 0x29, 0x80 }, 0, 0 },
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x02 }, 0, 0 },
	{ 0x15, 2, { 0x1b, 0x01 }, 0, 0 },
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x06 }, 0, 0 },
	{ 0x15, 2, { 0x4d, 0x80 }, 0, 0 },
	{ 0x15, 2, { 0x4e, 0x64 }, 0, 0 },
	{ 0x15, 2, { 0xc7, 0x05 }, 0, 0 },
	{ 0x15, 2, { 0x48, 0x09 }, 0, 0 },
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x00 }, 0, 0 },
	{ 0x15, 2, { 0x35, 0x00 }, 0, 0 },
	{ 0x15, 2, { 0x11, 0x00 }, 120, 1 },
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x07 }, 0, 0 },
	{ 0x15, 2, { 0x82, 0x13 }, 0, 1 },
	{ 0x15, 2, { 0x7f, 0xec }, 0, 1 },
	{ 0x15, 2, { 0x7d, 0x7e }, 0, 1 },
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x1e }, 0, 0 },
	{ 0x15, 2, { 0x65, 0x0b }, 0, 1 },
	{ 0x15, 2, { 0x66, 0xfe }, 0, 1 },
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x0b }, 0, 0 },
	{ 0x15, 2, { 0xc6, 0x85 }, 0, 1 },
	{ 0x15, 2, { 0xc7, 0x7a }, 0, 1 },
	{ 0x15, 2, { 0xc8, 0x04 }, 0, 1 },
	{ 0x15, 2, { 0xc9, 0x04 }, 0, 1 },
	{ 0x15, 2, { 0xca, 0x89 }, 0, 1 },
	{ 0x15, 2, { 0xcb, 0x89 }, 0, 1 },
	{ 0x15, 2, { 0xd8, 0x44 }, 0, 1 },
	{ 0x15, 2, { 0xd9, 0x94 }, 0, 1 },
	{ 0x15, 2, { 0xda, 0x03 }, 0, 1 },
	{ 0x15, 2, { 0xdb, 0x03 }, 0, 1 },
	{ 0x15, 2, { 0xdc, 0x72 }, 0, 1 },
	{ 0x15, 2, { 0xdd, 0x72 }, 0, 1 },
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x00 }, 0, 0 },
	{ 0x15, 2, { 0x29, 0x00 }, 50, 1 },
};

static const struct bln_cmd bln_off_cmds_201[] = {
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x00 }, 1, 1 },
	{ 0x15, 2, { 0x28, 0x00 }, 20, 1 },
	{ 0x15, 2, { 0x10, 0x00 }, 120, 1 },
};

static const struct bln_cmd bln_on_cmds_202[] = {
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x06 }, 0, 0 },
	{ 0x15, 2, { 0x3e, 0xe2 }, 0, 0 },
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x08 }, 0, 0 },
	{ 0x29, 3, { 0xfd, 0x00, 0x9f }, 0, 0 },
	{ 0x15, 2, { 0xe1, 0xe1 }, 0, 0 },
	{ 0x29, 3, { 0xfd, 0x00, 0x00 }, 0, 0 },
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x07 }, 0, 0 },
	{ 0x15, 2, { 0x29, 0x80 }, 0, 0 },
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x02 }, 0, 0 },
	{ 0x15, 2, { 0x1b, 0x01 }, 0, 0 },
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x00 }, 0, 0 },
	{ 0x15, 2, { 0x35, 0x00 }, 0, 0 },
	{ 0x05, 1, { 0x11 }, 120, 1 },
	{ 0x05, 1, { 0x29 }, 50, 1 },
	{ 0x29, 4, { 0xff, 0x78, 0x07, 0x06 }, 0, 0 },
	{ 0x15, 2, { 0x4d, 0x80 }, 0, 0 },
	{ 0x15, 2, { 0x4e, 0x64 }, 0, 0 },
	{ 0x15, 2, { 0xc7, 0x05 }, 0, 0 },
	{ 0x15, 2, { 0x48, 0x09 }, 0, 0 },
};

static const struct bln_cmd bln_off_cmds_202[] = {
	{ 0x05, 1, { 0x28 }, 20, 1 },
	{ 0x05, 1, { 0x10 }, 120, 1 },
};

/* ------------------------------------------------------------------ */
/* bias / backlight IC register tables                                 */
/* ------------------------------------------------------------------ */

/* KTZ8864 and LM36274 share the same register map and values */
static const struct bln_reg_val bln_ktz_init[] = {
	{ BLN_REG_BL_CONFIG_1, 0x30 },
	{ BLN_REG_BL_CONFIG_2, 0x85 },
	{ BLN_REG_BL_LSB, 0x00 },
	{ BLN_REG_BL_MSB, 0x00 },
	{ BLN_REG_AUTO_FREQ_LOW, 0x99 },
	{ BLN_REG_AUTO_FREQ_HIGH, 0xac },
	{ BLN_REG_BIAS_CONFIG_2, 0x91 },
	{ BLN_REG_BIAS_CONFIG_3, 0x00 },
	{ BLN_REG_LCM_BOOST, 0x2e },
	{ BLN_REG_VPOS, 0x1e },		/* 5.5V */
	{ BLN_REG_VNEG, 0x1e },		/* 5.5V */
	{ BLN_REG_BL_OPTION_1, 0x06 },
	{ BLN_REG_BL_OPTION_2, 0x76 },
	{ BLN_REG_BIAS_CONFIG_1, 0x99 },
	{ BLN_REG_BL_ENABLE, 0x1f },
};

static const struct bln_reg_val bln_rt4831_init[] = {
	{ BLN_REG_BL_CONFIG_1, 0x30 },
	{ BLN_REG_BL_CONFIG_2, 0x85 },
	{ BLN_REG_BL_LSB, 0x00 },
	{ BLN_REG_BL_MSB, 0x00 },
	{ BLN_REG_AUTO_FREQ_LOW, 0x15 },
	{ BLN_REG_AUTO_FREQ_HIGH, 0x22 },
	{ BLN_REG_BIAS_CONFIG_2, 0x91 },
	{ BLN_REG_BIAS_CONFIG_3, 0x00 },
	{ BLN_REG_LCM_BOOST, 0x2e },
	{ BLN_REG_VPOS, 0x1e },		/* 5.5V */
	{ BLN_REG_VNEG, 0x1e },		/* 5.5V */
	{ BLN_REG_BL_OPTION_1, 0x06 },
	{ BLN_REG_BL_OPTION_2, 0x76 },
	{ BLN_REG_BIAS_CONFIG_1, 0x99 },
	{ BLN_REG_RT_HIDDEN_F0, 0x69 },
	{ BLN_REG_RT_HIDDEN_B1, 0x6c },
	{ BLN_REG_BL_ENABLE, 0x1f },
};

struct bln_panel {
	struct device *dev;
	struct drm_panel panel;
	struct gpio_desc *reset_gpio;
	struct gpio_desc *bl_en_gpio;
	struct i2c_adapter *bl_adap;
	struct mutex lock;
	int variant;		/* 0: 201_208, 1: 202_210 */
	int bl_chip;		/* 0: ktz8864/lm36274, 1: rt4831 */
	int bl_level;
	int dim_state;
	bool prepared;
	bool enabled;
	int error;
};

static struct bln_panel *g_bln;
static int bln_variant = 0;

static inline struct bln_panel *panel_to_bln(struct drm_panel *panel)
{
	return container_of(panel, struct bln_panel, panel);
}

/* ------------------------------------------------------------------ */
/* DSI command helpers                                                 */
/* ------------------------------------------------------------------ */

static void bln_dcs_write(struct bln_panel *ctx, u8 dtype,
			  const u8 *data, size_t len)
{
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);
	ssize_t ret;

	if (ctx->error < 0)
		return;

	if (dtype == 0x29 || dtype == 0x13 || dtype == 0x04 ||
	    dtype == 0x14 || dtype == 0x24)
		ret = mipi_dsi_generic_write(dsi, data, len);
	else
		ret = mipi_dsi_dcs_write_buffer(dsi, data, len);

	if (ret < 0) {
		dev_err(ctx->dev, "dsi write dtype 0x%02x failed: %zd\n",
			dtype, ret);
		ctx->error = ret;
	}
}

static void bln_send_cmds(struct bln_panel *ctx, const struct bln_cmd *cmds,
			  int count)
{
	int i;

	for (i = 0; i < count; i++) {
		const struct bln_cmd *c = &cmds[i];

		bln_dcs_write(ctx, c->dtype, c->data, c->dlen);
		if (c->wait) {
			if (c->waittype == 1)
				msleep(c->wait);
			else
				udelay(c->wait);
		}
		if (ctx->error < 0)
			break;
	}
}

/* ------------------------------------------------------------------ */
/* I2C backlight / bias IC                                             */
/* ------------------------------------------------------------------ */

static int bln_i2c_write(struct bln_panel *ctx, u8 reg, u8 val)
{
	struct i2c_msg msg;
	u8 buf[2] = { reg, val };
	int ret;

	msg.addr = BLN_BL_ADDR;
	msg.flags = 0;
	msg.len = 2;
	msg.buf = buf;

	ret = i2c_transfer(ctx->bl_adap, &msg, 1);
	if (ret != 1) {
		dev_dbg(ctx->dev, "i2c write 0x%02x=0x%02x failed: %d\n",
			reg, val, ret);
		return ret < 0 ? ret : -EIO;
	}
	return 0;
}

static int bln_i2c_read(struct bln_panel *ctx, u8 reg, u8 *val)
{
	struct i2c_msg msgs[2];
	u8 buf[1] = { reg };
	int ret;

	msgs[0].addr = BLN_BL_ADDR;
	msgs[0].flags = 0;
	msgs[0].len = 1;
	msgs[0].buf = buf;
	msgs[1].addr = BLN_BL_ADDR;
	msgs[1].flags = I2C_M_RD;
	msgs[1].len = 1;
	msgs[1].buf = val;

	ret = i2c_transfer(ctx->bl_adap, msgs, 2);
	if (ret != 2)
		return ret < 0 ? ret : -EIO;
	return 0;
}

static int bln_detect_variant(struct bln_panel *ctx, int fallback)
{
	struct device_node *np;
	const char *type = NULL;
	int variant = fallback;

	/* LK records the detected panel type in DT at boot */
	np = of_find_compatible_node(NULL, NULL, "huawei,lcd_panel_type");
	if (np) {
		if (!of_property_read_string(np, "lcd_panel_type", &type) &&
		    type) {
			if (strstr(type, "202_210"))
				variant = 1;
			else if (strstr(type, "201_208"))
				variant = 0;
			dev_info(ctx->dev, "panel type from DT: %s -> variant %d\n",
				 type, variant);
		}
		of_node_put(np);
	}
	return variant;
}

static int bln_detect_chip(struct bln_panel *ctx)
{
	struct device_node *np;
	const char *name = NULL;
	u8 val = 0;
	int ret;

	/* LK recognizes the bias IC at boot and may record its name in DT */
	np = of_find_compatible_node(NULL, NULL, "huawei,lcd_panel_type");
	if (np) {
		ret = of_property_read_string(np, "lcd_bias_ic_name", &name);
		of_node_put(np);
		if (!ret && name) {
			dev_info(ctx->dev, "bias ic from DT: %s\n", name);
			if (strstr(name, "rt4831"))
				return 1;
			return 0;
		}
	}

	/* RT4831 hidden register probe */
	ret = bln_i2c_write(ctx, BLN_REG_RT_HIDDEN_F0, 0x69);
	if (!ret) {
		ret = bln_i2c_read(ctx, BLN_REG_RT_HIDDEN_F0, &val);
		if (!ret && val == 0x69) {
			dev_info(ctx->dev, "detected rt4831 bias ic\n");
			return 1;
		}
	}

	dev_info(ctx->dev, "assuming ktz8864/lm36274 bias ic\n");
	return 0;
}

static void bln_bl_power_on(struct bln_panel *ctx)
{
	const struct bln_reg_val *tbl;
	int i, n;

	gpiod_set_value_cansleep(ctx->bl_en_gpio, 1);
	mdelay(5);

	if (ctx->bl_chip == 1) {
		tbl = bln_rt4831_init;
		n = ARRAY_SIZE(bln_rt4831_init);
	} else {
		tbl = bln_ktz_init;
		n = ARRAY_SIZE(bln_ktz_init);
	}
	for (i = 0; i < n; i++)
		bln_i2c_write(ctx, tbl[i].reg, tbl[i].val);

	ctx->dim_state = BLN_DIM_ON;
}

static void bln_bl_power_down(struct bln_panel *ctx)
{
	/* pull bias rails down */
	bln_i2c_write(ctx, BLN_REG_VPOS, 0x1e);
	bln_i2c_write(ctx, BLN_REG_VNEG, 0x1e);
	bln_i2c_write(ctx, BLN_REG_BIAS_CONFIG_1, 0x99);
	bln_i2c_write(ctx, BLN_REG_LCM_BOOST, 0x14);
	mdelay(80);

	/* reset backlight ic and release hw enable */
	bln_i2c_write(ctx, BLN_REG_BL_ENABLE, 0x80);
	bln_i2c_write(ctx, BLN_REG_BL_LSB, 0x00);
	bln_i2c_write(ctx, BLN_REG_BL_MSB, 0x00);

	gpiod_set_value_cansleep(ctx->bl_en_gpio, 0);
	ctx->bl_level = 0;
	ctx->dim_state = BLN_DIM_OFF;
}

static void bln_bl_dimming(struct bln_panel *ctx, int level)
{
	if (level == 0) {
		bln_i2c_write(ctx, BLN_REG_BL_CONFIG_2, 0x85);
		ctx->dim_state = BLN_DIM_OFF;
		return;
	}
	if (ctx->dim_state == BLN_DIM_OFF) {
		ctx->dim_state = BLN_DIM_ON;
	} else if (ctx->dim_state == BLN_DIM_ON) {
		bln_i2c_write(ctx, BLN_REG_BL_CONFIG_2, 0xd5);
		ctx->dim_state = BLN_DIM_CONFIGURED;
	}
}

static void bln_bl_set_level(struct bln_panel *ctx, int level)
{
	if (level < 0)
		level = 0;
	if (level > 0x7ff)
		level = 0x7ff;

	mutex_lock(&ctx->lock);
	if (!ctx->prepared) {
		ctx->bl_level = level;
		mutex_unlock(&ctx->lock);
		return;
	}

	bln_bl_dimming(ctx, level);
	bln_i2c_write(ctx, BLN_REG_BL_LSB, level & BLN_MASK_BL_LSB);
	bln_i2c_write(ctx, BLN_REG_BL_MSB, level >> 3);
	ctx->bl_level = level;
	mutex_unlock(&ctx->lock);
}

/* ------------------------------------------------------------------ */
/* drm_panel callbacks                                                 */
/* ------------------------------------------------------------------ */

static int bln_prepare(struct drm_panel *panel)
{
	struct bln_panel *ctx = panel_to_bln(panel);
	const struct bln_cmd *on_cmds;
	int on_cnt;

	if (ctx->prepared)
		return 0;

	dev_info(ctx->dev, "prepare (variant %s)\n",
		 ctx->variant ? "202_210_6p7" : "201_208_6p7");
	ctx->error = 0;

	bln_bl_power_on(ctx);

	/* reset pulse: high 1ms, low 5ms, high 10ms */
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	mdelay(1);
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	mdelay(5);
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	mdelay(10);

	if (ctx->variant) {
		on_cmds = bln_on_cmds_202;
		on_cnt = ARRAY_SIZE(bln_on_cmds_202);
	} else {
		on_cmds = bln_on_cmds_201;
		on_cnt = ARRAY_SIZE(bln_on_cmds_201);
	}
	bln_send_cmds(ctx, on_cmds, on_cnt);

	ctx->prepared = true;
	bln_bl_set_level(ctx, BLN_BL_DEFAULT_LEVEL);

	return ctx->error;
}

static int bln_unprepare(struct drm_panel *panel)
{
	struct bln_panel *ctx = panel_to_bln(panel);
	const struct bln_cmd *off_cmds;
	int off_cnt;

	if (!ctx->prepared)
		return 0;

	dev_info(ctx->dev, "unprepare\n");
	ctx->error = 0;

	if (ctx->variant) {
		off_cmds = bln_off_cmds_202;
		off_cnt = ARRAY_SIZE(bln_off_cmds_202);
	} else {
		off_cmds = bln_off_cmds_201;
		off_cnt = ARRAY_SIZE(bln_off_cmds_201);
	}
	bln_send_cmds(ctx, off_cmds, off_cnt);
	mdelay(1);

	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	bln_bl_power_down(ctx);

	ctx->prepared = false;
	return 0;
}

static int bln_enable(struct drm_panel *panel)
{
	struct bln_panel *ctx = panel_to_bln(panel);

	if (ctx->enabled)
		return 0;

	ctx->enabled = true;
	return 0;
}

static int bln_disable(struct drm_panel *panel)
{
	struct bln_panel *ctx = panel_to_bln(panel);

	if (!ctx->enabled)
		return 0;

	bln_bl_set_level(ctx, 0);
	ctx->enabled = false;
	return 0;
}

/* ------------------------------------------------------------------ */
/* display modes                                                       */
/* ------------------------------------------------------------------ */

/* 201_208_6p7: hfp 160, hbp 22, hsw 20 */
static const struct drm_display_mode bln_mode_201_60 = {
	.clock = 281912,
	.hdisplay = 1080,
	.hsync_start = 1080 + 160,
	.hsync_end = 1080 + 160 + 20,
	.htotal = 1080 + 160 + 20 + 22,
	.vdisplay = 2388,
	.vsync_start = 2388 + 1245,
	.vsync_end = 2388 + 1245 + 2,
	.vtotal = 2388 + 1245 + 2 + 30,
	.vrefresh = 60,
};

static const struct drm_display_mode bln_mode_201_90 = {
	.clock = 282681,
	.hdisplay = 1080,
	.hsync_start = 1080 + 160,
	.hsync_end = 1080 + 160 + 20,
	.htotal = 1080 + 160 + 20 + 22,
	.vdisplay = 2388,
	.vsync_start = 2388 + 30,
	.vsync_end = 2388 + 30 + 2,
	.vtotal = 2388 + 30 + 2 + 30,
	.vrefresh = 90,
};

/* 202_210_6p7: hfp 240, hbp 40, hsw 2 */
static const struct drm_display_mode bln_mode_202_60 = {
	.clock = 298278,
	.hdisplay = 1080,
	.hsync_start = 1080 + 240,
	.hsync_end = 1080 + 240 + 2,
	.htotal = 1080 + 240 + 2 + 40,
	.vdisplay = 2388,
	.vsync_start = 2388 + 1240,
	.vsync_end = 2388 + 1240 + 2,
	.vtotal = 2388 + 1240 + 2 + 20,
	.vrefresh = 60,
};

static const struct drm_display_mode bln_mode_202_90 = {
	.clock = 297869,
	.hdisplay = 1080,
	.hsync_start = 1080 + 240,
	.hsync_end = 1080 + 240 + 2,
	.htotal = 1080 + 240 + 2 + 40,
	.vdisplay = 2388,
	.vsync_start = 2388 + 20,
	.vsync_end = 2388 + 20 + 2,
	.vtotal = 2388 + 20 + 2 + 20,
	.vrefresh = 90,
};

static int bln_get_modes(struct drm_panel *panel)
{
	struct bln_panel *ctx = panel_to_bln(panel);
	const struct drm_display_mode *m60, *m90;
	struct drm_display_mode *mode;

	if (ctx->variant) {
		m60 = &bln_mode_202_60;
		m90 = &bln_mode_202_90;
	} else {
		m60 = &bln_mode_201_60;
		m90 = &bln_mode_201_90;
	}

	mode = drm_mode_duplicate(panel->drm, m60);
	if (!mode)
		return -ENOMEM;
	drm_mode_set_name(mode);
	mode->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
	drm_mode_probed_add(panel->connector, mode);

	mode = drm_mode_duplicate(panel->drm, m90);
	if (!mode)
		return -ENOMEM;
	drm_mode_set_name(mode);
	mode->type = DRM_MODE_TYPE_DRIVER;
	drm_mode_probed_add(panel->connector, mode);

	panel->connector->display_info.width_mm = 70;
	panel->connector->display_info.height_mm = 155;

	return 2;
}

static const struct drm_panel_funcs bln_drm_funcs = {
	.disable = bln_disable,
	.unprepare = bln_unprepare,
	.prepare = bln_prepare,
	.enable = bln_enable,
	.get_modes = bln_get_modes,
};

/* ------------------------------------------------------------------ */
/* MTK panel ext                                                       */
/* ------------------------------------------------------------------ */

#if defined(CONFIG_MTK_PANEL_EXT)
static struct mtk_panel_params ext_params_60 = {
	.pll_clk = 495,
	.data_rate = 990,
	.cust_esd_check = 0,
	.esd_check_enable = 1,
	.lcm_esd_check_table[0] = {
		.cmd = 0x0a, .count = 1, .para_list[0] = 0x9c,
	},
	.is_cphy = 1,
	.ssc_disable = 1,
	.physical_width_um = 70000,
	.physical_height_um = 155000,
	.lane_swap_en = 0,
	.dyn_fps = {
		.switch_en = 0,
	},
	.dyn = {
		.switch_en = 0,
	},
};

static struct mtk_panel_params ext_params_90 = {
	.pll_clk = 495,
	.data_rate = 990,
	.cust_esd_check = 0,
	.esd_check_enable = 1,
	.lcm_esd_check_table[0] = {
		.cmd = 0x0a, .count = 1, .para_list[0] = 0x9c,
	},
	.is_cphy = 1,
	.ssc_disable = 1,
	.physical_width_um = 70000,
	.physical_height_um = 155000,
	.lane_swap_en = 0,
	.dyn_fps = {
		.switch_en = 0,
	},
	.dyn = {
		.switch_en = 0,
	},
};

static int bln_setbacklight_cmdq(void *dsi, dcs_write_gce cb,
				 void *handle, unsigned int level)
{
	if (!g_bln)
		return -ENODEV;

	bln_bl_set_level(g_bln, level);
	return 0;
}

static int bln_ext_param_set(struct drm_panel *panel, unsigned int mode)
{
	struct mtk_panel_ext *ext = find_panel_ext(panel);

	if (mode == 0)
		ext->params = &ext_params_60;
	else if (mode == 1)
		ext->params = &ext_params_90;
	else
		return 1;

	return 0;
}

static int bln_ext_param_get(struct mtk_panel_params *ext_para,
			     unsigned int mode)
{
	if (mode == 0)
		ext_para = &ext_params_60;
	else if (mode == 1)
		ext_para = &ext_params_90;
	else
		return 1;

	return 0;
}

static int bln_panel_reset(struct drm_panel *panel, int on)
{
	struct bln_panel *ctx = panel_to_bln(panel);

	gpiod_set_value_cansleep(ctx->reset_gpio, on ? 1 : 0);
	return 0;
}

static struct mtk_panel_funcs ext_funcs = {
	.reset = bln_panel_reset,
	.set_backlight_cmdq = bln_setbacklight_cmdq,
	.ext_param_set = bln_ext_param_set,
	.ext_param_get = bln_ext_param_get,
};
#endif

/* ------------------------------------------------------------------ */
/* probe / remove                                                      */
/* ------------------------------------------------------------------ */

static int bln_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct bln_panel *ctx;
	struct device_node *bl_np;
	int ret;

	dev_info(dev, "bln ili7807 panel probe\n");

	ctx = devm_kzalloc(dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	mutex_init(&ctx->lock);
	ctx->dev = dev;
	mipi_dsi_set_drvdata(dsi, ctx);

	dsi->lanes = 3;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_SYNC_PULSE |
			  MIPI_DSI_MODE_LPM | MIPI_DSI_MODE_EOT_PACKET |
			  MIPI_DSI_CLOCK_NON_CONTINUOUS;

	ctx->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->reset_gpio)) {
		dev_err(dev, "cannot get reset gpio: %ld\n",
			PTR_ERR(ctx->reset_gpio));
		return PTR_ERR(ctx->reset_gpio);
	}

	ctx->bl_en_gpio = devm_gpiod_get(dev, "pm-enable", GPIOD_OUT_LOW);
	if (IS_ERR(ctx->bl_en_gpio)) {
		dev_err(dev, "cannot get bl enable gpio: %ld\n",
			PTR_ERR(ctx->bl_en_gpio));
		return PTR_ERR(ctx->bl_en_gpio);
	}

	bl_np = of_parse_phandle(dev->of_node, "bln,i2c-bus", 0);
	if (!bl_np) {
		dev_err(dev, "missing bln,i2c-bus property\n");
		return -EINVAL;
	}
	ctx->bl_adap = of_get_i2c_adapter_by_node(bl_np);
	of_node_put(bl_np);
	if (!ctx->bl_adap) {
		dev_info(dev, "backlight i2c bus not ready, defer\n");
		return -EPROBE_DEFER;
	}

	{
		u32 dt_variant = 0;

		ctx->variant = bln_variant;
		if (!of_property_read_u32(dev->of_node, "bln,variant",
					  &dt_variant))
			ctx->variant = dt_variant;
		ctx->variant = !!ctx->variant;
	}
	ctx->variant = bln_detect_variant(ctx, ctx->variant);

#if defined(CONFIG_MTK_PANEL_EXT)
	if (ctx->variant) {
		ext_params_60.pll_clk = 530;
		ext_params_60.data_rate = 1060;
		ext_params_90.pll_clk = 530;
		ext_params_90.data_rate = 1060;
	}
#endif

	ctx->bl_chip = bln_detect_chip(ctx);

	g_bln = ctx;

	drm_panel_init(&ctx->panel);
	ctx->panel.dev = dev;
	ctx->panel.funcs = &bln_drm_funcs;

	ret = drm_panel_add(&ctx->panel);
	if (ret < 0)
		goto err_put_adap;

#if defined(CONFIG_MTK_PANEL_EXT)
	ret = mtk_panel_ext_create(dev, &ext_params_60, &ext_funcs,
				   &ctx->panel);
	if (ret < 0)
		goto err_panel_remove;
#endif

	ret = mipi_dsi_attach(dsi);
	if (ret < 0) {
		dev_err(dev, "mipi_dsi_attach failed: %d\n", ret);
		goto err_panel_remove;
	}

	dev_info(dev, "bln ili7807 panel ready (variant %s, bl_chip %s)\n",
		 ctx->variant ? "202_210" : "201_208",
		 ctx->bl_chip ? "rt4831" : "ktz8864/lm36274");
	return 0;

err_panel_remove:
	drm_panel_remove(&ctx->panel);
err_put_adap:
	if (ctx->bl_adap)
		i2c_put_adapter(ctx->bl_adap);
	ctx->bl_adap = NULL;
	g_bln = NULL;
	return ret;
}

static int bln_remove(struct mipi_dsi_device *dsi)
{
	struct bln_panel *ctx = mipi_dsi_get_drvdata(dsi);

	mipi_dsi_detach(dsi);
	drm_panel_remove(&ctx->panel);
	if (ctx->bl_adap)
		i2c_put_adapter(ctx->bl_adap);
	g_bln = NULL;
	return 0;
}

static const struct of_device_id bln_of_match[] = {
	{ .compatible = "bln,ili7807,vdo" },
	/* the stock dtbo overlays panel@0 with compatible = "kit_panel_common" */
	{ .compatible = "kit_panel_common" },
	{ },
};
MODULE_DEVICE_TABLE(of, bln_of_match);

static struct mipi_dsi_driver bln_driver = {
	.probe = bln_probe,
	.remove = bln_remove,
	.driver = {
		.name = "panel-bln-ili7807-vdo",
		.owner = THIS_MODULE,
		.of_match_table = bln_of_match,
	},
};

module_mipi_dsi_driver(bln_driver);

module_param_named(variant, bln_variant, int, 0644);
MODULE_PARM_DESC(variant, "Panel variant: 0 = 201_208_6p7 (default), 1 = 202_210_6p7");

MODULE_AUTHOR("BLN-AN00 port");
MODULE_DESCRIPTION("BLN-AN00 ILI7807S VDO panel driver");
MODULE_LICENSE("GPL v2");
