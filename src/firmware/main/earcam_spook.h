// EarCam firmware: hooks our SDK patch calls from the RTSP server spook (sdk/app/spook); implemented in stream.c.
// They run in spook's eloop task (2 KB stack) or its live_rtsp task (1 KB stack): no logging in them, only
// table updates; the board task writes the log lines (stream_tick).
#ifndef EARCAM_SPOOK_H
#define EARCAM_SPOOK_H
#include "typesdef.h"
void earcam_rtsp_setup(const void* ep, uint32 ip, int client_port);  // eloop: SETUP over UDP done
void earcam_rtsp_play(const void* ep);                               // eloop: PLAY
void earcam_rtsp_alive(const void* ep, int rtcp);                    // eloop: RTP/RTCP packet or RTSP request from the client
void earcam_rtsp_closing(const void* ep);                            // eloop: TEARDOWN or RTSP connection lost
void earcam_rtsp_gone(const void* ep);                               // live_rtsp (eloop on errors): endpoint freed
void earcam_rtsp_sent(const void* ep, int len);                      // live_rtsp: one RTP packet sent
void earcam_rtsp_frame(const void* ep, int complete);                // live_rtsp: one JPEG done for this viewer
void earcam_rtsp_frame_done(void);                                   // live_rtsp: one JPEG done for all viewers

// still picture (Standbild), stream.c: while it is held, the live task (spook frame.c) sends it again 5 times a second
// instead of the live frames. earcam_frozen_ref() returns it with a reference of its own (or NULL), which the send
// path gives back; earcam_resending is set by the live task around such a send, so that rtp-jpeg.c keeps its nodes.
int   earcam_frozen_active(void);
void* earcam_frozen_ref(void);
extern volatile int earcam_resending;
#endif
