// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2021 Stephan Gerhold
 *
 * Register definitions/sequences taken from various tfa98xx kernel drivers:
 * Copyright (C) 2014-2020 NXP Semiconductors, All Rights Reserved.
 * Copyright (C) 2013 Sony Mobile Communications Inc.
 */

#include <linux/bitfield.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>
#include <sound/soc.h>

#define TFA989X_STATUSREG		0x00
#define TFA989X_BATTERYVOLTAGE		0x01
#define TFA989X_TEMPERATURE		0x02
#define TFA989X_REVISIONNUMBER		0x03
#define TFA989X_REVISIONNUMBER_REV_MSK	GENMASK(7, 0)	/* device revision */
#define TFA989X_I2SREG			0x04
#define TFA989X_I2SREG_RCV		2	/* receiver mode */
#define TFA989X_I2SREG_CHSA		6	/* amplifier input select */
#define TFA989X_I2SREG_CHSA_MSK		GENMASK(7, 6)
#define TFA989X_I2SREG_I2SSR		12	/* sample rate */
#define TFA989X_I2SREG_I2SSR_MSK	GENMASK(15, 12)
#define TFA989X_BAT_PROT		0x05
#define TFA989X_AUDIO_CTR		0x06
#define TFA989X_AUDIO_CTR_ATTEN_MSK	GENMASK(4, 1)
#define TFA989X_DCDCBOOST		0x07
#define TFA989X_SPKR_CALIBRATION	0x08
#define TFA989X_SYS_CTRL		0x09
#define TFA989X_SYS_CTRL_PWDN		0	/* power down */
#define TFA989X_SYS_CTRL_I2CR		1	/* I2C reset */
#define TFA989X_SYS_CTRL_CFE		2	/* enable CoolFlux DSP */
#define TFA989X_SYS_CTRL_AMPE		3	/* enable amplifier */
#define TFA989X_SYS_CTRL_DCA		4	/* enable boost */
#define TFA989X_SYS_CTRL_SBSL		5	/* DSP configured */
#define TFA989X_SYS_CTRL_AMPC		6	/* amplifier enabled by DSP */
#define TFA989X_I2S_SEL_REG		0x0a
#define TFA989X_I2S_SEL_REG_SPKR_MSK	GENMASK(10, 9)	/* speaker impedance */
#define TFA989X_I2S_SEL_REG_DCFG_MSK	GENMASK(14, 11)	/* DCDC compensation */
#define TFA989X_TDM_CONFIG_REG0		0x10
#define TFA989X_TDM_CONFIG_REG0_PRF_MSK		GENMASK(2, 1)
#define TFA989X_TDM_CONFIG_REG0_TDMEN		BIT(3)
#define TFA989X_TDM_CONFIG_REG0_CKINV		BIT(4)
#define TFA989X_TDM_CONFIG_REG0_SAMSZ_MSK	GENMASK(14, 10)
#define TFA989X_TDM_CONFIG_REG1		0x11
#define TFA989X_TDM_CONFIG_REG1_DDEL		BIT(14)
#define TFA989X_TDM_CONFIG_REG2		0x12
#define TFA989X_TDM_CONFIG_REG2_SINK_EN_MSK	GENMASK(9, 8)
#define TFA989X_TDM_CONFIG_REG2_SOURCE_EN_MSK	GENMASK(12, 10)
#define TFA989X_TDM_CONFIG_REG2_SINK_IO_MSK	GENMASK(15, 14)
#define TFA989X_TDM_CONFIG_REG3		0x13
#define TFA989X_TDM_CONFIG_REG3_SINK1_SL_MSK	GENMASK(10, 7)
#define TFA989X_TDM_CONFIG_REG3_SINK2_SL_MSK	GENMASK(14, 11)
#define TFA989X_TDM_CONFIG_REG4		0x14
#define TFA989X_HIDE_UNHIDE_KEY	0x40
#define TFA989X_PWM_CONTROL		0x41
#define TFA989X_CURRENTSENSE1		0x46
#define TFA989X_CURRENTSENSE2		0x47
#define TFA989X_CURRENTSENSE3		0x48
#define TFA989X_CURRENTSENSE4		0x49
#define TFA9890_PLL_REG			0x59
#define TFA989X_MAX_REGISTER		0x88

