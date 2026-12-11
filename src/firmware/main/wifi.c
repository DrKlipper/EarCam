// EarCam firmware: Wi-Fi state, events, scan and the fallback to the setup Wi-Fi.
//
// The SDK sample starts Wi-Fi from sys_cfgs (config.c prepares it). We listen to its events (registered from
// main.c right after the SDK's own handlers, so ours runs first) and log them in plain text.
//   Home network (STA): no DHCP lease within STA_TIMEOUT_S after power-on, or the access point rejects the
//     password WRONG_KEY_LIMIT times in a row -> reboot once into the setup Wi-Fi (config.c, SETUP_ONCE).
//     Once connected the umac reconnects by itself after a drop; no fallback then.
//   Setup Wi-Fi (AP) after such a fallback: nobody connected for cfg_setup_idle_s() (5 min, doubled with
//     every fallback in a row up to 80 min) -> scan; reboot and try the home network again only if it is in
//     range (or after another hour, for hidden networks). So a router that was just off does not strand the
//     camera in setup mode, and an unreachable one does not cost a restart and flash writes every few minutes.
// A change between AP and STA always goes through a reboot: the SDK has no clean way to switch at runtime
// (docs/protokoll.md section 30).
#include "earcam.h"
#include "lib/common/sysevt.h"
#include "lib/syscfg/syscfg.h"
#include "syscfg.h"
#include "lib/umac/ieee80211.h"
#include "lib/lmac/hgic.h"
#include "lib/lmac/lmac.h"
#include "lwip/netif.h"
#include "netif/ethernetif.h"
#include <string.h>

#define STA_TIMEOUT_S      90    // power-on to DHCP lease; Wi-Fi itself starts about 5 s after power-on
#define WRONG_KEY_LIMIT     3
#define HIDDEN_RETRY_S   3600    // home network not seen in the scans: try anyway after this
#define RESCAN_S           60
#define SCAN_TIMEOUT_MS  5000

static const char hostname[] = "earwaxoscope";

static volatile int g_connected;      // STA associated
static volatile int g_dhcp_done;      // STA has a lease
static volatile int g_ever_up;        // STA had a lease once since power-on
static volatile int g_wrong_key;      // WRONG_KEY events since the last successful connect
static volatile int g_net_ready;      // user_protocol() ran
static uint32 g_net_ready_ms;

// scan results, copied right at SCAN_DONE: the umac drops entries it has not seen for 5 s
static struct os_mutex g_scan_lock;
static struct wifi_net g_nets[WIFI_MAX_NETS];
static int g_nnets;
static volatile int g_scan_busy;
static volatile int g_scan_count;     // finished scans since power-on
static uint32 g_scan_start_ms, g_scan_done_ms;
static struct hgic_bss_info g_bss[40];   // raw list: the home network is looked for in all of it
static volatile int g_home_seen;         // home network in the last scan

static uint32 now_ms(void) { return (uint32)os_jiffies(); }

int wifi_is_sta(void) { return sys_cfgs.wifi_mode == WIFI_MODE_STA; }
int wifi_connected(void) { return g_connected; }
int wifi_has_ip(void) { return wifi_is_sta() ? g_dhcp_done : g_net_ready; }

int earcam_wifi_rssi(void)
{
	struct ieee80211_stainfo st;
	if(!wifi_is_sta() || !g_connected)
		return 0;
	if(ieee80211_conf_get_stainfo(WIFI_MODE_STA, 0, NULL, &st) != 0)
		return 0;
	return st.rssi;
}

int wifi_channel(void)
{
	return ieee80211_conf_get_channel(wifi_is_sta() ? WIFI_MODE_STA : WIFI_MODE_AP);
}

int wifi_ap_clients(void)
{
	if(wifi_is_sta())
		return 0;
	int n = ieee80211_conf_get_stacnt(WIFI_MODE_AP);
	return n < 0 ? 0 : n;
}

uint32 wifi_ip(void)
{
	if(!wifi_has_ip())
		return 0;
	return lwip_netif_get_ip2("w0").addr;
}

const char* wifi_state_text(void)
{
	if(!wifi_is_sta())
		return "setup";
	if(g_dhcp_done)
		return "connected";
	if(g_connected)
		return "dhcp";
	return "connecting";
}

const char* wifi_hostname(void) { return hostname; }

// ---- scan ----

static const char* sec_name(int sec)
{
	switch(sec)
	{
		case WIFI_SEC_OPEN: return "open";
		case WIFI_SEC_WPA2: return "WPA2";
		case WIFI_SEC_WPA3: return "WPA3 only (not supported)";
		default:            return "other (not supported)";
	}
}

