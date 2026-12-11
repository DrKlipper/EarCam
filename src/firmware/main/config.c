// EarCam firmware: settings in flash and the Wi-Fi mode for this boot.
//
// Everything lives in sys_cfgs.earcam (earcam_cfg.h), saved with the SDK's syscfg_save(). The SDK's own
// Wi-Fi fields (sys_cfgs.ssid/passwd/psk/key_mgmt, shared by AP and STA) are rebuilt in RAM on every boot
// from our fields, before sys_wifi_init() reads them: home network as STA, or the setup Wi-Fi as AP. So
// whatever the SDK saves later (the access point cache on every connect, the AP channel) can never
// overwrite the home network.
//
// syscfg_save() writes the whole struct into one of two 4 KB sectors in turn and only marks the other one
// invalid, without erasing it. To really remove a password (forget, new network), we clear it everywhere in
// RAM and save twice, so both sectors are rewritten without it.
#include "earcam.h"
#include "lib/syscfg/syscfg.h"
#include "syscfg.h"
#include <string.h>

#define VIEW_SAVE_DELAY_MS 2000   // picture settings: save once the user stopped clicking

struct earcam_view_cfg earcam_cfg;

static const struct earcam_view_cfg view_defaults = {
	.mirror = 0,
	.flip = 0,
	.auto_turn = 1,
	.up_axis = 0,   // +Z points up while the picture is upright (docs/protokoll.md section 26)
	.ring = 1,
};

static int g_setup;          // this boot runs the setup Wi-Fi (AP)
static int g_setup_reason;   // EARCAM_FAIL_* that led to it, EARCAM_FAIL_NONE: no home network stored
static char g_setup_ssid[33];
static volatile int g_view_dirty, g_connected_note;
static volatile uint32 g_view_changed_ms, g_view_retry_ms = VIEW_SAVE_DELAY_MS;

static struct earcam_flash_cfg* fc(void) { return &sys_cfgs.earcam; }

int cfg_setup_mode(void) { return g_setup; }
int cfg_setup_reason(void) { return g_setup_reason; }
int cfg_have_home(void) { return fc()->sta_ssid[0] != 0; }
const char* cfg_home_ssid(void) { return (const char*)fc()->sta_ssid; }
const char* cfg_setup_ssid(void) { return g_setup_ssid; }
int cfg_fail_count(void) { return fc()->fail_count; }
// 1: a change waits for its save (2 s after the last one), 2: a save failed and is being retried
int cfg_view_pending(void) { return g_view_dirty ? (g_view_retry_ms > VIEW_SAVE_DELAY_MS ? 2 : 1) : 0; }
static void picture_changed(void);   // marks the settings as not saved, cfg_tick writes them
int cfg_lmac_stats(void) { return !(fc()->lmac_stats_off & 1); }
int cfg_btn_photo(void) { return (fc()->lmac_stats_off >> 1) & 1; }   // bit 1 of the same byte: the config struct has no room

int cfg_set_btn_photo(int on)
{
	if(cfg_btn_photo() == !!on)
		return 0;
	fc()->lmac_stats_off = (uint8)((fc()->lmac_stats_off & 1) | (on ? 2 : 0));
	LOGI("cfg", "button press once: %s", on ? "photo for the web page" : "still picture");
	int r = cfg_save("button");
	if(r)
		picture_changed();   // cfg_tick saves it later
	return r;
}

static const struct earcam_img_cfg img_defaults = { 0, 8, 0x8c, 100, 0x01, 0x5c };   // our BF20A6 table

const struct earcam_img_cfg* cfg_img(void) { return fc()->img.valid ? &fc()->img : &img_defaults; }
int cfg_img_custom(void) { return fc()->img.valid; }

// the ranges of the web page's sliders (contrast or AE target near 0 only give a black picture)
static void img_clamp(struct earcam_img_cfg* n)
{
	if(n->bright > 63) n->bright = 63;
	if(n->bright < -63) n->bright = -63;
	if(n->contrast < 32) n->contrast = 32;
	if(n->sat > EARCAM_SAT_MAX) n->sat = EARCAM_SAT_MAX;
	if(n->ae < 20) n->ae = 20;
	if(n->ae > 200) n->ae = 200;
}