#define TFA9890_REVISION		0x80
#define TFA9895_REVISION		0x12
#define TFA9896_REVISION		0x96
#define TFA9897_REVISION		0x97

#define TFA9896_TDM_SAMPLE_BITS		16

struct tfa989x_rev {
	unsigned int rev;
	int (*init)(struct regmap *regmap);
};

struct tfa989x {
	const struct tfa989x_rev *rev;
	struct regmap *regmap;
	struct regulator *vddd_supply;
	struct gpio_desc *rcv_gpiod;
};

static unsigned int tfa9896_sink_io;
static unsigned int tfa9896_prf;
static unsigned int tfa9896_ckinv;
static unsigned int tfa9896_ddel = 1;
static unsigned int tfa9896_atten = 5;

static int tfa9896_param_set_bit(const char *val, const struct kernel_param *kp)
{
	return param_set_uint_minmax(val, kp, 0, 1);
}

static int tfa9896_param_set_prf(const char *val, const struct kernel_param *kp)
{
	return param_set_uint_minmax(val, kp, 0, 3);
}

static int tfa9896_param_set_atten(const char *val, const struct kernel_param *kp)
{
	return param_set_uint_minmax(val, kp, 0, 15);
}

static const struct kernel_param_ops tfa9896_bit_ops = {
	.set = tfa9896_param_set_bit,
	.get = param_get_uint,
};

static const struct kernel_param_ops tfa9896_prf_ops = {
	.set = tfa9896_param_set_prf,
	.get = param_get_uint,
};

static const struct kernel_param_ops tfa9896_atten_ops = {
	.set = tfa9896_param_set_atten,
	.get = param_get_uint,
};

module_param_cb(tdm_sink_io, &tfa9896_bit_ops, &tfa9896_sink_io, 0644);
MODULE_PARM_DESC(tdm_sink_io, "TFA9896 data pin read by TDM sinks 1 and 2 (0-1)");
module_param_cb(tdm_prf, &tfa9896_prf_ops, &tfa9896_prf, 0644);
MODULE_PARM_DESC(tdm_prf, "TFA9896 TDM use case (0-3)");
module_param_cb(tdm_ckinv, &tfa9896_bit_ops, &tfa9896_ckinv, 0644);
MODULE_PARM_DESC(tdm_ckinv, "TFA9896 TDM clock inversion (0-1)");
module_param_cb(tdm_ddel, &tfa9896_bit_ops, &tfa9896_ddel, 0644);
MODULE_PARM_DESC(tdm_ddel, "TFA9896 TDM data delay (0-1)");
module_param_cb(atten, &tfa9896_atten_ops, &tfa9896_atten, 0644);
MODULE_PARM_DESC(atten, "TFA9896 gain attenuation code (0-15)");

static bool tfa989x_writeable_reg(struct device *dev, unsigned int reg)
{
	return reg > TFA989X_REVISIONNUMBER;
}

static bool tfa989x_readable_reg(struct device *dev, unsigned int reg)
{
	return reg <= TFA989X_TDM_CONFIG_REG4 ||
	       reg == TFA989X_CURRENTSENSE4 ||
	       reg == TFA9890_PLL_REG;
}

static bool tfa989x_volatile_reg(struct device *dev, unsigned int reg)
{
	return reg < TFA989X_REVISIONNUMBER ||
	       reg == TFA989X_I2SREG ||
	       reg == TFA989X_AUDIO_CTR ||
	       reg == TFA989X_SYS_CTRL ||
	       (reg >= TFA989X_TDM_CONFIG_REG0 && reg <= TFA989X_TDM_CONFIG_REG4);
}

static const struct regmap_config tfa989x_regmap = {
	.reg_bits = 8,
	.val_bits = 16,
	.max_register = TFA989X_MAX_REGISTER,

	.readable_reg	= tfa989x_readable_reg,
	.writeable_reg	= tfa989x_writeable_reg,
	.volatile_reg	= tfa989x_volatile_reg,
	.cache_type	= REGCACHE_RBTREE,
};

