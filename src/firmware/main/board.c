// EarCam firmware: the otoscope board. Found by disassembling the stock firmware and by tests with the
// debugger, see docs/protokoll.md sections 16, 20, 22 and 28:
//   PA3        power self-hold, also the green LED: must be 1 before the button is released
//   PA2        WIFI_PWR_EN in Taixin's reference schematic; the stock firmware sets it together with PA3
//   PC4 + PC5  LED ring at the tip, lit only if both are 1
//   PA0        blue LEDs on the board
//   PA13       both buttons, pressed = 1 (input with 100k pull-down)
//   PA14       1 while the charging cable is plugged in (measured: 1 on USB, 0 on battery)
//   PA1        battery through a 1:1 divider, ADC0: mV = raw * 5400 / 4096
#include "earcam.h"
#include "osal/irq.h"
#include "hal/adc.h"
#include "dev/adc/hgadc_v0.h"
#include "chip/txw81x/adc_voltage_type.h"
#include "lib/heap/sysheap.h"

// Undervoltage protection (docs/protokoll.md section 28): without it a weak battery breaks down as soon as
// Wi-Fi starts. The stock firmware refuses to start below about 3.5 V. (The boot log's "lvd fault" header is no
// sign of it: it appears on every start; earcam_reset_reason() in app.c tells the real reason.)
#define BOOT_MIN_MV     3400   // no charging cable and below this at power-on: do not start
#define RUN_MIN_MV      3300   // no charging cable and below this ...
#define RUN_LOW_CHECKS     3   // ... in 3 status checks in a row (every 10 s): switch off
#define BUTTON_OFF_MS   3000   // button held this long (after it was released once): switch off
#define STATUS_EVERY_MS 10000

#define HIST_N        180       // history: every 10 s, 30 min

static struct adc_device* g_adc;
static uint16 h_bat[HIST_N];
static int8 h_rssi[HIST_N], h_temp[HIST_N];
static int h_n, h_pos;
static uint32 g_heap_min = 0xffffffff;
static volatile uint32 g_activity_ms;   // last time somebody watched or did something (idle switch-off)
static int g_adc_ok, g_temp_ok;
static int g_last_mv, g_last_raw, g_last_temp = -999;

int board_on_usb(void) { return gpio_get_val(PA_14) ? 1 : 0; }
int board_button(void) { return gpio_get_val(PA_13) ? 1 : 0; }

static void out_pin(uint32 pin, int val)
{
	gpio_set_val(pin, val);
	gpio_set_dir(pin, GPIO_DIR_OUTPUT);
	gpio_iomap_output(pin, GPIO_IOMAP_OUTPUT);
}

void board_power_hold(void)
{
	// first thing: until here the camera only runs while the button is held
	out_pin(PA_3, 1);
	out_pin(PA_2, 1);
	out_pin(PC_4, 1);   // LED ring on as with the stock firmware; the stored setting follows in cfg_boot()
	out_pin(PC_5, 1);
	gpio_set_dir(PA_13, GPIO_DIR_INPUT);
	gpio_set_mode(PA_13, GPIO_PULL_DOWN, GPIO_PULL_LEVEL_100K);
	gpio_iomap_input(PA_13, GPIO_IOMAP_INPUT);
	gpio_set_dir(PA_14, GPIO_DIR_INPUT);
	gpio_iomap_input(PA_14, GPIO_IOMAP_INPUT);
	LOGI("board", "power hold set: PA3=%d PA2=%d, LED ring PC4=%d PC5=%d (read back), button PA13=%d, cable PA14=%d",
		gpio_get_val(PA_3), gpio_get_val(PA_2), gpio_get_val(PC_4), gpio_get_val(PC_5), board_button(), board_on_usb());
}

void board_set_ring(int on)
{
	on = on ? 1 : 0;
	gpio_set_val(PC_4, on);
	gpio_set_val(PC_5, on);
	LOGI("board", "LED ring %s (PC4=%d PC5=%d read back)", on ? "on" : "off", gpio_get_val(PC_4), gpio_get_val(PC_5));
}

// ADC0: channel = pin number, 12-bit raw value; the temperature sensor is an internal channel that the
// driver converts to degrees Celsius (hgadc_v0.c). Written after the SDK's lib/key/power_checkkey.c.
static void bat_adc_init(void)
{
	g_adc = (struct adc_device*)dev_get(HG_ADC0_DEVID);
	if(!g_adc)
	{
		LOGE("adc", "device HG_ADC0 not found: no battery voltage");
		return;
	}
	int32 r = adc_open(g_adc);   // may already be open: the Wi-Fi driver uses ADC0 too
	gpio_set_mode(PA_1, GPIO_PULL_NONE, GPIO_PULL_LEVEL_NONE);
	int32 rc = adc_add_channel(g_adc, PA_1);
	int32 rt = adc_add_channel(g_adc, ADC_CHANNEL_RF_TEMPERATURE);
	g_adc_ok = rc == RET_OK;
	g_temp_ok = rt == RET_OK;
	LOGI("adc", "adc_open %d, battery channel PA1 %d, temperature channel %d", (int)r, (int)rc, (int)rt);
}

