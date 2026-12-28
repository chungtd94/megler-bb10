/* BB10's OpenMAX IL core (omx.c opens it), for the phone's own decoder (omx.c) and encoder (omxenc.c) of H.264. */
#ifndef PLAYER_OMX_H
#define PLAYER_OMX_H

#include <pthread.h>
#include <string.h>
#include <time.h>

#include "OMX_Core.h"
#include "OMX_Component.h"
#include "OMX_Video.h"
#include "OMX_IVCommon.h"

OMX_ERRORTYPE player_omx_component(OMX_HANDLETYPE *h, const char *name, void *app, OMX_CALLBACKTYPE *cb);
void player_omx_component_free(OMX_HANDLETYPE h);

#define INIT(X)                                                                                                        \
    do {                                                                                                               \
        memset(&(X), 0, sizeof(X));                                                                                    \
        (X).nSize = sizeof(X);                                                                                         \
        (X).nVersion.s.nVersionMajor = 1;                                                                              \
        (X).nVersion.s.nVersionMinor = 1;                                                                              \
        (X).nVersion.s.nRevision = 2;                                                                                  \
    } while (0)

/* Waits (the lock held) until `done` holds, or `ms` milliseconds; false on the time running out. */
#define WAIT_FOR(d, done, ms)                                                                                          \
    ({                                                                                                                 \
        struct timespec t_;                                                                                            \
        bool ok_ = true;                                                                                               \
        clock_gettime(CLOCK_REALTIME, &t_);                                                                            \
        t_.tv_sec += (ms) / 1000;                                                                                      \
        t_.tv_nsec += ((ms) % 1000) * 1000000l;                                                                        \
        if (t_.tv_nsec >= 1000000000l) { t_.tv_sec++; t_.tv_nsec -= 1000000000l; }                                     \
        while (!(done))                                                                                                \
            if (pthread_cond_timedwait(&(d)->cond, &(d)->lock, &t_)) { ok_ = (done); break; }                         \
        ok_;                                                                                                           \
    })

#endif
