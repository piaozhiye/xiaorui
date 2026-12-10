#define _POSIX_C_SOURCE 200809L
#include "music_client.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <arpa/inet.h>

static int send_all(int fd, const char *data, size_t length)
{
    size_t sent = 0;
    while (sent < length) {
        ssize_t count = send(fd, data + sent, length - sent, MSG_NOSIGNAL);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            return -1;
        sent += (size_t)count;
    }
    return 0;
}

static int copy_json_string(const char *json, const char *key, char *out,
                            size_t capacity)
{
    char needle[48];
    if (snprintf(needle, sizeof(needle), "\"%s\":", key) >= (int)sizeof(needle))
        return -1;
    const char *cursor = strstr(json, needle);
    if (!cursor)
        return -1;
    cursor += strlen(needle);
    while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n')
        cursor++;
    if (*cursor++ != '"')
        return -1;
    size_t used = 0;
    while (*cursor && *cursor != '"') {
        unsigned char ch = (unsigned char)*cursor++;
        if (ch == '\\') {
            ch = (unsigned char)*cursor++;
            if (!ch)
                return -1;
            switch (ch) {
            case 'n': ch = '\n'; break;
            case 'r': ch = '\r'; break;
            case 't': ch = '\t'; break;
            case 'b': ch = '\b'; break;
            case 'f': ch = '\f'; break;
            case '"': case '\\': case '/': break;
            default: return -1;
            }
        }
        if (used + 1 >= capacity)
            return -1;
        out[used++] = (char)ch;
    }
    if (*cursor != '"')
        return -1;
    out[used] = '\0';
    return 0;
}

static int response_from_http(const char *raw, char *response, size_t capacity)
{
    if (!raw || !response || capacity == 0) return -1;
    response[0] = '\0';
    const char *body = strstr(raw, "\r\n\r\n");
    if (!body) return -1;
    body += 4;
    if (!strstr(raw, " 200 ") ||
        (!strstr(body, "\"ok\": true") && !strstr(body, "\"ok\":true"))) {
        (void)copy_json_string(body, "error", response, capacity);
        return -1;
    }
    return copy_json_string(body, "response", response, capacity);
}

int xr_music_client_request(const char *action, int value, char *response,
                            unsigned long response_capacity)
{
    static const char *const allowed[] = {
        "status", "pause", "resume", "next", "previous", "volume_set", "seek"
    };
    if (!action || !response || response_capacity == 0)
        return -1;
    response[0] = '\0';
    int valid = 0;
    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); ++i)
        if (strcmp(action, allowed[i]) == 0)
            valid = 1;
    if (!valid || (strcmp(action, "volume_set") == 0 && (value < 0 || value > 100)))
        return -1;

    const char *port_text = getenv("XR_MUSIC_CONTROL_PORT");
    long port = port_text && *port_text ? strtol(port_text, NULL, 10) : 8766;
    if (port < 1 || port > 65535)
        return -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    /* Seeking stops the current Snapcast stream, creates a new FIFO stream,
     * and reassigns the player group. That transaction routinely takes longer
     * than the short timeout used by simple controls such as pause/volume. */
    struct timeval timeout = strcmp(action, "seek") == 0
        ? (struct timeval){.tv_sec = 5, .tv_usec = 0}
        : (struct timeval){.tv_sec = 0, .tv_usec = 350000};
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_port = htons((uint16_t)port),
        .sin_addr.s_addr = htonl(INADDR_LOOPBACK),
    };
    if (connect(fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        close(fd);
        return -1;
    }

    char body[128];
    int body_length = strcmp(action, "volume_set") == 0
        ? snprintf(body, sizeof(body), "{\"action\":\"%s\",\"volume\":%d}", action, value)
        : strcmp(action, "seek") == 0
            ? snprintf(body, sizeof(body), "{\"action\":\"%s\",\"position_seconds\":%d}", action, value)
        : snprintf(body, sizeof(body), "{\"action\":\"%s\"}", action);
    if (body_length < 0 || (size_t)body_length >= sizeof(body)) {
        close(fd);
        return -1;
    }
    char request[512];
    int request_length = snprintf(request, sizeof(request),
        "POST /api/voice HTTP/1.1\r\nHost: 127.0.0.1:%ld\r\n"
        "Content-Type: application/json\r\nConnection: close\r\n"
        "Content-Length: %d\r\n\r\n%s", port, body_length, body);
    if (request_length < 0 || (size_t)request_length >= sizeof(request) ||
        send_all(fd, request, (size_t)request_length) < 0) {
        close(fd);
        return -1;
    }

    char raw[2048];
    size_t length = 0;
    while (length + 1 < sizeof(raw)) {
        ssize_t count = recv(fd, raw + length, sizeof(raw) - length - 1, 0);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            break;
        length += (size_t)count;
    }
    close(fd);
    raw[length] = '\0';
    return response_from_http(raw, response, (size_t)response_capacity);
}

