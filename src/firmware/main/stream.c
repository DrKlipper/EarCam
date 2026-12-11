// EarCam firmware: RTSP viewers and frame statistics, and the picture for the web page (GET /snap.jpg).
// Background in docs/protokoll.md section 30 (efw-4).
//
// Viewers: spook (the SDK's RTSP server) calls the earcam_rtsp_* hooks of our patch (earcam_spook.h) from its eloop
// and live_rtsp tasks. They only fill a small table under disable_irq(); everything else reads it from here.
// A viewer counts while it plays, is not closing and - if it ever sent RTCP reports (VLC, ffmpeg: every ~5 s) -
// sent one within 30 s. A viewer that vanishes without closing is caught by TCP keepalive within a minute
// (our patch of tcp.c).
//
// Still picture (button, web page): the snapshot consumer takes one frame and keeps it - one data reference and
// its node references, with a producer reference of its own so the encoder stays open (closing it as the last user
// would free the node pool). /snap.jpg sends it without giving nodes back, and spook's live task (patch in
// sdk/app/spook/frame.c) sends it again 5 times a second instead of the live frames, with a reference of its own.
//
// Snapshot: frames are complete JPEGs (SOI...), shared zero-copy between all consumers in 1308-byte nodes of a
// 40-node pool. The JPEG encoder only runs while somebody holds the producer stream "jpeg" (normally RTSP).
// RTSP drops all its sessions after ~1 s without a frame, so we never pin frames: our consumer is enabled only
// while it waits for one frame, every node goes back to the pool as soon as lwIP has copied it. Without an RTSP
// viewer we start the encoder ourselves and keep it for SNAP_LINGER_MS after the last picture, so a preview
// every 1-5 s does not restart it each time; as soon as RTSP takes part we let go of it.
#include "earcam.h"
#include "earcam_spook.h"
#include "lwip/sockets.h"
#include "stream_frame.h"   // sdk/app/algorithm/stream_frame: open_stream, recv_real_data, free_data, ...
#include "jpgdef.h"         // sdk/app: struct stream_jpeg_data_s, GET_DATA_BUF/LEN, GET_NODE_LEN/COUNT
#include "utlist.h"         // sdk/app/uthash: DL_FOREACH, LL_DELETE
#include <stdio.h>

// ---------------------------------------------------------------- viewers

#define RV_MAX      4
#define RV_RTCP_MS  30000

struct rv {
	const void* ep;                       // spook's struct rtp_endpoint, NULL = free
	uint32 ip;                            // network byte order
	uint16 port;                          // client RTP port
	uint8  playing, closing, logged;
	uint32 since_ms, alive_ms, rtcp_ms;   // rtcp_ms 0: no RTCP from this client yet
	uint32 frames, drops;
};
static struct rv g_rv[RV_MAX], g_left;
static volatile int g_left_new;

static struct rv* rv_get(const void* ep)
{
	for(int i = 0; i < RV_MAX; i++)
		if(g_rv[i].ep == ep)
			return &g_rv[i];
	return NULL;
}

void earcam_rtsp_setup(const void* ep, uint32 ip, int port)
{
	uint32 now = (uint32)os_jiffies(), fl = disable_irq();
	struct rv* v = rv_get(ep);
	if(!v)
		v = rv_get(NULL);
	if(v)
	{
		os_memset(v, 0, sizeof(*v));
		v->ep = ep;
		v->ip = ip;
		v->port = (uint16)port;
		v->since_ms = v->alive_ms = now;
	}
	enable_irq(fl);
}

void earcam_rtsp_play(const void* ep)
{
	uint32 now = (uint32)os_jiffies(), fl = disable_irq();
	struct rv* v = rv_get(ep);
	if(v)
	{
		v->playing = 1;
		v->alive_ms = now;
	}
	enable_irq(fl);
}

void earcam_rtsp_alive(const void* ep, int rtcp)
{
	uint32 now = (uint32)os_jiffies(), fl = disable_irq();
	struct rv* v = rv_get(ep);
	if(v)
	{
		v->alive_ms = now;
		if(rtcp)
			v->rtcp_ms = now ? now : 1;
	}
	enable_irq(fl);
}

void earcam_rtsp_closing(const void* ep)
{
	uint32 fl = disable_irq();
	struct rv* v = rv_get(ep);
	if(v)
		v->closing = 1;
	enable_irq(fl);
}

