#define _POSIX_C_SOURCE 200809L
#include "beat_client.h"

#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *test_name = "/xr_beat_client_test";
static xr_beat_wire_t *producer;

static void setup_shared_status(void)
{
    int fd = shm_open(test_name, O_CREAT | O_RDWR, 0600);
    assert(fd >= 0);
    assert(ftruncate(fd, sizeof(*producer)) == 0);
    producer = mmap(NULL, sizeof(*producer), PROT_READ | PROT_WRITE,
                    MAP_SHARED, fd, 0);
    assert(producer != MAP_FAILED);
    memset(producer, 0, sizeof(*producer));
    producer->magic = XR_BEAT_MAGIC;
    producer->active = 1;
    producer->seq = 2;
    producer->beat_seq = 23;
    producer->bpm_x10 = 987;
    producer->energy = 142;
    producer->bass = 88;
    producer->mid = 110;
    producer->treble = 67;
    for (unsigned int i = 0; i < XR_BEAT_N_BANDS; ++i)
        producer->bands[i] = i * 10;
    for (unsigned int i = 0; i < XR_BEAT_WAVE_N; ++i)
        producer->wave[i] = (int16_t)(i - 64);
    close(fd);
}

static void test_reads_a_stable_visualizer_frame(void)
{
    xr_beat_client_t client;
    xr_beat_frame_t frame;
    assert(xr_beat_client_open(&client, test_name) == 0);
    assert(xr_beat_client_read(&client, &frame) == XR_BEAT_FRAME_READY);
    assert(frame.beat_seq == 23);
    assert(frame.bpm_x10 == 987);
    assert(frame.energy == 142 && frame.bass == 88);
    assert(frame.mid == 110 && frame.treble == 67);
    assert(frame.bands[0] == 0 && frame.bands[15] == 150);
    assert(frame.wave[0] == -64 && frame.wave[127] == 63);
    xr_beat_client_close(&client);
}

static void test_inactive_or_unstable_frame_is_not_rendered(void)
{
    xr_beat_client_t client;
    xr_beat_frame_t frame;
    assert(xr_beat_client_open(&client, test_name) == 0);
    producer->active = 0;
    assert(xr_beat_client_read(&client, &frame) == XR_BEAT_FRAME_INACTIVE);
    producer->active = 1;
    producer->seq = 3;
    assert(xr_beat_client_read(&client, &frame) == XR_BEAT_FRAME_INACTIVE);
    xr_beat_client_close(&client);
}

static void test_rejects_an_incompatible_shared_memory_object(void)
{
    xr_beat_client_t client;
    xr_beat_frame_t frame;
    assert(xr_beat_client_open(&client, test_name) == 0);
    producer->magic = 0;
    producer->seq = 4;
    assert(xr_beat_client_read(&client, &frame) == XR_BEAT_FRAME_INVALID);
    xr_beat_client_close(&client);
}

static void test_reads_from_recreated_shared_memory_object(void)
{
    xr_beat_client_t client;
    xr_beat_frame_t frame;
    producer->magic = XR_BEAT_MAGIC;
    producer->active = 1;
    producer->seq = 6;
    producer->beat_seq = 24;
    assert(xr_beat_client_open(&client, test_name) == 0);

    /* The ALSA plugin unlinks and recreates this name when a playback stream
     * is reopened. The client's existing mapping must not remain stale. */
    assert(shm_unlink(test_name) == 0);
    assert(munmap(producer, sizeof(*producer)) == 0);
    int fd = shm_open(test_name, O_CREAT | O_RDWR, 0600);
    assert(fd >= 0);
    assert(ftruncate(fd, sizeof(*producer)) == 0);
    producer = mmap(NULL, sizeof(*producer), PROT_READ | PROT_WRITE,
                    MAP_SHARED, fd, 0);
    assert(producer != MAP_FAILED);
    memset(producer, 0, sizeof(*producer));
    producer->magic = XR_BEAT_MAGIC;
    producer->active = 1;
    producer->seq = 2;
    producer->beat_seq = 99;
    producer->energy = 201;
    close(fd);

    assert(xr_beat_client_read(&client, &frame) == XR_BEAT_FRAME_REPLACED);
    xr_beat_client_close(&client);
    assert(xr_beat_client_open(&client, test_name) == 0);
    assert(xr_beat_client_read(&client, &frame) == XR_BEAT_FRAME_READY);
    assert(frame.beat_seq == 99);
    assert(frame.energy == 201);
    xr_beat_client_close(&client);
}

int main(void)
{
    setup_shared_status();
    test_reads_a_stable_visualizer_frame();
    test_inactive_or_unstable_frame_is_not_rendered();
    test_rejects_an_incompatible_shared_memory_object();
    test_reads_from_recreated_shared_memory_object();
    munmap(producer, sizeof(*producer));
    shm_unlink(test_name);
    puts("beat client protocol tests passed");
    return 0;
}
