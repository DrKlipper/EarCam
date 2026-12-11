// EarCam firmware: runtime access to the BF20A6 image sensor. The SDK sample application sets the camera
// up (main.c hardware_init: jpg_cfg, csi_cfg with our BF20A6 table, csi_open) and spook streams it as RTSP.
// Here only mirror/flip: register 0x4a, bit 3 = horizontal mirror, bit 2 = vertical flip (as in Espressif's
// esp32-camera bf20a6.c). See docs/protokoll.md sections 25 and 27.
#include "earcam.h"
#include "hal/i2c.h"

extern struct i2c_device* iic_test;   // camera sensor I2C (I2C2, csi_v2.c)

// Pins of the camera sensor I2C. OpenTXW81X's pin_function.c reads them from here (OpenBeken let them be
// set as pin roles; on this board they are fixed, as in the stock firmware).
int dvp_scl = PC_2;
int dvp_sda = PC_3;

static int g_ready;
static int g_last_bits = -1;           // last mirror/flip bits written and read back
static int g_testbar;
static struct os_mutex g_lock;         // the g-sensor task and the web server both talk to the sensor
static struct os_mutex g_img_lock;     // one set of picture controls at a time (web server, g-sensor task retry)
static volatile int g_img_retry;       // tries left for picture controls that did not read back
static volatile int g_img_failed;      // the last set did not take even after all tries

#define IMG_RETRIES 50                 // 10 s at the g-sensor task's 200 ms

// Read-modify-write of a BF20A6 register. csi_v2.c closes the sensor I2C right after the init table
// (i2c_close at "SENSR ident ok"), so every access opens it with the init settings (120 kHz, SDA delay and
// filter 20, strong output, 7-bit address 0x6E = write command 0xDC >> 1) and closes it again.
// mask = 0 only reads. Returns the value read back afterwards, or -1 if the sensor did not answer.
static int cam_reg_raw(uint8 reg, uint8 mask, uint8 bits)
{
	int8 r = (int8)reg, val = 0;
	int ret;
	if(g_lock.magic)
		os_mutex_lock(&g_lock, osWaitForever);
	i2c_open(iic_test, IIC_MODE_MASTER, IIC_ADDR_7BIT, 0);
	i2c_set_baudrate(iic_test, 120000);
	i2c_ioctl(iic_test, IIC_SDA_OUTPUT_DELAY, 20);
	i2c_ioctl(iic_test, IIC_FILTERING, 20);
	i2c_ioctl(iic_test, IIC_STRONG_OUTPUT, 1);
	i2c_ioctl(iic_test, IIC_SET_DEVICE_ADDR, 0xDC >> 1);
	ret = i2c_read(iic_test, &r, 1, &val, 1);
	if(ret == RET_OK && mask)
	{
		val = (int8)(((uint8)val & ~mask) | (bits & mask));
		i2c_write(iic_test, &r, 1, &val, 1);
		val = 0;
		ret = i2c_read(iic_test, &r, 1, &val, 1);
	}
	i2c_close(iic_test);
	if(g_lock.magic)
		os_mutex_unlock(&g_lock);
	return ret == RET_OK ? (uint8)val : -1;
}

int cam_reg(uint8 reg, uint8 mask, uint8 bits)
{
	if(!g_ready)
		return -1;
	return cam_reg_raw(reg, mask, bits);
}

// Called once the SDK has set the camera up: checks that the BF20A6 answers (id 0x20a6 in 0xfc/0xfd)
void cam_set_ready(void)
{
	if(os_mutex_init(&g_lock) != RET_OK || os_mutex_init(&g_img_lock) != RET_OK)
	{
		LOGE("cam", "no mutex for the sensor I2C: picture settings off");
		return;
	}
	if(!iic_test)
	{
		LOGE("cam", "camera not set up by the SDK (no sensor I2C): no picture");
		return;
	}
	int hi = cam_reg_raw(0xfc, 0, 0), lo = cam_reg_raw(0xfd, 0, 0), v = cam_reg_raw(0x4a, 0, 0);
	if(hi != 0x20 || lo != 0xa6)
	{
		LOGE("cam", "BF20A6 not answering: id 0x%02x%02x (read %d/%d), expected 0x20a6", hi & 0xff, lo & 0xff, hi, lo);
		return;
	}
	g_ready = 1;
	LOGI("cam", "BF20A6 answers (id 0x20a6), register 0x4a = 0x%02x; RTSP stream rtsp://<ip>:7070/webcam", v);
}

// Mirror/flip from earcam_cfg, both inverted while the automatic 180 degree turn is active. Called every
// 200 ms by the g-sensor task; writes only on a change and verifies the read back. Also the place where picture
// controls that did not read back are tried again.
static void img_retry(void);