static int bss_security(struct hgic_bss_info* b)
{
	struct ieee80211_bss_wpadata d;
	if(!b->encrypt)
		return WIFI_SEC_OPEN;
	os_memset(&d, 0, sizeof(d));
	if(ieee80211_bss_get_wpadata(b->bssid, IEEE80211_BAND_2GHZ, &d) != 0)
		return WIFI_SEC_OTHER;
	if(d.key_mgmt & (WPA_KEY_MGMT_PSK | WPA_KEY_MGMT_PSK_SHA256))
		return WIFI_SEC_WPA2;   // also WPA2/WPA3 mixed mode
	if(d.key_mgmt & WPA_KEY_MGMT_SAE)
		return WIFI_SEC_WPA3;
	return WIFI_SEC_OTHER;      // WEP, enterprise
}

static void scan_collect(const char* why)
{
	int n = ieee80211_get_bsslist(g_bss, sizeof(g_bss) / sizeof(g_bss[0]), 0);   // strongest first
	if(n < 0)
		n = 0;
	int home = 0;
	for(int i = 0; i < n && cfg_have_home(); i++)
	{
		g_bss[i].ssid[sizeof(g_bss[i].ssid) - 1] = 0;
		if(strcmp((char*)g_bss[i].ssid, cfg_home_ssid()) == 0)
			home = 1;
	}
	g_home_seen = home;
	os_mutex_lock(&g_scan_lock, osWaitForever);
	g_nnets = 0;
	for(int i = 0; i < n && g_nnets < WIFI_MAX_NETS; i++)
	{
		struct hgic_bss_info* b = &g_bss[i];
		b->ssid[sizeof(b->ssid) - 1] = 0;
		if(!b->ssid[0])
			continue;   // hidden network
		int dup = 0;
		for(int k = 0; k < g_nnets && !dup; k++)
			dup = strcmp(g_nets[k].ssid, (char*)b->ssid) == 0;   // same network, weaker access point
		if(dup)
			continue;
		struct wifi_net* w = &g_nets[g_nnets++];
		os_memset(w, 0, sizeof(*w));
		os_memcpy(w->ssid, b->ssid, strlen((char*)b->ssid));
		w->rssi = b->signal;
		w->channel = b->freq >= 2412 ? (uint8)((b->freq - 2407) / 5) : 0;
		w->sec = (uint8)bss_security(b);
	}
	int found = g_nnets;
	os_mutex_unlock(&g_scan_lock);
	g_scan_busy = 0;
	g_scan_count++;
	g_scan_done_ms = now_ms();
	LOGI("wifi", "scan done (%s): %d access points, %d networks%s", why, n, found,
		cfg_have_home() ? (home ? ", home network in range" : ", home network not seen") : "");
	for(int i = 0; i < found; i++)
		LOGD("wifi", "  %-32s %4d dBm  ch %2d  %s", g_nets[i].ssid, g_nets[i].rssi, g_nets[i].channel,
			sec_name(g_nets[i].sec));
}

int wifi_scan_start(void)
{
	return wifi_scan_start_for(NULL);
}

int wifi_scan_start_for(const char* ssid)
{
	if(g_scan_busy)
		return 0;
	struct ieee80211_scandata p;
	os_memset(&p, 0, sizeof(p));   // the SDK example leaves ssid and flags as stack garbage
	if(ssid)
		strncpy((char*)p.ssid, ssid, sizeof(p.ssid) - 1);   // probe requests for this network
	p.chan_bitmap = 0x1FFF;        // channels 1-13
	p.scan_time = 120;             // ms per channel
	p.scan_cnt = 1;
	int ifidx = wifi_is_sta() ? WIFI_MODE_STA : WIFI_MODE_AP;
	int32 r = ieee80211_scan(ifidx, 1, &p);
	if(r != 0)
	{
		LOGW("wifi", "scan not started (%d)%s", (int)r, r == -16 ? ": busy, try again" : "");
		return (int)r;
	}
	g_scan_busy = 1;
	g_scan_start_ms = now_ms();
	LOGI("wifi", "scanning channels 1-13 (%s interface)%s", wifi_is_sta() ? "STA" : "AP",
		wifi_is_sta() ? "" : ", clients of the setup Wi-Fi may pause for about 2 s");
	return 0;
}

int wifi_scan_get(struct wifi_net* out, int max, int* busy, int* count)
{
	os_mutex_lock(&g_scan_lock, osWaitForever);
	int n = g_nnets < max ? g_nnets : max;
	os_memcpy(out, g_nets, n * sizeof(*out));
	os_mutex_unlock(&g_scan_lock);
	*busy = g_scan_busy;
	*count = g_scan_count;
	return n;
}

