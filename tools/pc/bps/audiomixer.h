/* BPS's audio mixer as app/bb10/audio.c asks it, for tools/test-audio.c. */
#ifndef PC_AUDIOMIXER_H
#define PC_AUDIOMIXER_H
#include <stdbool.h>
#include <bps/bps.h>
#ifndef BPS_SUCCESS
#define BPS_SUCCESS 0
#endif
int bps_event_get_domain(bps_event_t *ev);
enum { AUDIOMIXER_OUTPUT_DEFAULT = 0 };
int audiomixer_get_output_level(int output, float *level);
int audiomixer_get_output_mute(int output, bool *muted);
int audiomixer_set_output_level(int output, float level);
int audiomixer_set_output_mute(int output, bool muted);
int audiomixer_request_events(int flags);
int audiomixer_get_domain(void);
float audiomixer_event_get_output_level(bps_event_t *ev, int output);
bool audiomixer_event_get_output_mute(bps_event_t *ev, int output);
#endif
