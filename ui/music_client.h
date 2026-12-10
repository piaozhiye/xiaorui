#ifndef XR_MUSIC_CLIENT_H
#define XR_MUSIC_CLIENT_H

#define XR_MUSIC_TEXT_CAP 256
#define XR_MUSIC_LIBRARY_CAP 24
#define XR_MUSIC_QUEUE_CAP 20

typedef struct {
    char id[512];
    char title[XR_MUSIC_TEXT_CAP];
    char artist[XR_MUSIC_TEXT_CAP];
    char album[XR_MUSIC_TEXT_CAP];
    char folder[XR_MUSIC_TEXT_CAP];
    char format[16];
    char source[64];
    char thumb_path[128];
    int duration_seconds;
    unsigned long long size_bytes;
} xr_music_track_t;

typedef struct {
    char state[16];
    char title[XR_MUSIC_TEXT_CAP];
    char artist[XR_MUSIC_TEXT_CAP];
    char album[XR_MUSIC_TEXT_CAP];
    char source[96];
    char error[XR_MUSIC_TEXT_CAP];
    double position_seconds;
    double position_updated_at;
    double duration_seconds;
    int has_position;
    int has_position_updated_at;
    int has_duration;
    int queue_index;
    int queue_size;
    int shuffle_enabled;
    char repeat_mode[16];
    int volume;
    int has_volume;
} xr_music_status_t;

int xr_music_client_request(const char *action, int value, char *response,
                            unsigned long response_capacity);
int xr_music_client_library(xr_music_track_t *tracks, unsigned long capacity,
                            unsigned long *count);
int xr_music_client_ma_library(xr_music_track_t *tracks, unsigned long capacity,
                               unsigned long *count, char *error,
                               unsigned long error_capacity);
int xr_music_client_ma_library_page(int page, xr_music_track_t *tracks,
                                    unsigned long capacity, unsigned long *count,
                                    int *has_more, char *error,
                                    unsigned long error_capacity);
int xr_music_client_ma_playlists(xr_music_track_t *playlists, unsigned long capacity,
                                 unsigned long *count, char *error,
                                 unsigned long error_capacity);
int xr_music_client_ma_playlists_page(int page, xr_music_track_t *playlists,
                                      unsigned long capacity, unsigned long *count,
                                      int *has_more, char *error,
                                      unsigned long error_capacity);
int xr_music_client_ma_playlist_tracks(const char *playlist_uri,
                                       xr_music_track_t *tracks,
                                       unsigned long capacity,
                                       unsigned long *count, char *error,
                                       unsigned long error_capacity);
int xr_music_client_ma_playlist_tracks_page(const char *playlist_uri, int page,
                                            xr_music_track_t *tracks,
                                            unsigned long capacity,
                                            unsigned long *count, int *has_more,
                                            char *error,
                                            unsigned long error_capacity);
int xr_music_client_ma_play(const char *uri, char *response,
                            unsigned long response_capacity);
int xr_music_client_ma_request(const char *action, int value, char *response,
                               unsigned long response_capacity);
int xr_music_client_status(xr_music_status_t *status);
int xr_music_client_ma_status(xr_music_status_t *status);
int xr_music_client_play(const char *title, char *response,
                         unsigned long response_capacity);
int xr_music_client_play_queue(const xr_music_track_t *tracks,
                               unsigned long count, unsigned long index,
                               char *response, unsigned long response_capacity);

#define XR_WIFI_NETWORK_CAP 16

typedef struct {
    char ssid[96];
    int rssi;
    int secured;
    int connected;
} xr_wifi_network_t;

typedef struct {
    int available;
    int connected;
    int rssi;
    char state[32];
    char ssid[96];
    char ip[48];
} xr_wifi_status_t;

int xr_wifi_client_status(xr_wifi_status_t *status);
int xr_wifi_client_scan(xr_wifi_network_t *networks, unsigned long capacity,
                        unsigned long *count, char *error,
                        unsigned long error_capacity);
int xr_wifi_client_connect(const char *ssid, const char *password,
                           char *response, unsigned long response_capacity);

int xr_music_client_ma_source_login_start(const char *domain, const char *method,
                                          char *flow_id, unsigned long flow_cap,
                                          char *qr_bmp, unsigned long qr_cap,
                                          char *error, unsigned long error_cap);
int xr_music_client_ma_source_login_poll(const char *flow_id,
                                         char *step_type, unsigned long type_cap,
                                         char *qr_bmp, unsigned long qr_cap,
                                         char *reason, unsigned long reason_cap);

#endif
