// EarCam firmware: the log over Wi-Fi. All console output - our lines and those of the SDK, the Wi-Fi stack
// and the RTSP server - goes through hgprintf_out() (sdk/lib/common/string.c). print_redirect() lets us take
// it over: every message still goes to the UART (DP pad, 921600 baud) and is also copied into a ring buffer.
// A TCP server on port 9000 sends the buffer (the boot log, as far as it still fits) and then everything new:
//   nc <camera ip> 9000
#include "earcam.h"
#include "osal/irq.h"
#include "osal/string.h"
#include "hal/uart.h"
#include "lwip/sockets.h"

#define RING_SIZE   8192          // power of two
#define MAX_CLIENTS 2
#define STALL_MS    30000         // a client that takes nothing for this long is dropped

extern void* console_handle;      // sdk/lib/common/string.c

static char ring[RING_SIZE];
static volatile uint32 ring_head;  // bytes written so far; position = ring_head & (RING_SIZE - 1)

static void ring_put(const char* s)
{
	uint32 flag = disable_irq();
	uint32 h = ring_head;
	while(*s)
		ring[h++ & (RING_SIZE - 1)] = *s++;
	ring_head = h;
	enable_irq(flag);
}

// replaces the SDK's UART output: same output as before, plus the copy
static void tee_hook(void* priv, char* msg)
{
	for(char* p = msg; *p; p++)
		uart_putc((struct uart_device*)console_handle, *p);
	ring_put(msg);
}

void logsrv_init(void)
{
	print_redirect(tee_hook, NULL);
}

// The log since position from, for GET /api/log: up to two pieces of the ring (it wraps), the position to ask
// for next time, and how much was overwritten before it could be fetched. Lines written while the pieces are
// sent can overwrite their oldest part; the 512 bytes of margin make that unlikely.
void logsrv_read(uint32 from, const char** a, int* an, const char** b, int* bn, uint32* head_out, uint32* skipped)
{
	uint32 head = ring_head;
	uint32 oldest = head > RING_SIZE - 512 ? head - (RING_SIZE - 512) : 0;
	*skipped = 0;
	if(from > head)
		from = oldest;   // the camera restarted since the page asked last time
	if(from < oldest)
	{
		*skipped = oldest - from;
		from = oldest;
	}
	uint32 off = from & (RING_SIZE - 1), len = head - from;
	uint32 first = len < RING_SIZE - off ? len : RING_SIZE - off;
	*a = ring + off;
	*an = (int)first;
	*b = ring;
	*bn = (int)(len - first);
	*head_out = head;
}

struct client {
	int fd;
	uint32 pos;       // next byte of the ring to send
	uint32 idle_ms;   // time without progress
	char ip[16];
};

static void client_close(struct client* c, const char* why)
{
	LOGI("log", "client %s disconnected (%s)", c->ip, why);
	closesocket(c->fd);
	c->fd = -1;
}

static void client_send(struct client* c, int step_ms)
{
	uint32 head = ring_head;
	if(head - c->pos > RING_SIZE - 512)   // fell behind: the oldest part is being overwritten
	{
		static const char msg[] = "\r\n[log: output too slow, lines skipped]\r\n";
		send(c->fd, msg, sizeof(msg) - 1, MSG_DONTWAIT);
		c->pos = head - (RING_SIZE - 512);
	}
	int progress = 0;
	while(c->pos != head)
	{
		uint32 off = c->pos & (RING_SIZE - 1);
		uint32 len = head - c->pos;
		if(len > RING_SIZE - off)
			len = RING_SIZE - off;   // up to the end of the buffer, the rest in the next round
		int r = send(c->fd, ring + off, len, MSG_DONTWAIT);
		if(r <= 0)
			break;                   // send buffer full: later
		c->pos += r;
		progress = 1;
	}
	if(progress || c->pos == head)
		c->idle_ms = 0;
	else if((c->idle_ms += step_ms) >= STALL_MS)
		client_close(c, "not taking data");
}

static void logsrv_task(void* arg)
{
	struct client cl[MAX_CLIENTS];
	for(int i = 0; i < MAX_CLIENTS; i++)
		cl[i].fd = -1;

	int ls = socket(AF_INET, SOCK_STREAM, 0);
	int one = 1;
	setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	struct sockaddr_in a;
	os_memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(EARCAM_LOG_PORT);
	a.sin_addr.s_addr = htonl(INADDR_ANY);
	if(ls < 0 || bind(ls, (struct sockaddr*)&a, sizeof(a)) < 0 || listen(ls, 2) < 0)
	{
		LOGE("log", "TCP log server on port %d failed to start (socket %d)", EARCAM_LOG_PORT, ls);
		if(ls >= 0)
			closesocket(ls);
		return;
	}
	LOGI("log", "TCP log server listening on port %d (nc <ip> %d)", EARCAM_LOG_PORT, EARCAM_LOG_PORT);

	const int step = 100;
	while(1)
	{
		fd_set rfds;
		FD_ZERO(&rfds);
		FD_SET(ls, &rfds);
		int maxfd = ls;
		for(int i = 0; i < MAX_CLIENTS; i++)
			if(cl[i].fd >= 0)
			{
				FD_SET(cl[i].fd, &rfds);
				if(cl[i].fd > maxfd)
					maxfd = cl[i].fd;
			}
		struct timeval tv = { 0, step * 1000 };
		int n = select(maxfd + 1, &rfds, NULL, NULL, &tv);
		if(n > 0 && FD_ISSET(ls, &rfds))
		{
			struct sockaddr_in peer;
			socklen_t plen = sizeof(peer);
			int fd = accept(ls, (struct sockaddr*)&peer, &plen);
			if(fd >= 0)
			{
				struct client* c = NULL;
				for(int i = 0; i < MAX_CLIENTS && !c; i++)
					if(cl[i].fd < 0)
						c = &cl[i];
				uint32 ip = peer.sin_addr.s_addr;
				if(!c)
				{
					static const char busy[] = "EarWaxoscope log: too many clients\r\n";
					send(fd, busy, sizeof(busy) - 1, 0);
					closesocket(fd);
					LOGW("log", "client %d.%d.%d.%d refused: %d clients already", IP2STR_N(ip), MAX_CLIENTS);
				}
				else
				{
					char hello[96];
					int len = snprintf(hello, sizeof(hello), "EarWaxoscope log, firmware %s - last %d bytes first\r\n",
						EARCAM_FW_VERSION, RING_SIZE - 512);
					send(fd, hello, len, 0);
					c->fd = fd;
					c->idle_ms = 0;
					uint32 head = ring_head;
					c->pos = head > RING_SIZE - 512 ? head - (RING_SIZE - 512) : 0;
					snprintf(c->ip, sizeof(c->ip), "%d.%d.%d.%d", IP2STR_N(ip));
					LOGI("log", "client %s connected", c->ip);
				}
			}
		}
		for(int i = 0; i < MAX_CLIENTS; i++)
		{
			struct client* c = &cl[i];
			if(c->fd < 0)
				continue;
			if(n > 0 && FD_ISSET(c->fd, &rfds))
			{
				char buf[32];
				int r = recv(c->fd, buf, sizeof(buf), MSG_DONTWAIT);   // input is ignored
				if(r == 0)
				{
					client_close(c, "closed");
					continue;
				}
			}
			client_send(c, step);
		}
	}
}

void logsrv_start(void)
{
	os_task_create("earcam_log", logsrv_task, NULL, OS_TASK_PRIORITY_BELOW_NORMAL, 0, NULL, 2048);
}
