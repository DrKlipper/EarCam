// EarCam firmware: log lines "[  12.345] I tag    text" on the UART (os_printf). Stage 2 adds a copy for
// the TCP log port and the web page.
#include "earcam.h"
#include <stdarg.h>
#include <stdio.h>

int earcam_log_level = EL_DEBUG;

static const char lvl_char[] = { ' ', 'E', 'W', 'I', 'D' };

void earcam_log(int level, const char* tag, const char* fmt, ...)
{
	if(level > earcam_log_level)
		return;
	char line[320];   // the status line is about 250 characters
	uint32 ms = (uint32)os_jiffies();
	int n = snprintf(line, sizeof(line), "[%5u.%03u] %c %-6s ", (unsigned)(ms / 1000), (unsigned)(ms % 1000),
		lvl_char[level & 7], tag);
	if(n < 0)
		return;
	va_list ap;
	va_start(ap, fmt);
	if(n < (int)sizeof(line))
		n += vsnprintf(line + n, sizeof(line) - n, fmt, ap);
	va_end(ap);
	if(n > (int)sizeof(line) - 3)
		n = sizeof(line) - 3;
	line[n++] = '\r';
	line[n++] = '\n';
	line[n] = 0;
	_os_printf("%s", line);   // without the SDK's tick prefix, the line has its own
}