int board_battery_mv(int* raw_out)
{
	if(!g_adc_ok)
		return 0;
	uint32 sum = 0, raw;
	for(int i = 0; i < 5; i++)   // the stock firmware also averages five samples
	{
		raw = 0;
		if(adc_get_value(g_adc, PA_1, &raw) != RET_OK)
		{
			LOGW("adc", "reading PA1 failed");
			return 0;
		}
		sum += raw;
	}
	int r = (int)(sum / 5);
	if(raw_out)
		*raw_out = r;
	g_last_raw = r;
	g_last_mv = r * 5400 / 4096;
	return g_last_mv;
}

int board_temperature(void)
{
	uint32 t = 0;
	if(g_temp_ok && adc_get_value(g_adc, ADC_CHANNEL_RF_TEMPERATURE, &t) == RET_OK)
		g_last_temp = (int)(int32)t;
	return g_last_temp;
}

// Charge in % from the voltage: a typical Li-ion curve under the camera's load, rough (no fuel gauge on the
// board). The undervoltage protection switches off at 3.30 V, that is 0 % here.
int board_battery_pct(int mv)
{
	static const int16 t[][2] = { { 4150, 100 }, { 4050, 90 }, { 3950, 80 }, { 3870, 70 }, { 3800, 60 }, { 3750, 50 },
		{ 3710, 40 }, { 3670, 30 }, { 3620, 20 }, { 3550, 10 }, { 3450, 5 }, { 3300, 0 } };
	if(mv >= t[0][0])
		return 100;
	for(unsigned i = 1; i < sizeof(t) / sizeof(t[0]); i++)
		if(mv >= t[i][0])
			return t[i][1] + (mv - t[i][0]) * (t[i - 1][1] - t[i][1]) / (t[i - 1][0] - t[i][0]);
	return 0;
}

int board_history_len(void) { return h_n; }

// i = 0 is the oldest entry
void board_history(int i, int* mv, int* rssi, int* temp)
{
	int k = (h_pos - h_n + i + HIST_N) % HIST_N;
	*mv = h_bat[k];
	*rssi = h_rssi[k];
	*temp = h_temp[k];
}

uint32 board_heap_min(void) { return g_heap_min; }

void board_activity(void) { g_activity_ms = (uint32)os_jiffies(); }

static volatile int g_idle_left = -1;   // seconds until the idle switch-off, -1: does not apply right now
int board_idle_left_s(void) { return g_idle_left; }

void board_last_battery(int* mv, int* raw)
{
	*mv = g_last_mv;
	*raw = g_last_raw;
}

// Blue LEDs blink n times: the "battery empty" signal. PA3, the green LED, is the power latch and must stay
// on until the end; the LED ring goes off first, it draws most.
static void blink_blue(int n)
{
	gpio_set_val(PC_4, 0);
	gpio_set_val(PC_5, 0);
	out_pin(PA_0, 0);
	for(int i = 0; i < n; i++)
	{
		gpio_set_val(PA_0, 1);
		os_sleep_ms(150);
		gpio_set_val(PA_0, 0);
		os_sleep_ms(150);
	}
}

// Power off the way the stock firmware does ("auto close pwr", 0x18005f78 in its image): clear the LED and
// power pins, PA3 last. With the charging cable plugged in the camera stays powered.
void board_power_off(const char* reason, int low_battery)
{
	static const uint32 pins[] = { PC_4, PC_5, PA_0, PA_2, PA_3 };
	LOGW("board", "power off (%s)", reason);
	os_sleep_ms(50);   // let the line above leave the UART
	for(unsigned i = 0; i < sizeof(pins) / sizeof(pins[0]); i++)
		gpio_set_val(pins[i], 0);
	// the button is in the power path too: the camera only goes dark once it is released
	for(int ms = 0; board_button() && ms < 30000; ms += 50)
		os_sleep_ms(50);
	os_sleep_ms(1500);
	if(!low_battery)
	{
		LOGW("board", "still powered after power off and button released - charging cable in (PA14=%d)? Carrying on",
			board_on_usb());
		gpio_set_val(PA_3, 1);
		gpio_set_val(PA_2, 1);
		board_set_ring(earcam_cfg.ring);
		return;
	}
	// low battery: do not carry on (the button may still be held). Plugging in the charging cable restarts.
	LOGW("board", "still powered (button held?) - waiting; plugging in the charging cable restarts");
	while(1)
	{
		os_sleep_ms(500);
		if(board_on_usb())
		{
			LOGI("board", "charging cable detected, restarting");
			os_sleep_ms(100);
			mcu_reset();
		}
	}
}