void cam_apply_view(int turned)
{
	static int fails;   // failed writes of 0x4a in a row
	if(!g_ready)
		return;
	if(g_img_retry)
		img_retry();
	int mirror = earcam_cfg.mirror ? 1 : 0, flip = earcam_cfg.flip ? 1 : 0;
	int bits = ((mirror ^ turned) << 3) | ((flip ^ turned) << 2);
	if(bits == g_last_bits)
		return;
	int rb = cam_reg_raw(0x4a, 0x0c, (uint8)bits);
	if(rb < 0 || (rb & 0x0c) != bits)
	{
		// The first read back after a write usually still shows the old bits (0x4a seems to take effect with the next
		// frame; every change in the efw-4 logs needed exactly one more pass), so only a second failure is worth a line.
		if(fails == 1)
			LOGW("cam", "writing BF20A6 0x4a bits 0x%02x failed twice (read back %d), retrying", bits, rb);
		else if(fails && fails % 25 == 0)   // then at most every 5 s
			LOGE("cam", "writing BF20A6 0x4a bits 0x%02x still failing after %d tries (read back %d)", bits, fails + 1, rb);
		fails++;
		return;   // g_last_bits unchanged: the next pass retries
	}
	g_last_bits = bits;
	fails = 0;
	LOGI("cam", "BF20A6 0x4a = 0x%02x read back (mirror %d, flip %d, auto turn %d, turned over %d)", rb, mirror, flip,
		earcam_cfg.auto_turn, turned);
}

// ---- picture controls (registers from the BF20A6 datasheet, docs/protokoll.md section 30) ----

static int g_bad_reg, g_bad_val, g_bad_rb;   // the first register that did not read back (for the log)

// writes one register (or its bits in mask); 1 = it reads back as written
static int rmw(uint8 reg, uint8 mask, uint8 v)
{
	int rb = cam_reg(reg, mask, v);
	if(rb >= 0 && (rb & mask) == (v & mask))
		return 1;
	if(g_bad_reg < 0)
	{
		g_bad_reg = reg;
		g_bad_val = v;
		g_bad_rb = rb;
	}
	return 0;
}

static int wr(uint8 reg, uint8 v) { return rmw(reg, 0xff, v); }

// writes all controls, returns the number of registers that did not read back
static int img_write(const struct earcam_img_cfg* c)
{
	g_bad_reg = -1;
	static const uint8 sat_base[4] = { 0xb0, 0x90, 0xd0, 0xb0 };   // our table's colour coefficients
	int bad = 0, b = c->bright;
	if(b > 63) b = 63;
	if(b < -63) b = -63;
	bad += !wr(0x6f, b >= 0 ? (uint8)(0x40 | b) : (uint8)(-b));
	bad += !wr(0xd6, c->contrast);
	for(int i = 0; i < 4; i++)
	{
		int x = sat_base[i] * c->sat / 100;   // config.c limits sat so that no coefficient clips
		bad += !wr(0xb1 + i, (uint8)(x > 255 ? 255 : x));
	}
	bad += !wr(0x78, c->sharp);
	bad += !wr(0x24, c->ae);
	return bad;
}

// ---- camera settings ----

static volatile int g_ae_locked;
static int g_wb_last = -1;   // white balance mode last written; -1 the table's state, 99 unknown: the next change resets the gains
volatile uint32 earcam_jpg_target_len = 15000;   // read by the JPEG interrupt (patch in sdk/lib/video/dvp/jpeg/jpg_v2.c)

static int g_jpeg_kb = 15, g_jpeg_hold;
static void jpeg_target_set(void)
{
	uint32 n = (uint32)g_jpeg_kb * 1000;
	earcam_jpg_target_len = g_jpeg_hold && n > 12000 ? 12000 : n;
}
void cam_jpeg_target(int kb) { g_jpeg_kb = kb ? kb : 15; jpeg_target_set(); }
void cam_jpeg_hold(int on) { g_jpeg_hold = on; jpeg_target_set(); }   // a still picture stays in the node pool

// our table's narrow white balance range (around the LED ring's light) and the range for "Auto weit" and "Weiss
// merken": blue 4..63, red 9..63, as far as the 6 bit registers go (a2 blue min, a3 max, a4 red min, a5 max)
static const uint8 wb_narrow[4] = { 0x04, 0x06, 0x26, 0x30 };
static const uint8 wb_wide[4] = { 0x04, 0x3f, 0x09, 0x3f };