static const char * const chsa_text[] = { "Left", "Right", /* "DSP" */ };
static SOC_ENUM_SINGLE_DECL(chsa_enum, TFA989X_I2SREG, TFA989X_I2SREG_CHSA, chsa_text);
static const struct snd_kcontrol_new chsa_mux = SOC_DAPM_ENUM("Amp Input", chsa_enum);

static const struct snd_soc_dapm_widget tfa989x_dapm_widgets[] = {
	SND_SOC_DAPM_OUTPUT("OUT"),
	SND_SOC_DAPM_SUPPLY("POWER", TFA989X_SYS_CTRL, TFA989X_SYS_CTRL_PWDN, 1, NULL, 0),
	SND_SOC_DAPM_OUT_DRV("AMPE", TFA989X_SYS_CTRL, TFA989X_SYS_CTRL_AMPE, 0, NULL, 0),

	SND_SOC_DAPM_MUX("Amp Input", SND_SOC_NOPM, 0, 0, &chsa_mux),
	SND_SOC_DAPM_AIF_IN("AIFINL", "HiFi Playback", 0, SND_SOC_NOPM, 0, 0),
	SND_SOC_DAPM_AIF_IN("AIFINR", "HiFi Playback", 1, SND_SOC_NOPM, 0, 0),
};

static const struct snd_soc_dapm_route tfa989x_dapm_routes[] = {
	{"OUT", NULL, "AMPE"},
	{"AMPE", NULL, "POWER"},
	{"AMPE", NULL, "Amp Input"},
	{"Amp Input", "Left", "AIFINL"},
	{"Amp Input", "Right", "AIFINR"},
};

static int tfa989x_put_mode(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tfa989x *tfa989x = snd_soc_component_get_drvdata(component);

	gpiod_set_value_cansleep(tfa989x->rcv_gpiod, ucontrol->value.enumerated.item[0]);

	return snd_soc_put_enum_double(kcontrol, ucontrol);
}

static const char * const mode_text[] = { "Speaker", "Receiver" };
static SOC_ENUM_SINGLE_DECL(mode_enum, TFA989X_I2SREG, TFA989X_I2SREG_RCV, mode_text);
static const struct snd_kcontrol_new tfa989x_mode_controls[] = {
	SOC_ENUM_EXT("Mode", mode_enum, snd_soc_get_enum_double, tfa989x_put_mode),
};

static int tfa989x_probe(struct snd_soc_component *component)
{
	struct tfa989x *tfa989x = snd_soc_component_get_drvdata(component);

	if (tfa989x->rev->rev == TFA9897_REVISION)
		return snd_soc_add_component_controls(component, tfa989x_mode_controls,
						      ARRAY_SIZE(tfa989x_mode_controls));

	return 0;
}

static const struct snd_soc_component_driver tfa989x_component = {
	.probe			= tfa989x_probe,
	.dapm_widgets		= tfa989x_dapm_widgets,
	.num_dapm_widgets	= ARRAY_SIZE(tfa989x_dapm_widgets),
	.dapm_routes		= tfa989x_dapm_routes,
	.num_dapm_routes	= ARRAY_SIZE(tfa989x_dapm_routes),
	.use_pmdown_time	= 1,
	.endianness		= 1,
};

static const unsigned int tfa989x_rates[] = {
	8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000
};

static int tfa989x_find_sample_rate(unsigned int rate)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(tfa989x_rates); ++i)
		if (tfa989x_rates[i] == rate)
			return i;

	return -EINVAL;
}

static int tfa989x_hw_params(struct snd_pcm_substream *substream,
			     struct snd_pcm_hw_params *params,
			     struct snd_soc_dai *dai)
{
	struct snd_soc_component *component = dai->component;
	int sr;

	sr = tfa989x_find_sample_rate(params_rate(params));
	if (sr < 0)
		return sr;

	return snd_soc_component_update_bits(component, TFA989X_I2SREG,
					     TFA989X_I2SREG_I2SSR_MSK,
					     sr << TFA989X_I2SREG_I2SSR);
}

struct tfa9896_field {
	unsigned int reg;
	unsigned int mask;
	unsigned int val;
};

#define TFA9896_TDM_FIELDS	3
#define TFA9896_FIELDS		4