static void cam_clamp(struct earcam_cam_cfg* c)
{
	if(c->wb > EARCAM_WB_FIXED)
		c->wb = EARCAM_WB_AUTO;
	if(c->gain > 127)
		c->gain = 127;
	if(c->exp_max > 20)   // 20 steps are 0.2 s per frame; more would drop RTSP viewers (they expect frames every second)
		c->exp_max = 20;
	if(c->exp_max == 3)
		c->exp_max = 0;   // our table's value
	if(c->jpeg_kb && (c->jpeg_kb < 8 || c->jpeg_kb > 17))
		c->jpeg_kb = c->jpeg_kb < 8 ? 8 : 17;   // larger would starve the 40 node pool
	if(c->jpeg_kb == 15)
		c->jpeg_kb = 0;   // the default
	if(c->wb_r > 63)   // 6 bit registers
		c->wb_r = 63;
	if(c->wb_b > 63)
		c->wb_b = 63;

	c->bits &= EARCAM_CAM_DENOISE | EARCAM_CAM_NEGATIVE;
}

static void picture_changed(void)
{
	g_view_changed_ms = (uint32)os_jiffies();
	g_view_dirty = 1;
}

// apply now, saved 2 s after the last change (as the picture settings); reset = back to the table's values
int cfg_set_image(const struct earcam_img_cfg* c, int reset)
{
	struct earcam_img_cfg n = reset ? img_defaults : *c;
	img_clamp(&n);
	n.valid = reset ? 0 : 1;
	fc()->img = n;   // first: a retry running at the same time (camera.c) must not write the old values back
	if(reset)
	{
		memset(&fc()->cam, 0, sizeof(fc()->cam));   // "Standard" resets the camera settings too, and the lock
		cam_jpeg_target(0);
		cam_set_ae_lock(0);
		cam_ae_lock_clear();   // also if the sensor did not take it: the settings below write the register anyway
	}
	int r = cam_apply_settings();
	picture_changed();
	return r;
}

const struct earcam_cam_cfg* cfg_cam(void) { return &fc()->cam; }

int cfg_cam_custom(void)   // measured gains kept for a later "Fest" do not count
{
	static const struct earcam_cam_cfg zero;
	struct earcam_cam_cfg c = fc()->cam;
	if(c.wb != EARCAM_WB_FIXED)
		c.wb_r = c.wb_b = 0;
	return memcmp(&c, &zero, sizeof(zero)) != 0;
}

// camera settings (white balance, gain, exposure limit, denoise, negative, JPEG size)
int cfg_set_cam(const struct earcam_cam_cfg* c)
{
	struct earcam_cam_cfg n = *c;
	cam_clamp(&n);
	fc()->cam = n;
	cam_jpeg_target(n.jpeg_kb);
	int r = cam_apply_settings();
	picture_changed();
	return r;
}

int cfg_off_min(void) { return fc()->off_min; }

int cfg_set_off_min(int min)
{
	if(min < 0)
		min = 0;
	if(min > 240)
		min = 240;
	if(fc()->off_min == min)
		return 0;
	fc()->off_min = (uint8)min;
	LOGI("cfg", "switch off on battery after %d min nobody watched%s", min, min ? "" : " (never)");
	return cfg_save("idle switch-off");
}

int cfg_set_lmac_stats(int on)
{
	fc()->lmac_stats_off = (uint8)((fc()->lmac_stats_off & ~1) | (on ? 0 : 1));
	wifi_set_lmac_stats(on);
	return cfg_save(on ? "Wi-Fi statistics on" : "Wi-Fi statistics off");
}

const char* cfg_fail_text(int reason)
{
	switch(reason)
	{
		case EARCAM_FAIL_TIMEOUT:   return "home network not reached";
		case EARCAM_FAIL_WRONG_KEY: return "password rejected";
		case EARCAM_FAIL_USER:      return "started from the web page";
		default:                    return "no home network stored";
	}
}