// Undervoltage at power-on: on battery and below BOOT_MIN_MV the camera does not start Wi-Fi and the camera
// stream (which would break the voltage down), but blinks five times and switches off.
void board_boot_battery_check(void)
{
	bat_adc_init();
	int raw = 0;
	int mv = board_battery_mv(&raw);
	int usb = board_on_usb();
	LOGI("board", "battery at power-on %d mV (raw %d), %s; minimum without cable %d mV", mv, raw,
		usb ? "charging cable in" : "on battery", BOOT_MIN_MV);
	if(usb || mv >= BOOT_MIN_MV || !g_adc_ok || mv == 0)   // 0: the reading failed, not an empty battery
		return;
	LOGE("board", "battery too low to start (%d mV) - charge it, then switch on again", mv);
	blink_blue(5);
	board_power_off("battery too low at power-on", 1);
}

static void status_line(void)
{
	int raw = 0, ok, xyz[3], turn, across, turned;
	int mv = board_battery_mv(&raw);
	int usb = board_on_usb();
	gsensor_get(&ok, xyz, &turn, &across, &turned);
	uint32 ip = wifi_ip();
	uint32 up = (uint32)(os_jiffies() / 1000);
	char net[48];
	if(wifi_is_sta())
		snprintf(net, sizeof(net), "%s rssi %d", wifi_state_text(), earcam_wifi_rssi());
	else
		snprintf(net, sizeof(net), "setup ch %d, %d device(s)", wifi_channel(), wifi_ap_clients());
	int temp = board_temperature(), rssi = earcam_wifi_rssi();
	LOGI("status", "battery %d mV %d %% (raw %d) %s | button %d | ring %d | g-sensor %s x %d y %d z %d turn %d deg%s | "
		"chip %d C | heap %u free (min %u) | wifi %s ip %d.%d.%d.%d | viewers %d | up %u:%02u:%02u",
		mv, board_battery_pct(mv), raw, usb ? "cable" : "battery", board_button(), gpio_get_val(PC_4) & gpio_get_val(PC_5),
		ok ? "ok" : "--", xyz[0], xyz[1], xyz[2], turn, turned ? " (turned over)" : "", temp,
		(unsigned)sysheap_freesize(&sram_heap), (unsigned)g_heap_min, net, IP2STR_N(ip), stream_viewers(),
		(unsigned)(up / 3600), (unsigned)(up / 60 % 60), (unsigned)(up % 60));
	h_bat[h_pos] = (uint16)mv;
	h_rssi[h_pos] = (int8)(rssi < -127 ? -127 : rssi);
	h_temp[h_pos] = (int8)(temp < -127 ? -127 : temp > 127 ? 127 : temp);
	h_pos = (h_pos + 1) % HIST_N;
	if(h_n < HIST_N)
		h_n++;

	// undervoltage while running: three low readings in a row (30 s), on battery only
	static int low_checks;
	if(mv == 0)
		return;   // the reading failed: neither low nor fine
	if(usb || mv >= RUN_MIN_MV || !g_adc_ok)
	{
		low_checks = 0;
		return;
	}
	low_checks++;
	LOGW("board", "battery low (%d mV < %d mV), check %d of %d before switching off", mv, RUN_MIN_MV, low_checks,
		RUN_LOW_CHECKS);
	if(low_checks >= RUN_LOW_CHECKS)
	{
		blink_blue(3);
		board_power_off("battery low while running", 1);
	}
}

// Button: press once = still picture on/off (web page and stream), twice within BUTTON_DOUBLE_MS = LED ring, held
// for BUTTON_OFF_MS = power off. Counting starts only after the button was released once, so holding it at
// power-on does not switch the camera off again. Presses shorter than BUTTON_MIN_MS are bounce and ignored.
static volatile int g_blink;   // blue LED: blinks asked for by any task
void board_blink(int n) { g_blink = n; }

// one 20 ms step: 60 ms on, 80 ms off per blink, without holding up the button
static void blink_tick(int step_ms)
{
	static int init, phases, t;   // phases left (on, off, on, off ...), t = ms in this phase
	if(!phases)
	{
		int n = g_blink;
		if(!n)
			return;
		g_blink = 0;
		if(!init)
		{
			out_pin(PA_0, 0);
			init = 1;
		}
		phases = n * 2;
		t = 0;
		gpio_set_val(PA_0, 1);
		return;
	}
	t += step_ms;
	if(t < (phases % 2 == 0 ? 60 : 80))   // even: LED on
		return;
	t = 0;
	phases--;
	gpio_set_val(PA_0, phases % 2 == 0 && phases ? 1 : 0);
	if(!phases)
		gpio_set_val(PA_0, 0);
}

