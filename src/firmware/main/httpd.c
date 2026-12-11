// EarCam firmware: web server on port 80. The SDK has none that is usable (docs/protokoll.md section 30), so
// this is a small HTTP/1.0 server of our own: one task, "Connection: close", up to MAX_CONN connections open
// at the same time. Browsers open spare connections in advance and send the next request over one of them,
// possibly much later. Closing such an idle connection early makes a POST sent over it fail (browsers repeat
// a GET by themselves, a POST not), so idle connections may stay open longer than browsers keep them
// (Chrome: 10 s), and whichever connection has a complete request is served first.
//   GET  /             the page (src/firmware/web/index.html, gzip, built into page_html.h by tools/fw)
//   GET  /api/status   all sensor data and settings as JSON (the page polls it every 2 s; ?vis=1: page in front)
//   GET  /snap.jpg     one JPEG from the camera (stream.c)
//   GET  /api/log      the log from a position (logsrv.c ring buffer)
//   POST /api/view, /api/image, /api/cam, /api/power ...   settings (form encoded, missing keys stay)
//   POST /api/freeze, /api/photo_done, /api/button, /api/wb_here   still picture, photo, button mode, white balance
//   POST /wifi         home network (ssid, pass), saved, then restart into it
// The complete list with curl examples is on the page's Info tab (API table in web/index.html).
// In the setup Wi-Fi every other host or path is redirected to http://192.168.4.1/ (together with the DNS
// answers in dns_eloop.c phones then open the page by themselves).
// No login, as with the stock firmware and OpenBeken; but other web pages must not change anything: a POST
// whose Origin is not this camera gets 403 (cross-site forms), and in the home network only the camera's IP
// and its host name are accepted as Host (DNS rebinding).
//
// lwIP on this SDK: SO_RCVTIMEO/SO_SNDTIMEO take an int in ms (LWIP_SO_SNDRCVTIMEO_NONSTANDARD), socket 0 is
// valid (so never close()/read()/write(), always closesocket()/recv()/send()), and closing with unread input
// sends a RST, so the request is read completely and drained before closing.
#include "earcam.h"
#include "lwip/sockets.h"
#include "lib/syscfg/syscfg.h"
#include "syscfg.h"
#include "lib/heap/sysheap.h"
#include "netif/ethernetif.h"
#include "page_html.h"
#include "osal/string.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>

#define HTTP_PORT        80
#define SEND_TIMEOUT_MS  5000

enum { ACT_NONE, ACT_REBOOT, ACT_OFF };

struct request {
	char method[8];
	char path[48];
	char query[64];
	char host[48];
	char origin[64];
	const char* body;
	int body_len;
};

#define MAX_CONN        3
#define REQ_SIZE        1536
#define IDLE_MS         15000   // connection without a single byte (spare connection of a browser)
#define PARTIAL_MS      5000    // a started request must be complete within this

struct conn {
	int    fd;          // -1 = free
	int    len;         // bytes in buf
	uint32 since_ms;    // accepted at, then: first byte of the request arrived at
	uint32 peer;        // IPv4, network byte order
	char   buf[REQ_SIZE];
};

static struct conn g_conn[MAX_CONN];
static char out[1536];
static int out_len, out_fd, out_err;
static int g_action;
static const char* g_action_why;

// ---- output ----

static int send_all(int fd, const char* p, int n)
{
	while(n > 0)
	{
		int r = send(fd, p, n, 0);
		if(r <= 0)
			return -1;
		p += r;
		n -= r;
	}
	return 0;
}

static void out_flush(void)
{
	if(out_len && !out_err && send_all(out_fd, out, out_len) < 0)
		out_err = 1;
	out_len = 0;
}

static void out_raw(const char* p, int n)
{
	if(out_len + n > (int)sizeof(out))
		out_flush();
	if(n > (int)sizeof(out))
	{
		if(!out_err && send_all(out_fd, p, n) < 0)   // large constant (the page): straight from flash
			out_err = 1;
		return;
	}
	os_memcpy(out + out_len, p, n);
	out_len += n;
}

static void out_str(const char* s) { out_raw(s, strlen(s)); }