static int simple_http(const char *method, const char *path, const char *body,
                       char *raw, size_t capacity)
{
    const char *port_text = getenv("XR_MUSIC_CONTROL_PORT");
    long port = port_text && *port_text ? strtol(port_text, NULL, 10) : 8766;
    if (port < 1 || port > 65535 || capacity < 2) return -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct timeval timeout = {.tv_sec = 0, .tv_usec = 500000};
    if (strstr(path, "/api/wifi/connect") != NULL ||
        strstr(path, "/api/ma/sources/login") != NULL)
        timeout = (struct timeval){.tv_sec = 22, .tv_usec = 0};
    else if (strstr(path, "/api/wifi/scan") != NULL)
        timeout = (struct timeval){.tv_sec = 8, .tv_usec = 0};
    else if (strstr(path, "/api/wifi/status") != NULL)
        timeout = (struct timeval){.tv_sec = 2, .tv_usec = 0};
    else if (strstr(path, "/api/ma/play") != NULL ||
             strstr(path, "/api/ma/playlist") != NULL ||
             strstr(path, "/api/ma/control") != NULL)
        timeout = (struct timeval){.tv_sec = 5, .tv_usec = 0};
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    struct sockaddr_in address = {.sin_family = AF_INET,
        .sin_port = htons((uint16_t)port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (connect(fd, (struct sockaddr *)&address, sizeof(address)) < 0) { close(fd); return -1; }
    char request[2048];
    int request_len = body
        ? snprintf(request, sizeof(request), "%s %s HTTP/1.1\r\nHost: 127.0.0.1:%ld\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: %zu\r\n\r\n%s", method, path, port, strlen(body), body)
        : snprintf(request, sizeof(request), "%s %s HTTP/1.1\r\nHost: 127.0.0.1:%ld\r\nConnection: close\r\n\r\n", method, path, port);
    if (request_len < 0 || (size_t)request_len >= sizeof(request) ||
        send_all(fd, request, (size_t)request_len) < 0) { close(fd); return -1; }
    size_t used = 0;
    while (used + 1 < capacity) {
        ssize_t n = recv(fd, raw + used, capacity - used - 1, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        used += (size_t)n;
    }
    close(fd); raw[used] = '\0';
    /* Keep an HTTP error body so response_from_http can surface the
     * Music Assistant's actionable reason to the UI. */
    return strstr(raw, "\r\n\r\n") ? 0 : -1;
}

static int copy_json_number(const char *json, const char *key, double *value)
{
    char needle[48];
    if (snprintf(needle, sizeof(needle), "\"%s\":", key) >= (int)sizeof(needle))
        return -1;
    const char *cursor = strstr(json, needle);
    if (!cursor) return 1;
    cursor += strlen(needle);
    while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n')
        cursor++;
    if (strncmp(cursor, "null", 4) == 0) return 1;
    char *end = NULL;
    double parsed = strtod(cursor, &end);
    if (end == cursor || parsed < 0.0) return -1;
    *value = parsed;
    return 0;
}

static const char *json_object_end(const char *object)
{
    if (!object || *object != '{')
        return NULL;
    unsigned int depth = 0;
    int in_string = 0;
    int escaped = 0;
    for (const char *cursor = object; *cursor; ++cursor) {
        if (in_string) {
            if (escaped) {
                escaped = 0;
            } else if (*cursor == '\\') {
                escaped = 1;
            } else if (*cursor == '"') {
                in_string = 0;
            }
            continue;
        }
        if (*cursor == '"') {
            in_string = 1;
        } else if (*cursor == '{') {
            depth++;
        } else if (*cursor == '}' && --depth == 0) {
            return cursor;
        }
    }
    return NULL;
}

static int music_status_from_path(const char *path, xr_music_status_t *status)
{
    if (!status) return -1;
    memset(status, 0, sizeof(*status));
    char raw[8192];
    if (simple_http("GET", path, NULL, raw, sizeof(raw)) < 0)
        return -1;
    const char *json = strstr(raw, "\r\n\r\n");
    json = json ? strstr(json + 4, "\"queue\"") : NULL;
    if (!json) return -1;
    if (copy_json_string(json, "state", status->state, sizeof(status->state)) < 0)
        return -1;
    (void)copy_json_string(json, "current_title", status->title, sizeof(status->title));
    (void)copy_json_string(json, "current_artist", status->artist, sizeof(status->artist));
    (void)copy_json_string(json, "current_album", status->album, sizeof(status->album));
    (void)copy_json_string(json, "source", status->source, sizeof(status->source));
    (void)copy_json_string(json, "error", status->error, sizeof(status->error));
    double number = 0.0;
    int parsed = copy_json_number(json, "position_seconds", &number);
    if (parsed < 0) return -1;
    if (parsed == 0) { status->position_seconds = number; status->has_position = 1; }
    parsed = copy_json_number(json, "position_updated_at", &number);
    if (parsed < 0) return -1;
    if (parsed == 0) {
        status->position_updated_at = number;
        status->has_position_updated_at = 1;
    }
    parsed = copy_json_number(json, "duration_seconds", &number);
    if (parsed < 0) return -1;
    if (parsed == 0) { status->duration_seconds = number; status->has_duration = 1; }
    parsed = copy_json_number(json, "index", &number);
    if (parsed < 0) return -1;
    if (parsed == 0) status->queue_index = (int)number;
    parsed = copy_json_number(json, "queue_size", &number);
    if (parsed < 0 || parsed == 1) return -1;
    status->queue_size = (int)number;
    status->shuffle_enabled = (strstr(json, "\"shuffle_enabled\": true") != NULL ||
                               strstr(json, "\"shuffle_enabled\":true") != NULL) ? 1 : 0;
    (void)copy_json_string(json, "repeat_mode", status->repeat_mode,
                           sizeof(status->repeat_mode));
    parsed = copy_json_number(json, "volume", &number);
    if (parsed == 0 && number >= 0.0 && number <= 100.0) {
        status->volume = (int)(number + 0.5);
        status->has_volume = 1;
    }
    return 0;
}

int xr_music_client_status(xr_music_status_t *status)
{
    return music_status_from_path("/api/music/status", status);
}

int xr_music_client_ma_status(xr_music_status_t *status)
{
    return music_status_from_path("/api/ma/status", status);
}

static int music_library_from_path_ex(const char *path, xr_music_track_t *tracks,
                                      unsigned long capacity, unsigned long *count,
                                      int *has_more, char *error, size_t error_capacity)
{
    if (!tracks || !capacity || !count) return -1;
    if (has_more) *has_more = 0;
    if (error && error_capacity)
        error[0] = '\0';
    char raw[32768];
    if (simple_http("GET", path, NULL, raw, sizeof(raw)) < 0) return -1;
    const char *json = strstr(raw, "\r\n\r\n");
    const char *body = json ? json + 4 : NULL;
    if (body && (strstr(body, "\"ok\":false") || strstr(body, "\"ok\": false"))) {
        if (error && error_capacity)
            (void)copy_json_string(body, "error", error, error_capacity);
        return -1;
    }
    if (has_more && body &&
        (strstr(body, "\"has_more\": true") || strstr(body, "\"has_more\":true")))
        *has_more = 1;
    json = body ? strstr(body, "\"tracks\"") : NULL;
    if (!json) return -1;
    json += strlen("\"tracks\"");
    while (*json == ' ' || *json == '\t' || *json == '\r' || *json == '\n') json++;
    if (*json++ != ':') return -1;
    while (*json == ' ' || *json == '\t' || *json == '\r' || *json == '\n') json++;
    if (*json++ != '[') return -1;
    *count = 0;
    while (*json) {
        while (*json == ' ' || *json == '\t' || *json == '\r' || *json == '\n' || *json == ',') json++;
        if (*json == ']') break;
        const char *object = strchr(json, '{');
        if (object != json) return -1;
        const char *end = json_object_end(object);
        if (!end) return -1;
        if (*count == capacity) break;
        size_t size = (size_t)(end - object + 1);
        char item[3072];
        if (size >= sizeof(item)) return -1;
        memcpy(item, object, size); item[size] = '\0';
        xr_music_track_t *track = &tracks[(*count)++];
        memset(track, 0, sizeof(*track));
        if (copy_json_string(item, "id", track->id, sizeof(track->id)) < 0 ||
            copy_json_string(item, "title", track->title, sizeof(track->title)) < 0)
            return -1;
        (void)copy_json_string(item, "artist", track->artist, sizeof(track->artist));
        (void)copy_json_string(item, "album", track->album, sizeof(track->album));
        (void)copy_json_string(item, "folder", track->folder, sizeof(track->folder));
        (void)copy_json_string(item, "format", track->format,
                               sizeof(track->format));
        (void)copy_json_string(item, "source", track->source,
                               sizeof(track->source));
        (void)copy_json_string(item, "thumb_path", track->thumb_path,
                               sizeof(track->thumb_path));
        const char *size_field = strstr(item, "\"size_bytes\":");
        if (size_field) {
            const char *value = size_field + strlen("\"size_bytes\":");
            while (*value == ' ' || *value == '\t' || *value == '\r' || *value == '\n') value++;
            char *end = NULL;
            unsigned long long bytes = strtoull(value, &end, 10);
            if (end != value && bytes > 0)
                track->size_bytes = bytes;
        }
        const char *duration = strstr(item, "\"duration_seconds\":");
        if (duration) {
            const char *value = duration + strlen("\"duration_seconds\":");
            while (*value == ' ' || *value == '\t' || *value == '\r' || *value == '\n') value++;
            char *end = NULL;
            double seconds = strtod(value, &end);
            if (end != value && seconds > 0.0 && seconds < 7.0 * 24.0 * 60.0 * 60.0)
                track->duration_seconds = (int)seconds;
        }
        json = end + 1;
    }
    return 0;
}

int xr_music_client_library(xr_music_track_t *tracks, unsigned long capacity,
                            unsigned long *count)
{
    return music_library_from_path_ex("/api/library", tracks, capacity, count,
                                      NULL, NULL, 0);
}

int xr_music_client_ma_library_page(int page, xr_music_track_t *tracks,
                                    unsigned long capacity, unsigned long *count,
                                    int *has_more, char *error,
                                    unsigned long error_capacity)
{
    if (page < 0) page = 0;
    char path[96];
    snprintf(path, sizeof(path), "/api/ma/library?page=%d&page_size=24", page);
    return music_library_from_path_ex(path, tracks, capacity, count, has_more,
                                      error, (size_t)error_capacity);
}

int xr_music_client_ma_library(xr_music_track_t *tracks, unsigned long capacity,
                               unsigned long *count, char *error,
                               unsigned long error_capacity)
{
    return xr_music_client_ma_library_page(0, tracks, capacity, count, NULL,
                                           error, error_capacity);
}

int xr_music_client_ma_playlists_page(int page, xr_music_track_t *playlists,
                                      unsigned long capacity, unsigned long *count,
                                      int *has_more, char *error,
                                      unsigned long error_capacity)
{
    if (page < 0) page = 0;
    char path[96];
    snprintf(path, sizeof(path), "/api/ma/playlists?page=%d&page_size=24", page);
    return music_library_from_path_ex(path, playlists, capacity, count, has_more,
                                      error, (size_t)error_capacity);
}

int xr_music_client_ma_playlists(xr_music_track_t *playlists, unsigned long capacity,
                                 unsigned long *count, char *error,
                                 unsigned long error_capacity)
{
    return xr_music_client_ma_playlists_page(0, playlists, capacity, count, NULL,
                                             error, error_capacity);
}

int xr_music_client_ma_playlist_tracks_page(const char *playlist_uri, int page,
                                            xr_music_track_t *tracks,
                                            unsigned long capacity,
                                            unsigned long *count, int *has_more,
                                            char *error,
                                            unsigned long error_capacity)
{
    if (!playlist_uri || !*playlist_uri || strlen(playlist_uri) > 512)
        return -1;
    if (page < 0) page = 0;
    static const char hex[] = "0123456789ABCDEF";
    char path[1600];
    size_t used = (size_t)snprintf(path, sizeof(path),
                                   "/api/ma/playlist/tracks?page=%d&page_size=24&uri=",
                                   page);
    for (const unsigned char *p = (const unsigned char *)playlist_uri; *p; ++p) {
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
            (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' || *p == '.' || *p == '~') {
            if (used + 1 >= sizeof(path)) return -1;
            path[used++] = (char)*p;
        } else {
            if (used + 3 >= sizeof(path)) return -1;
            path[used++] = '%';
            path[used++] = hex[(*p >> 4) & 0xF];
            path[used++] = hex[*p & 0xF];
        }
    }
    path[used] = '\0';
    return music_library_from_path_ex(path, tracks, capacity, count, has_more,
                                      error, (size_t)error_capacity);
}

int xr_music_client_ma_playlist_tracks(const char *playlist_uri,
                                       xr_music_track_t *tracks,
                                       unsigned long capacity,
                                       unsigned long *count, char *error,
                                       unsigned long error_capacity)
{
    return xr_music_client_ma_playlist_tracks_page(playlist_uri, 0, tracks,
                                                   capacity, count, NULL,
                                                   error, error_capacity);
}

static int music_source_request(const char *path, const char *action, int value,
                                char *response, unsigned long response_capacity)
{
    static const char *const allowed[] = {
        "status", "pause", "resume", "stop", "next", "previous",
        "volume_set", "volume_up", "volume_down",
        "seek", "shuffle_toggle", "repeat_cycle"
    };
    if (!path || !action || !response || response_capacity == 0) return -1;
    int valid = 0;
    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); ++i)
        if (strcmp(action, allowed[i]) == 0) valid = 1;
    if (!valid || (strcmp(action, "volume_set") == 0 && (value < 0 || value > 100)) ||
        (strcmp(action, "seek") == 0 && value < 0))
        return -1;
    char body[128];
    int body_length = strcmp(action, "volume_set") == 0
        ? snprintf(body, sizeof(body), "{\"action\":\"%s\",\"volume\":%d}", action, value)
        : strcmp(action, "seek") == 0
            ? snprintf(body, sizeof(body), "{\"action\":\"%s\",\"position_seconds\":%d}", action, value)
            : snprintf(body, sizeof(body), "{\"action\":\"%s\"}", action);
    if (body_length < 0 || (size_t)body_length >= sizeof(body)) return -1;
    char raw[2048];
    if (simple_http("POST", path, body, raw, sizeof(raw)) < 0) return -1;
    return response_from_http(raw, response, response_capacity);
}

int xr_music_client_ma_request(const char *action, int value, char *response,
                               unsigned long response_capacity)
{
    return music_source_request("/api/ma/control", action, value,
                                response, response_capacity);
}

int xr_music_client_ma_play(const char *uri, char *response,
                            unsigned long response_capacity)
{
    if (!uri || !*uri || strlen(uri) > 512 || !response || response_capacity < 2)
        return -1;
    char body[1200];
    size_t used = (size_t)snprintf(body, sizeof(body), "{\"uri\":\"");
    for (const unsigned char *cursor = (const unsigned char *)uri; *cursor; ++cursor) {
        if (*cursor == '"' || *cursor == '\\') {
            if (used + 2 >= sizeof(body)) return -1;
            body[used++] = '\\';
            body[used++] = (char)*cursor;
        } else if (*cursor < 0x20) {
            return -1;
        } else {
            if (used + 1 >= sizeof(body)) return -1;
            body[used++] = (char)*cursor;
        }
    }
    if (used + 3 > sizeof(body)) return -1;
    body[used++] = '"';
    body[used++] = '}';
    body[used] = '\0';
    char raw[2048];
    if (simple_http("POST", "/api/ma/play", body, raw, sizeof(raw)) < 0)
        return -1;
    return response_from_http(raw, response, response_capacity);
}

int xr_music_client_play(const char *title, char *response,
                         unsigned long response_capacity)
{
    if (!title || !*title || strlen(title) > 120 || !response || response_capacity < 2)
        return -1;
    char body[512];
    size_t used = (size_t)snprintf(body, sizeof(body), "{\"action\":\"play\",\"query\":\"");
    for (const unsigned char *p = (const unsigned char *)title; *p; ++p) {
        if (*p == '"' || *p == '\\') {
            if (used + 2 >= sizeof(body)) return -1;
            body[used++] = '\\'; body[used++] = (char)*p;
        } else if (*p < 0x20) return -1;
        else { if (used + 1 >= sizeof(body)) return -1; body[used++] = (char)*p; }
    }
    if (used + 3 > sizeof(body)) return -1;
    body[used++] = '"'; body[used++] = '}'; body[used] = '\0';
    char raw[2048];
    if (simple_http("POST", "/api/voice", body, raw, sizeof(raw)) < 0) return -1;
    const char *reply = strstr(raw, "\r\n\r\n") + 4;
    if (!strstr(reply, "\"ok\": true") && !strstr(reply, "\"ok\":true")) return -1;
    return copy_json_string(reply, "response", response, (size_t)response_capacity);
}

int xr_music_client_play_queue(const xr_music_track_t *tracks,
                               unsigned long count, unsigned long index,
                               char *response, unsigned long response_capacity)
{
    if (!tracks || count == 0 || count > XR_MUSIC_QUEUE_CAP || index >= count ||
        !response || response_capacity < 2)
        return -1;
    char body[1024];
    size_t used = (size_t)snprintf(body, sizeof(body),
                                   "{\"action\":\"play_queue\",\"track_ids\":[");
    for (unsigned long item = 0; item < count; ++item) {
        if (strlen(tracks[item].id) != 20) return -1;
        for (size_t digit = 0; digit < 20; ++digit)
            if (!((tracks[item].id[digit] >= '0' && tracks[item].id[digit] <= '9') ||
                  (tracks[item].id[digit] >= 'a' && tracks[item].id[digit] <= 'f')))
                return -1;
        int written = snprintf(body + used, sizeof(body) - used,
                               "%s\"%s\"", item ? "," : "", tracks[item].id);
        if (written < 0 || (size_t)written >= sizeof(body) - used) return -1;
        used += (size_t)written;
    }
    int written = snprintf(body + used, sizeof(body) - used,
                           "],\"index\":%lu}", index);
    if (written < 0 || (size_t)written >= sizeof(body) - used) return -1;
    char raw[2048] = {0};
    (void)simple_http("POST", "/api/voice", body, raw, sizeof(raw));
    return response_from_http(raw, response, (size_t)response_capacity);
}

static int copy_json_signed_int(const char *json, const char *key, int *out)
{
    char needle[48];
    if (snprintf(needle, sizeof(needle), "\"%s\":", key) >= (int)sizeof(needle))
        return -1;
    const char *cursor = strstr(json, needle);
    if (!cursor) return -1;
    cursor += strlen(needle);
    while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n')
        cursor++;
    char *end = NULL;
    long v = strtol(cursor, &end, 10);
    if (end == cursor) return -1;
    *out = (int)v;
    return 0;
}

static int json_bool_true(const char *json, const char *key)
{
    char pat1[64], pat2[64];
    snprintf(pat1, sizeof(pat1), "\"%s\": true", key);
    snprintf(pat2, sizeof(pat2), "\"%s\":true", key);
    return (strstr(json, pat1) != NULL || strstr(json, pat2) != NULL) ? 1 : 0;
}

int xr_wifi_client_status(xr_wifi_status_t *status)
{
    if (!status) return -1;
    memset(status, 0, sizeof(*status));
    status->rssi = -100;
    char raw[4096];
    if (simple_http("GET", "/api/wifi/status", NULL, raw, sizeof(raw)) < 0)
        return -1;
    const char *body = strstr(raw, "\r\n\r\n");
    if (!body) return -1;
    body += 4;
    if (!json_bool_true(body, "ok")) return -1;
    status->available = json_bool_true(body, "available");
    status->connected = json_bool_true(body, "connected");
    (void)copy_json_string(body, "state", status->state, sizeof(status->state));
    (void)copy_json_string(body, "ssid", status->ssid, sizeof(status->ssid));
    (void)copy_json_string(body, "ip", status->ip, sizeof(status->ip));
    (void)copy_json_signed_int(body, "rssi", &status->rssi);
    return 0;
}

int xr_wifi_client_scan(xr_wifi_network_t *networks, unsigned long capacity,
                        unsigned long *count, char *error,
                        unsigned long error_capacity)
{
    if (!networks || !capacity || !count) return -1;
    *count = 0;
    if (error && error_capacity) error[0] = '\0';
    char raw[16384];
    if (simple_http("GET", "/api/wifi/scan", NULL, raw, sizeof(raw)) < 0)
        return -1;
    const char *body = strstr(raw, "\r\n\r\n");
    if (!body) return -1;
    body += 4;
    if (!json_bool_true(body, "ok")) {
        if (error && error_capacity)
            (void)copy_json_string(body, "error", error, (size_t)error_capacity);
        return -1;
    }
    const char *json = strstr(body, "\"networks\"");
    if (!json) return -1;
    json += strlen("\"networks\"");
    while (*json == ' ' || *json == '\t' || *json == '\r' || *json == '\n') json++;
    if (*json++ != ':') return -1;
    while (*json == ' ' || *json == '\t' || *json == '\r' || *json == '\n') json++;
    if (*json++ != '[') return -1;
    while (*json) {
        while (*json == ' ' || *json == '\t' || *json == '\r' || *json == '\n' || *json == ',') json++;
        if (*json == ']') break;
        const char *object = strchr(json, '{');
        if (object != json) return -1;
        const char *end = json_object_end(object);
        if (!end) return -1;
        if (*count == capacity) break;
        size_t size = (size_t)(end - object + 1);
        char item[512];
        if (size >= sizeof(item)) return -1;
        memcpy(item, object, size);
        item[size] = '\0';
        xr_wifi_network_t *net = &networks[(*count)++];
        memset(net, 0, sizeof(*net));
        net->rssi = -99;
        if (copy_json_string(item, "ssid", net->ssid, sizeof(net->ssid)) < 0)
            return -1;
        (void)copy_json_signed_int(item, "rssi", &net->rssi);
        net->secured = json_bool_true(item, "secured");
        net->connected = json_bool_true(item, "connected");
        json = end + 1;
    }
    return 0;
}

static int append_json_escaped(char *buf, size_t cap, size_t *used, const char *src)
{
    for (const unsigned char *p = (const unsigned char *)src; *p; ++p) {
        if (*p == '"' || *p == '\\') {
            if (*used + 2 >= cap) return -1;
            buf[(*used)++] = '\\';
            buf[(*used)++] = (char)*p;
        } else if (*p < 0x20) {
            return -1;
        } else {
            if (*used + 1 >= cap) return -1;
            buf[(*used)++] = (char)*p;
        }
    }
    buf[*used] = '\0';
    return 0;
}

int xr_wifi_client_connect(const char *ssid, const char *password,
                           char *response, unsigned long response_capacity)
{
    if (!ssid || !*ssid || !response || response_capacity < 2) return -1;
    if (!password) password = "";
    char body[512];
    size_t used = (size_t)snprintf(body, sizeof(body), "{\"ssid\":\"");
    if (append_json_escaped(body, sizeof(body), &used, ssid) < 0) return -1;
    int mid = snprintf(body + used, sizeof(body) - used, "\",\"password\":\"");
    if (mid < 0 || (size_t)mid >= sizeof(body) - used) return -1;
    used += (size_t)mid;
    if (append_json_escaped(body, sizeof(body), &used, password) < 0) return -1;
    if (used + 3 > sizeof(body)) return -1;
    body[used++] = '"';
    body[used++] = '}';
    body[used] = '\0';
    char raw[2048] = {0};
    if (simple_http("POST", "/api/wifi/connect", body, raw, sizeof(raw)) < 0)
        return -1;
    return response_from_http(raw, response, (size_t)response_capacity);
}

int xr_music_client_ma_source_login_start(const char *domain, const char *method,
                                          char *flow_id, unsigned long flow_cap,
                                          char *qr_bmp, unsigned long qr_cap,
                                          char *error, unsigned long error_cap)
{
    if (flow_id && flow_cap) flow_id[0] = '\0';
    if (qr_bmp && qr_cap) qr_bmp[0] = '\0';
    if (error && error_cap) error[0] = '\0';
    if (!domain || !*domain) return -1;
    char body[256];
    int len = snprintf(body, sizeof(body),
                       "{\"domain\":\"%s\",\"method\":\"%s\"}",
                       domain, (method && *method) ? method : "wx");
    if (len <= 0 || (size_t)len >= sizeof(body)) return -1;
    char raw[4096] = {0};
    if (simple_http("POST", "/api/ma/sources/login", body, raw, sizeof(raw)) < 0) {
        if (error && error_cap)
            snprintf(error, (size_t)error_cap, "无法连接音乐服务");
        return -1;
    }
    const char *json = strstr(raw, "\r\n\r\n");
    json = json ? json + 4 : raw;
    if (strstr(json, "\"ok\":false") || strstr(json, "\"ok\": false")) {
        if (error && error_cap)
            (void)copy_json_string(json, "error", error, (size_t)error_cap);
        return -1;
    }
    if (flow_id && flow_cap)
        (void)copy_json_string(json, "flow_id", flow_id, (size_t)flow_cap);
    if (qr_bmp && qr_cap)
        (void)copy_json_string(json, "qr_bmp", qr_bmp, (size_t)qr_cap);
    return 0;
}

int xr_music_client_ma_source_login_poll(const char *flow_id,
                                         char *step_type, unsigned long type_cap,
                                         char *qr_bmp, unsigned long qr_cap,
                                         char *reason, unsigned long reason_cap)
{
    if (step_type && type_cap) step_type[0] = '\0';
    if (qr_bmp && qr_cap) qr_bmp[0] = '\0';
    if (reason && reason_cap) reason[0] = '\0';
    if (!flow_id || !*flow_id) return -1;
    char path[256];
    int len = snprintf(path, sizeof(path), "/api/ma/sources/login?flow_id=%s", flow_id);
    if (len <= 0 || (size_t)len >= sizeof(path)) return -1;
    char raw[4096] = {0};
    if (simple_http("GET", path, NULL, raw, sizeof(raw)) < 0) return -1;
    const char *json = strstr(raw, "\r\n\r\n");
    json = json ? json + 4 : raw;
    if (strstr(json, "\"ok\":false") || strstr(json, "\"ok\": false")) return -1;
    if (step_type && type_cap)
        (void)copy_json_string(json, "type", step_type, (size_t)type_cap);
    if (qr_bmp && qr_cap)
        (void)copy_json_string(json, "qr_bmp", qr_bmp, (size_t)qr_cap);
    if (reason && reason_cap)
        (void)copy_json_string(json, "reason", reason, (size_t)reason_cap);
    return 0;
}