#define BUTTON_SHORT_MS  800
#define BUTTON_MIN_MS    40
#define BUTTON_DOUBLE_MS 400
static void button_check(int step_ms)
{
	static int released_once, held_ms, last_usb = -1, clicks, gap_ms, up_samples;
	int usb = board_on_usb();
	if(usb != last_usb)
	{
		if(last_usb >= 0)
			LOGI("board", "charging cable %s (PA14=%d)", usb ? "plugged in" : "pulled out", usb);
		last_usb = usb;
	}
	if(!board_button() && released_once && held_ms && ++up_samples < 2)
		return;   // one sample low in the middle of a press (a bad contact): not a release yet
	if(board_button())
		up_samples = 0;
	if(!board_button())
	{
		if(!released_once)
		{
			LOGI("board", "button released after power-on; 1x: still picture, 2x: LED ring, holding it %d s switches off",
				BUTTON_OFF_MS / 1000);
			released_once = 1;
			held_ms = 0;
			return;
		}
		if(held_ms >= BUTTON_MIN_MS)
		{
			if(held_ms <= BUTTON_SHORT_MS)
			{
				clicks++;
				gap_ms = 0;
			}
			else
			{
				LOGI("board", "button released after %d ms", held_ms);
				clicks = 0;
			}
		}
		held_ms = 0;
		if(clicks)
		{
			gap_ms += step_ms;
			if(gap_ms >= BUTTON_DOUBLE_MS)
			{
				board_activity();
				if(clicks == 1 && cfg_btn_photo() && httpd_page_open())
				{
					LOGI("board", "button pressed once: photo for the web page");
					stream_photo_request();
				}
				else if(clicks == 1)
				{
					LOGI("board", "button pressed once: still picture %s", stream_frozen() ? "off" : "on");
					stream_freeze_request(-1);
				}
				else
				{
					struct earcam_view_cfg v = earcam_cfg;
					v.ring = !v.ring;
					LOGI("board", "button pressed twice: LED ring %s", v.ring ? "on" : "off");
					cfg_set_view(&v);
				}
				clicks = 0;
			}
		}
		return;
	}
	if(!released_once)
		return;
	held_ms += step_ms;
	if(held_ms >= BUTTON_OFF_MS)
	{
		held_ms = 0;
		clicks = 0;
		board_power_off("button held", 0);
	}
}

// Idle switch-off (setting on the web page): on battery and nobody watching (no RTSP viewer, no web page open
// in the foreground, no click) for cfg_off_min() minutes. One minute before, a warning in the log; /api/status
// says how long it is still (idle_left), the page itself never sees it run low, as an open page counts as watching.
static void idle_check(void)
{
	static int warned;
	int min = cfg_off_min();
	uint32 now = (uint32)os_jiffies();
	if(!min || board_on_usb() || stream_viewers() > 0 || !g_activity_ms)
	{
		g_activity_ms = now;   // the countdown starts afresh once it applies
		warned = 0;
		g_idle_left = -1;
		return;
	}
	int32 d = (int32)(now - g_activity_ms);   // < 0 if board_activity() on another task ran after our "now"
	uint32 idle = d > 0 ? (uint32)d : 0, limit = (uint32)min * 60000;
	if(idle > limit)
		idle = limit;
	g_idle_left = (int)((limit - idle) / 1000);
	if(idle + 60000 < limit)
		warned = 0;   // somebody watched again since the last warning
	else if(!warned)
	{
		warned = 1;
		LOGW("board", "nobody watched for %u min: switching off in 1 min (setting \"Selbst aus\")", (unsigned)(idle / 60000));
	}
	if(idle >= limit)
	{
		LOGW("board", "nobody watched for %d min on battery: switching off", min);
		board_power_off("idle", 0);
		g_activity_ms = (uint32)os_jiffies();   // still powered: charging cable or button held
	}
}

static void board_task(void* arg)
{
	const int step = 20;   // the button needs it (double press)
	int t = 0, s = 0;
	while(1)
	{
		os_sleep_ms(step);
		button_check(step);
		blink_tick(step);
		t += step;
		s += step;
		if(s >= 1000)
		{
			s = 0;
			uint32 heap = sysheap_freesize(&sram_heap);
			if(heap < g_heap_min)
				g_heap_min = heap;
			wifi_tick();
			cfg_tick();
			stream_tick();
			idle_check();
		}
		if(t >= STATUS_EVERY_MS)
		{
			t = 0;
			status_line();
		}
	}
}

// the first status line comes after 10 s, once Wi-Fi runs: the temperature sensor sits in the radio part
void board_start_task(void)
{
	os_task_create("earcam_board", board_task, NULL, OS_TASK_PRIORITY_NORMAL, 0, NULL, 2048);
}
