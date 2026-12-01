#define _POSIX_C_SOURCE 200809L
#include "beat_client.h"

#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

int xr_beat_client_open(xr_beat_client_t *client, const char *shm_name)
{
    if (!client)
        return -1;
    client->fd = -1;
    client->wire = NULL;
    if (!shm_name || !*shm_name)
        shm_name = XR_BEAT_SHM_NAME;

    int fd = shm_open(shm_name, O_RDONLY, 0);
    if (fd < 0)
        return -1;
    struct stat info;
    if (fstat(fd, &info) < 0 || info.st_size < (off_t)sizeof(xr_beat_wire_t)) {
        close(fd);
        return -1;
    }
    void *mapping = mmap(NULL, sizeof(xr_beat_wire_t), PROT_READ, MAP_SHARED, fd, 0);
    if (mapping == MAP_FAILED) {
        close(fd);
        return -1;
    }
    client->fd = fd;
    client->wire = mapping;
    return 0;
}

int xr_beat_client_read(const xr_beat_client_t *client, xr_beat_frame_t *frame)
{
    if (!client || !client->wire || !frame)
        return XR_BEAT_FRAME_INVALID;

    const xr_beat_wire_t *wire = client->wire;
    struct stat mapping_info;
    if (fstat(client->fd, &mapping_info) < 0)
        return XR_BEAT_FRAME_INVALID;
    /* The ALSA plugin may unlink and recreate its named shared-memory object
     * when a PCM stream is reopened. An existing mmap then remains readable,
     * but it points at an unlinked, stale inode. Let the UI reopen by name. */
    if (mapping_info.st_nlink == 0)
        return XR_BEAT_FRAME_REPLACED;

    for (int attempt = 0; attempt < 4; ++attempt) {
        uint32_t before = __atomic_load_n(&wire->seq, __ATOMIC_ACQUIRE);
        if (before & 1u)
            continue;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (wire->magic != XR_BEAT_MAGIC)
            return XR_BEAT_FRAME_INVALID;
        if (!wire->active)
            return XR_BEAT_FRAME_INACTIVE;

        xr_beat_frame_t candidate;
        candidate.beat_seq = wire->beat_seq;
        candidate.bpm_x10 = wire->bpm_x10;
        candidate.energy = wire->energy;
        candidate.bass = wire->bass;
        candidate.mid = wire->mid;
        candidate.treble = wire->treble;
        memcpy(candidate.bands, wire->bands, sizeof(candidate.bands));
        memcpy(candidate.wave, wire->wave, sizeof(candidate.wave));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        uint32_t after = __atomic_load_n(&wire->seq, __ATOMIC_ACQUIRE);
        if (before == after && !(after & 1u)) {
            *frame = candidate;
            return XR_BEAT_FRAME_READY;
        }
    }
    return XR_BEAT_FRAME_INACTIVE;
}

void xr_beat_client_close(xr_beat_client_t *client)
{
    if (!client)
        return;
    if (client->wire)
        munmap((void *)client->wire, sizeof(xr_beat_wire_t));
    if (client->fd >= 0)
        close(client->fd);
    client->wire = NULL;
    client->fd = -1;
}