int wifi_scan_has_home(void)
{
	return g_home_seen;
}

// ---- events (system workqueue: keep short) ----

static void set_hostname(void)
{
	struct netif* nif = netif_find("w0");
	if(nif && nif->hostname != hostname)
		netif_set_hostname(nif, hostname);
}

static sysevt_hdl_res wifi_event(uint32 event_id, uint32 data, uint32 priv)
{
	switch(event_id & 0xffff)
	{
		case SYSEVT_WIFI_CONNECT_START:
			set_hostname();
			LOGI("wifi", "connecting to \"%s\" ...", cfg_home_ssid());
			return SYSEVT_CONSUMED;   // main.c only prints "no this event"
		case SYSEVT_WIFI_CONNECTTED:
		{
			uint8 b[6] = { 0 };
			set_hostname();   // before main.c restarts DHCP for this connection
			ieee80211_conf_get_bssid(WIFI_MODE_STA, b);
			g_connected = 1;
			g_wrong_key = 0;
			LOGI("wifi", "connected to \"%s\", access point " MACSTR ", channel %d", cfg_home_ssid(), MAC2STR(b),
				(int)ieee80211_conf_get_channel(WIFI_MODE_STA));
			break;            // main.c: DHCP, access point cache
		}
		case SYSEVT_WIFI_CONNECT_FAIL:
			LOGW("wifi", "connect failed, status code %u", (unsigned)data);
			return SYSEVT_CONSUMED;
		case SYSEVT_WIFI_DISCONNECT:
			g_connected = 0;
			g_dhcp_done = 0;
			if(data == 60000)
				LOGW("wifi", "\"%s\" not found (out of range, switched off, or 5 GHz only?)", cfg_home_ssid());
			else
				LOGW("wifi", "disconnected, reason %u", (unsigned)data);
			break;
		case SYSEVT_WIFI_WRONG_KEY:
			g_wrong_key++;
			LOGW("wifi", "access point rejected the password (%d of %d before the setup Wi-Fi starts)", g_wrong_key,
				WRONG_KEY_LIMIT);
			return SYSEVT_CONSUMED;
		case SYSEVT_WIFI_SCAN_START:
			return SYSEVT_CONSUMED;
		case SYSEVT_WIFI_SCAN_DONE:
			if(g_scan_busy)
				scan_collect("event");
			break;
		case SYSEVT_WIFI_STA_CONNECTTED:
			LOGI("wifi", "device joined the setup Wi-Fi (AID %u), now %d", (unsigned)data, wifi_ap_clients());
			break;
		case SYSEVT_WIFI_STA_DISCONNECT:
			LOGI("wifi", "device left the setup Wi-Fi (AID %u)", (unsigned)data);
			break;
		case SYSEVT_WIFI_TX_SUCCESS:
		case SYSEVT_WIFI_TX_FAIL:
		case SYSEVT_WIFI_UNPAIR:
			return SYSEVT_CONSUMED;
		default:
			break;
	}
	return SYSEVT_CONTINUE;
}

static sysevt_hdl_res net_event(uint32 event_id, uint32 data, uint32 priv)
{
	if(event_id == SYS_EVENT(SYS_EVENT_NETWORK, SYSEVT_LWIP_DHCPC_DONE))
	{
		struct netif* nif = (struct netif*)data;
		g_dhcp_done = 1;
		if(!g_ever_up)
		{
			LOGI("wifi", "home network up %u ms after power-on", (unsigned)now_ms());
			cfg_note_connected();
		}
		g_ever_up = 1;
		if(nif)
			LOGI("wifi", "IP " IPSTR " (mask " IPSTR ", gateway " IPSTR "), host name \"%s\": picture rtsp://" IPSTR
				":7070/webcam, web page http://" IPSTR "/, log nc " IPSTR " %d", IP2STR_N(nif->ip_addr.addr),
				IP2STR_N(nif->netmask.addr), IP2STR_N(nif->gw.addr), hostname, IP2STR_N(nif->ip_addr.addr),
				IP2STR_N(nif->ip_addr.addr), IP2STR_N(nif->ip_addr.addr), EARCAM_LOG_PORT);
	}
	else if(event_id == SYS_EVENT(SYS_EVENT_NETWORK, SYSEVT_DHCPD_NEW_IP))
		LOGI("wifi", "setup Wi-Fi: gave " IPSTR " to a device", IP2STR_H(data));   // host byte order here
	return SYSEVT_CONTINUE;
}