static void tfa9896_param_fields(struct tfa9896_field *f)
{
	unsigned int prf = READ_ONCE(tfa9896_prf);
	unsigned int ckinv = READ_ONCE(tfa9896_ckinv);
	unsigned int ddel = READ_ONCE(tfa9896_ddel);
	unsigned int sink_io = READ_ONCE(tfa9896_sink_io);
	unsigned int atten = READ_ONCE(tfa9896_atten);

	f[0].reg = TFA989X_TDM_CONFIG_REG0;
	f[0].mask = TFA989X_TDM_CONFIG_REG0_PRF_MSK | TFA989X_TDM_CONFIG_REG0_CKINV;
	f[0].val = FIELD_PREP(TFA989X_TDM_CONFIG_REG0_PRF_MSK, prf) |
		   FIELD_PREP(TFA989X_TDM_CONFIG_REG0_CKINV, ckinv);

	f[1].reg = TFA989X_TDM_CONFIG_REG1;
	f[1].mask = TFA989X_TDM_CONFIG_REG1_DDEL;
	f[1].val = FIELD_PREP(TFA989X_TDM_CONFIG_REG1_DDEL, ddel);

	f[2].reg = TFA989X_TDM_CONFIG_REG2;
	f[2].mask = TFA989X_TDM_CONFIG_REG2_SINK_IO_MSK;
	f[2].val = sink_io ? TFA989X_TDM_CONFIG_REG2_SINK_IO_MSK : 0;

	f[3].reg = TFA989X_AUDIO_CTR;
	f[3].mask = TFA989X_AUDIO_CTR_ATTEN_MSK;
	f[3].val = FIELD_PREP(TFA989X_AUDIO_CTR_ATTEN_MSK, atten);
}

static int tfa9896_params_match(struct regmap *regmap,
				const struct tfa9896_field *f)
{
	unsigned int val;
	int i, ret;

	ret = regmap_read(regmap, TFA989X_TDM_CONFIG_REG0, &val);
	if (ret)
		return ret;
	if (!(val & TFA989X_TDM_CONFIG_REG0_TDMEN))
		return 0;

	for (i = 0; i < TFA9896_FIELDS; i++) {
		ret = regmap_read(regmap, f[i].reg, &val);
		if (ret)
			return ret;
		if ((val & f[i].mask) != f[i].val)
			return 0;
	}

	return 1;
}

static int tfa9896_apply_params(struct regmap *regmap,
				const struct tfa9896_field *f)
{
	int i, ret;

	ret = regmap_clear_bits(regmap, TFA989X_TDM_CONFIG_REG0,
				TFA989X_TDM_CONFIG_REG0_TDMEN);
	if (ret)
		return ret;

	for (i = 0; i < TFA9896_TDM_FIELDS; i++) {
		ret = regmap_update_bits(regmap, f[i].reg, f[i].mask, f[i].val);
		if (ret)
			return ret;
	}

	ret = regmap_set_bits(regmap, TFA989X_TDM_CONFIG_REG0,
			      TFA989X_TDM_CONFIG_REG0_TDMEN);
	if (ret)
		return ret;

	return regmap_update_bits(regmap, f[TFA9896_TDM_FIELDS].reg,
				  f[TFA9896_TDM_FIELDS].mask,
				  f[TFA9896_TDM_FIELDS].val);
}

static int tfa989x_prepare(struct snd_pcm_substream *substream,
			   struct snd_soc_dai *dai)
{
	struct snd_soc_component *component = dai->component;
	struct tfa989x *tfa989x = snd_soc_component_get_drvdata(component);
	struct tfa9896_field f[TFA9896_FIELDS];
	unsigned int sys_ctrl;
	int ret;

	if (tfa989x->rev->rev != TFA9896_REVISION)
		return 0;

	tfa9896_param_fields(f);

	ret = tfa9896_params_match(tfa989x->regmap, f);
	if (ret < 0)
		return ret;
	if (ret)
		return 0;

	ret = regmap_read(tfa989x->regmap, TFA989X_SYS_CTRL, &sys_ctrl);
	if (ret)
		return ret;

	if (!(sys_ctrl & BIT(TFA989X_SYS_CTRL_PWDN))) {
		dev_err(component->dev, "TDM parameters changed while powered up, not applied\n");
		return -EBUSY;
	}

