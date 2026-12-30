/* The audio manager's calls app/bb10/audio.c makes, for tools/test-audio.c. */
#ifndef PC_AUDIO_MANAGER_H
#define PC_AUDIO_MANAGER_H
#include <stdbool.h>
#ifndef EOK
#define EOK 0
#endif
enum { AUDIO_TYPE_MULTIMEDIA = 1, AUDIO_TYPE_VOICE = 2 };
enum { AUDIO_DEVICE_DEFAULT = 0, AUDIO_DEVICE_SPEAKER = 1, AUDIO_DEVICE_UNCHANGED = -1 };
enum { SETTINGS_RESET_ON_DEVICE_CONNECTION = 1 };
int audio_manager_get_handle(int type, int pid, bool start_suspended, unsigned *handle);
int audio_manager_free_handle(unsigned handle);
int audio_manager_set_handle_type(unsigned handle, int type, int output, int input);
int audio_manager_set_handle_routing_conditions(unsigned handle, int conditions);
#endif