// called from main.c after sys_event_init() and the SDK's handlers, before sys_wifi_init()
void earcam_sysevents_init(void)
{
	os_mutex_init(&g_scan_lock);
	int32 a = sys_event_take(SYS_EVENT(SYS_EVENT_WIFI, 0), wifi_event, 0);
	int32 b = sys_event_take(SYS_EVENT(SYS_EVENT_NETWORK, 0), net_event, 0);
	LOGI("wifi", "event handlers registered (%d, %d)", (int)a, (int)b);
}

// liblmac: debug level 0 = quiet, 1..2 = statistics block every 5 s (lmac_bgn_main_task prints it whenever
// the level is not 0), from 3 on also the session keys, so never above 2
static void* g_lmac_ops;

void wifi_set_lmac_stats(int on)
{
	extern int32 lmac_bgn_set_dbg_level(void* ops, uint8 level);
	if(g_lmac_ops)
		lmac_bgn_set_dbg_level(g_lmac_ops, on ? 2 : 0);
}

// from main.c right after lmac_bgn_init()
void earcam_lmac_ready(void* ops)
{
	g_lmac_ops = ops;
	wifi_set_lmac_stats(cfg_lmac_stats());
	LOGI("wifi", "liblmac debug level %d (%s)", cfg_lmac_stats() ? 2 : 0,
		cfg_lmac_stats() ? "statistics every 5 s; can be switched off on the web page" : "no statistics");
}

// No transmit level setting: efw-4 had one (lmac_set_rf_pwr_level 10, "high current"). On this board level 10
// stopped all transmission within seconds (frames queued, none sent, the access points dropped us with reason
// 34), and as it was stored, the camera stayed off the network after every restart. docs/protokoll.md section 30.

void wifi_net_ready(void)
{
	g_net_ready = 1;
	g_net_ready_ms = now_ms();
	set_hostname();
}

// ---- once a second from the board task ----

void earcam_reboot(const char* why)
{
	cfg_flush();
	LOGW("main", "restart: %s", why);
	os_sleep_ms(300);   // let the log line out (UART and TCP)
	mcu_reset();
}

void wifi_tick(void)
{
	static uint32 idle_s;
	static int first_scan_done, scan_tries;
	uint32 t = now_ms();
	if(g_scan_busy && t - g_scan_start_ms > SCAN_TIMEOUT_MS)
		scan_collect("timeout");   // no SCAN_DONE event: take what the umac has
	if(!g_net_ready)
		return;
	if(wifi_is_sta())
	{
		if(g_ever_up)
			return;   // was up once: the umac reconnects by itself
		if(g_wrong_key >= WRONG_KEY_LIMIT)
		{
			LOGE("wifi", "\"%s\" rejected the password %d times: starting the setup Wi-Fi", cfg_home_ssid(), g_wrong_key);
			cfg_setup_once(EARCAM_FAIL_WRONG_KEY);
			earcam_reboot("setup Wi-Fi (password rejected)");
		}
		if(t >= STA_TIMEOUT_S * 1000)
		{
			LOGE("wifi", "no connection to \"%s\" within %d s: starting the setup Wi-Fi", cfg_home_ssid(), STA_TIMEOUT_S);
			cfg_setup_once(EARCAM_FAIL_TIMEOUT);
			earcam_reboot("setup Wi-Fi (home network not reached)");
		}
		return;
	}
	// setup Wi-Fi: scan once shortly after start, before anybody joins
	if(!first_scan_done && t - g_net_ready_ms > 2000)
		first_scan_done = wifi_scan_start() == 0 || ++scan_tries >= 10;
	if(!cfg_have_home())
		return;   // nothing to go back to
	if(wifi_ap_clients() > 0)
	{
		idle_s = 0;
		return;
	}
	uint32 limit = cfg_setup_idle_s();
	if(++idle_s < limit)
		return;
	if(idle_s == limit)
		LOGI("wifi", "nobody in the setup Wi-Fi for %u s: looking for \"%s\"", (unsigned)limit, cfg_home_ssid());
	if(g_scan_count && t - g_scan_done_ms < RESCAN_S * 1000 && wifi_scan_has_home())
		earcam_reboot("home network in range again");
	if(idle_s >= limit + HIDDEN_RETRY_S)
		earcam_reboot("home network not seen for an hour, trying anyway (hidden network?)");
	if(!g_scan_busy && (!g_scan_count || t - g_scan_done_ms >= RESCAN_S * 1000))
		wifi_scan_start_for(cfg_home_ssid());
}