	ret = tfa9896_apply_params(tfa989x->regmap, f);
	if (ret)
		dev_err(component->dev, "failed to apply TDM parameters: %d\n", ret);

	return ret;
}

static const struct snd_soc_dai_ops tfa989x_dai_ops = {
	.hw_params = tfa989x_hw_params,
	.prepare = tfa989x_prepare,
};

static struct snd_soc_dai_driver tfa989x_dai = {
	.name = "tfa989x-hifi",
	.playback = {
		.stream_name	= "HiFi Playback",
		.formats	= SNDRV_PCM_FMTBIT_S16_LE,
		.rates		= SNDRV_PCM_RATE_8000_48000,
		.rate_min	= 8000,
		.rate_max	= 48000,
		.channels_min	= 1,
		.channels_max	= 2,
	},
	.ops = &tfa989x_dai_ops,
};

static int tfa9890_init(struct regmap *regmap)
{
	int ret;

	/* temporarily allow access to hidden registers */
	ret = regmap_write(regmap, TFA989X_HIDE_UNHIDE_KEY, 0x5a6b);
	if (ret)
		return ret;

	/* update PLL registers */
	ret = regmap_set_bits(regmap, TFA9890_PLL_REG, 0x3);
	if (ret)
		return ret;

	/* hide registers again */
	ret = regmap_write(regmap, TFA989X_HIDE_UNHIDE_KEY, 0x0000);
	if (ret)
		return ret;

	return regmap_write(regmap, TFA989X_CURRENTSENSE2, 0x7BE1);
}

static const struct tfa989x_rev tfa9890_rev = {
	.rev	= TFA9890_REVISION,
	.init	= tfa9890_init,
};

static const struct reg_sequence tfa9895_reg_init[] = {
	/* some other registers must be set for optimal amplifier behaviour */
	{ TFA989X_BAT_PROT, 0x13ab },
	{ TFA989X_AUDIO_CTR, 0x001f },

	/* peak voltage protection is always on, but may be written */
	{ TFA989X_SPKR_CALIBRATION, 0x3c4e },

	/* TFA989X_SYSCTRL_DCA = 0 */
	{ TFA989X_SYS_CTRL, 0x024d },
	{ TFA989X_PWM_CONTROL, 0x0308 },
	{ TFA989X_CURRENTSENSE4, 0x0e82 },
};

static int tfa9895_init(struct regmap *regmap)
{
	return regmap_multi_reg_write(regmap, tfa9895_reg_init,
				      ARRAY_SIZE(tfa9895_reg_init));
}

static const struct tfa989x_rev tfa9895_rev = {
	.rev	= TFA9895_REVISION,
	.init	= tfa9895_init,
};

static const struct reg_sequence tfa9896_reg_init[] = {
	{ TFA989X_AUDIO_CTR, 0x000b },
	{ TFA989X_DCDCBOOST, 0x3e7f },
	{ 0x0a, 0x0d8a },
	{ TFA989X_CURRENTSENSE3, 0x0300 },
	{ 0x88, 0x0100 },
};

static int tfa9896_init(struct regmap *regmap)
{
	int ret;

	ret = regmap_multi_reg_write(regmap, tfa9896_reg_init,
				     ARRAY_SIZE(tfa9896_reg_init));
	if (ret)
		return ret;

	ret = regmap_clear_bits(regmap, TFA989X_TDM_CONFIG_REG0,
				TFA989X_TDM_CONFIG_REG0_TDMEN);
	if (ret)
		return ret;

	ret = regmap_update_bits(regmap, TFA989X_TDM_CONFIG_REG0,
				 TFA989X_TDM_CONFIG_REG0_SAMSZ_MSK,
				 FIELD_PREP(TFA989X_TDM_CONFIG_REG0_SAMSZ_MSK,
					    TFA9896_TDM_SAMPLE_BITS - 1));
	if (ret)
		return ret;

	ret = regmap_update_bits(regmap, TFA989X_TDM_CONFIG_REG3,
				 TFA989X_TDM_CONFIG_REG3_SINK1_SL_MSK |
				 TFA989X_TDM_CONFIG_REG3_SINK2_SL_MSK,
				 FIELD_PREP(TFA989X_TDM_CONFIG_REG3_SINK1_SL_MSK, 0) |
				 FIELD_PREP(TFA989X_TDM_CONFIG_REG3_SINK2_SL_MSK, 1));
	if (ret)
		return ret;

	ret = regmap_update_bits(regmap, TFA989X_TDM_CONFIG_REG2,
				 TFA989X_TDM_CONFIG_REG2_SINK_EN_MSK |
				 TFA989X_TDM_CONFIG_REG2_SOURCE_EN_MSK,
				 TFA989X_TDM_CONFIG_REG2_SINK_EN_MSK);
	if (ret)
		return ret;

	ret = regmap_set_bits(regmap, TFA989X_TDM_CONFIG_REG0,
			      TFA989X_TDM_CONFIG_REG0_TDMEN);
	if (ret)
		return ret;

	return regmap_clear_bits(regmap, TFA989X_CURRENTSENSE4, 0x1);
}

