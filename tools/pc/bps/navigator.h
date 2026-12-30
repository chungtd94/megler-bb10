/* What installs.c asks of BlackBerry 10's navigator, for tools/test-installs.c on a PC. */
#pragma once
enum { BPS_SUCCESS = 0, BPS_FAILURE = -1, NAVIGATOR_INVOKE_TARGET_RESULT = 0x91 };
int navigator_get_domain(void);
int bps_event_get_domain(bps_event_t *ev);
unsigned bps_event_get_code(bps_event_t *ev);
const char *navigator_event_get_id(bps_event_t *ev);
const char *navigator_event_get_err(bps_event_t *ev);