int cfg_save(const char* why)
{
	fc()->view = earcam_cfg;
	for(int attempt = 1; attempt <= 2; attempt++)
	{
		uint32 t0 = (uint32)os_jiffies();
		int32 r = syscfg_save();
		uint32 ms = (uint32)os_jiffies() - t0;
		if(r == RET_OK)
		{
			LOGI("cfg", "settings saved (%s), %u ms", why, (unsigned)ms);
			return 0;
		}
		// another save (the SDK's access point cache) may have changed sys_cfgs during the check
		LOGW("cfg", "saving settings (%s) failed (%d), attempt %d", why, (int)r, attempt);
		os_sleep_ms(100);
	}
	LOGE("cfg", "settings NOT saved (%s)", why);
	return -1;
}

// both sectors: the second save goes to the other one, so no older copy is left behind. Once the first save
// went through, the new record is the valid one: no rollback then, only a warning if the second one failed.
static int cfg_save_both(const char* why)
{
	if(cfg_save(why) != 0)
		return -1;
	if(cfg_save(why) != 0)
		LOGW("cfg", "second save failed: the other flash sector may still hold the previous record");
	return 0;
}

static void sanitize_view(struct earcam_view_cfg* v)
{
	v->mirror = v->mirror ? 1 : 0;
	v->flip = v->flip ? 1 : 0;
	v->auto_turn = v->auto_turn ? 1 : 0;
	v->up_axis &= 3;
	v->ring = v->ring ? 1 : 0;
}

static int sdk_has_secret(void)
{
	static const uint8 zero[32];
	return sys_cfgs.passwd[0] != 0 || memcmp(sys_cfgs.psk, zero, sizeof(sys_cfgs.psk)) != 0;
}

// The SDK's working copy of the network: only needed until sys_wifi_init() has passed it to the umac
static void scrub_sdk_wifi(void)
{
	os_memset(sys_cfgs.ssid, 0, sizeof(sys_cfgs.ssid));
	os_memset(sys_cfgs.passwd, 0, sizeof(sys_cfgs.passwd));
	os_memset(sys_cfgs.psk, 0, sizeof(sys_cfgs.psk));
	sys_cfgs.key_mgmt = WPA_KEY_MGMT_NONE;
	os_memset(sys_cfgs.bssid, 0, sizeof(sys_cfgs.bssid));   // access point cache of the old network
	os_memset(&sys_cfgs.bss_data, 0, sizeof(sys_cfgs.bss_data));
	sys_cfgs.station_channel = 0;
}