static const struct tfa989x_rev tfa9896_rev = {
	.rev	= TFA9896_REVISION,
	.init	= tfa9896_init,
};

static int tfa9897_init(struct regmap *regmap)
{
	int ret;

	/* Reduce slewrate by clearing iddqtestbst to avoid booster damage */
	ret = regmap_write(regmap, TFA989X_CURRENTSENSE3, 0x0300);
	if (ret)
		return ret;

	/* Enable clipping */
	ret = regmap_clear_bits(regmap, TFA989X_CURRENTSENSE4, 0x1);
	if (ret)
		return ret;

	/* Set required TDM configuration */
	return regmap_write(regmap, TFA989X_TDM_CONFIG_REG4, 0x0);
}

static const struct tfa989x_rev tfa9897_rev = {
	.rev	= TFA9897_REVISION,
	.init	= tfa9897_init,
};

/*
 * Note: At the moment this driver bypasses the "CoolFlux DSP" built into the
 * TFA989X amplifiers. Unfortunately, there seems to be absolutely
 * no documentation for it - the public "short datasheets" do not provide
 * any information about the DSP or available registers.
 *
 * Usually the TFA989X amplifiers are configured through proprietary userspace
 * libraries. There are also some (rather complex) kernel drivers but even those
 * rely on obscure firmware blobs for configuration (so-called "containers").
 * They seem to contain different "profiles" with tuned speaker settings, sample
 * rates and volume steps (which would be better exposed as separate ALSA mixers).
 *
 * Bypassing the DSP disables volume control (and perhaps some speaker
 * optimization?), but at least allows using the speaker without obscure
 * kernel drivers and firmware.
 *
 * Ideally NXP (or now Goodix) should release proper documentation for these
 * amplifiers so that support for the "CoolFlux DSP" can be implemented properly.
 */
static int tfa989x_dsp_bypass(struct regmap *regmap, unsigned int rev)
{
	int ret;

	/* Clear CHSA to bypass DSP and take input from I2S 1 left channel */
	ret = regmap_clear_bits(regmap, TFA989X_I2SREG, TFA989X_I2SREG_CHSA_MSK);
	if (ret)
		return ret;

	if (rev != TFA9896_REVISION) {
		/* Set DCDC compensation to off and speaker impedance to 8 ohm */
		ret = regmap_update_bits(regmap, TFA989X_I2S_SEL_REG,
					 TFA989X_I2S_SEL_REG_DCFG_MSK |
					 TFA989X_I2S_SEL_REG_SPKR_MSK,
					 TFA989X_I2S_SEL_REG_SPKR_MSK);
		if (ret)
			return ret;
	}

	/* Set DCDC to follower mode and disable CoolFlux DSP */
	return regmap_clear_bits(regmap, TFA989X_SYS_CTRL,
				 BIT(TFA989X_SYS_CTRL_DCA) |
				 BIT(TFA989X_SYS_CTRL_CFE) |
				 BIT(TFA989X_SYS_CTRL_AMPC));
}

static void tfa989x_regulator_disable(void *data)
{
	struct tfa989x *tfa989x = data;

	regulator_disable(tfa989x->vddd_supply);
}

