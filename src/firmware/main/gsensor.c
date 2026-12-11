// EarCam firmware: g-sensor and automatic 180 degree turn. See docs/protokoll.md sections 20, 26 and 27.
//
// The g-sensor is a MiraMEMS DA2xx accelerometer (chip id 0x13 in register 0x01, data in 0x02..0x07) at
// 7-bit address 0x27 on I2C1 (PA4 SCL, PA5 SDA), driven like the stock firmware does (g_sensor_init at
// 0x1800ffa4 in its image, tables at 0x18049eb4 / 0x18049ec4). Measured mounting: X = viewing direction
// (camera pointing straight down: x = -1 g), Y and Z across it. With the "up" axis u from the settings and
// the axis s 90 degrees from it, the turn is atan2(g.s, g.u). Beyond 100 degrees the picture is turned over,
// below 80 degrees back (the gap avoids flicker). Looking within ~20 degrees of straight down or up the turn
// is undefined and the state is kept. A turn by 90 degrees is not possible on the camera (no frame buffer,
// section 27); it belongs in the receiver.
#include "earcam.h"
#include "hal/i2c.h"
#include <math.h>
#include <stdlib.h>

#define GS_ADDR      0x27
#define GS_ID_REG    0x01
#define GS_ID        0x13
#define GS_DELAY_REG 0xFC   // pseudo register in the stock table: wait <value> ms

#define GS_FLIP_DEG     100
#define GS_UNFLIP_DEG    80
#define GS_MIN_SIDE_PCT  35   // gravity across the viewing axis below 35 % of 1 g: turn undefined

static const uint8 gs_init[][2] = {
	{ 0x00, 0x24 }, { GS_DELAY_REG, 5 }, { 0x0F, 0x61 }, { 0x11, 0x34 }, { 0x10, 0x09 }, { GS_DELAY_REG, 5 },
	{ 0x7F, 0x05 }, { 0x7F, 0x69 }, { 0x7F, 0xBD }, { GS_DELAY_REG, 5 },
};

static struct i2c_device* g_gs;
static int g_ok;
static int g_xyz[3];
static int g_turn;       // turn about the viewing axis, -180..180
static int g_across;     // gravity across the viewing axis in % of the total
static int g_turned;     // automatic 180 degree turn active

static int gs_write(uint8 reg, uint8 val)
{
	int8 r = (int8)reg, v = (int8)val;
	return i2c_write(g_gs, &r, 1, &v, 1);
}

static int gs_read(uint8 reg, uint8* val)
{
	int8 r = (int8)reg;
	return i2c_read(g_gs, &r, 1, (int8*)val, 1);
}

int gsensor_init(void)
{
	g_gs = (struct i2c_device*)dev_get(HG_I2C1_DEVID);
	if(!g_gs)
	{
		LOGE("gsens", "I2C1 (HG_I2C1_DEVID) is not registered: no g-sensor");
		return 0;
	}
	// as the stock firmware: master, 7-bit, 346 kHz, SDA delay and filter 20
	int r = i2c_open(g_gs, IIC_MODE_MASTER, IIC_ADDR_7BIT, 0);
	i2c_set_baudrate(g_gs, 346000);
	i2c_ioctl(g_gs, IIC_SDA_OUTPUT_DELAY, 20);
	i2c_ioctl(g_gs, IIC_FILTERING, 20);
	i2c_ioctl(g_gs, IIC_SET_DEVICE_ADDR, GS_ADDR);
	uint8 id = 0xff;
	int rr = gs_read(GS_ID_REG, &id);
	LOGI("gsens", "i2c_open %d, chip id at 0x%02x reg 0x%02x = 0x%02x (expected 0x%02x, read %d)", r, GS_ADDR,
		GS_ID_REG, id, GS_ID, rr);
	if(id != GS_ID)
	{
		LOGE("gsens", "MiraMEMS DA2xx not found: no automatic turn");
		return 0;
	}
	for(unsigned i = 0; i < sizeof(gs_init) / sizeof(gs_init[0]); i++)
	{
		if(gs_init[i][0] == GS_DELAY_REG)
			os_sleep_ms(gs_init[i][1]);
		else
			gs_write(gs_init[i][0], gs_init[i][1]);
	}
	LOGI("gsens", "MiraMEMS DA2xx ready, init table written (%d entries)", (int)(sizeof(gs_init) / sizeof(gs_init[0])));
	g_ok = 1;
	return 1;
}