void earcam_rtsp_gone(const void* ep)
{
	uint32 fl = disable_irq();
	struct rv* v = rv_get(ep);
	if(v)
	{
		if(v->playing)
		{
			g_left = *v;
			g_left_new = 1;
		}
		v->ep = NULL;
	}
	enable_irq(fl);
}

// rates over 2 s windows, written by the live_rtsp task only
static uint32 w_start, w_frames, w_bytes;
static int w_any;
static volatile uint32 r_fps10, r_kbps, r_at;

void earcam_rtsp_sent(const void* ep, int len) { w_bytes += (uint32)len; }

void earcam_rtsp_frame(const void* ep, int complete)
{
	uint32 fl = disable_irq();
	struct rv* v = rv_get(ep);
	if(v)
	{
		if(complete)
			v->frames++;
		else
			v->drops++;
	}
	enable_irq(fl);
	w_any |= complete;
}

void earcam_rtsp_frame_done(void)
{
	uint32 now = (uint32)os_jiffies(), dt = now - w_start;
	w_frames += w_any;
	w_any = 0;
	if(dt < 2000)
		return;
	if(dt < 10000)   // else the first frame after a pause: only start a new window
	{
		r_fps10 = w_frames * 10000 / dt;
		r_kbps = w_bytes * 8 / dt;   // bytes/ms * 8 = kbit/s (RTP + JPEG payload, without UDP/IP), all viewers
		r_at = now;
	}
	w_start = now;
	w_frames = w_bytes = 0;
}

static int rv_live(const struct rv* v, uint32 now)
{
	return v->ep && v->playing && !v->closing && (!v->rtcp_ms || now - v->rtcp_ms < RV_RTCP_MS);
}

int stream_viewer_ips(uint32* ips, int max)
{
	uint32 now = (uint32)os_jiffies(), fl = disable_irq();
	int n = 0;
	for(int i = 0; i < RV_MAX; i++)
		if(rv_live(&g_rv[i], now))
		{
			if(ips && n < max)
				ips[n] = g_rv[i].ip;
			n++;
		}
	enable_irq(fl);
	return ips && n > max ? max : n;
}

int stream_viewers(void) { return stream_viewer_ips(NULL, 0); }

// any RTSP endpoint at all (also one not playing yet): then RTSP holds the JPEG producer
static int rtsp_sessions(void)
{
	int n = 0;
	uint32 fl = disable_irq();
	for(int i = 0; i < RV_MAX; i++)
		n += g_rv[i].ep != NULL;
	enable_irq(fl);
	return n;
}

void stream_rates(int* fps10, int* kbps)
{
	int fresh = (uint32)os_jiffies() - r_at < 5000;   // no frame for 5 s (nobody plays): 0
	*fps10 = fresh ? (int)r_fps10 : 0;
	*kbps = fresh ? (int)r_kbps : 0;
}

// board task, once a second: viewers coming and going in the log
void stream_tick(void)
{
	struct rv joined[RV_MAX], left;
	int nj = 0, left_new;
	uint32 fl = disable_irq();
	for(int i = 0; i < RV_MAX; i++)
		if(g_rv[i].ep && g_rv[i].playing && !g_rv[i].logged)
		{
			g_rv[i].logged = 1;
			joined[nj++] = g_rv[i];
		}
	left = g_left;
	left_new = g_left_new;
	g_left_new = 0;
	enable_irq(fl);
	for(int i = 0; i < nj; i++)
		LOGI("rtsp", "viewer " IPSTR " (RTP port %u) watching", IP2STR_N(joined[i].ip), joined[i].port);
	if(left_new)
		LOGI("rtsp", "viewer " IPSTR " left after %u s: %u frames, %u cut off%s", IP2STR_N(left.ip),
			(unsigned)(((uint32)os_jiffies() - left.since_ms) / 1000), (unsigned)left.frames, (unsigned)left.drops,
			left.rtcp_ms ? "" : ", it sent no RTCP");
}

// ---------------------------------------------------------------- snapshot

extern stream* new_video_app_stream(const char* name);   // sdk/app/video_app/new_video_app.c
extern void* get_jpeg_node_buf(void* d);                 // sdk/lib/video/dvp/jpeg/jpg_v2.c
extern void del_jpeg_node(void* d, uint32_t jpg_num);    // jpg_v2.c

