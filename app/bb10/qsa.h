/*
 * QSA's reads and writes, with the registers of floating point a caller may count on kept. libasound makes 44100 Hz the hardware's 48000 with code of its own that
 * uses d8 to d15 and leaves them as they fall, where AAPCS has whoever is called give them back: a number the compiler kept in one across the call -- a volume in the
 * core's mixer, a time -- was another after it (probe/qsadelay.c, BlackBerry 10.3.3).
 */
#ifndef PLAYER_QSA_H
#define PLAYER_QSA_H

#include <stdint.h>
#include <sys/asoundlib.h>
#include <sys/types.h>

static __attribute__((noinline, unused)) ssize_t qsa_write(snd_pcm_t *pcm, const void *data, size_t bytes)
{
    uint64_t kept[8];
    ssize_t r;
    __asm__ volatile("vstmia %0, {d8-d15}" : : "r"(kept) : "memory");
    r = snd_pcm_plugin_write(pcm, data, bytes);
    __asm__ volatile("vldmia %0, {d8-d15}" : : "r"(kept) : "memory");
    return r;
}

static __attribute__((noinline, unused)) ssize_t qsa_read(snd_pcm_t *pcm, void *data, size_t bytes)
{
    uint64_t kept[8];
    ssize_t r;
    __asm__ volatile("vstmia %0, {d8-d15}" : : "r"(kept) : "memory");
    r = snd_pcm_plugin_read(pcm, data, bytes);
    __asm__ volatile("vldmia %0, {d8-d15}" : : "r"(kept) : "memory");
    return r;
}

#endif