static void out_fmt(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void out_fmt(const char* fmt, ...)
{
	for(int pass = 0; pass < 2; pass++)
	{
		va_list ap;
		va_start(ap, fmt);
		int room = (int)sizeof(out) - out_len;
		int n = vsnprintf(out + out_len, room, fmt, ap);
		va_end(ap);
		if(n < 0)
			return;
		if(n < room)
		{
			out_len += n;
			return;
		}
		if(pass == 0)
			out_flush();   // did not fit: send what is there and try again in the empty buffer
		else
			out_len = sizeof(out) - 1;   // longer than the whole buffer: truncated
	}
}

static void out_json_str(const char* s)
{
	char b[8];
	out_raw("\"", 1);
	for(; *s; s++)
	{
		unsigned char ch = (unsigned char)*s;
		if(ch == '"' || ch == '\\')
		{
			b[0] = '\\';
			b[1] = (char)ch;
			out_raw(b, 2);
		}
		else if(ch < 0x20)
		{
			snprintf(b, sizeof(b), "\\u%04x", ch);
			out_raw(b, 6);
		}
		else
			out_raw((const char*)s, 1);
	}
	out_raw("\"", 1);
}

static void out_html_str(const char* s)
{
	for(; *s; s++)
	{
		switch(*s)
		{
			case '&': out_str("&amp;"); break;
			case '<': out_str("&lt;"); break;
			case '>': out_str("&gt;"); break;
			case '"': out_str("&quot;"); break;
			case '\'': out_str("&#39;"); break;
			default: out_raw(s, 1); break;
		}
	}
}

static void out_header(int code, const char* reason, const char* ctype)
{
	out_fmt("HTTP/1.0 %d %s\r\nContent-Type: %s\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", code, reason,
		ctype);
}

// ---- request ----

static int ci_eq_prefix(const char* s, const char* prefix)
{
	for(; *prefix; s++, prefix++)
	{
		char a = *s, b = *prefix;
		if(a >= 'A' && a <= 'Z') a += 32;
		if(b >= 'A' && b <= 'Z') b += 32;
		if(a != b)
			return 0;
	}
	return 1;
}

// returns 0 if it had to cut
static int copy_token(char* dst, int size, const char* src, int len)
{
	int ok = len <= size - 1;
	if(!ok)
		len = size - 1;
	os_memcpy(dst, src, len);
	dst[len] = 0;
	return ok;
}

// Parses what arrived so far (buf[0..len), NUL-terminated). Returns 0 if the request is complete (request
// line, headers and Content-Length bytes of body), 1 if more is needed, else the HTTP status for an error.
static int parse_request(char* buf, int len, int size, struct request* r)
{
	os_memset(r, 0, sizeof(*r));
	char* e = strstr(buf, "\r\n\r\n");
	if(!e)
		return len >= size - 1 ? 431 : 1;
	int hdr_end = (int)(e - buf) + 4;

	// request line: METHOD SP PATH[?query] SP HTTP/x.y
	const char* p = buf;
	const char* sp = strchr(p, ' ');
	if(!sp || sp - p >= (int)sizeof(r->method))
		return 400;
	copy_token(r->method, sizeof(r->method), p, sp - p);
	p = sp + 1;
	int plen = 0;
	while(p[plen] && p[plen] != ' ' && p[plen] != '?' && p[plen] != '\r')
		plen++;
	copy_token(r->path, sizeof(r->path), p, plen);
	if(p[plen] == '?')
	{
		const char* q = p + plen + 1;
		int qlen = 0;
		while(q[qlen] && q[qlen] != ' ' && q[qlen] != '\r')
			qlen++;
		copy_token(r->query, sizeof(r->query), q, qlen);
	}

	// headers
	int content_len = 0;
	const char* line = strstr(buf, "\r\n") + 2;
	while(line < buf + hdr_end - 2)
	{
		const char* eol = strstr(line, "\r\n");
		if(!eol)
			break;
		if(ci_eq_prefix(line, "host:"))
		{
			const char* v = line + 5;
			while(*v == ' ')
				v++;
			if(!copy_token(r->host, sizeof(r->host), v, eol - v))
				return 431;   // a cut Host would no longer match its Origin
		}
		else if(ci_eq_prefix(line, "origin:"))
		{
			const char* v = line + 7;
			while(*v == ' ')
				v++;
			if(!copy_token(r->origin, sizeof(r->origin), v, eol - v))
				return 431;
		}
		else if(ci_eq_prefix(line, "content-length:"))
			content_len = atoi(line + 15);
		line = eol + 2;
	}

	// body
	if(content_len < 0 || content_len > size - 1 - hdr_end)
		return 413;
	if(len - hdr_end < content_len)
		return 1;
	buf[hdr_end + content_len] = 0;
	r->body = buf + hdr_end;
	r->body_len = content_len;
	return 0;
}

static int hexval(char ch)
{
	if(ch >= '0' && ch <= '9') return ch - '0';
	if(ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
	if(ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
	return -1;
}

// Value of key in a form-encoded body ("a=1&b=x%20y"), decoded. Returns its length, -1 if missing.
static int form_get(const char* body, const char* key, char* dst, int size)
{
	int kl = strlen(key);
	const char* p = body;
	while(p && *p)
	{
		if(strncmp(p, key, kl) == 0 && p[kl] == '=')
		{
			p += kl + 1;
			int n = 0;
			while(*p && *p != '&')
			{
				char ch = *p++;
				if(ch == '+')
					ch = ' ';
				else if(ch == '%' && hexval(p[0]) >= 0 && hexval(p[1]) >= 0)
				{
					ch = (char)(hexval(p[0]) << 4 | hexval(p[1]));
					p += 2;
				}
				if(n < size - 1)
					dst[n++] = ch;
			}
			dst[n] = 0;
			return n;
		}
		p = strchr(p, '&');
		if(p)
			p++;
	}
	if(size > 0)
		dst[0] = 0;
	return -1;
}

// hex string ("4d75656c6c6572") to bytes; returns the length, -1 if not valid hex
static int hex_to_bytes(const char* hex, uint8* dst, int size)
{
	int n = 0;
	while(hex[0] && hex[1])
	{
		int hi = hexval(hex[0]), lo = hexval(hex[1]);
		if(hi < 0 || lo < 0 || n >= size)
			return -1;
		dst[n++] = (uint8)(hi << 4 | lo);
		hex += 2;
	}
	return hex[0] ? -1 : n;
}

static int form_int(const char* body, const char* key, int def)
{
	char v[8];
	return form_get(body, key, v, sizeof(v)) > 0 ? atoi(v) : def;
}

static uint8 form_u8(const char* body, const char* key, int def)
{
	int v = form_int(body, key, def);
	return (uint8)(v < 0 ? 0 : v > 255 ? 255 : v);
}

static uint32 g_vis_ms;    // last /api/status?vis=1 (a page open in the foreground)
int httpd_page_open(void) { return g_vis_ms && (uint32)os_jiffies() - g_vis_ms < 6000; }

static uint32 g_boot_id;   // random per boot: the log view notices a restart by it (X-Log-Boot)

// ---- pages ----

static void send_status_json(void)
{
	int raw = 0, ok, xyz[3], turn, across, turned;
	int mv = board_battery_mv(&raw);
	gsensor_get(&ok, xyz, &turn, &across, &turned);
	uint32 ip = wifi_ip();
	out_header(200, "OK", "application/json");
	out_fmt("{\"fw\":\"%s\",\"up\":%u,\"heap\":%u,\"heap_min\":%u,\"bat\":%d,\"bat_pct\":%d,\"bat_raw\":%d,\"usb\":%d,"
		"\"btn\":%d,\"temp\":%d,\"lmac\":%d,\"off_min\":%d,\"idle_left\":%d,\"reset\":", EARCAM_FW_VERSION,
		(unsigned)(os_jiffies() / 1000), (unsigned)sysheap_freesize(&sram_heap), (unsigned)board_heap_min(), mv,
		board_battery_pct(mv), raw, board_on_usb(), board_button(), board_temperature(), cfg_lmac_stats(), cfg_off_min(),
		board_idle_left_s());
	out_json_str(earcam_reset_reason());
	out_fmt(",\"reset_bits\":%u,\"lvd_run\":%d,", (unsigned)(earcam_reset_bits() & 0x7fff), earcam_lvd_since_boot());
	{
		const struct earcam_img_cfg* c = cfg_img();
		int luma, expo;
		cam_live(&luma, &expo);
		out_fmt("\"img\":{\"custom\":%d,\"bright\":%d,\"contrast\":%u,\"sat\":%u,\"sharp\":%u,\"ae\":%u,\"testbar\":%d,"
			"\"luma\":%d,\"exp\":%d,\"failed\":%d}", cfg_img_custom(), c->bright, c->contrast, c->sat, c->sharp, c->ae, cam_testbar(),
			luma, expo, cam_img_failed());
	}
	{
		const struct earcam_cam_cfg* c = cfg_cam();
		int r, b;
		cam_wb_live(&r, &b);
		out_fmt(",\"cam\":{\"custom\":%d,\"wb\":%u,\"wb_r\":%u,\"wb_b\":%u,\"gain\":%u,\"exp_max\":%u,\"jpeg_kb\":%u,"
			"\"denoise\":%d,\"negative\":%d,\"ae_lock\":%d,\"live_r\":%d,\"live_b\":%d},\"frozen\":%d,\"frozen_s\":%u,"
			"\"photo_seq\":%u,\"photo_pending\":%d,\"btn_photo\":%d,\"boot\":\"%08x\"",
			cfg_cam_custom(), c->wb, c->wb_r, c->wb_b, c->gain, c->exp_max, c->jpeg_kb ? c->jpeg_kb : 15,
			!!(c->bits & EARCAM_CAM_DENOISE), !!(c->bits & EARCAM_CAM_NEGATIVE), cam_ae_locked(), r, b, stream_frozen(),
			(unsigned)stream_frozen_s(), (unsigned)stream_photo_seq(), stream_photo_pending(), cfg_btn_photo(), (unsigned)g_boot_id);
	}
	{
		uint32 ips[4];
		int n = stream_viewer_ips(ips, 4), fps10 = 0, kbps = 0;
		stream_rates(&fps10, &kbps);
		out_str(",\"stream\":{\"viewers\":[");
		for(int i = 0; i < n; i++)
			out_fmt("%s\"" IPSTR "\"", i ? "," : "", IP2STR_N(ips[i]));
		out_fmt("],\"fps\":%d.%d,\"kbps\":%d},", fps10 / 10, fps10 % 10, kbps);
	}
	out_fmt("\"gs\":{\"ok\":%d,\"x\":%d,\"y\":%d,\"z\":%d,\"turn\":%d,\"across\":%d,\"turned\":%d},", ok, xyz[0], xyz[1],
		xyz[2], turn, across, turned);
	out_fmt("\"view\":{\"mirror\":%d,\"flip\":%d,\"auto\":%d,\"up\":%d,\"ring\":%d,\"pending\":%d},", earcam_cfg.mirror,
		earcam_cfg.flip, earcam_cfg.auto_turn, earcam_cfg.up_axis, earcam_cfg.ring, cfg_view_pending());
	out_fmt("\"wifi\":{\"mode\":\"%s\",\"state\":\"%s\",\"ssid\":", wifi_is_sta() ? "sta" : "ap", wifi_state_text());
	out_json_str(wifi_is_sta() ? cfg_home_ssid() : cfg_setup_ssid());
	out_str(",\"home\":");
	out_json_str(cfg_home_ssid());
	out_fmt(",\"reason\":%d,\"fails\":%d,\"idle_s\":%u,\"reason_text\":", cfg_setup_reason(), cfg_fail_count(),
		(unsigned)cfg_setup_idle_s());
	out_json_str(cfg_fail_text(cfg_setup_reason()));
	out_fmt(",\"ip\":\"" IPSTR "\",\"rssi\":%d,\"ch\":%d,\"clients\":%d,\"mac\":\"" MACSTR "\",\"host\":\"%s\"}}",
		IP2STR_N(ip), earcam_wifi_rssi(), wifi_channel(), wifi_ap_clients(), MAC2STR(sys_cfgs.mac), wifi_hostname());
}

static void send_history_json(void)
{
	int n = board_history_len(), mv, rssi, temp;
	out_header(200, "OK", "application/json");
	out_str("{\"step\":10,\"bat\":[");
	for(int i = 0; i < n; i++)
	{
		board_history(i, &mv, &rssi, &temp);
		out_fmt("%s%d", i ? "," : "", mv);
	}
	out_str("],\"rssi\":[");
	for(int i = 0; i < n; i++)
	{
		board_history(i, &mv, &rssi, &temp);
		out_fmt("%s%d", i ? "," : "", rssi);
	}
	out_str("],\"temp\":[");
	for(int i = 0; i < n; i++)
	{
		board_history(i, &mv, &rssi, &temp);
		out_fmt("%s%d", i ? "," : "", temp);
	}
	out_str("]}");
}

// GET /api/log?from=N: the log as text from position N, straight out of the ring buffer of logsrv.c
static void send_log(const struct request* r)
{
	const char *a, *b;
	int an, bn;
	uint32 head, skipped, from = 0;
	char v[16];
	if(form_get(r->query, "from", v, sizeof(v)) > 0)
		from = (uint32)strtoul(v, NULL, 10);
	logsrv_read(from, &a, &an, &b, &bn, &head, &skipped);
	out_fmt("HTTP/1.0 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\nCache-Control: no-store\r\n"
		"X-Log-Head: %u\r\nX-Log-Skipped: %u\r\nX-Log-Boot: %08x\r\nContent-Length: %d\r\nConnection: close\r\n\r\n",
		(unsigned)head, (unsigned)skipped, (unsigned)g_boot_id, an + bn);
	out_raw(a, an);
	out_raw(b, bn);
}

static void send_scan_json(void)
{
	static struct wifi_net nets[WIFI_MAX_NETS];
	int busy, count;
	int n = wifi_scan_get(nets, WIFI_MAX_NETS, &busy, &count);
	out_header(200, "OK", "application/json");
	out_fmt("{\"busy\":%d,\"count\":%d,\"nets\":[", busy, count);
	for(int i = 0; i < n; i++)
	{
		out_str(i ? ",{\"ssid\":" : "{\"ssid\":");
		out_json_str(nets[i].ssid);
		out_str(",\"hex\":\"");   // the raw bytes: names that are not UTF-8 survive the round trip
		for(const char* c = nets[i].ssid; *c; c++)
			out_fmt("%02x", (unsigned char)*c);
		out_fmt("\",\"rssi\":%d,\"ch\":%d,\"sec\":%d}", nets[i].rssi, nets[i].channel, nets[i].sec);
	}
	out_str("]}");
}

static void send_ok_json(const char* msg)
{
	out_header(200, "OK", "application/json");
	out_str("{\"ok\":1,\"msg\":");
	out_json_str(msg);
	out_str("}");
}

static void send_message_page(int code, const char* title, const char* text, const char* detail)
{
	out_header(code, code == 200 ? "OK" : "Bad Request", "text/html; charset=utf-8");
	out_str("<!doctype html><html lang=\"de\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" "
		"content=\"width=device-width,initial-scale=1\"><title>EarWaxoscope</title><style>body{font:16px/1.5 "
		"system-ui,sans-serif;max-width:560px;margin:0 auto;padding:16px;background:#f4f5f7;color:#1c1e21}"
		"@media(prefers-color-scheme:dark){body{background:#15171a;color:#e8eaed}}a{color:#5e8fd6}</style></head>"
		"<body><h1>");
	out_html_str(title);
	out_str("</h1><p>");
	out_html_str(text);
	out_str("</p>");
	if(detail)
	{
		out_str("<p>");
		out_html_str(detail);
		out_str("</p>");
	}
	if(code != 200)
		out_str("<p><a href=\"/\">Zurück</a></p>");
	out_str("</body></html>");
}

static void handle_wifi_post(const struct request* r)
{
	static char detail[400];
	char ssid[40], hex[72], pass[72];
	uint8 raw[33];
	int sl = -1;
	form_get(r->body, "pass", pass, sizeof(pass));
	// picked from the list: the raw bytes as hex; typed by hand: the text field
	if(form_get(r->body, "ssid_hex", hex, sizeof(hex)) > 0)
		sl = hex_to_bytes(hex, raw, 31);
	if(sl < 0)
	{
		int n = form_get(r->body, "ssid", ssid, sizeof(ssid));
		sl = n > 31 ? 32 : (n < 0 ? 0 : n);   // 32 = too long, cfg_set_home says so
		os_memcpy(raw, ssid, sl > 31 ? 31 : sl);
	}
	raw[sl > 31 ? 31 : sl] = 0;
	const char* err = cfg_set_home(raw, sl, pass);
	os_memset(pass, 0, sizeof(pass));
	if(err)
	{
		send_message_page(400, "Nicht gespeichert", err, NULL);
		return;
	}
	snprintf(detail, sizeof(detail), "Die Kamera startet jetzt neu und verbindet sich mit \u201e%s\u201c. Im Heimnetz ist sie "
		"unter http://%s/ erreichbar, wenn der Router Namen auflöst, sonst unter der IP aus dem Router. Klappt die "
		"Verbindung nicht, öffnet sie nach etwa 90 s wieder das WLAN \u201e%s\u201c.", (char*)raw, wifi_hostname(),
		cfg_setup_ssid());
	send_message_page(200, "Gespeichert", detail, NULL);
	g_action = ACT_REBOOT;
	g_action_why = "new home network";
}

// Host header is the camera itself: its IP (with optional port 80), its host name alone, or its host name in
// one of the usual local domains of home routers. Any other name could be DNS rebinding (an outside domain
// that suddenly points to the camera), so not "earwaxoscope.<anything>".
static int host_is_us(const char* host)
{
	static const char* const local_domains[] = { "fritz.box", "speedport.ip", "box", "lan", "home", "local",
		"localdomain", "home.arpa", "internal", "router", NULL };
	char h[48];
	int n = strlen(host);
	if(n == 0)
		return 1;   // HTTP/1.0 client without Host
	if(n >= (int)sizeof(h))
		return 0;
	os_memcpy(h, host, n + 1);
	if(n > 3 && strcmp(h + n - 3, ":80") == 0)
		h[n -= 3] = 0;
	if(n > 0 && h[n - 1] == '.')
		h[--n] = 0;   // fully qualified with the trailing dot
	char ip[16];
	uint32 a = lwip_netif_get_ip2("w0").addr;   // also while DHCP renews after a reconnect
	snprintf(ip, sizeof(ip), IPSTR, IP2STR_N(a));
	if(a && strcmp(h, ip) == 0)
		return 1;
	if(!wifi_is_sta() && strcmp(h, "192.168.4.1") == 0)
		return 1;
	const char* name = wifi_hostname();
	int hl = strlen(name);
	if(!ci_eq_prefix(h, name))
		return 0;
	if(h[hl] == 0)
		return 1;
	if(h[hl] != '.')
		return 0;
	for(int i = 0; local_domains[i]; i++)
		if(strlen(h + hl + 1) == strlen(local_domains[i]) && ci_eq_prefix(h + hl + 1, local_domains[i]))
			return 1;
	return 0;
}

// POST from another web page? Browsers always send Origin with a cross-site POST.
static int origin_ok(const struct request* r)
{
	if(!r->origin[0])
		return 1;   // curl & co.
	if(strncmp(r->origin, "http://", 7) != 0)
		return 0;   // also "null" (sandboxed frames)
	return r->host[0] && strcmp(r->origin + 7, r->host) == 0;
}

static void handle(const struct request* r)
{
	int is_get = strcmp(r->method, "GET") == 0 || strcmp(r->method, "HEAD") == 0;
	int is_post = strcmp(r->method, "POST") == 0;
	const char* path = r->path;

	if(!host_is_us(r->host))
	{
		if(!wifi_is_sta())
		{
			// setup Wi-Fi: everything that is not addressed to us goes to the setup page (captive portal)
			out_str("HTTP/1.0 302 Found\r\nLocation: http://192.168.4.1/\r\nCache-Control: no-store\r\n"
				"Content-Length: 0\r\nConnection: close\r\n\r\n");
			return;
		}
		LOGW("http", "request for host \"%s\" refused (only the IP or \"%s\")", r->host, wifi_hostname());
		out_header(403, "Forbidden", "text/plain; charset=utf-8");
		out_str("Bitte die Kamera über ihre IP-Adresse oder als http://earwaxoscope/ aufrufen.\n");
		return;
	}
	if(is_post && !origin_ok(r))
	{
		LOGW("http", "POST %s from foreign page \"%s\" refused", path, r->origin);
		out_header(403, "Forbidden", "application/json");
		out_str("{\"ok\":0,\"msg\":\"foreign origin\"}");
		return;
	}

	if(is_get && (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0))
	{
		out_fmt("HTTP/1.0 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Encoding: gzip\r\n"
			"Content-Length: %u\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", (unsigned)sizeof(page_gz));
		if(strcmp(r->method, "HEAD") != 0)
			out_raw((const char*)page_gz, sizeof(page_gz));
	}
	else if(is_get && strcmp(path, "/api/status") == 0)
	{
		if(form_int(r->query, "vis", 0))
		{
			board_activity();   // the page is open in the foreground (idle switch-off)
			g_vis_ms = (uint32)os_jiffies();
			stream_seen();      // ... and looks at a still picture (stays until the page leaves)
		}
		send_status_json();
	}
	else if(is_get && strcmp(path, "/api/history") == 0)
		send_history_json();
	else if(is_get && strcmp(path, "/api/log") == 0)
	{
		if(form_int(r->query, "vis", 0))
			board_activity();
		send_log(r);
	}
	else if(is_get && strcmp(path, "/snap.jpg") == 0)
	{
		board_activity();   // somebody watches the picture on the web page
		if(snap_send(out_fd, strcmp(r->method, "HEAD") == 0) < 0)
			out_err = 1;
	}
	else if(is_get && strcmp(path, "/api/scan") == 0)
		send_scan_json();
	else if(is_post && strcmp(path, "/api/scan") == 0)
	{
		int rc = wifi_scan_start();
		if(rc == 0)
			send_ok_json("scanning");
		else
		{
			out_header(503, "Busy", "application/json");
			out_fmt("{\"ok\":0,\"err\":%d}", rc);
		}
	}
	else if(is_post && strcmp(path, "/api/view") == 0)
	{
		struct earcam_view_cfg v = earcam_cfg;
		v.mirror = (uint8)form_int(r->body, "mirror", v.mirror);
		v.flip = (uint8)form_int(r->body, "flip", v.flip);
		v.auto_turn = (uint8)form_int(r->body, "auto", v.auto_turn);
		v.up_axis = (uint8)form_int(r->body, "up", v.up_axis);
		v.ring = (uint8)form_int(r->body, "ring", v.ring);
		cfg_set_view(&v);
		send_ok_json("applied, saved in 2 s");
	}
	else if(is_post && strcmp(path, "/api/log") == 0)
	{
		if(cfg_set_lmac_stats(form_int(r->body, "lmac", cfg_lmac_stats())) == 0)
			send_ok_json("saved");
		else
		{
			out_header(500, "Error", "application/json");
			out_str("{\"ok\":0,\"active\":1,\"msg\":\"Gilt jetzt, ist aber nicht im Flash gespeichert (Details im Log).\"}");
		}
	}
	else if(is_post && strcmp(path, "/wifi") == 0)
		handle_wifi_post(r);
	else if(is_post && strcmp(path, "/api/up_here") == 0)
	{
		int up = gsensor_up_here();
		if(up < 0)
		{
			out_header(409, "Conflict", "application/json");
			out_str("{\"ok\":0,\"msg\":\"Die Kamera schaut fast senkrecht nach unten oder oben: Sie bitte etwas seitlich halten.\"}");
		}
		else
		{
			struct earcam_view_cfg v = earcam_cfg;
			v.up_axis = (uint8)up;
			cfg_set_view(&v);
			out_header(200, "OK", "application/json");
			out_fmt("{\"ok\":1,\"up\":%d}", up);
		}
	}
	else if(is_post && strcmp(path, "/api/image") == 0)
	{
		struct earcam_img_cfg c = *cfg_img();
		int tb = form_int(r->body, "testbar", -1), ok = 1;
		int b = form_int(r->body, "bright", c.bright);
		c.bright = (int8)(b < -63 ? -63 : b > 63 ? 63 : b);
		c.contrast = form_u8(r->body, "contrast", c.contrast);
		c.sat = form_u8(r->body, "sat", c.sat);
		c.sharp = form_u8(r->body, "sharp", c.sharp);
		c.ae = form_u8(r->body, "ae", c.ae);
		if(tb >= 0)
			ok = cam_set_testbar(tb) == 0;
		else
			ok = cfg_set_image(&c, form_int(r->body, "reset", 0)) == 0 || cam_img_retrying();   // stored, being retried
		if(ok)
			send_ok_json("applied, saved in 2 s");
		else
		{
			out_header(500, "Error", "application/json");
			out_str("{\"ok\":0,\"msg\":\"Der Bildsensor hat nicht alles übernommen (Details im Log).\"}");
		}
	}
	else if(is_post && strcmp(path, "/api/cam") == 0)
	{
		struct earcam_cam_cfg c = *cfg_cam();
		int v, set = 0, ok = 1, lock = form_int(r->body, "ae_lock", -1);
#define SET(key, field) if((v = form_int(r->body, key, -1)) >= 0) { field = (uint8)(v > 255 ? 255 : v); set = 1; }
		SET("wb", c.wb)
		SET("wb_r", c.wb_r)
		SET("wb_b", c.wb_b)
		SET("gain", c.gain)
		SET("exp_max", c.exp_max)
		SET("jpeg_kb", c.jpeg_kb)
#undef SET
		if((v = form_int(r->body, "denoise", -1)) >= 0)
		{
			c.bits = v ? c.bits | EARCAM_CAM_DENOISE : c.bits & ~EARCAM_CAM_DENOISE;
			set = 1;
		}
		if((v = form_int(r->body, "negative", -1)) >= 0)
		{
			c.bits = v ? c.bits | EARCAM_CAM_NEGATIVE : c.bits & ~EARCAM_CAM_NEGATIVE;
			set = 1;
		}
		if(set && c.wb == EARCAM_WB_FIXED && (!c.wb_r || !c.wb_b))
		{
			int lr, lb;
			cam_wb_live(&lr, &lb);   // "Fest" without stored gains keeps what the automatic has at the moment
			if(!c.wb_r)
				c.wb_r = (uint8)(lr > 0 ? lr : 0x28);
			if(!c.wb_b)
				c.wb_b = (uint8)(lb > 0 ? lb : 0x06);
		}
		if(lock >= 0)
			ok = cam_set_ae_lock(lock) == 0;   // not stored
		if(set && cfg_set_cam(&c) != 0 && !cam_img_retrying())
			ok = 0;   // (if it did not take but is being retried: stored, answered as fine)
		if(ok)
			send_ok_json("applied, saved in 2 s");
		else
		{
			out_header(500, "Error", "application/json");
			out_str("{\"ok\":0,\"msg\":\"Der Bildsensor hat nicht alles übernommen (Details im Log).\"}");
		}
	}
	else if(is_post && strcmp(path, "/api/wb_here") == 0)
	{
		struct earcam_cam_cfg c = *cfg_cam();
		int rr, bb, edge = cam_wb_here(&rr, &bb);   // 0 measured, 1 at the edge of the range, -1 not
		if(edge >= 0)
		{
			c.wb = EARCAM_WB_FIXED;
			c.wb_r = (uint8)rr;
			c.wb_b = (uint8)bb;
			if(cfg_set_cam(&c) == 0 || cam_img_retrying())
			{
				out_header(200, "OK", "application/json");
				out_fmt("{\"ok\":1,\"wb_r\":%d,\"wb_b\":%d,\"edge\":%d}", rr, bb, edge);
			}
			else
			{
				out_header(500, "Error", "application/json");
				out_str("{\"ok\":0,\"msg\":\"Der Bildsensor hat die Werte nicht übernommen (Details im Log).\"}");
			}
		}
		else
		{
			out_header(500, "Error", "application/json");
			out_str("{\"ok\":0,\"msg\":\"Der Bildsensor antwortet nicht.\"}");
		}
	}
	else if(is_post && strcmp(path, "/api/photo_done") == 0)
	{
		if(stream_photo_done(form_int(r->body, "seq", -1)) == 0)
			send_ok_json("released");
		else
		{
			out_header(409, "Conflict", "application/json");
			out_str("{\"ok\":0,\"msg\":\"Es wartet kein Foto.\"}");
		}
	}
	else if(is_post && strcmp(path, "/api/button") == 0)
	{
		if(cfg_set_btn_photo(form_int(r->body, "photo", cfg_btn_photo())) == 0)
			send_ok_json("saved");
		else
		{
			out_header(500, "Error", "application/json");
			out_str("{\"ok\":0,\"active\":1,\"msg\":\"Gilt jetzt, ist aber nicht im Flash gespeichert (Details im Log).\"}");
		}
	}
	else if(is_post && strcmp(path, "/api/freeze") == 0)
	{
		int on = form_int(r->body, "on", -1);
		if(on < 0)
			on = !stream_frozen();
		int rc = stream_freeze_set(on);
		if(rc == 0)
		{
			out_header(200, "OK", "application/json");
			out_fmt("{\"ok\":1,\"frozen\":%d}", stream_frozen());
		}
		else if(rc == -2)
		{
			out_header(409, "Conflict", "application/json");
			out_str("{\"ok\":0,\"msg\":\"Ein Foto wartet noch auf die Seite, gleich noch einmal versuchen.\"}");
		}
		else
		{
			out_header(503, "Busy", "application/json");
			out_str("{\"ok\":0,\"msg\":\"Kein Standbild: Die Kamera liefert gerade kein Bild (Details im Log).\"}");
		}
	}
	else if(is_post && strcmp(path, "/api/power") == 0)
	{
		if(cfg_set_off_min(form_int(r->body, "off_min", cfg_off_min())) == 0)
			send_ok_json("saved");
		else
		{
			out_header(500, "Error", "application/json");
			out_str("{\"ok\":0,\"active\":1,\"msg\":\"Gilt jetzt, ist aber nicht im Flash gespeichert (Details im Log).\"}");
		}
	}
	else if(is_post && strcmp(path, "/api/off") == 0)
	{
		if(board_on_usb())   // the charging cable keeps it powered: board_power_off() would only carry on
		{
			out_header(200, "OK", "application/json");
			out_str("{\"ok\":1,\"usb\":1,\"msg\":\"Am Ladekabel bleibt die Kamera an.\"}");
		}
		else
		{
			send_ok_json("switching off");
			g_action = ACT_OFF;
		}
	}
	else if(is_post && strcmp(path, "/api/reboot") == 0)
	{
		send_ok_json("restarting");
		g_action = ACT_REBOOT;
		g_action_why = "requested on the web page";
	}
	else if(is_post && (strcmp(path, "/api/setup") == 0 || strcmp(path, "/api/forget") == 0))
	{
		int forget = strcmp(path, "/api/forget") == 0;
		// save first: only report success (and restart) if it is really in flash
		if((forget ? cfg_forget_home() : cfg_setup_once(EARCAM_FAIL_USER)) != 0)
		{
			out_header(500, "Error", "application/json");
			out_str("{\"ok\":0,\"msg\":\"Speichern im Flash fehlgeschlagen, bitte noch einmal versuchen\"}");
			return;
		}
		send_ok_json(forget ? "home network forgotten, restarting into the setup Wi-Fi" :
			"restarting into the setup Wi-Fi");
		g_action = ACT_REBOOT;
		g_action_why = forget ? "home network forgotten" : "setup Wi-Fi, requested on the web page";
	}
	else if(strcmp(path, "/favicon.ico") == 0)
		out_str("HTTP/1.0 204 No Content\r\nConnection: close\r\n\r\n");
	else if(!wifi_is_sta())
		out_str("HTTP/1.0 302 Found\r\nLocation: http://192.168.4.1/\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
	else
	{
		out_header(404, "Not Found", "text/plain");
		out_str("not found\n");
	}
}

static void close_gracefully(int fd)
{
	char buf[64];
	int t = 300;
	shutdown(fd, SHUT_WR);
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof(t));
	for(int i = 0; i < 8 && recv(fd, buf, sizeof(buf), 0) > 0; i++)
		;
	closesocket(fd);
}

static void conn_close(struct conn* c, int graceful)
{
	if(graceful)
		close_gracefully(c->fd);
	else
		closesocket(c->fd);   // nothing unread: no RST
	c->fd = -1;
	c->len = 0;
}

// a complete request (or a parse error) on connection c: answer, close, then any restart
static void serve(struct conn* c, int rc, struct request* r)
{
	uint32 t0 = (uint32)os_jiffies();
	out_fd = c->fd;
	out_len = 0;
	out_err = 0;
	g_action = ACT_NONE;
	if(rc == 0)
		handle(r);
	else
	{
		out_header(rc, rc == 413 ? "Payload Too Large" : rc == 431 ? "Request Header Fields Too Large" :
			rc == 408 ? "Request Timeout" : "Bad Request", "text/plain");
		out_str("bad request\n");
	}
	out_flush();
	uint32 peer = c->peer;
	conn_close(c, 1);
	if(rc == 0 && strcmp(r->method, "POST") == 0)
		LOGI("http", "%d.%d.%d.%d POST %s%s", IP2STR_N(peer), r->path, out_err ? " (answer not sent)" : "");
	else if(rc == 0 && strncmp(r->path, "/api/", 5) != 0 && strcmp(r->path, "/snap.jpg") != 0)   // polled: not logged
		LOGD("http", "%d.%d.%d.%d %s %s -> %s, %u ms", IP2STR_N(peer), r->method, r->path,
			out_err ? "send failed" : "sent", (unsigned)((uint32)os_jiffies() - t0));
	else if(rc != 0)
		LOGW("http", "%d.%d.%d.%d: bad request (%d)", IP2STR_N(peer), rc);
	if(rc == 0 && strcmp(r->method, "POST") == 0)
		board_activity();   // a click counts as watching (idle switch-off)
	if(g_action == ACT_REBOOT)
	{
		os_sleep_ms(700);   // the browser gets the answer before Wi-Fi goes away
		earcam_reboot(g_action_why);
	}
	else if(g_action == ACT_OFF)
	{
		os_sleep_ms(700);
		cfg_flush();
		board_power_off("web page", 0);
	}
}

static void accept_one(int ls)
{
	struct sockaddr_in peer;
	socklen_t plen = sizeof(peer);
	int fd = accept(ls, (struct sockaddr*)&peer, &plen);
	if(fd < 0)
		return;
	struct conn* c = NULL;
	struct conn* oldest_idle = NULL;
	for(int i = 0; i < MAX_CONN; i++)
	{
		if(g_conn[i].fd < 0 && !c)
			c = &g_conn[i];
		else if(g_conn[i].fd >= 0 && g_conn[i].len == 0 && (!oldest_idle || (int32)(g_conn[i].since_ms -
			oldest_idle->since_ms) < 0))
			oldest_idle = &g_conn[i];
	}
	if(!c && oldest_idle)
	{
		conn_close(oldest_idle, 0);   // all slots taken: the oldest spare connection makes room
		c = oldest_idle;
	}
	if(!c)
	{
		static const char busy[] = "HTTP/1.0 503 Busy\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
		send(fd, busy, sizeof(busy) - 1, MSG_DONTWAIT);
		close_gracefully(fd);
		return;
	}
	int st = SEND_TIMEOUT_MS;
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &st, sizeof(st));
	c->fd = fd;
	c->len = 0;
	c->buf[0] = 0;
	c->since_ms = (uint32)os_jiffies();
	c->peer = peer.sin_addr.s_addr;
}

static void httpd_task(void* arg)
{
	for(int i = 0; i < MAX_CONN; i++)
		g_conn[i].fd = -1;
	int ls = socket(AF_INET, SOCK_STREAM, 0);
	if(ls < 0)
	{
		LOGE("http", "no socket for the web server");
		return;
	}
	int one = 1;
	setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	struct sockaddr_in a;
	os_memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(HTTP_PORT);
	a.sin_addr.s_addr = htonl(INADDR_ANY);
	if(bind(ls, (struct sockaddr*)&a, sizeof(a)) < 0 || listen(ls, 4) < 0)
	{
		LOGE("http", "web server could not listen on port %d", HTTP_PORT);
		closesocket(ls);
		return;
	}
	LOGI("http", "web server listening on port %d (page %u bytes, %u gzipped, up to %d connections)", HTTP_PORT,
		(unsigned)PAGE_RAW_SIZE, (unsigned)sizeof(page_gz), MAX_CONN);

	while(1)
	{
		fd_set rfds;
		FD_ZERO(&rfds);
		FD_SET(ls, &rfds);
		int maxfd = ls;
		for(int i = 0; i < MAX_CONN; i++)
			if(g_conn[i].fd >= 0)
			{
				FD_SET(g_conn[i].fd, &rfds);
				if(g_conn[i].fd > maxfd)
					maxfd = g_conn[i].fd;
			}
		struct timeval tv = { 0, 100 * 1000 };
		int n = select(maxfd + 1, &rfds, NULL, NULL, &tv);
		if(n < 0)
			os_sleep_ms(50);   // e.g. no heap for select's semaphore: do not spin
		snap_tick();
		freeze_tick();   // still picture asked for by the button
		uint32 now = (uint32)os_jiffies();

		for(int i = 0; i < MAX_CONN; i++)
		{
			struct conn* c = &g_conn[i];
			if(c->fd < 0)
				continue;
			if(n > 0 && FD_ISSET(c->fd, &rfds))
			{
				int r = recv(c->fd, c->buf + c->len, REQ_SIZE - 1 - c->len, MSG_DONTWAIT);
				if(r <= 0)
				{
					conn_close(c, 0);   // closed by the browser (r == 0) or broken
					continue;
				}
				if(c->len == 0)
					c->since_ms = now;   // the 5 s for the rest of the request start now
				c->len += r;
				c->buf[c->len] = 0;
				struct request req;
				int rc = parse_request(c->buf, c->len, REQ_SIZE, &req);
				if(rc != 1)
					serve(c, rc, &req);
				continue;
			}
			uint32 age = now - c->since_ms;
			if(c->len == 0 && age > IDLE_MS)
				conn_close(c, 0);           // spare connection the browser never used
			else if(c->len > 0 && age > PARTIAL_MS)
			{
				struct request req;
				os_memset(&req, 0, sizeof(req));
				serve(c, 408, &req);
			}
		}
		if(n > 0 && FD_ISSET(ls, &rfds))
			accept_one(ls);
	}
}

void httpd_start(void)
{
	os_random_bytes((uint8*)&g_boot_id, sizeof(g_boot_id));   // SDK: core timer and TRNG
	os_task_create("earcam_http", httpd_task, NULL, OS_TASK_PRIORITY_BELOW_NORMAL, 0, NULL, 4096);
}