// the automatic gain and exposure bits of 0x13 in one write: a locked exposure also switches the automatic gain off
// (else the gain would follow the light), bit 3 takes the gain from 0x87 when it is fixed
static uint8 reg13(const struct earcam_cam_cfg* c, int locked)
{
	return (uint8)((c->gain ? 0x08 : locked ? 0x00 : 0x04) | (locked ? 0x00 : 0x01));
}

// Writes the camera settings, returns the number of registers that did not read back. Our table pins the automatic
// white balance to a narrow range (blue 4..6, red 38..48), around the LED ring's light: EARCAM_WB_AUTO keeps that.
static int cam_write(const struct earcam_cam_cfg* c)
{
	const uint8* win = c->wb == EARCAM_WB_WIDE ? wb_wide : wb_narrow;
	int bad = 0;
	if(c->wb == EARCAM_WB_FIXED)
	{
		bad += !rmw(0xa0, 0x01, 0x00);   // AWB off: the gains stay as they are, or as written below
		if(c->wb_b)
			bad += !wr(0x01, c->wb_b);
		if(c->wb_r)
			bad += !wr(0x02, c->wb_r);
	}
	else
	{
		int b0 = bad;
		int reset = g_wb_last >= 0 && g_wb_last != c->wb;
		if(reset)   // the automatic starts from the table's gains, not from the ones of the
		{                                          // last mode, which may be far from what it accepts as white
			bad += !rmw(0xa0, 0x01, 0x00);
			bad += !wr(0x01, 0x06);
			bad += !wr(0x02, 0x28);
		}
		for(int i = 0; i < 4; i++)
			bad += !wr(0xa2 + i, win[i]);
		bad += !rmw(0xa0, 0x01, 0x01);
		if(bad == b0)
			g_wb_last = c->wb;   // the mode is done only once all of it is written: a retry starts over
		else if(reset)
			g_wb_last = 99;
	}
	if(c->wb == EARCAM_WB_FIXED)
		g_wb_last = EARCAM_WB_FIXED;
	bad += !rmw(0x13, 0x0d, reg13(c, g_ae_locked));
	if(c->gain)
		bad += !wr(0x87, c->gain);
	bad += !rmw(0xf0, 0x3f, c->exp_max ? c->exp_max : 0x03);
	bad += !rmw(0x70, 0x01, c->bits & EARCAM_CAM_DENOISE ? 0x01 : 0x00);
	bad += !rmw(0x15, 0x02, c->bits & EARCAM_CAM_NEGATIVE ? 0x02 : 0x00);
	return bad;
}

// What the automatic white balance sets at the moment (registers 0x02 red and 0x01 blue, read back while it runs).
void cam_wb_live(int* r, int* b)
{
	*r = cam_reg(0x02, 0, 0);
	*b = cam_reg(0x01, 0, 0);
}

// one register write, up to 5 tries: like 0x4a some registers read back the old value right after a write
static int rmw_try(uint8 reg, uint8 mask, uint8 v)
{
	for(int i = 0; i < 5; i++)
	{
		if(rmw(reg, mask, v))
			return 1;
		os_sleep_ms(40);
	}
	return 0;
}

// "White here": the automatic over its wide range for 1.5 s while the camera looks at a white surface, then its gains
// become fixed (stored by the caller). 0 = gains in *r, *b, -1 = not done (the stored settings are put back)
int cam_wb_here(int* r, int* b)
{
	if(!g_ready)
		return -1;
	os_mutex_lock(&g_img_lock, osWaitForever);   // until the gains are read: a retry must not narrow the range again
	// as our init table does it: automatic off, the table's gains, then the range and the automatic on again
	int ok = rmw_try(0xa0, 0x01, 0x00) && rmw_try(0x01, 0xff, 0x06) && rmw_try(0x02, 0xff, 0x28);
	for(int i = 0; i < 4 && ok; i++)
		ok = rmw_try(0xa2 + i, 0xff, wb_wide[i]);
	ok = ok && rmw_try(0xa0, 0x01, 0x01);
	int rr = -1, bb = -1;
	if(ok)
	{
		os_sleep_ms(1500);   // the automatic needs some frames
		cam_wb_live(&rr, &bb);
		ok = rr > 0 && bb > 0;
	}
	g_wb_last = 99;   // the stored settings are written back below in both cases, with the gains reset
	os_mutex_unlock(&g_img_lock);
	if(!ok)
	{
		LOGW("cam", "white balance: not measured, the stored settings are put back");
		cam_apply_settings();
		return -1;
	}
	int edge = rr >= 0x3f || rr <= 0x09 || bb >= 0x3f || bb <= 0x04;
	if(edge)
		LOGW("cam", "white balance: at the edge of the range (red %d, blue %d) - is the surface white?", rr, bb);
	*r = rr > 63 ? 63 : rr;
	*b = bb > 63 ? 63 : bb;
	LOGI("cam", "white balance measured on the white surface: red %d, blue %d", rr, bb);
	return edge;   // 0 measured, 1 measured but at the edge of the range
}