static int tfa989x_i2c_probe(struct i2c_client *i2c)
{
	struct device *dev = &i2c->dev;
	const struct tfa989x_rev *rev;
	struct tfa989x *tfa989x;
	struct regmap *regmap;
	unsigned int val;
	int ret;

	rev = device_get_match_data(dev);
	if (!rev) {
		dev_err(dev, "unknown device revision\n");
		return -ENODEV;
	}

	tfa989x = devm_kzalloc(dev, sizeof(*tfa989x), GFP_KERNEL);
	if (!tfa989x)
		return -ENOMEM;

	tfa989x->rev = rev;
	i2c_set_clientdata(i2c, tfa989x);

	tfa989x->vddd_supply = devm_regulator_get(dev, "vddd");
	if (IS_ERR(tfa989x->vddd_supply))
		return dev_err_probe(dev, PTR_ERR(tfa989x->vddd_supply),
				     "Failed to get vddd regulator\n");

	if (tfa989x->rev->rev == TFA9897_REVISION) {
		tfa989x->rcv_gpiod = devm_gpiod_get_optional(dev, "rcv", GPIOD_OUT_LOW);
		if (IS_ERR(tfa989x->rcv_gpiod))
			return PTR_ERR(tfa989x->rcv_gpiod);
	}

	regmap = devm_regmap_init_i2c(i2c, &tfa989x_regmap);
	if (IS_ERR(regmap))
		return PTR_ERR(regmap);
	tfa989x->regmap = regmap;

	ret = regulator_enable(tfa989x->vddd_supply);
	if (ret) {
		dev_err(dev, "Failed to enable vddd regulator: %d\n", ret);
		return ret;
	}

	ret = devm_add_action_or_reset(dev, tfa989x_regulator_disable, tfa989x);
	if (ret)
		return ret;

	/* Bypass regcache for reset and init sequence */
	regcache_cache_bypass(regmap, true);

	/* Dummy read to generate i2c clocks, required on some devices */
	regmap_read(regmap, TFA989X_REVISIONNUMBER, &val);

	ret = regmap_read(regmap, TFA989X_REVISIONNUMBER, &val);
	if (ret) {
		dev_err(dev, "failed to read revision number: %d\n", ret);
		return ret;
	}

	val &= TFA989X_REVISIONNUMBER_REV_MSK;
	if (val != rev->rev) {
		dev_err(dev, "invalid revision number, expected %#x, got %#x\n",
			rev->rev, val);
		return -ENODEV;
	}

	ret = regmap_write(regmap, TFA989X_SYS_CTRL, BIT(TFA989X_SYS_CTRL_I2CR));
	if (ret) {
		dev_err(dev, "failed to reset I2C registers: %d\n", ret);
		return ret;
	}

	ret = rev->init(regmap);
	if (ret) {
		dev_err(dev, "failed to initialize registers: %d\n", ret);
		return ret;
	}

	ret = tfa989x_dsp_bypass(regmap, rev->rev);
	if (ret) {
		dev_err(dev, "failed to enable DSP bypass: %d\n", ret);
		return ret;
	}
	regcache_cache_bypass(regmap, false);

	return devm_snd_soc_register_component(dev, &tfa989x_component,
					       &tfa989x_dai, 1);
}

static const struct of_device_id tfa989x_of_match[] = {
	{ .compatible = "nxp,tfa9890", .data = &tfa9890_rev },
	{ .compatible = "nxp,tfa9895", .data = &tfa9895_rev },
	{ .compatible = "nxp,tfa9896", .data = &tfa9896_rev },
	{ .compatible = "nxp,tfa9897", .data = &tfa9897_rev },
	{ }
};
MODULE_DEVICE_TABLE(of, tfa989x_of_match);

static struct i2c_driver tfa989x_i2c_driver = {
	.driver = {
		.name = "tfa989x",
		.of_match_table = tfa989x_of_match,
	},
	.probe = tfa989x_i2c_probe,
};
module_i2c_driver(tfa989x_i2c_driver);

MODULE_DESCRIPTION("ASoC NXP/Goodix TFA989X (TFA1) driver");
MODULE_AUTHOR("Stephan Gerhold <stephan@gerhold.net>");
MODULE_LICENSE("GPL");
