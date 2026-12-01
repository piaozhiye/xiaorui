#ifndef XR_BEAT_CLIENT_H
#define XR_BEAT_CLIENT_H

#include <stdint.h>

#define XR_BEAT_SHM_NAME "/rkaudio_beat_status"
#define XR_BEAT_MAGIC UINT32_C(0x42454155)
#define XR_BEAT_N_BANDS 16
#define XR_BEAT_WAVE_N 128

/* Shared-memory ABI emitted by the prebuilt ALSA beat plugin. This is only
 * the wire layout; the beat analysis remains inside the vendor .so. */
typedef struct {
    uint32_t magic;
    uint32_t active;
    uint32_t beat_seq;
    uint32_t bpm_x10;
    uint32_t energy;
    uint32_t bass;
    uint32_t mid;
    uint32_t treble;
    uint32_t bands[XR_BEAT_N_BANDS];
    int16_t wave[XR_BEAT_WAVE_N];
    uint32_t seq;
} xr_beat_wire_t;

_Static_assert(sizeof(xr_beat_wire_t) == 356, "unexpected beat shared-memory ABI");

typedef struct {
    int fd;
    const xr_beat_wire_t *wire;
} xr_beat_client_t;

typedef struct {
    uint32_t beat_seq;
    uint32_t bpm_x10;
    uint32_t energy;
    uint32_t bass;
    uint32_t mid;
    uint32_t treble;
    uint32_t bands[XR_BEAT_N_BANDS];
    int16_t wave[XR_BEAT_WAVE_N];
} xr_beat_frame_t;

enum {
    XR_BEAT_FRAME_INVALID = -1,
    XR_BEAT_FRAME_INACTIVE = 0,
    XR_BEAT_FRAME_READY = 1,
    XR_BEAT_FRAME_REPLACED = 2,
};

int xr_beat_client_open(xr_beat_client_t *client, const char *shm_name);
int xr_beat_client_read(const xr_beat_client_t *client, xr_beat_frame_t *frame);
void xr_beat_client_close(xr_beat_client_t *client);

#endif