// Called from user_io_preconfig(): sys_cfgs is loaded, Wi-Fi not started yet
void cfg_boot(void)
{
	struct earcam_flash_cfg* c = fc();
	int dirty = 0, scrub_both = 0;
	if(c->magic != EARCAM_CFG_MAGIC || c->version != EARCAM_CFG_VERSION)
	{
		LOGI("cfg", "no EarCam settings in flash (magic 0x%08x, version %u): defaults, no home network",
			(unsigned)c->magic, (unsigned)c->version);
		memset(c, 0, sizeof(*c));
		c->magic = EARCAM_CFG_MAGIC;
		c->version = EARCAM_CFG_VERSION;
		c->len = sizeof(*c);
		c->view = view_defaults;
		dirty = 1;
	}
	c->sta_ssid[sizeof(c->sta_ssid) - 1] = 0;
	if(c->img.valid)
		img_clamp(&c->img);   // an earlier efw-4 stored saturation up to 200 %
	cam_clamp(&c->cam);
	cam_jpeg_target(c->cam.jpeg_kb);
	if(c->rf_level)
	{
		// efw-4's transmit level 10 cut the camera off the network (wifi.c): back to the normal level for good
		LOGW("cfg", "transmit level %u stored by efw-4 removed: it stopped Wi-Fi on this board", (unsigned)c->rf_level);
		c->rf_level = 0;
		dirty = 1;
	}
	c->sta_passwd[sizeof(c->sta_passwd) - 1] = 0;
	sanitize_view(&c->view);
	earcam_cfg = c->view;
	snprintf(g_setup_ssid, sizeof(g_setup_ssid), "%s%02x%02x%02x", SSID_DEFAULT, sys_cfgs.mac[5], sys_cfgs.mac[4],
		sys_cfgs.mac[3]);

	if(c->flags & EARCAM_FLAG_SETUP_ONCE)
	{
		// one boot in the setup Wi-Fi; the next one tries the home network again
		c->flags &= ~EARCAM_FLAG_SETUP_ONCE;
		g_setup = 1;
		g_setup_reason = c->last_fail;
		dirty = 1;
	}
	else if(!cfg_have_home())
	{
		g_setup = 1;
		g_setup_reason = EARCAM_FAIL_NONE;
	}

	if(g_setup)
	{
		if(!cfg_have_home() && sdk_has_secret())
			dirty = scrub_both = 1;   // a password left in the SDK fields (older record): out of both sectors
		scrub_sdk_wifi();
		sys_cfgs.default_wifi_mode = WIFI_MODE_AP;
		os_memcpy(sys_cfgs.ssid, g_setup_ssid, strlen(g_setup_ssid));
		sys_cfgs.channel = 0;   // automatic channel selection at boot
		sys_cfgs.ipaddr = IP_ADDR_DEFAULT;
		sys_cfgs.netmask = NET_MASK_DEFAULT;
		sys_cfgs.gw_ip = GW_IP_DEFAULT;
		sys_cfgs.dhcpd_startip = DHCP_START_IP_DEFAULT;
		sys_cfgs.dhcpd_endip = DHCP_END_IP_DEFAULT;
		sys_cfgs.dhcpd_lease_time = 3600;
		sys_cfgs.dhcpd_en = 1;
		if(cfg_have_home())
			LOGI("cfg", "Wi-Fi: setup mode (%s, %u time(s) in a row), own open Wi-Fi \"%s\" at 192.168.4.1; home "
				"network \"%s\" stays stored", cfg_fail_text(g_setup_reason), (unsigned)c->fail_count, g_setup_ssid,
				c->sta_ssid);
		else
			LOGI("cfg", "Wi-Fi: setup mode (%s), own open Wi-Fi \"%s\" at 192.168.4.1", cfg_fail_text(g_setup_reason),
				g_setup_ssid);
	}
	else
	{
		uint8 bssid[6], ch = sys_cfgs.station_channel;
		struct ieee80211_bss_wpadata bd;
		os_memcpy(bssid, sys_cfgs.bssid, sizeof(bssid));   // the access point cache survives the scrub
		bd = sys_cfgs.bss_data;
		scrub_sdk_wifi();
		os_memcpy(sys_cfgs.bssid, bssid, sizeof(bssid));
		sys_cfgs.bss_data = bd;
		sys_cfgs.station_channel = ch;
		sys_cfgs.default_wifi_mode = WIFI_MODE_STA;
		os_memcpy(sys_cfgs.ssid, c->sta_ssid, strlen((char*)c->sta_ssid));   // at most 31 characters
		strncpy(sys_cfgs.passwd, c->sta_passwd, sizeof(sys_cfgs.passwd) - 1);
		os_memcpy(sys_cfgs.psk, c->sta_psk, sizeof(sys_cfgs.psk));
		sys_cfgs.key_mgmt = c->sta_key_mgmt;
		sys_cfgs.dhcpc_en = 1;
		sys_cfgs.ipaddr = 0;    // from DHCP; until then 0.0.0.0 instead of the setup address
		sys_cfgs.netmask = 0;
		sys_cfgs.gw_ip = 0;
		LOGI("cfg", "Wi-Fi: home network \"%s\" (%s), DHCP%s", c->sta_ssid,
			c->sta_key_mgmt == WPA_KEY_MGMT_NONE ? "open" : "WPA2-PSK",
			sys_cfgs.station_channel ? ", access point cached from last time" : "");
	}
	LOGI("cfg", "picture: mirror %d, flip %d, auto turn %d, up axis %d, LED ring %d", earcam_cfg.mirror,
		earcam_cfg.flip, earcam_cfg.auto_turn, earcam_cfg.up_axis, earcam_cfg.ring);
	if(scrub_both)
		cfg_save_both("boot, Wi-Fi password fields cleared in both sectors");
	else if(dirty)
		cfg_save("boot");
}