#define R_HTTP_JPEG      "http-jpeg"   // literal: the framework keeps the name pointer
#define SNAP_WAIT_MS     1500
#define SNAP_SNDTIMEO_MS 1000          // per send(): a browser that stops reading (phone asleep) frees the frame soon
#define SNAP_LINGER_MS   6000          // encoder started by us: kept this long after the last picture

static stream* g_rx;                   // our consumer, opened once; enabled only while waiting
static stream* g_src;                  // producer held between pictures (started by us, no RTSP)
static uint32 g_src_used_ms;
static uint32 g_snaps, g_cold_starts;

static int snap_send_all(int fd, const void* p, int n)
{
	const char* c = (const char*)p;
	while(n > 0)
	{
		int r = send(fd, c, n, 0);
		if(r <= 0)
			return -1;
		c += r;
		n -= r;
	}
	return 0;
}

static void rx_drain(stream* rx)
{
	struct data_structure* f;
	while((f = recv_real_data(rx)) != NULL)
		free_data(f);
}

// already a destination of src? (streamSrc_bind_streamDest would print "alread ..." on every call)
static int is_bound(stream* src, stream* dst)
{
	struct stream_list* el;
	int found = 0;
	uint32_t flags = disable_irq();
	DL_FOREACH(src->s_list, el)
		if(el->s == dst)
		{
			found = 1;
			break;
		}
	enable_irq(flags);
	return found;
}

static int frame_byte(struct stream_jpeg_data_s* head, uint32 node_len, uint32 off)
{
	struct stream_jpeg_data_s* el;
	for(el = head->next; el && off >= node_len; el = el->next)
		off -= node_len;
	return el ? ((const uint8*)get_jpeg_node_buf(el->data))[off] : -1;
}

// node sent (lwIP copied it): back to the pool now, like DEL_JPEG_NODE (new_video_app.c), with interrupts off
static void node_done(struct stream_jpeg_data_s* head, struct stream_jpeg_data_s* el)
{
	uint32_t flags = disable_irq();
	if(--el->ref == 0)
	{
		LL_DELETE(head, el);
		del_jpeg_node(el->data, 0);
	}
	enable_irq(flags);
}

// JPEG producer with one reference for us (give back with close_stream): RTSP's if a client watches, else
// started here, which switches the encoder on (*cold = 1)
static stream* source_get(stream* rx, int* cold)
{
	stream* src = get_stream_available(S_JPEG);
	*cold = 0;
	if(!src)
	{
		src = new_video_app_stream(S_JPEG);
		*cold = 1;
	}
	if(!src)
		return NULL;   // e.g. RTSP's producer is just closing (an open fails until the GC ran)
	if(!is_bound(src, rx) && streamSrc_bind_streamDest(src, R_HTTP_JPEG) != 0)
	{
		close_stream(src);
		return NULL;
	}
	enable_stream(src, 1);   // already 1 while RTSP runs
	return src;
}

static struct data_structure* wait_frame(stream* rx, uint32 ms, int skip)
{
	struct data_structure* f = NULL;
	uint32 t0 = (uint32)os_jiffies();
	rx_drain(rx);
	enable_stream(rx, 1);
	while((uint32)os_jiffies() - t0 < ms)
	{
		f = recv_real_data(rx);
		if(f && skip)
		{
			free_data(f);   // the first frame after the encoder start can be under-exposed or cut
			f = NULL;
			skip = 0;
		}
		if(f)
			break;
		os_sleep_ms(10);
	}
	enable_stream(rx, 0);
	rx_drain(rx);   // anything queued meanwhile would pin one of the producer's 2 frame slots
	return f;
}

static int frame_check(struct data_structure* f, uint32* len, int* eoi)
{
	struct stream_jpeg_data_s* head = (struct stream_jpeg_data_s*)GET_DATA_BUF(f);
	uint32 n = GET_DATA_LEN(f), node_len = GET_NODE_LEN(f), nodes = GET_NODE_COUNT(f);
	if(GET_DATA_TYPE1(f->type) != JPEG || GET_DATA_TYPE2(f->type) != JPEG_DVP_NODE || !head || !node_len || n < 4 ||
		nodes * node_len < n)
		return -1;
	if(frame_byte(head, node_len, 0) != 0xff || frame_byte(head, node_len, 1) != 0xd8)
		return -1;
	*eoi = frame_byte(head, node_len, n - 2) != 0xff || frame_byte(head, node_len, n - 1) != 0xd9;
	*len = n;
	return 0;
}

