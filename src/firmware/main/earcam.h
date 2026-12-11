// EarCam firmware: own firmware for the TXW816 otoscope "EarWaxoscope", without OpenBeken.
//
// Base is Taixin's SDK sample application (sdk/OpenTXW81X/project/main.c: Wi-Fi AP/STA from syscfg, DHCP,
// camera pipeline). It has weak hooks that we fill:
//   earcam_early_init()  first thing in main() (our patch): power self-hold                  (app.c)
//   user_io_preconfig()  syscfg loaded, before Wi-Fi: settings, Wi-Fi mode, battery check    (app.c)
//   earcam_sysevents_init()  after sys_event_init() (our patch): Wi-Fi and network events    (wifi.c)
//   user_protocol()      network and camera are up: RTSP, web page, g-sensor, TCP log        (app.c)
// Hardware facts come from the stock firmware and tests, see docs/protokoll.md sections 16-28 and 30.
#ifndef EARCAM_H
#define EARCAM_H

#include "sys_config.h"
#include "typesdef.h"
#include "list.h"
#include "dev.h"
#include "devid.h"
#include "osal/string.h"
#include "osal/semaphore.h"
#include "osal/mutex.h"
#include "osal/irq.h"
#include "osal/task.h"
#include "osal/sleep.h"
#include "osal/time.h"
#include "hal/gpio.h"

#ifndef EARCAM_FW_VERSION
#define EARCAM_FW_VERSION "dev"
#endif