static int hexval(char ch)
{
	if(ch >= '0' && ch <= '9') return ch - '0';
	if(ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
	if(ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
	return -1;
}

// New home network from the web page; ssid are raw bytes (not necessarily UTF-8). Returns NULL when saved,
// else the reason in plain text (German, shown on the page).
const char* cfg_set_home(const uint8* ssid, int sl, const char* pass)
{
	struct earcam_flash_cfg* c = fc();
	struct earcam_flash_cfg old = *c;
	size_t pl = strlen(pass);
	uint8 psk[32];
	uint32 key_mgmt;
	if(sl < 1 || sl > 31)
		return "Der Netzwerkname muss 1 bis 31 Zeichen lang sein.";
	if(memchr(ssid, 0, sl))
		return "Der Netzwerkname enthält ein Nullzeichen.";
	if(pl == 0)
		key_mgmt = WPA_KEY_MGMT_NONE;
	else if(pl == 64)
	{
		// 64 hex digits are the key itself (PMK), no passphrase
		for(int i = 0; i < 32; i++)
		{
			int hi = hexval(pass[2 * i]), lo = hexval(pass[2 * i + 1]);
			if(hi < 0 || lo < 0)
				return "Ein Schlüssel mit 64 Zeichen muss aus Hex-Ziffern bestehen.";
			psk[i] = (uint8)(hi << 4 | lo);
		}
		key_mgmt = WPA_KEY_MGMT_PSK;
	}
	else if(pl >= 8 && pl <= 63)
	{
		uint8 s[33];
		os_memset(s, 0, sizeof(s));
		os_memcpy(s, ssid, sl);
		uint32 t0 = (uint32)os_jiffies();
		mcu_watchdog_feed();
		wpa_passphrase(s, (char*)pass, psk);   // PBKDF2 with 4096 rounds, in software
		mcu_watchdog_feed();
		LOGI("cfg", "WPA2 key derived from the passphrase in %u ms", (unsigned)((uint32)os_jiffies() - t0));
		key_mgmt = WPA_KEY_MGMT_PSK;
	}
	else
		return "Das Passwort muss 8 bis 63 Zeichen lang sein (oder leer für ein offenes Netz).";

	os_memset(c->sta_ssid, 0, sizeof(c->sta_ssid));
	os_memcpy(c->sta_ssid, ssid, sl);
	os_memset(c->sta_passwd, 0, sizeof(c->sta_passwd));
	os_memcpy(c->sta_passwd, pass, pl);
	if(key_mgmt == WPA_KEY_MGMT_PSK)
		os_memcpy(c->sta_psk, psk, sizeof(c->sta_psk));
	else
		os_memset(c->sta_psk, 0, sizeof(c->sta_psk));
	os_memset(psk, 0, sizeof(psk));
	c->sta_key_mgmt = key_mgmt;
	c->flags &= ~EARCAM_FLAG_SETUP_ONCE;
	c->last_fail = EARCAM_FAIL_NONE;
	c->fail_count = 0;
	scrub_sdk_wifi();   // old network out of the SDK fields; cfg_boot builds them anew after the restart
	LOGI("cfg", "new home network \"%s\" (%s)", c->sta_ssid, key_mgmt == WPA_KEY_MGMT_NONE ? "open" : "WPA2-PSK");
	if(cfg_save_both("home network") != 0)
	{
		*c = old;
		return "Speichern im Flash ist fehlgeschlagen (Details im Log). Bitte noch einmal versuchen.";
	}
	return NULL;
}

int cfg_forget_home(void)
{
	struct earcam_flash_cfg* c = fc();
	struct earcam_flash_cfg old = *c;
	os_memset(c->sta_ssid, 0, sizeof(c->sta_ssid));
	os_memset(c->sta_passwd, 0, sizeof(c->sta_passwd));
	os_memset(c->sta_psk, 0, sizeof(c->sta_psk));
	c->sta_key_mgmt = WPA_KEY_MGMT_NONE;
	c->flags &= ~EARCAM_FLAG_SETUP_ONCE;
	c->last_fail = EARCAM_FAIL_NONE;
	c->fail_count = 0;
	scrub_sdk_wifi();
	if(cfg_save_both("forget home network") != 0)
	{
		*c = old;
		return -1;
	}
	LOGW("cfg", "home network forgotten (both flash sectors rewritten)");
	return 0;
}

int cfg_setup_once(int reason)
{
	struct earcam_flash_cfg* c = fc();
	struct earcam_flash_cfg old = *c;
	c->flags |= EARCAM_FLAG_SETUP_ONCE;
	c->last_fail = (uint8)reason;
	if(reason != EARCAM_FAIL_USER && c->fail_count < 255)
		c->fail_count++;
	if(cfg_save("setup Wi-Fi on next boot") != 0)
	{
		*c = old;
		return -1;
	}
	return 0;
}

// Setup Wi-Fi after a fallback: how long nobody may be connected before trying the home network again.
// 5 min, doubled for every fallback in a row up to 80 min, so an unreachable network does not cost a restart
// and two flash writes every few minutes forever.
uint32 cfg_setup_idle_s(void)
{
	int n = fc()->fail_count;
	if(n < 1)
		n = 1;
	if(n > 5)
		n = 5;
	return 300u << (n - 1);
}

// The home network gave us an address: reset the fallback counter (saved by cfg_tick, not in the event handler)
void cfg_note_connected(void)
{
	if(fc()->fail_count || fc()->last_fail)
		g_connected_note = 1;
}

int cfg_set_view(const struct earcam_view_cfg* v)
{
	struct earcam_view_cfg n = *v;
	sanitize_view(&n);
	if(memcmp(&n, &earcam_cfg, sizeof(n)) == 0)
		return 0;
	int ring_changed = n.ring != earcam_cfg.ring;
	earcam_cfg = n;   // the g-sensor task applies mirror/flip within 200 ms
	if(ring_changed)
		board_set_ring(n.ring);
	LOGI("cfg", "picture: mirror %d, flip %d, auto turn %d, up axis %d, LED ring %d (saved in %d s)", n.mirror, n.flip,
		n.auto_turn, n.up_axis, n.ring, VIEW_SAVE_DELAY_MS / 1000);
	g_view_changed_ms = (uint32)os_jiffies();
	g_view_dirty = 1;
	return 0;
}

// before a restart: do not lose a picture change made in the last 2 s
void cfg_flush(void)
{
	if(g_view_dirty)
	{
		g_view_dirty = 0;
		cfg_save("picture settings, before restart");
	}
}

// once a second from the board task: delayed saves
void cfg_tick(void)
{
	if(g_connected_note)
	{
		g_connected_note = 0;
		fc()->fail_count = 0;
		fc()->last_fail = EARCAM_FAIL_NONE;
		cfg_save("home network reached, fallback counter reset");
	}
	if(g_view_dirty && (uint32)os_jiffies() - g_view_changed_ms >= g_view_retry_ms)
	{
		g_view_dirty = 0;   // a change during the save sets it again
		if(cfg_save("picture settings") == 0)
			g_view_retry_ms = VIEW_SAVE_DELAY_MS;
		else
		{
			// try again later, waiting longer each time (a worn sector must not be erased every second)
			g_view_retry_ms = g_view_retry_ms < 300000 ? g_view_retry_ms * 2 : 300000;
			g_view_changed_ms = (uint32)os_jiffies();
			g_view_dirty = 1;
		}
	}
}