// X, Y, Z: low/high byte each in 0x02..0x07, 14 bit left-aligned (raw counts, only the direction matters)
static int gs_read_xyz(int* xyz)
{
	uint8 b[6];
	for(int i = 0; i < 6; i++)
		if(gs_read(0x02 + i, &b[i]) != RET_OK)
			return 0;
	for(int i = 0; i < 3; i++)
		xyz[i] = ((int16)(b[2 * i] | (b[2 * i + 1] << 8))) >> 2;
	return 1;
}

// Turn about the viewing axis (X) for the "up" axis: 0 +Z, 1 +Y, 2 -Z, 3 -Y
static void update_turn(int up)
{
	float x = (float)g_xyz[0], y = (float)g_xyz[1], z = (float)g_xyz[2];
	float u, s;
	switch(up & 3)
	{
		case 1:  u = y;  s = -z; break;
		case 2:  u = -z; s = -y; break;
		case 3:  u = -y; s = z;  break;
		default: u = z;  s = y;  break;
	}
	float total = sqrtf(x * x + y * y + z * z);
	g_across = total > 0 ? (int)(100.0f * sqrtf(y * y + z * z) / total) : 0;
	g_turn = (int)(atan2f(s, u) * 57.29578f);
}

// "So ist oben": the camera is held the way the picture should be upright. The g-sensor reads +1 g upwards, so
// the axis with the largest reading across the viewing axis is "up". Returns 0..3 (+Z, +Y, -Z, -Y), or -1 if
// the camera looks almost straight down or up (then every axis is nearly horizontal).
int gsensor_up_here(void)
{
	if(!g_ok || g_across < GS_MIN_SIDE_PCT)
		return -1;
	int y = g_xyz[1], z = g_xyz[2];
	int cand[4] = { z, y, -z, -y };
	int best = 0;
	for(int i = 1; i < 4; i++)
		if(cand[i] > cand[best])
			best = i;
	LOGI("gsens", "up here: x %d y %d z %d -> up axis %d", g_xyz[0], y, z, best);
	return best;
}

void gsensor_get(int* ok, int xyz[3], int* turn_deg, int* across_pct, int* turned)
{
	*ok = g_ok;
	for(int i = 0; i < 3; i++)
		xyz[i] = g_xyz[i];
	*turn_deg = g_turn;
	*across_pct = g_across;
	*turned = g_turned;
}

static void gs_task(void* arg)
{
	int fails = 0, last_logged_turn = 9999, last_turned = -1;
	while(1)
	{
		os_sleep_ms(200);
		if(g_ok)
		{
			if(!gs_read_xyz(g_xyz))
			{
				if(fails++ % 50 == 0)   // at most every 10 s
					LOGW("gsens", "reading x/y/z failed (%d times)", fails);
			}
			else
			{
				update_turn(earcam_cfg.up_axis);
				int defined = g_across >= GS_MIN_SIDE_PCT;
				if(!earcam_cfg.auto_turn)
					g_turned = 0;
				else if(defined && abs(g_turn) > GS_FLIP_DEG)
					g_turned = 1;
				else if(defined && abs(g_turn) < GS_UNFLIP_DEG)
					g_turned = 0;
				// log changes only: the status line every 10 s shows the values anyway
				if(g_turned != last_turned || abs(g_turn - last_logged_turn) >= 15)
				{
					LOGD("gsens", "x %d y %d z %d, turn %d deg, across %d %%%s, auto %d, turned %d", g_xyz[0], g_xyz[1],
						g_xyz[2], g_turn, g_across, defined ? "" : " (looking up/down: keep)", earcam_cfg.auto_turn,
						g_turned);
					last_logged_turn = g_turn;
					last_turned = g_turned;
				}
			}
		}
		cam_apply_view(g_turned);   // also without g-sensor: mirror/flip changes act within 200 ms
	}
}

void gsensor_start_task(void)
{
	os_task_create("earcam_gsens", gs_task, NULL, OS_TASK_PRIORITY_NORMAL, 0, NULL, 2048);
}