// keep: the nodes stay (still picture); else every node goes back to the pool as soon as it is sent
static int frame_send(int fd, struct data_structure* f, uint32 len, int eoi, int keep)
{
	struct stream_jpeg_data_s* head = (struct stream_jpeg_data_s*)GET_DATA_BUF(f);
	struct stream_jpeg_data_s* el = head->next;
	uint32 node_len = GET_NODE_LEN(f), left = len;
	while(el && left)
	{
		struct stream_jpeg_data_s* next = el->next;   // stable: we still hold next's reference
		uint32 n = left < node_len ? left : node_len;
		if(snap_send_all(fd, get_jpeg_node_buf(el->data), (int)n) < 0)
			return -1;   // the rest is freed by free_data()
		left -= n;
		if(!keep)
			node_done(head, el);
		el = next;
	}
	if(left)
		return -1;
	return eoi ? snap_send_all(fd, "\xff\xd9", 2) : 0;
}

// ---------------------------------------------------------------- still picture

static struct data_structure* volatile g_frozen;   // written only by the web server task, read by the live task
static stream* g_frozen_src;                        // producer reference held as long as the picture
static uint32 g_frozen_len, g_frozen_ms;
static int g_frozen_eoi;
enum { FREEZE_NONE, FREEZE_ON, FREEZE_OFF, FREEZE_TOGGLE, FREEZE_PHOTO };
static int g_frozen_photo;                          // the held picture is a photo for the web page: the stream goes on
static volatile int g_freeze_req;                   // from the button; done by the web server task (freeze_tick)
static volatile uint32 g_freeze_req_ms;
static uint32 g_frozen_seen_ms;                     // last time somebody watched while a still picture was held
static volatile uint32 g_photo_seq;                 // photos taken with the button since start (the page notices by it)
volatile int earcam_resending;

int earcam_frozen_active(void) { return g_frozen != NULL && !g_frozen_photo; }
int stream_frozen(void) { return g_frozen != NULL && !g_frozen_photo; }
uint32 stream_frozen_s(void) { return g_frozen && !g_frozen_photo ? ((uint32)os_jiffies() - g_frozen_ms) / 1000 : 0; }
uint32 stream_photo_seq(void) { return g_photo_seq; }
int stream_photo_pending(void) { return g_frozen != NULL && g_frozen_photo; }
void stream_freeze_request(int on)
{
	g_freeze_req_ms = (uint32)os_jiffies();
	g_freeze_req = on < 0 ? FREEZE_TOGGLE : on ? FREEZE_ON : FREEZE_OFF;
}

void stream_photo_request(void)
{
	g_freeze_req_ms = (uint32)os_jiffies();
	g_freeze_req = FREEZE_PHOTO;
}

// the page (status with vis=1) has the photo's number or looks at the still picture: it counts as watching
void stream_seen(void) { g_frozen_seen_ms = (uint32)os_jiffies(); }

void* earcam_frozen_ref(void)
{
	uint32 fl = disable_irq();
	struct data_structure* d = g_frozen;
	if(d)
		d->ref++;   // given back by the send path's free_data
	enable_irq(fl);
	return d;
}

// web server task: hold one picture; if one is held already, it is replaced only if the new one is fine.
// photo: for the web page only, the stream goes on (earcam_frozen_active() stays 0).
static int freeze_take(int photo)
{
	int cold = 0, eoi = 0;
	uint32 len = 0;
	struct data_structure* f = NULL;
	stream* src;
	if(!g_rx)
		g_rx = open_stream(R_HTTP_JPEG, 0, 1, NULL, NULL);
	if(g_frozen)
		src = g_frozen_src;   // the producer is held already; its second frame slot takes the new picture
	else
		src = g_rx ? source_get(g_rx, &cold) : NULL;
	if(src)
		f = wait_frame(g_rx, SNAP_WAIT_MS, cold);
	if(!f || frame_check(f, &len, &eoi) != 0)
	{
		LOGW("snap", "no still picture: %s", !src ? "no JPEG producer" : !f ? "no frame within 1.5 s" : "unusable frame");
		if(f)
			free_data(f);
		if(src && src != g_frozen_src)
			close_stream(src);
		return -1;
	}
	g_frozen_photo = photo;   // before the picture appears: the live task looks at both (earcam_frozen_active)
	uint32 fl = disable_irq();
	struct data_structure* old = g_frozen;
	g_frozen = f;
	enable_irq(fl);
	if(old)
		free_data(old);   // the live task may still be sending it: its own reference keeps it until it is done
	g_frozen_len = len;
	g_frozen_eoi = eoi;
	g_frozen_src = src;
	g_frozen_ms = g_frozen_seen_ms = (uint32)os_jiffies();
	cam_jpeg_hold(1);   // smaller frames while it is held: the pool has 40 nodes, and one picture stays in it
	if(photo)
		LOGI("snap", "photo %u taken (%u bytes), waiting for the web page", (unsigned)g_photo_seq + 1, (unsigned)len);
	else
		LOGI("snap", "still picture on (%u bytes)", (unsigned)len);
	return 0;
}

