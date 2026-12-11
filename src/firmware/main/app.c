// EarCam firmware: the application. Taixin's sample main.c (sdk/OpenTXW81X/project/main.c) does the system
// work - heap, syscfg, Wi-Fi (AP or STA from syscfg), lwIP, DHCP server in AP mode, camera and JPEG
// pipeline - and calls our hooks:
//   earcam_early_init()  first thing in main() (our patch of main.c)
//   user_io_preconfig()  right after loading syscfg, before Wi-Fi starts (weak hook of the sample)
//   earcam_sysevents_init()  after the SDK's event handlers, before Wi-Fi starts (our patch, wifi.c)
//   user_protocol()      once the network and the camera are up (weak hook, from app_network_init)
#include "earcam.h"
#include "lib/syscfg/syscfg.h"
#include "syscfg.h"
#include "version.h"
#include "spook.h"
#include "chip/txw81x/pmu.h"

// Why the chip started. SystemInit fills sri (libcore, sys_reset_detect) before main(); the lvd interrupt
// writes it again at runtime, so it is copied first thing. Note: the boot log's "------- lvd fault -----------"
// header appears on EVERY start (its bit 31 is always set); a real undervoltage adds lines like "[lvd]".
static uint32 g_reset_bits;

uint32 earcam_reset_bits(void) { return g_reset_bits; }

const char* earcam_reset_reason(void)
{
	uint32 b = g_reset_bits & 0x7fff;
	if(b & (BIT(4) | BIT(5) | BIT(6) | BIT(12) | BIT(13)))
		return "Überstrom an einer Versorgung";
	if(b & (BIT(3) | BIT(7) | BIT(8) | BIT(9) | BIT(10)))
		return "Unterspannung";
	if(b & BIT(2))
		return "Watchdog";
	if(b & BIT(14))
		return "Watchdog (Stromsparen)";
	if(b & BIT(11))
		return "Aufwachen aus dem Tiefschlaf";
	if(b & BIT(1))
		return "Neustart per Software";
	if(b & BIT(0))
		return "Reset-Pin";
	return "Einschalten";
}

int earcam_lvd_since_boot(void) { return sri.system_reset_pending != g_reset_bits; }

void earcam_early_init(void)
{
	g_reset_bits = sri.system_reset_pending;
	logsrv_init();       // from here on all console output is also kept for the TCP log
	board_power_hold();  // until here the camera only runs while the button is held
}

void user_io_preconfig(void)
{
	LOGI("main", "EarWaxoscope firmware %s (own firmware on Taixin SDK %d.%d.%d, without OpenBeken)",
		EARCAM_FW_VERSION, SDK_MVER, SDK_BVER, SDK_PVER);
	LOGI("main", "started because of: %s (reset bits 0x%04x)", earcam_reset_reason(), (unsigned)(g_reset_bits & 0x7fff));
	cfg_boot();                   // settings from flash; home network (STA) or setup Wi-Fi (AP)
	board_set_ring(earcam_cfg.ring);
	board_boot_battery_check();   // before Wi-Fi starts: an empty battery would break down
	board_start_task();           // button, Wi-Fi fallback, status line every 10 s, undervoltage
	LOGI("main", "starting Wi-Fi and network (SDK)");
}

void user_protocol(void)
{
	LOGI("main", "network up, Wi-Fi mode %s; starting web page, RTSP server, g-sensor and TCP log",
		wifi_is_sta() ? "STA (home network)" : "AP (setup Wi-Fi)");
	wifi_net_ready();
	logsrv_start();
	httpd_start();
	cam_set_ready();
	if(cfg_img_custom() || cfg_cam_custom())
		cam_apply_settings();   // picture controls and camera settings set on the web page
	spook_init();   // RTSP: rtsp://<ip>:7070/webcam
	gsensor_init();
	gsensor_start_task();
	if(!wifi_is_sta())
		LOGI("main", "setup Wi-Fi \"%s\" (open): page http://192.168.4.1/, log nc 192.168.4.1 %d, picture "
			"rtsp://192.168.4.1:7070/webcam", (char*)sys_cfgs.ssid, EARCAM_LOG_PORT);
}
