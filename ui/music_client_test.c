#define _POSIX_C_SOURCE 200809L
#include "music_client.c"

#include <assert.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <netinet/in.h>

static int listen_fd;
static int server_port;
static char received[512];
static char received_play[512];
static char received_queue[1024];
static char received_seek[512];
static char received_ma_library[512];
static char received_ma_play[512];
static char received_ma_status[512];
static char received_ma_control[512];
static char received_ma_error[512];
static char received_ma_library_error[512];
static char received_ma_playlists[512];
static char received_ma_playlist_tracks[512];

static void test_send_to_closed_peer_does_not_raise_sigpipe(void)
{
    int sockets[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
    assert(signal(SIGPIPE, SIG_DFL) != SIG_ERR);
    close(sockets[1]);
    assert(send_all(sockets[0], "request", 7) < 0);
    close(sockets[0]);
}

static void *fake_server(void *unused)
{
    (void)unused;
    for (int turn = 0; turn < 14; ++turn) {
        int client = accept(listen_fd, NULL, NULL);
        assert(client >= 0);
        char request[1024] = {0};
        ssize_t count = recv(client, request, sizeof(request) - 1, 0);
        assert(count > 0);
        request[count] = '\0';
        if (turn == 0)
            snprintf(received, sizeof(received), "%s", request);
        if (turn == 2)
            snprintf(received_play, sizeof(received_play), "%s", request);
        if (turn == 3)
            snprintf(received_queue, sizeof(received_queue), "%s", request);
        if (turn == 5)
            snprintf(received_seek, sizeof(received_seek), "%s", request);
        if (turn == 6)
            snprintf(received_ma_library, sizeof(received_ma_library), "%s", request);
        if (turn == 7)
            snprintf(received_ma_play, sizeof(received_ma_play), "%s", request);
        if (turn == 8)
            snprintf(received_ma_status, sizeof(received_ma_status), "%s", request);
        if (turn == 9)
            snprintf(received_ma_control, sizeof(received_ma_control), "%s", request);
        if (turn == 10)
            snprintf(received_ma_error, sizeof(received_ma_error), "%s", request);
        if (turn == 11)
            snprintf(received_ma_library_error, sizeof(received_ma_library_error), "%s", request);
        if (turn == 12)
            snprintf(received_ma_playlists, sizeof(received_ma_playlists), "%s", request);
        if (turn == 13)
            snprintf(received_ma_playlist_tracks, sizeof(received_ma_playlist_tracks), "%s", request);
        if (turn == 5) {
            const struct timespec delay = {.tv_sec = 0, .tv_nsec = 500000000};
            nanosleep(&delay, NULL);
        }
        const char *body = turn == 0
            ? "{\"ok\": true, \"response\": \"晨光 · 正在播放\"}"
            : turn == 1
            ? "{\"ok\": true, \"tracks\": [{\"id\": \"0123456789abcdefabcd\", \"title\": \"晨光 }现场\", \"artist\": \"小瑞\", \"album\": \"清晨\", \"folder\": \"专辑/清晨\", \"format\": \"MP3\", \"size_bytes\": 8388608, \"duration_seconds\": 125.5}, {\"id\": \"abcdef0123456789abcd\", \"title\": \"未标注时长\", \"duration_seconds\": null}]}"
                : turn == 2
                    ? "{\"ok\":true,\"response\":\"正在播放\"}"
                    : turn == 3
                        ? "{\"ok\":true,\"response\":\"晨光，正在播放（队列 2 首）\"}"
                        : turn == 4
                            ? "{\"ok\":true,\"queue\":{\"state\":\"playing\",\"current_title\":\"晨光\",\"current_artist\":\"小瑞\",\"current_album\":\"清晨\",\"position_seconds\":65.5,\"duration_seconds\":125.5,\"index\":1,\"queue_size\":2,\"track_ids\":[\"a\",\"b\"]}}"
                            : turn == 5
                                ? "{\"ok\":true,\"response\":\"已定位到曲目位置\"}"
                                : turn == 6
                                    ? "{\"ok\":true,\"source\":\"music_assistant\",\"total\":1,\"tracks\":[{\"id\":\"qqmusic://track/1\",\"title\":\"晴天\",\"artist\":\"周杰伦\",\"album\":\"叶惠美\",\"duration_seconds\":269}]}"
                                    : turn == 7
                                        ? "{\"ok\":true,\"response\":\"正在播放晴天\"}"
                                        : turn == 8
                                            ? "{\"ok\":true,\"queue\":{\"state\":\"playing\",\"current_title\":\"晴天\",\"current_artist\":\"周杰伦\",\"current_album\":\"叶惠美\",\"position_seconds\":35,\"position_updated_at\":1796040910.45,\"duration_seconds\":269,\"index\":0,\"queue_size\":3}}"
                                            : turn == 9
                                                ? "{\"ok\":true,\"response\":\"暂停了\"}"
                                                : turn == 10
                                                    ? "{\"ok\":false,\"error\":\"MA source failed\"}"
                                                    : turn == 11
                                                        ? "{\"ok\":false,\"error\":\"访问令牌无效或已过期，请联系管理员更新设备连接配置。\"}"
                                                        : turn == 12
                                                            ? "{\"ok\":true,\"tracks\":[{\"id\":\"library://playlist/9\",\"title\":\"我喜欢\",\"artist\":\"QQ 音乐歌单\",\"source\":\"QQ 音乐\",\"format\":\"playlist\",\"duration_seconds\":0}]}"
                                                            : "{\"ok\":true,\"tracks\":[{\"id\":\"qqmusic://track/9\",\"title\":\"夜曲\",\"artist\":\"周杰伦\",\"album\":\"十一月的萧邦\",\"source\":\"QQ 音乐\",\"duration_seconds\":226}]}";
        char reply[512];
        int length = snprintf(reply, sizeof(reply),
            "HTTP/1.1 %d %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n%s",
            (turn == 10 || turn == 11) ? 503 : 200,
            (turn == 10 || turn == 11) ? "Service Unavailable" : "OK",
            strlen(body), body);
        assert(length > 0 && (size_t)length < sizeof(reply));
        assert(send(client, reply, (size_t)length, 0) == length);
        close(client);
    }
    return NULL;
}

int main(void)
{
    test_send_to_closed_peer_does_not_raise_sigpipe();
    listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    assert(listen_fd >= 0);
    struct sockaddr_in address = {.sin_family = AF_INET,
                                  .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    assert(bind(listen_fd, (struct sockaddr *)&address, sizeof(address)) == 0);
    socklen_t length = sizeof(address);
    assert(getsockname(listen_fd, (struct sockaddr *)&address, &length) == 0);
    server_port = ntohs(address.sin_port);
    assert(listen(listen_fd, 1) == 0);
    char port_text[16];
    snprintf(port_text, sizeof(port_text), "%d", server_port);
    assert(setenv("XR_MUSIC_CONTROL_PORT", port_text, 1) == 0);

    pthread_t thread;
    assert(pthread_create(&thread, NULL, fake_server, NULL) == 0);
    char response[XR_MUSIC_TEXT_CAP];
    assert(xr_music_client_request("status", 0, response, sizeof(response)) == 0);
    assert(strcmp(response, "晨光 · 正在播放") == 0);
    xr_music_track_t tracks[XR_MUSIC_LIBRARY_CAP];
    unsigned long count = 0;
    assert(xr_music_client_library(tracks, XR_MUSIC_LIBRARY_CAP, &count) == 0);
    assert(count == 2 && strcmp(tracks[0].title, "晨光 }现场") == 0);
    assert(strcmp(tracks[0].id, "0123456789abcdefabcd") == 0);
    assert(strcmp(tracks[0].artist, "小瑞") == 0 && tracks[0].duration_seconds == 125);
    assert(strcmp(tracks[0].album, "清晨") == 0);
    assert(strcmp(tracks[0].folder, "专辑/清晨") == 0);
    assert(strcmp(tracks[0].format, "MP3") == 0);
    assert(tracks[0].size_bytes == 8388608ULL);
    assert(strcmp(tracks[1].title, "未标注时长") == 0 && tracks[1].duration_seconds == 0);
    assert(xr_music_client_play("A \"B\"", response, sizeof(response)) == 0);
    xr_music_track_t queue[2] = {0};
    snprintf(queue[0].id, sizeof(queue[0].id), "%s", "0123456789abcdefabcd");
    snprintf(queue[1].id, sizeof(queue[1].id), "%s", "abcdef0123456789abcd");
    assert(xr_music_client_play_queue(queue, 2, 1, response, sizeof(response)) == 0);
    assert(strcmp(response, "晨光，正在播放（队列 2 首）") == 0);
    xr_music_status_t status;
    assert(xr_music_client_status(&status) == 0);
    assert(strcmp(status.state, "playing") == 0);
    assert(strcmp(status.title, "晨光") == 0);
    assert(strcmp(status.artist, "小瑞") == 0);
    assert(strcmp(status.album, "清晨") == 0);
    assert(status.has_position && status.position_seconds == 65.5);
    assert(status.has_duration && status.duration_seconds == 125.5);
    assert(status.queue_index == 1 && status.queue_size == 2);
    assert(xr_music_client_request("seek", 83, response, sizeof(response)) == 0);
    assert(strcmp(response, "已定位到曲目位置") == 0);
    char library_error[XR_MUSIC_TEXT_CAP];
    assert(xr_music_client_ma_library(tracks, XR_MUSIC_LIBRARY_CAP, &count,
                                      library_error, sizeof(library_error)) == 0);
    assert(count == 1 && strcmp(tracks[0].title, "晴天") == 0);
    assert(strcmp(tracks[0].id, "qqmusic://track/1") == 0);
    assert(xr_music_client_ma_play(tracks[0].id, response, sizeof(response)) == 0);
    assert(strcmp(response, "正在播放晴天") == 0);
    assert(xr_music_client_ma_status(&status) == 0);
    assert(strcmp(status.title, "晴天") == 0 && status.has_position);
    assert(status.has_position_updated_at && status.position_updated_at == 1796040910.45);
    assert(xr_music_client_ma_request("pause", 0, response, sizeof(response)) == 0);
    assert(xr_music_client_ma_request("next", 0, response, sizeof(response)) < 0);
    assert(strcmp(response, "MA source failed") == 0);
    assert(xr_music_client_ma_library(tracks, XR_MUSIC_LIBRARY_CAP, &count,
                                      library_error, sizeof(library_error)) < 0);
    assert(strcmp(library_error,
                  "访问令牌无效或已过期，请联系管理员更新设备连接配置。") == 0);
    assert(xr_music_client_ma_playlists(tracks, XR_MUSIC_LIBRARY_CAP, &count,
                                        library_error, sizeof(library_error)) == 0);
    assert(count == 1 && strcmp(tracks[0].id, "library://playlist/9") == 0);
    assert(strcmp(tracks[0].title, "我喜欢") == 0);
    assert(xr_music_client_ma_playlist_tracks("library://playlist/9",
                                              tracks, XR_MUSIC_LIBRARY_CAP, &count,
                                              library_error, sizeof(library_error)) == 0);
    assert(count == 1 && strcmp(tracks[0].title, "夜曲") == 0);
    assert(pthread_join(thread, NULL) == 0);
    assert(strstr(received, "POST /api/voice HTTP/1.1") != NULL);
    assert(strstr(received, "{\"action\":\"status\"}") != NULL);
    assert(strstr(received_play, "POST /api/voice HTTP/1.1") != NULL);
    assert(strstr(received_play, "A \\\"B\\\"") != NULL);
    assert(strstr(received_queue, "POST /api/voice HTTP/1.1") != NULL);
    assert(strstr(received_queue,
                  "\"action\":\"play_queue\",\"track_ids\":[\"0123456789abcdefabcd\",\"abcdef0123456789abcd\"],\"index\":1") != NULL);
    assert(strstr(received_seek, "POST /api/voice HTTP/1.1") != NULL);
    assert(strstr(received_seek, "\"action\":\"seek\",\"position_seconds\":83") != NULL);
    assert(strstr(received_ma_library,
                  "GET /api/ma/library?page=0&page_size=24 HTTP/1.1") != NULL);
    assert(strstr(received_ma_play, "POST /api/ma/play HTTP/1.1") != NULL);
    assert(strstr(received_ma_play, "\"uri\":\"qqmusic://track/1\"") != NULL);
    assert(strstr(received_ma_status, "GET /api/ma/status HTTP/1.1") != NULL);
    assert(strstr(received_ma_control, "POST /api/ma/control HTTP/1.1") != NULL);
    assert(strstr(received_ma_error, "POST /api/ma/control HTTP/1.1") != NULL);
    assert(strstr(received_ma_library_error,
                  "GET /api/ma/library?page=0&page_size=24 HTTP/1.1") != NULL);
    assert(strstr(received_ma_playlists,
                  "GET /api/ma/playlists?page=0&page_size=24 HTTP/1.1") != NULL);
    assert(strstr(received_ma_playlist_tracks,
                  "GET /api/ma/playlist/tracks?page=0&page_size=24&uri=library%3A%2F%2Fplaylist%2F9 HTTP/1.1") != NULL);
    assert(xr_music_client_request("arbitrary", 0, response, sizeof(response)) < 0);
    close(listen_fd);
    puts("music client protocol tests passed");
    return 0;
}