static void freeze_release(void)
{
	uint32 held_s = g_frozen ? ((uint32)os_jiffies() - g_frozen_ms) / 1000 : 0, fl = disable_irq();
	struct data_structure* d = g_frozen;
	g_frozen = NULL;
	enable_irq(fl);
	if(!d)
		return;
	free_data(d);   // the live task may still be sending it: its own reference keeps it until it is done
	if(g_frozen_src)
		close_stream(g_frozen_src);   // AFTER the frame: the pool goes with the producer if nobody else uses it
	g_frozen_src = NULL;
	cam_jpeg_hold(0);
	if(g_frozen_photo)
		LOGD("snap", "photo released");
	else
		LOGI("snap", "still picture off after %u s", (unsigned)held_s);
	g_frozen_photo = 0;
}

// web server task (POST /api/freeze): 1 on, 0 off; 0 = ok
// 0 = ok, -1 = no picture, -2 = a photo waits to be fetched (not touched)
int stream_freeze_set(int on)
{
	if(stream_photo_pending())
		return -2;
	if(on)
		return freeze_take(0);
	freeze_release();
	return 0;
}

// web server task (POST /api/photo_done): the page has photo number seq (-1: any), 0 = ok, -1 = it is not waiting (any
// more): a late answer must not release the next photo
int stream_photo_done(int seq)
{
	if(!stream_photo_pending() || (seq >= 0 && (uint32)seq != g_photo_seq))
		return -1;
	freeze_release();
	return 0;
}

// web server loop: what the button asked for; a request that had to wait (a sleeping phone blocks the web server
// for seconds) is dropped, the picture would show the wrong moment. And a still picture nobody watches ends after
// 10 minutes: it keeps the encoder running.
void freeze_tick(void)
{
	uint32 now = (uint32)os_jiffies();
	int req = g_freeze_req;
	if(req != FREEZE_NONE)
	{
		int32 age = (int32)(now - g_freeze_req_ms);   // < 0: the button was pressed between the two lines
		g_freeze_req = FREEZE_NONE;
		if(age > 2000)
		{
			LOGW("snap", "button press ignored: the web server was busy for %d ms", (int)age);
			board_blink(2);
		}
		else if(req == FREEZE_PHOTO)
		{
			if(g_frozen && !g_frozen_photo)
				freeze_release();   // a still picture is on: the press ends it, no photo
			else if(g_frozen)
			{
				LOGW("snap", "photo not taken: the last one is not fetched by the page yet");
				board_blink(2);
			}
			else if(freeze_take(1) == 0)
			{
				g_photo_seq++;
				board_blink(1);
			}
			else
				board_blink(2);
		}
		else if(stream_freeze_set(req == FREEZE_TOGGLE ? !stream_frozen() : req == FREEZE_ON) == -2)
		{
			LOGW("snap", "button press ignored: a photo waits for the web page");
			board_blink(2);
		}
	}
	if(g_frozen)
	{
		now = (uint32)os_jiffies();   // freeze_take() waited for a frame: a fresh clock for the comparisons below
		if(g_frozen_photo)
		{
			if((int32)(now - g_frozen_ms) > 8000)
			{
				LOGW("snap", "no web page fetched the photo within 8 s");
				board_blink(2);   // the one blink when it was taken said "ok"
				freeze_release();
			}
		}
		else if(stream_viewers() > 0)
			g_frozen_seen_ms = now;
		else if((int32)(now - g_frozen_seen_ms) > 600000)
		{
			LOGI("snap", "nobody watched the still picture for 10 min");
			freeze_release();
		}
	}
}