// ---- log (log.c): one line per message on the UART (DP pad, 921600 baud) ----
enum { EL_ERR = 1, EL_WARN, EL_INFO, EL_DEBUG };
extern int earcam_log_level;
void earcam_log(int level, const char* tag, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
#define LOGE(tag, ...) earcam_log(EL_ERR, tag, __VA_ARGS__)
#define LOGW(tag, ...) earcam_log(EL_WARN, tag, __VA_ARGS__)
#define LOGI(tag, ...) earcam_log(EL_INFO, tag, __VA_ARGS__)
#define LOGD(tag, ...) earcam_log(EL_DEBUG, tag, __VA_ARGS__)

// ---- settings (config.c): in flash with the SDK's system configuration, see earcam_cfg.h ----
#include "earcam_cfg.h"
extern struct earcam_view_cfg earcam_cfg;   // current picture settings (tasks read it directly)
void cfg_boot(void);                         // load settings, choose home network or setup Wi-Fi
int  cfg_save(const char* why);              // 0 = saved
int  cfg_setup_mode(void);                   // this boot runs the setup Wi-Fi
int  cfg_setup_reason(void);                 // EARCAM_FAIL_*
const char* cfg_fail_text(int reason);
int  cfg_have_home(void);
const char* cfg_home_ssid(void);
const char* cfg_setup_ssid(void);            // "EarWaxoscope_" + 3 bytes of the MAC
const char* cfg_set_home(const uint8* ssid, int len, const char* pass);   // NULL = saved, else the reason (German)
int  cfg_forget_home(void);                  // 0 = done (both flash sectors rewritten)
int  cfg_setup_once(int reason);             // next boot: setup Wi-Fi once; 0 = saved
uint32 cfg_setup_idle_s(void);               // setup Wi-Fi after a fallback: idle time before trying home again
int  cfg_fail_count(void);
void cfg_note_connected(void);               // home network reached: reset the fallback counter
int  cfg_set_view(const struct earcam_view_cfg* v);   // apply now, saved 2 s after the last change
int  cfg_view_pending(void);                 // picture settings not saved yet
void cfg_tick(void);                         // once a second: delayed saves
void cfg_flush(void);                        // save pending picture settings now (before a restart)
int  cfg_btn_photo(void);                // button press once: 1 = photo for the web page, 0 = still picture
int  cfg_set_btn_photo(int on);
int  cfg_lmac_stats(void);                   // liblmac statistics block in the log (every 5 s)
const struct earcam_img_cfg* cfg_img(void);  // picture controls (the table's values unless set)
int  cfg_img_custom(void);
const struct earcam_cam_cfg* cfg_cam(void);  // camera settings (white balance ...), all 0: as the table
int  cfg_cam_custom(void);
int  cfg_set_cam(const struct earcam_cam_cfg* c);
int  cfg_set_image(const struct earcam_img_cfg* c, int reset);   // apply, save in 2 s; reset: table values
int  cfg_off_min(void);                      // idle switch-off on battery in minutes, 0 = never
int  cfg_set_off_min(int min);               // 0 = saved
int  cfg_set_lmac_stats(int on);             // apply and save; 0 = saved

// ---- board (board.c): pins, battery, power ----
void board_power_hold(void);
int  board_on_usb(void);
int  board_button(void);
int  board_battery_mv(int* raw);         // reads the ADC (5 samples)
void board_last_battery(int* mv, int* raw);   // last value, no ADC access
int  board_temperature(void);            // chip temperature in degrees Celsius, -999 if unknown
int  board_battery_pct(int mv);          // rough charge in % (0 % = 3.30 V, where the protection switches off)
int  board_history_len(void);            // history every 10 s, up to 30 min
void board_history(int i, int* mv, int* rssi, int* temp);   // i = 0: oldest
uint32 board_heap_min(void);
void board_activity(void);               // somebody watches or acts: restarts the idle switch-off
int  board_idle_left_s(void);            // seconds until the idle switch-off, -1: does not apply now
int  stream_viewers(void);               // RTSP clients playing (stream.c)
int  stream_viewer_ips(uint32* ips, int max);   // their IPv4 addresses, network byte order
void stream_rates(int* fps10, int* kbps);       // frames per second x10 and kbit/s sent over RTP, last seconds
int  snap_send(int fd, int head_only);   // GET /snap.jpg: whole HTTP answer; 0 sent, 1 no picture (503), -1 broken
int  stream_frozen(void);                // still picture held (Standbild)
uint32 stream_frozen_s(void);            // since how many seconds
void stream_freeze_request(int on);      // any task (button): -1 toggle, 1 on, 0 off; done by the web server task
int  stream_freeze_set(int on);          // web server task: 0 = ok, -1 = no picture
void stream_photo_request(void);         // any task (button): a photo for the web page
int  stream_photo_done(int seq);         // web server task (POST /api/photo_done): the page has photo seq
uint32 stream_photo_seq(void);           // number of photos taken with the button
int  stream_photo_pending(void);         // a photo waits to be fetched by the page
void stream_seen(void);                  // the web page looks (status?vis=1): counts as watching a still picture
int  httpd_page_open(void);              // a web page asked /api/status?vis=1 within the last 6 s
void board_blink(int n);                 // blue LED: 1 = photo taken, 2 = not taken (any task; done by the board task)
void freeze_tick(void);                  // web server loop
void snap_tick(void);                    // web server loop: let go of the JPEG encoder kept for the preview
void stream_tick(void);                  // board task, once a second: viewers coming and going in the log
const char* earcam_reset_reason(void);   // why the chip started, in German (app.c)
uint32 earcam_reset_bits(void);          // the raw bits (sri, chip/txw81x/pmu.h)
int  earcam_lvd_since_boot(void);        // an undervoltage/over-current event while running (no reset)
void board_set_ring(int on);
void board_power_off(const char* reason, int low_battery);
void board_boot_battery_check(void);
void board_start_task(void);

// ---- g-sensor (gsensor.c) ----
int  gsensor_init(void);
void gsensor_start_task(void);
void gsensor_get(int* ok, int xyz[3], int* turn_deg, int* across_pct, int* turned);
int  gsensor_up_here(void);              // up axis for the current position, -1 if looking straight down/up

// ---- network (wifi.c, logsrv.c, httpd.c) ----
#define WIFI_MAX_NETS 20
enum { WIFI_SEC_OPEN, WIFI_SEC_WPA2, WIFI_SEC_WPA3, WIFI_SEC_OTHER };
struct wifi_net {
	char  ssid[33];
	int8  rssi;
	uint8 channel;
	uint8 sec;        // WIFI_SEC_*
};
int  wifi_is_sta(void);                  // running as STA in the home network (else setup Wi-Fi)
int  wifi_connected(void);
int  wifi_has_ip(void);
uint32 wifi_ip(void);                    // network byte order, 0 without address
int  earcam_wifi_rssi(void);             // signal of the access point in STA mode, 0 if unknown
int  wifi_channel(void);
int  wifi_ap_clients(void);              // devices in the setup Wi-Fi
const char* wifi_state_text(void);       // setup, connecting, dhcp, connected
const char* wifi_hostname(void);
int  wifi_scan_start(void);              // 0 = started; results via wifi_scan_get after a few seconds
int  wifi_scan_start_for(const char* ssid);   // scan that also probes for this (possibly hidden or weak) network
int  wifi_scan_get(struct wifi_net* out, int max, int* busy, int* count);
int  wifi_scan_has_home(void);           // home network in the last scan
void wifi_net_ready(void);               // from user_protocol()
void wifi_tick(void);                    // once a second: fallback to the setup Wi-Fi and back
void earcam_reboot(const char* why);
void wifi_set_lmac_stats(int on);       // liblmac debug level 2 (statistics every 5 s) or 0
void logsrv_init(void);                  // copies all console output (os_printf too) into a ring buffer
void logsrv_start(void);                 // TCP log on port 9000: backlog, then live ("nc <ip> 9000")
void logsrv_read(uint32 from, const char** a, int* an, const char** b, int* bn, uint32* head, uint32* skipped);
#define EARCAM_LOG_PORT 9000
void httpd_start(void);                  // web page on port 80

// SDK (chip/txw81x/sysctrl.h)
void mcu_reset(void);
void mcu_watchdog_feed(void);

// ---- camera (camera.c) ----
void cam_set_ready(void);
int  cam_reg(uint8 reg, uint8 mask, uint8 bits);   // read-modify-write a BF20A6 register, returns read back or -1
void cam_apply_view(int turned);                    // mirror/flip from earcam_cfg, both inverted while turned
int  cam_apply_settings(void);          // picture controls and camera settings from config.c
void cam_jpeg_target(int kb);           // size of a frame the JPEG encoder aims at, 0 = 15 KB
int  cam_wb_here(int* r, int* b);       // automatic white balance on a white surface, read back the gains
int  cam_set_ae_lock(int on);           // exposure automatic off (frozen as it is), not stored
int  cam_ae_locked(void);
void cam_ae_lock_clear(void);
void cam_jpeg_hold(int on);             // a still picture is held: smaller frames, the node pool is small
void cam_wb_live(int* r, int* b);       // gains the sensor uses at the moment
int  cam_set_testbar(int on);
int  cam_img_retrying(void);   // picture controls did not read back yet, the g-sensor task tries again
int  cam_img_failed(void);     // ... and gave up after 10 s (details in the log)
int  cam_testbar(void);
void cam_live(int* luma, int* exposure);               // mean brightness and exposure as measured, -1 unknown

#endif