int cam_set_ae_lock(int on)
{
	if(!g_ready)
		return -1;
	os_mutex_lock(&g_img_lock, osWaitForever);
	const struct earcam_cam_cfg* c = cfg_cam();
	int ok = 0;
	for(int i = 0; i < 5 && !ok; i++)
	{
		ok = cam_reg(0x13, 0x0d, reg13(c, on)) >= 0 && (cam_reg(0x13, 0, 0) & 0x0d) == reg13(c, on);
		if(!ok)
			os_sleep_ms(40);
	}
	if(ok)
		g_ae_locked = on ? 1 : 0;
	os_mutex_unlock(&g_img_lock);
	LOGI("cam", "exposure %s%s", on ? "locked" : "automatic", ok ? "" : " - NOT written");
	return ok ? 0 : -1;
}

int cam_ae_locked(void) { return g_ae_locked; }
void cam_ae_lock_clear(void) { g_ae_locked = 0; }   // a reset: the settings are written right after

static void img_log(const struct earcam_img_cfg* c, const char* how)
{
	LOGI("cam", "picture controls%s: brightness %d, contrast 0x%02x, saturation %u %%, sharpness 0x%02x, AE target 0x%02x",
		how, c->bright, c->contrast, c->sat, c->sharp, c->ae);
}

// Writes all controls and camera settings as stored; 0 = all read back as written. If not (right after the camera
// start the sensor drops the first writes, as with 0x4a), the g-sensor task retries with the stored values every
// 200 ms for 10 s.
int cam_apply_settings(void)
{
	if(!g_ready)
		return -1;
	os_mutex_lock(&g_img_lock, osWaitForever);
	struct earcam_img_cfg v = *cfg_img();
	struct earcam_cam_cfg cam = *cfg_cam();
	int bad = img_write(&v) + cam_write(&cam);
	g_img_retry = bad ? IMG_RETRIES : 0;
	g_img_failed = 0;
	int reg = g_bad_reg, val = g_bad_val, rb = g_bad_rb;
	os_mutex_unlock(&g_img_lock);
	if(bad)
		LOGW("cam", "picture controls: %d register(s) did not read back (first 0x%02x: wrote 0x%02x, read %d), retrying",
			bad, reg, val, rb);
	else
		img_log(&v, "");
	return bad ? -1 : 0;
}

int cam_img_retrying(void) { return g_img_retry > 0; }
int cam_img_failed(void) { return g_img_failed; }

// g-sensor task: one more try with the stored values (cfg_set_image stores them before it applies them)
static void img_retry(void)
{
	os_mutex_lock(&g_img_lock, osWaitForever);
	if(!g_img_retry)
	{
		os_mutex_unlock(&g_img_lock);
		return;
	}
	struct earcam_img_cfg v = *cfg_img();
	struct earcam_cam_cfg cam = *cfg_cam();
	int bad = img_write(&v) + cam_write(&cam), left = bad ? g_img_retry - 1 : 0;
	int reg = g_bad_reg, val = g_bad_val, rb = g_bad_rb;
	g_img_retry = left;
	g_img_failed = bad && !left;
	os_mutex_unlock(&g_img_lock);
	if(!bad)
		img_log(&v, " written on a retry");
	else if(!left)
		LOGE("cam", "picture controls: %d register(s) still not written after %d tries (first 0x%02x: wrote 0x%02x, read %d)",
			bad, IMG_RETRIES, reg, val, rb);
}

// colour bars of the sensor (0xb6 TEST_MODE 0x01 = vertical bars), e.g. to set up OBS; not stored
int cam_set_testbar(int on)
{
	uint8 v = on ? 0x01 : 0x00;
	int ok = cam_reg(0xb6, 0xff, v) == v;   // not wr(): that one belongs to img_write under g_img_lock
	if(ok)
		g_testbar = on ? 1 : 0;
	LOGI("cam", "test pattern %s%s", on ? "on" : "off", ok ? "" : " - NOT written");
	return ok ? 0 : -1;
}

int cam_testbar(void) { return g_testbar; }

// what the automatic exposure measures: mean brightness (0x88 Y_AVER) and integration time (0x8c/0x8d)
void cam_live(int* luma, int* exposure)
{
	int y = cam_reg(0x88, 0, 0), h = cam_reg(0x8c, 0, 0), l = cam_reg(0x8d, 0, 0);
	*luma = y;
	*exposure = (h < 0 || l < 0) ? -1 : ((h & 0x1f) << 8) | l;
}
