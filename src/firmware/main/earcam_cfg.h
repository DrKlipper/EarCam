// EarCam firmware: our part of the SDK's system configuration. project/syscfg.h appends it to struct
// sys_config (under EARCAM_FW, as the last member), so the SDK's syscfg_save() stores it with everything
// else: two 4 KB sectors at 0xFE000/0xFF000 used in turn, CRC16, the old record stays valid until the new
// one is verified (docs/protokoll.md section 30).
//
// Only append fields at the end and raise nothing but EARCAM_CFG_VERSION for a new layout; config.c then
// keeps what it can. Never change CFG_VERSION_NUM again: that throws away the whole record, Wi-Fi included.
#ifndef EARCAM_CFG_H
#define EARCAM_CFG_H

#define EARCAM_CFG_MAGIC     0x31464345u   // "ECF1"
#define EARCAM_CFG_VERSION   1

#define EARCAM_FLAG_SETUP_ONCE  0x01       // start the setup Wi-Fi on the next boot only (fallback)

#define EARCAM_FAIL_NONE        0
#define EARCAM_FAIL_TIMEOUT     1          // home network not reached in time (not found, out of range, ...)
#define EARCAM_FAIL_WRONG_KEY   2          // the access point rejected the password
#define EARCAM_FAIL_USER        3          // started from the web page

struct earcam_view_cfg {
	uint8 mirror;      // BF20A6 register 0x4a bit 3
	uint8 flip;        // BF20A6 register 0x4a bit 2 (mirror + flip = turned by 180 degrees)
	uint8 auto_turn;   // g-sensor turns the picture over when the camera is upside down
	uint8 up_axis;     // g-sensor axis that points up while the picture is upright: 0 +Z, 1 +Y, 2 -Z, 3 -Y
	uint8 ring;        // LED ring at the tip on
};

// picture controls of the BF20A6 (camera.c cam_apply_image); valid = 0: the values of our init table
struct earcam_img_cfg {
	uint8 valid;
	int8  bright;      // register 0x6f: -63..63 (table +8)
	uint8 contrast;    // 0xd6 Y coefficient, 0x80 about neutral (table 0x8c)
	uint8 sat;         // 0xb1..0xb4 colour coefficients in % of the table's, 0 = grey (table 100)
	uint8 sharp;       // 0x78 edge gain, raw (table 0x01)
	uint8 ae;          // 0x24 target brightness of the automatic exposure (table 0x5c)
};
// above 122 % the largest coefficient (0xd0) clips at 255 and the colours shift; the page's slider ends here too
#define EARCAM_SAT_MAX 120

// camera settings beyond the picture controls (camera.c cam_write); all 0 = as our init table sets the sensor up
#define EARCAM_WB_AUTO  0      // automatic, narrow range of our table (around the light of the LED ring)
#define EARCAM_WB_WIDE  1      // automatic, the sensor's full range
#define EARCAM_WB_FIXED 2      // fixed gains wb_r/wb_b
#define EARCAM_CAM_DENOISE  1  // bits
#define EARCAM_CAM_NEGATIVE 2
struct earcam_cam_cfg {
	uint8 wb;          // EARCAM_WB_*
	uint8 wb_r, wb_b;  // gains for EARCAM_WB_FIXED (0 = not measured yet: the table's), 1..127
	uint8 gain;        // 0 automatic, 1..127 fixed (0x87)
	uint8 exp_max;     // longest exposure in steps of 0x8a (0xf0 bits 5:0), 0 = our table (3), 1..63
	uint8 jpeg_kb;     // size of a frame the JPEG encoder aims at, 0 = 15 (8..17)
	uint8 bits;        // EARCAM_CAM_DENOISE | EARCAM_CAM_NEGATIVE
};

struct earcam_flash_cfg {
	uint32 magic;                  // EARCAM_CFG_MAGIC once set up
	uint16 version, len;           // EARCAM_CFG_VERSION, sizeof(struct earcam_flash_cfg)
	struct earcam_view_cfg view;
	uint8  flags;                  // EARCAM_FLAG_*
	uint8  last_fail;              // EARCAM_FAIL_*: why the setup Wi-Fi was started on this boot
	uint8  fail_count;             // fallbacks in a row without reaching the home network (back-off)
	uint8  sta_ssid[33];           // home network, NUL-terminated, at most 31 characters (config.c)
	char   sta_passwd[65];         // passphrase (8-63 characters) or 64 hex digits, NUL-terminated
	uint8  sta_psk[32];            // PMK = PBKDF2-SHA1(passphrase, ssid, 4096), computed once when saving
	uint32 sta_key_mgmt;           // WPA_KEY_MGMT_PSK or WPA_KEY_MGMT_NONE (open network)
	uint8  lmac_stats_off;         // bit 0: no Wi-Fi statistics block from liblmac in the log (every 5 s); bit 1: button press
	                                // once = photo for the web page (else still picture)
	uint8  off_min;                // on battery: switch off after this many minutes nobody watched, 0 = never
	struct earcam_img_cfg img;     // picture controls
	uint8  rf_level;               // unused, always 0 (efw-4: Wi-Fi transmit level 10, which stopped Wi-Fi; cleared at boot)
	struct earcam_cam_cfg cam;     // was rsv[7], all 0 before efw-6: the same size, so stored settings stay valid
};

#endif