static int snap_send_frozen(int fd, int head_only)
{
	struct data_structure* f = (struct data_structure*)g_frozen;
	char hdr[200];
	int ms = SNAP_SNDTIMEO_MS;
	g_frozen_seen_ms = (uint32)os_jiffies();
	int n = snprintf(hdr, sizeof(hdr), "HTTP/1.0 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n"
		"Cache-Control: no-store\r\nX-Still: %d\r\nX-Photo: %u\r\nConnection: close\r\n\r\n", (unsigned)(g_frozen_len + (g_frozen_eoi ? 2 : 0)),
		!g_frozen_photo, (unsigned)g_photo_seq);
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &ms, sizeof(ms));
	int rc = snap_send_all(fd, hdr, n) == 0 && (head_only || frame_send(fd, f, g_frozen_len, g_frozen_eoi, 1) == 0) ? 0 : -1;
	if(rc < 0)
		LOGW("snap", "still picture not sent completely (%u bytes)", (unsigned)g_frozen_len);
	return rc;
}

// let go of a producer we keep: after SNAP_LINGER_MS without a picture, or at once when RTSP takes part
void snap_tick(void)
{
	if(g_src && ((uint32)os_jiffies() - g_src_used_ms > SNAP_LINGER_MS || rtsp_sessions() > 0))
	{
		close_stream(g_src);   // last user: the encoder stops; RTSP joined: only our reference goes
		g_src = NULL;
		LOGD("snap", "JPEG encoder released (%u pictures since it started)", (unsigned)g_snaps);
	}
}

// GET/HEAD /snap.jpg. Returns 0 sent, 1 no picture (503 sent), -1 connection broken.
int snap_send(int fd, int head_only)
{
	static const char no_pic[] = "HTTP/1.0 503 Service Unavailable\r\nContent-Type: text/plain\r\n"
		"Cache-Control: no-store\r\nRetry-After: 1\r\nConnection: close\r\n\r\nno picture\n";
	struct data_structure* f = NULL;
	stream* src = g_src;
	uint32 len = 0, t0 = (uint32)os_jiffies();
	int cold = 0, eoi = 0, rc = 1;
	char hdr[160];

	if(g_frozen)
		return snap_send_frozen(fd, head_only);
	if(!g_rx)
		g_rx = open_stream(R_HTTP_JPEG, 0, 1, NULL, NULL);   // no own frames, queue depth 1, starts disabled
	if(g_rx && !src)
	{
		src = source_get(g_rx, &cold);
		if(src && cold)
		{
			g_cold_starts++;
			g_snaps = 0;
			LOGI("snap", "no RTSP viewer: JPEG encoder started for the web page (start %u)", (unsigned)g_cold_starts);
		}
	}
	if(src)
		f = wait_frame(g_rx, SNAP_WAIT_MS, cold);
	if(f && frame_check(f, &len, &eoi) == 0)
	{
		int ms = SNAP_SNDTIMEO_MS;
		int n = snprintf(hdr, sizeof(hdr), "HTTP/1.0 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n"
			"Cache-Control: no-store\r\nConnection: close\r\n\r\n", (unsigned)(len + (eoi ? 2 : 0)));
		setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &ms, sizeof(ms));   // int ms (LWIP_SO_SNDRCVTIMEO_NONSTANDARD)
		rc = (snap_send_all(fd, hdr, n) == 0 && (head_only || frame_send(fd, f, len, eoi, 0) == 0)) ? 0 : -1;
		g_snaps++;
	}
	else if(f)
		LOGW("snap", "unusable frame: type 0x%x, %u bytes", (unsigned)f->type, (unsigned)GET_DATA_LEN(f));
	else
		LOGW("snap", "no frame within %d ms (%s)", SNAP_WAIT_MS, !g_rx ? "no consumer stream" : !src ? "no JPEG producer" :
			"producer silent");
	if(rc == 1 && snap_send_all(fd, no_pic, sizeof(no_pic) - 1) < 0)
		rc = -1;
	if(f)
		free_data(f);   // BEFORE close_stream(src): closing as last user frees the node pool
	if(src)
	{
		if((cold || src == g_src) && rtsp_sessions() == 0)
		{
			g_src = src;   // keep the encoder running for the next picture (snap_tick lets go)
			g_src_used_ms = (uint32)os_jiffies();
		}
		else
		{
			if(src == g_src)
				g_src = NULL;
			close_stream(src);   // RTSP watching: only our reference goes
		}
	}
	if(rc < 0)
		LOGW("snap", "picture not sent completely (%u bytes, %u ms)", (unsigned)len, (unsigned)((uint32)os_jiffies() - t0));
	return rc;
}
