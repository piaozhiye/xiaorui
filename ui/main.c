#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>

#include <lvgl/src/extra/libs/freetype/lv_freetype.h>
#include "third_party/lvgl/include/lvgl/src/extra/libs/qrcode/qrcodegen.h"

#include "ui_client.h"
#include "wayland_port.h"
#include "beat_client.h"
#include "music_client.h"

/* Hi-Fi Acoustic Obsidian & Warm Amber design tokens (frontend-design + emil-design-eng) */
#define XR_COL_BG           0x0e0d0b
#define XR_COL_SURFACE      0x171513
#define XR_COL_SURFACE_2    0x211e1a
#define XR_COL_BORDER       0x2e2a24
#define XR_COL_TEXT         0xf3efe6
#define XR_COL_TEXT_MUTED   0x9b9284
#define XR_COL_AMBER        0xe5a24c
#define XR_COL_AMBER_SOFT   0xf2c98a
#define XR_COL_LISTEN       0x6fd4a8
#define XR_COL_DANGER       0xe06c65

static lv_style_t xr_press_style;
static lv_style_transition_dsc_t xr_press_tr;
static bool xr_press_style_ready;

static void xr_init_press_style(void) {
    if (xr_press_style_ready) return;
    static const lv_style_prop_t props[] = {
        LV_STYLE_TRANSFORM_ZOOM, LV_STYLE_OPA, 0
    };
    lv_style_transition_dsc_init(&xr_press_tr, props, lv_anim_path_ease_out, 150, 0, NULL);
    lv_style_init(&xr_press_style);
    lv_style_set_transform_zoom(&xr_press_style, 248); /* ~scale(0.97) tactile press */
    lv_style_set_opa(&xr_press_style, LV_OPA_90);
    lv_style_set_transition(&xr_press_style, &xr_press_tr);
    xr_press_style_ready = true;
}

static void xr_enable_press_feedback(lv_obj_t *obj) {
    if (!obj) return;
    xr_init_press_style();
    lv_obj_set_style_transform_pivot_x(obj, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(obj, LV_PCT(50), 0);
    lv_obj_set_style_transition(obj, &xr_press_tr, 0);
    lv_obj_add_style(obj, &xr_press_style, LV_STATE_PRESSED);
}

static lv_obj_t *xr_btn_create(lv_obj_t *parent) {
    lv_obj_t *btn = lv_btn_create(parent);
    xr_enable_press_feedback(btn);
    return btn;
}

static volatile sig_atomic_t interrupted;
static volatile sig_atomic_t dump_requested;
static lv_ft_info_t body_font;
static lv_ft_info_t title_font;
static lv_ft_info_t large_font;
static lv_ft_info_t small_font;
static const lv_font_t *tag_font;
static lv_obj_t *conversation_page;
static lv_obj_t *settings_page;
static lv_obj_t *settings_pairing_card;
static lv_obj_t *settings_ma_card;
static lv_obj_t *settings_ma_qr_canvas;
static lv_obj_t *settings_ma_url_label;
static lv_obj_t *settings_sound_card;
static lv_obj_t *settings_device_card;
static lv_obj_t *settings_ma_status;
static lv_obj_t *settings_ma_admin_label;
static uint64_t settings_ma_admin_checked_ms;

/* Touchscreen Music Source QR Login Modal */
#define MA_LOGIN_QR_SIZE 280
static lv_obj_t *ma_login_overlay;
static lv_obj_t *ma_login_card;
static lv_obj_t *ma_login_title_label;
static lv_obj_t *ma_login_qr_canvas;
static lv_obj_t *ma_login_status_label;
static lv_obj_t *qq_wx_login_button;
static lv_obj_t *qq_qq_login_button;
static lv_obj_t *netease_login_button;
static lv_color32_t ma_login_qr_pixels[MA_LOGIN_QR_SIZE * MA_LOGIN_QR_SIZE];
static pthread_mutex_t ma_login_mutex = PTHREAD_MUTEX_INITIALIZER;
static bool ma_login_active;
static bool ma_login_cancel;
static bool ma_login_dirty;
static bool ma_login_has_qr;
static bool ma_login_succeeded;
static uint64_t ma_login_auto_close_ms;
static char ma_login_domain[32];
static char ma_login_method[16];
static char ma_login_qr_path[160];
static char ma_login_status_text[160];
static lv_obj_t *settings_network_status;
static lv_obj_t *settings_exit_button;
static lv_obj_t *settings_exit_hint;
static uint64_t settings_network_checked_ms;
static lv_obj_t *music_page;
static lv_obj_t *music_library_page;
static lv_obj_t *app_header;
static lv_obj_t *header_brand_label;
static lv_obj_t *header_subtitle_label;
static lv_obj_t *navigation_bar;
static lv_obj_t *navigation_captions[4];
static lv_obj_t *voice_meter_track;
static lv_obj_t *voice_meter_caption;
static lv_obj_t *voice_env_caption;
static lv_obj_t *home_wake_card;
static lv_obj_t *home_wake_hint;
static lv_obj_t *home_playing_chevron;
static lv_obj_t *settings_heading_label;
static lv_obj_t *settings_subtitle_label;
static lv_obj_t *settings_master_section;
static lv_obj_t *settings_voice_section;
static lv_obj_t *settings_master_min_label;
static lv_obj_t *settings_master_mid_label;
static lv_obj_t *settings_master_max_label;
static lv_obj_t *settings_voice_min_label;
static lv_obj_t *settings_voice_mid_label;
static lv_obj_t *settings_voice_max_label;
static lv_obj_t *settings_dev_title;
static lv_obj_t *settings_dev_net_cap;
static lv_obj_t *settings_dev_svc_cap;
static lv_obj_t *settings_dev_state_cap;
static lv_obj_t *settings_notice_label;
static lv_obj_t *music_sync_badge;
static lv_obj_t *music_output_card;
static lv_obj_t *music_vol_min_label;
static lv_obj_t *music_vol_max_label;
static lv_obj_t *music_library_heading_label;
static lv_obj_t *music_library_now_card;
static lv_obj_t *music_library_now_sub;
static lv_obj_t *music_library_open_btn;
static lv_obj_t *music_lib_prev_btn;
static lv_obj_t *music_lib_toggle_btn;
static lv_obj_t *music_lib_next_btn;
static lv_obj_t *music_library_refresh_btn;
static lv_obj_t *music_library_filter_pills[5];
static int music_library_source_filter = 0; /* 0=全部 1=歌单 2=QQ 3=网易云 4=本地 */
static int ma_playlist_view = 0;            /* 0=曲库歌曲 1=歌单列表 2=歌单内曲目 */
static char ma_active_playlist_uri[512];
static char ma_active_playlist_name[XR_MUSIC_TEXT_CAP];
static bool music_library_user_selected = false;
static lv_obj_t *music_library_list;
static lv_obj_t *music_library_hint;
static lv_obj_t *music_library_local_tab;
static lv_obj_t *music_library_ma_tab;
static bool music_library_ma;
static bool music_current_ma;
static lv_obj_t *music_empty_card;
static lv_obj_t *music_empty_title;
static lv_obj_t *music_empty_detail;
static lv_obj_t *music_now_label;
static lv_obj_t *music_home_art;
static lv_obj_t *music_art_frame;
static lv_obj_t *music_player_art;
static lv_obj_t *music_back_button;
static lv_obj_t *music_player_heading;
static lv_obj_t *music_more_button;
static lv_obj_t *music_track_rows[XR_MUSIC_LIBRARY_CAP];
static lv_obj_t *music_track_marks[XR_MUSIC_LIBRARY_CAP];
static lv_obj_t *music_track_duration_labels[XR_MUSIC_LIBRARY_CAP];
static lv_obj_t *music_track_thumb_canvases[XR_MUSIC_LIBRARY_CAP];
static bool music_track_thumb_loaded[XR_MUSIC_LIBRARY_CAP];
#define XR_TRACK_THUMB_SIZE 72
static lv_color32_t music_track_thumb_pixels[XR_MUSIC_LIBRARY_CAP][XR_TRACK_THUMB_SIZE * XR_TRACK_THUMB_SIZE];
static xr_music_track_t music_tracks[XR_MUSIC_LIBRARY_CAP];
static unsigned long music_track_count;
static lv_obj_t *music_status_label;
static lv_obj_t *music_library_status_dot;
static lv_obj_t *music_library_status_label;
static lv_obj_t *music_home_state_label;
static lv_obj_t *music_title_label;
static lv_obj_t *music_subtitle_label;
static lv_obj_t *music_play_icon;
static lv_obj_t *music_previous_icon;
static lv_obj_t *music_next_icon;
static bool music_transport_icon_playing;
#define XR_TRANSPORT_ICON_SIZE 64
static lv_color32_t music_play_icon_pixels[XR_TRANSPORT_ICON_SIZE * XR_TRANSPORT_ICON_SIZE];
static lv_color32_t music_previous_icon_pixels[XR_TRANSPORT_ICON_SIZE * XR_TRANSPORT_ICON_SIZE];
static lv_color32_t music_next_icon_pixels[XR_TRANSPORT_ICON_SIZE * XR_TRANSPORT_ICON_SIZE];
static lv_obj_t *music_elapsed_label;
static lv_obj_t *music_duration_label;
static lv_obj_t *music_progress_bar;
static bool music_seek_dragging;
static double music_seek_duration;
static pthread_mutex_t music_seek_mutex = PTHREAD_MUTEX_INITIALIZER;
static bool music_seek_pending;
static bool music_seek_uncertain;
static bool music_seek_completed;
static bool music_seek_has_status;
static int music_seek_result;
static int music_seek_origin_slider_value;
static char music_seek_response[XR_MUSIC_TEXT_CAP];
static xr_music_status_t music_seek_status;
static lv_obj_t *music_volume_label;
static lv_obj_t *music_volume_percent_label;
static lv_obj_t *music_volume_slider;
static lv_obj_t *music_previous_button;
static lv_obj_t *music_next_button;
static lv_obj_t *music_toggle_button;
static lv_obj_t *music_shuffle_button;
static lv_obj_t *music_repeat_button;
static bool music_ma_shuffle_enabled;
static char music_ma_repeat_mode[16] = "off";
static char music_last_cover_title[XR_MUSIC_TEXT_CAP];
static uint64_t music_cover_dimmed_at_ms;
static int music_library_page_num = 0;
static int music_library_has_more = 0;
static lv_obj_t *music_library_return_button;
#define XR_MUSIC_VIS_BARS 64
static lv_obj_t *music_visualizer_bars[XR_MUSIC_VIS_BARS];
static lv_point_t music_visualizer_points[XR_MUSIC_VIS_BARS][2];
static float music_visualizer_levels[XR_MUSIC_VIS_BARS];
static lv_obj_t *music_visualizer_glow;
static lv_obj_t *music_tempo_pill;
static lv_obj_t *music_tempo_label;
static lv_color32_t music_art_large[956 * 620];
static lv_color32_t music_art_small[220 * 220];
static bool music_art_loaded;
static xr_beat_client_t beat_client = {.fd = -1, .wire = NULL};
static xr_beat_frame_t last_beat_frame;
static uint64_t last_music_poll_ms;
static uint64_t last_beat_retry_ms;
static pthread_mutex_t music_ma_cache_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_t music_ma_status_thread;
static bool music_ma_status_thread_started;
static bool music_ma_status_thread_stop;
static bool music_ma_status_cache_ready;
static xr_music_status_t music_ma_cached_status;
static uint64_t music_ma_cache_updated_ms;
static uint64_t music_ma_transition_started_ms;
static int music_volume = 35;
static bool music_visible;
static bool music_library_online;
static char current_music_status[XR_MUSIC_TEXT_CAP];
static uint64_t monotonic_ms(void);
static bool music_status_is_active(const xr_music_status_t *status);
static bool music_status_should_use_ma(const xr_music_status_t *ma_status,
                                      const xr_music_status_t *local_status,
                                      bool ma_fresh, bool ma_was_selected);
static void music_status_advance_position(xr_music_status_t *status,
                                          double now_epoch_seconds);
static xr_music_status_t music_status_hold_transition(
    const xr_music_status_t *previous, const xr_music_status_t *incoming,
    uint64_t *transition_started_ms, uint64_t now_ms);
static lv_obj_t *state_label;
static lv_obj_t *state_dot;
static lv_obj_t *state_chip;
static lv_obj_t *connection_label;
static lv_obj_t *home_soundscape_card;
static lv_obj_t *home_soundscape_hint;
static lv_obj_t *home_soundscape_lines[3];
static lv_point_t home_soundscape_points[3][41];
static lv_obj_t *home_playing_card;
static lv_obj_t *home_playing_title;
static lv_obj_t *home_playing_status;
static lv_obj_t *home_playing_detail;
static lv_obj_t *question_label;
static lv_obj_t *answer_label;
static lv_obj_t *question_card;
static lv_obj_t *voice_suggestions;
static lv_obj_t *voice_suggestion_cards[3];
static lv_obj_t *clock_label;
static lv_obj_t *volume_slider;
static lv_obj_t *volume_label;
static lv_obj_t *tts_volume_slider;
static lv_obj_t *tts_volume_label;
static lv_obj_t *stop_button;
static lv_obj_t *answer_card;
static lv_obj_t *navigation_items[4];
static lv_obj_t *navigation_marks[4];
static lv_obj_t *navigation_icons[4];
static lv_obj_t *navigation_underlines[4];
#define XR_NAV_ICON_SIZE 64
static lv_color32_t navigation_icon_pixels[4][XR_NAV_ICON_SIZE * XR_NAV_ICON_SIZE];
static int active_navigation = 0;
static lv_obj_t *standby_overlay;
static lv_obj_t *standby_clock_label;
static lv_obj_t *standby_date_label;
static lv_obj_t *standby_divider;
static lv_obj_t *standby_media_label;
static lv_obj_t *standby_hint_label;
static lv_obj_t *standby_night_btn;
static int standby_night_override = -1; /* -1=自动(22:00-07:00), 0=日间, 1=夜间 */
static lv_obj_t *wifi_settings_button;
static lv_obj_t *wifi_overlay;
static lv_obj_t *wifi_modal;
static lv_obj_t *wifi_modal_title;
static lv_obj_t *wifi_modal_status;
static lv_obj_t *wifi_scan_btn;
static lv_obj_t *wifi_close_btn;
static lv_obj_t *wifi_list_container;
static lv_obj_t *wifi_pwd_panel;
static lv_obj_t *wifi_pwd_ssid_label;
static lv_obj_t *wifi_pwd_textarea;
static lv_obj_t *wifi_pwd_eye_btn;
static lv_obj_t *wifi_pwd_back_btn;
static lv_obj_t *wifi_pwd_connect_btn;
static lv_obj_t *wifi_pwd_feedback;
static lv_obj_t *wifi_keyboard;
static bool wifi_overlay_visible;
static bool wifi_pwd_visible;
static void open_wifi_overlay_clicked(lv_event_t *event);
static char wifi_selected_ssid[96];
static xr_wifi_network_t wifi_networks[XR_WIFI_NETWORK_CAP];
static unsigned long wifi_network_count;
static pthread_mutex_t wifi_async_mutex = PTHREAD_MUTEX_INITIALIZER;
static bool wifi_scan_busy;
static bool wifi_scan_done;
static int wifi_scan_rc;
static xr_wifi_network_t wifi_scan_buf[XR_WIFI_NETWORK_CAP];
static unsigned long wifi_scan_buf_count;
static char wifi_scan_err[XR_MUSIC_TEXT_CAP];
static xr_wifi_status_t wifi_status_cache;
static bool wifi_status_cache_ok;
static bool wifi_connect_busy;
static bool wifi_connect_done;
static int wifi_connect_rc;
static char wifi_connect_msg[XR_MUSIC_TEXT_CAP];
static lv_ft_info_t standby_clock_font;
static bool standby_visible;
static uint64_t last_activity_ms;
static int standby_displayed_min = -1;
#define XR_STANDBY_IDLE_MS (180ULL * 1000ULL)
static lv_obj_t *greeting_label;
static lv_obj_t *date_label;
static lv_obj_t *exit_caption;
static lv_obj_t *voice_meter_fill;
static lv_obj_t *service_label;
static lv_obj_t *detail_volume;
static lv_obj_t *memory_label;
static lv_obj_t *memory_caption;
static lv_obj_t *pairing_qr_canvas;
static lv_obj_t *pairing_code_label;
static lv_obj_t *pairing_url_label;
static lv_obj_t *pairing_hint_label;
static lv_obj_t *pairing_refresh_button;
static lv_obj_t *uptime_label;
static lv_obj_t *uptime_caption;
static lv_obj_t *platform_label;
static lv_obj_t *diagnostics_toggle;
static lv_obj_t *orientation_toggle;
static bool settings_visible;
static bool diagnostics_expanded;
static bool demo;
static bool connected;
/* 连上后的第一帧 STATUS 是上一轮残留, 忽略(见 refresh 里的说明) */
static bool first_status_seen;
static bool fonts_ready;
static bool answer_follow = true;
static bool exit_armed;
static uint32_t exit_armed_at;
static const lv_font_t *caption_font;
static const char *font_path_used;
static uint32_t displayed_state = UINT32_MAX;
static int displayed_hour = -1;
static int ui_level;
static uint64_t started_ms;
static uint64_t last_memory_ms;
static uint64_t last_pairing_refresh_ms;
static uint64_t pairing_request_started_ms;
static bool pairing_request_pending;
static char pairing_previous_payload[320];
static int displayed_volume = -1;
static int displayed_tts_gain = -1;
static int displayed_speaking = -1;
static char displayed_question[256];
static char displayed_answer[XR_UI_ANSWER_CAPACITY];
#define PAIRING_QR_SIZE 210
static lv_color_t pairing_qr_pixels[PAIRING_QR_SIZE * PAIRING_QR_SIZE];
static char displayed_pairing_payload[320];
static char pairing_info_path[512];
static char pairing_rotate_path[512];
#define SETTINGS_MA_QR_SIZE PAIRING_QR_SIZE
static lv_color_t settings_ma_qr_pixels[SETTINGS_MA_QR_SIZE * SETTINGS_MA_QR_SIZE];
static char settings_ma_qr_payload[320];

static void set_active_navigation(int active);
static void apply_layout(void);
static void on_display_resized(int width, int height);
static void set_music_controls(bool service_available, bool has_track);
static uint32_t mix_color(uint32_t from, uint32_t to, int percent);
static uint32_t visualizer_color(int index);

static void clear_music_track_widgets(void) {
    for (unsigned long index = 0; index < XR_MUSIC_LIBRARY_CAP; ++index) {
        music_track_rows[index] = NULL;
        music_track_marks[index] = NULL;
        music_track_duration_labels[index] = NULL;
        music_track_thumb_canvases[index] = NULL;
        music_track_thumb_loaded[index] = false;
    }
}

static bool music_vis_idle_settled = false;

static void update_music_visualizer(const uint32_t *bands, uint32_t energy,
                                    bool active) {
    if (!active && music_vis_idle_settled)
        return;
    bool landscape = xr_display_is_landscape();
    const int left = landscape ? 56 : 72;
    const int right = landscape ? 716 : 1008;
    const int baseline = landscape ? 900 : 930;
    const int max_height = landscape ? 96 : 66;
    bool all_zero = !active;
    for (int index = 0; index < XR_MUSIC_VIS_BARS; ++index) {
        float target = 0.0f;
        float raw = 0.0f;
        if (active && bands) {
            float band_position = (float)index * XR_BEAT_N_BANDS / XR_MUSIC_VIS_BARS;
            int left = (int)band_position;
            int right = (left + 1) % XR_BEAT_N_BANDS;
            float fraction = band_position - left;
            float a = (float)bands[left];
            float b = (float)bands[right];
            raw = a + (b - a) * fraction;
            if (raw > 255.0f) raw = 255.0f;
            target = 5.0f + raw * max_height / 255.0f;
        }
        /* 快速响应瞬态，较慢回落，既跟随节拍又避免频谱抖成噪点。 */
        float smoothing = target > music_visualizer_levels[index] ? 0.72f : 0.18f;
        music_visualizer_levels[index] +=
            (target - music_visualizer_levels[index]) * smoothing;
        if (!active && music_visualizer_levels[index] < 0.5f)
            music_visualizer_levels[index] = 0.0f;
        if (music_visualizer_levels[index] > 0.0f)
            all_zero = false;
        int x = left + index * (right - left) / (XR_MUSIC_VIS_BARS - 1);
        music_visualizer_points[index][0] = (lv_point_t){
            x, baseline};
        music_visualizer_points[index][1] = (lv_point_t){
            x, baseline - (int)music_visualizer_levels[index]};
        if (music_visualizer_bars[index]) {
            lv_line_set_points(music_visualizer_bars[index],
                               music_visualizer_points[index], 2);
            lv_obj_set_style_line_opa(music_visualizer_bars[index],
                                      active ? (lv_opa_t)(100 + raw * 155.0f / 255.0f) : LV_OPA_0,
                                      0);
        }
    }
    if (music_visualizer_glow) {
        int opacity = active ? 10 + (int)(energy * 38 / 255) : 4;
        lv_obj_set_style_bg_opa(music_visualizer_glow, (lv_opa_t)opacity, 0);
    }
    music_vis_idle_settled = all_zero;
}

/* Beat, tonal balance and bass update the outer halo while the bands animate. */
static void update_music_center(const xr_beat_frame_t *frame, bool active,
                                uint64_t now_ms) {
    (void)now_ms;
    if (!music_tempo_pill || !music_tempo_label)
        return;
    if (!active || !frame) {
        lv_obj_add_flag(music_tempo_pill, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(music_tempo_label, LV_OBJ_FLAG_HIDDEN);
    } else {
        if (frame->bpm_x10 >= 300 && frame->bpm_x10 <= 3000) {
            char tempo[24];
            if (frame->bpm_x10 % 10)
                snprintf(tempo, sizeof(tempo), "%.1f BPM",
                         frame->bpm_x10 / 10.0);
            else
                snprintf(tempo, sizeof(tempo), "%u BPM", frame->bpm_x10 / 10);
            lv_label_set_text(music_tempo_label, tempo);
            lv_obj_clear_flag(music_tempo_pill, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(music_tempo_label, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(music_tempo_pill, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(music_tempo_label, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void set_music_library_connection(bool online) {
    music_library_online = online;
    if (music_library_status_dot)
        lv_obj_set_style_bg_color(music_library_status_dot,
                                  lv_color_hex(online ? 0xe5a24c : 0xe5a24c), 0);
    if (music_library_status_label)
        lv_label_set_text(music_library_status_label,
                          online ? (music_library_ma ? "MA 曲库 · 在线" : "本地曲库 · 在线")
                                 : (music_library_ma ? "MA 曲库 · 未连接" : "本地曲库 · 未连接"));
}

static bool music_response_has_track(const char *response) {
    if (!response || strstr(response, "当前没有正在播放"))
        return false;
    return strstr(response, "正在播放") ||
                        strstr(response, "已暂停") ||
                        strstr(response, "正在启动") ||
                        strstr(response, "播放完成") ||
                        strstr(response, "播放失败") ||
                        strstr(response, "同步播放：");
}

/* Status strings come from the local controller. Keep the product UI's
 * title, transport state, and service state separate so a successful idle
 * service never looks like a song is playing. */
static void set_music_session_display(const char *response, bool service_online) {
    const bool has_track = service_online && music_response_has_track(response);
    const bool paused = has_track && strstr(response, "已暂停");
    const bool starting = has_track && strstr(response, "正在启动");
    const bool completed = has_track && strstr(response, "播放完成");
    const bool failed = has_track && strstr(response, "播放失败");
    const bool playing = has_track && !paused && !starting && !completed && !failed;
    char title[XR_MUSIC_TEXT_CAP];
    const char *state = "准备就绪";
    const char *subtitle = music_current_ma ? "Music Assistant · 等待播放"
                                           : "从本地曲库选一首开始播放";
    char queue_subtitle[80];

    if (!service_online) {
        snprintf(title, sizeof(title), "音乐服务暂不可用");
        state = "服务离线";
        subtitle = music_current_ma ? "检查 Music Assistant 服务后重试"
                                    : "检查本机音乐服务后重试";
    } else if (!has_track) {
        snprintf(title, sizeof(title), "还没有选择歌曲");
    } else {
        const char *separator = strstr(response, "，");
        const char *sync_title = strstr(response, "同步播放：");
        const char *begin = response;
        size_t length = strlen(response);
        if (sync_title) {
            begin = sync_title + strlen("同步播放：");
            length = strlen(begin);
        } else if (separator) {
            length = (size_t)(separator - response);
        }
        if (length >= sizeof(title)) length = sizeof(title) - 1;
        memcpy(title, begin, length);
        title[length] = '\0';
        if (paused) {
            state = "已暂停";
            subtitle = music_current_ma ? "Music Assistant · 等待继续播放"
                                        : "Snapcast · 等待继续播放";
        } else if (completed) {
            state = "播放完成";
            subtitle = "队列已播放完毕";
        } else if (failed) {
            state = "播放异常";
            subtitle = "请从音乐曲库重新播放";
        } else if (starting) {
            state = "正在启动";
            subtitle = music_current_ma ? "Music Assistant · 正在连接播放设备"
                                        : "Snapcast · 正在连接播放设备";
        } else if (playing) {
            state = "正在播放";
            subtitle = music_current_ma ? "Music Assistant · Snapcast 多房间同步"
                                        : "Snapcast · 多房间同步播放";
            const char *queued = strstr(response, "队列 ");
            const char *end = queued ? strstr(queued, " 首") : NULL;
            if (queued && end) {
                int length = (int)(end + strlen(" 首") - queued);
                if (length < (int)sizeof(queue_subtitle)) {
                    snprintf(queue_subtitle, sizeof(queue_subtitle), "%s · %.*s",
                             music_current_ma ? "Music Assistant" : "Snapcast",
                             length, queued);
                    subtitle = queue_subtitle;
                }
            }
        }
    }

    if (music_home_state_label) lv_label_set_text(music_home_state_label, state);
    if (music_now_label) lv_label_set_text(music_now_label, title);
    if (home_playing_title) lv_label_set_text(home_playing_title, title);
    if (home_playing_status) lv_label_set_text(home_playing_status, state);
    if (home_playing_detail) lv_label_set_text(home_playing_detail, subtitle);
    if (music_title_label) lv_label_set_text(music_title_label, title);
    if (music_subtitle_label) lv_label_set_text(music_subtitle_label, subtitle);
    if (music_status_label) {
        const char *status = !service_online ? "音乐服务未连接" :
            paused ? (music_current_ma ? "Music Assistant · 已暂停" : "Snapcast · 已暂停") :
            completed ? "播放完成" :
            failed ? "播放异常" :
            starting ? (music_current_ma ? "Music Assistant · 正在启动" : "Snapcast · 正在启动") :
            playing ? (music_current_ma ? "MA + Snapcast · 播放中" : "Snapcast · 播放中") :
                      (music_current_ma ? "Music Assistant · 等待播放" : "Snapcast · 等待播放");
        lv_label_set_text(music_status_label, status);
    }
    if (service_online)
        set_music_controls(true, has_track);
    else
        set_music_controls(false, false);
}

static void draw_transport_shape(lv_obj_t *canvas, lv_color_t color,
                                 const lv_point_t *triangle, int first_bar_x,
                                 int second_bar_x) {
    if (!canvas) return;
    lv_canvas_fill_bg(canvas, lv_color_black(), LV_OPA_TRANSP);
    lv_draw_rect_dsc_t shape;
    lv_draw_rect_dsc_init(&shape);
    shape.bg_color = color;
    shape.bg_opa = LV_OPA_COVER;
    shape.border_width = 0;
    if (triangle)
        lv_canvas_draw_polygon(canvas, triangle, 3, &shape);
    if (first_bar_x >= 0)
        lv_canvas_draw_rect(canvas, first_bar_x, 9, 8, 46, &shape);
    if (second_bar_x >= 0)
        lv_canvas_draw_rect(canvas, second_bar_x, 9, 8, 46, &shape);
}

static void set_music_play_icon(bool playing) {
    music_transport_icon_playing = playing;
    if (!music_play_icon) return;
    static const lv_point_t play_triangle[] = {{18, 8}, {54, 32}, {18, 56}};
    draw_transport_shape(music_play_icon, lv_color_hex(0x191714),
                         playing ? NULL : play_triangle,
                         playing ? 16 : -1, playing ? 40 : -1);
    if (music_lib_toggle_btn) {
        lv_obj_t *cap = lv_obj_get_child(music_lib_toggle_btn, 0);
        if (cap)
            lv_label_set_text(cap, playing ? "暂停" : "播放");
    }
}

static void update_music_transport_icons(void) {
    static const lv_point_t previous_triangle[] = {{52, 9}, {22, 32}, {52, 55}};
    static const lv_point_t next_triangle[] = {{12, 9}, {42, 32}, {12, 55}};
    lv_color_t previous_color = lv_color_hex(
        music_previous_button && lv_obj_has_state(music_previous_button,
            LV_STATE_DISABLED) ? 0x8a8275 : 0xf3efe6);
    lv_color_t next_color = lv_color_hex(
        music_next_button && lv_obj_has_state(music_next_button,
            LV_STATE_DISABLED) ? 0x8a8275 : 0xf3efe6);
    draw_transport_shape(music_previous_icon, previous_color,
                         previous_triangle, 12, -1);
    draw_transport_shape(music_next_icon, next_color,
                         next_triangle, 44, -1);
}

static void set_music_transport_status(const xr_music_status_t *status) {
    if (!status) return;
    if (music_previous_button)
        lv_obj_clear_state(music_previous_button, LV_STATE_DISABLED);
    if (music_next_button) {
        if (status->queue_size > 0 && status->queue_index + 1 < status->queue_size &&
            (strcmp(status->state, "playing") == 0 ||
             strcmp(status->state, "paused") == 0))
            lv_obj_clear_state(music_next_button, LV_STATE_DISABLED);
        else
            lv_obj_add_state(music_next_button, LV_STATE_DISABLED);
    }
    set_music_play_icon(strcmp(status->state, "playing") == 0);
    update_music_transport_icons();
    if (music_toggle_button) {
        if (strcmp(status->state, "completed") == 0 ||
            strcmp(status->state, "error") == 0)
            lv_obj_add_state(music_toggle_button, LV_STATE_DISABLED);
        else if (status->title[0])
            lv_obj_clear_state(music_toggle_button, LV_STATE_DISABLED);
    }
}

static void format_music_time(double seconds, char *text, size_t capacity) {
    if (seconds < 0.0) seconds = 0.0;
    unsigned long whole = (unsigned long)seconds;
    unsigned long hours = whole / 3600;
    unsigned long minutes = (whole / 60) % 60;
    unsigned long remainder = whole % 60;
    if (hours)
        snprintf(text, capacity, "%lu:%02lu:%02lu", hours, minutes, remainder);
    else
        snprintf(text, capacity, "%lu:%02lu", whole / 60, remainder);
}

static bool music_seek_is_pending(void) {
    pthread_mutex_lock(&music_seek_mutex);
    bool pending = music_seek_pending;
    pthread_mutex_unlock(&music_seek_mutex);
    return pending;
}

static bool music_seek_is_busy(void) {
    pthread_mutex_lock(&music_seek_mutex);
    bool busy = music_seek_pending || music_seek_uncertain;
    pthread_mutex_unlock(&music_seek_mutex);
    return busy;
}

/* While the user is scrubbing (or a seek is still in flight), avoid the
 * periodic status/visualizer updates that repaint unrelated music widgets.
 * The drag preview remains local and the regular refresh resumes immediately
 * after the seek completes. */
static bool music_refresh_updates_allowed(void) {
    return !music_seek_dragging && !music_seek_is_pending();
}

static void music_seek_set_busy_controls(bool busy) {
    /* A seek only needs to lock the seek bar. Disabling the transport, volume,
     * and navigation controls makes unrelated buttons flash/repaint on every
     * seek, which looks like the entire player is refreshing. */
    if (!music_progress_bar) return;
    if (busy) lv_obj_add_state(music_progress_bar, LV_STATE_DISABLED);
    else lv_obj_clear_state(music_progress_bar, LV_STATE_DISABLED);
}

static void set_music_timeline(const xr_music_status_t *status) {
    if (!status) return;
    if (!status->title[0] || strcmp(status->state, "stopped") == 0) {
        if (music_elapsed_label) lv_label_set_text(music_elapsed_label, "0:00");
        if (music_duration_label) lv_label_set_text(music_duration_label, "--:--");
        music_seek_duration = 0.0;
        music_seek_dragging = false;
        if (music_progress_bar) {
            lv_slider_set_value(music_progress_bar, 0, LV_ANIM_OFF);
            lv_obj_add_state(music_progress_bar, LV_STATE_DISABLED);
        }
        return;
    }
    char elapsed[32], duration[32];
    if (status->has_position) format_music_time(status->position_seconds, elapsed, sizeof(elapsed));
    else snprintf(elapsed, sizeof(elapsed), "--:--");
    if (status->has_duration) format_music_time(status->duration_seconds, duration, sizeof(duration));
    else snprintf(duration, sizeof(duration), "--:--");
    music_seek_duration = status->has_duration ? status->duration_seconds : 0.0;
    if (!music_seek_dragging && music_elapsed_label)
        lv_label_set_text(music_elapsed_label, elapsed);
    if (music_duration_label) lv_label_set_text(music_duration_label, duration);
    if (music_progress_bar) {
        int value = 0;
        if (status->has_position && status->has_duration && status->duration_seconds > 0.0) {
            double fraction = status->position_seconds / status->duration_seconds;
            if (fraction > 1.0) fraction = 1.0;
            value = (int)(fraction * 1000.0 + 0.5);
        }
        if (!music_seek_dragging)
            lv_slider_set_value(music_progress_bar, value, LV_ANIM_OFF);
        if (music_seek_is_busy()) {
            lv_obj_add_state(music_progress_bar, LV_STATE_DISABLED);
        } else if (status->has_duration && status->duration_seconds > 0.0 &&
            (strcmp(status->state, "playing") == 0 ||
             strcmp(status->state, "paused") == 0))
            lv_obj_clear_state(music_progress_bar, LV_STATE_DISABLED);
        else
            lv_obj_add_state(music_progress_bar, LV_STATE_DISABLED);
    }
    if (music_subtitle_label &&
        (status->artist[0] || status->album[0] || status->source[0])) {
        char metadata[XR_MUSIC_TEXT_CAP];
        if (status->artist[0] && status->album[0]) {
            if (music_current_ma)
                snprintf(metadata, sizeof(metadata), "MA · %.92s · %.92s",
                         status->artist, status->album);
            else
                snprintf(metadata, sizeof(metadata), "%.110s  ·  %.110s",
                         status->artist, status->album);
        } else if (music_current_ma && status->artist[0]) {
            snprintf(metadata, sizeof(metadata), "MA · %.190s",
                     status->artist);
        } else if (music_current_ma && status->album[0] &&
                   strcmp(status->album, status->title) != 0) {
            snprintf(metadata, sizeof(metadata), "MA · %.190s", status->album);
        } else if (music_current_ma && status->source[0]) {
            snprintf(metadata, sizeof(metadata), "%.190s", status->source);
        } else if (music_current_ma) {
            snprintf(metadata, sizeof(metadata), "MA · %.190s", status->album);
        } else {
            snprintf(metadata, sizeof(metadata), "%s",
                     status->artist[0] ? status->artist : status->album);
        }
        lv_label_set_text(music_subtitle_label, metadata);
        if (home_playing_detail)
            lv_label_set_text(home_playing_detail, metadata);
    }
}

static void update_music_mode_buttons(void) {
    if (music_shuffle_button) {
        if (!music_current_ma) {
            lv_obj_add_flag(music_shuffle_button, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_clear_flag(music_shuffle_button, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_bg_color(music_shuffle_button,
                lv_color_hex(music_ma_shuffle_enabled ? 0x211e1a : 0x1b1815), 0);
            lv_obj_set_style_border_color(music_shuffle_button,
                lv_color_hex(music_ma_shuffle_enabled ? 0xe5a24c : 0x3a342c), 0);
            lv_obj_t *lbl = lv_obj_get_child(music_shuffle_button, 0);
            if (lbl) {
                lv_label_set_text(lbl, music_ma_shuffle_enabled ? "随机 开" : "随机");
                lv_obj_set_style_text_color(lbl,
                    lv_color_hex(music_ma_shuffle_enabled ? 0xe5a24c : 0xb5ac9e), 0);
            }
        }
    }
    if (music_repeat_button) {
        if (!music_current_ma) {
            lv_obj_add_flag(music_repeat_button, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_clear_flag(music_repeat_button, LV_OBJ_FLAG_HIDDEN);
            bool is_one = strcmp(music_ma_repeat_mode, "one") == 0;
            bool is_all = strcmp(music_ma_repeat_mode, "all") == 0;
            bool active = is_one || is_all;
            lv_obj_set_style_bg_color(music_repeat_button,
                lv_color_hex(is_one ? 0x483824 : (is_all ? 0x211e1a : 0x1b1815)), 0);
            lv_obj_set_style_border_color(music_repeat_button,
                lv_color_hex(is_one ? 0xe5a24c : (is_all ? 0xe5a24c : 0x3a342c)), 0);
            lv_obj_t *lbl = lv_obj_get_child(music_repeat_button, 0);
            if (lbl) {
                lv_label_set_text(lbl, is_one ? "单曲" : (is_all ? "循环" : "顺序"));
                lv_obj_set_style_text_color(lbl,
                    lv_color_hex(active ? (is_one ? 0xffd08a : 0xe5a24c) : 0xb5ac9e), 0);
            }
        }
    }
}

static void apply_music_status_to_ui(const xr_music_status_t *status) {
    if (!status) return;
    if (status->has_volume && status->volume != music_volume) {
        bool dragging =
            (music_volume_slider && lv_obj_has_state(music_volume_slider, LV_STATE_PRESSED)) ||
            (volume_slider && lv_obj_has_state(volume_slider, LV_STATE_PRESSED));
        if (!dragging) {
            char vtext[16];
            music_volume = status->volume;
            snprintf(vtext, sizeof(vtext), "%d%%", music_volume);
            if (music_volume_slider)
                lv_slider_set_value(music_volume_slider, music_volume, LV_ANIM_OFF);
            if (music_volume_percent_label)
                lv_label_set_text(music_volume_percent_label, vtext);
            if (volume_slider)
                lv_slider_set_value(volume_slider, music_volume, LV_ANIM_OFF);
            if (volume_label)
                lv_label_set_text(volume_label, vtext);
        }
    }
    if (music_current_ma) {
        music_ma_shuffle_enabled = status->shuffle_enabled != 0;
        snprintf(music_ma_repeat_mode, sizeof(music_ma_repeat_mode), "%s",
                 status->repeat_mode[0] ? status->repeat_mode : "off");
    }
    update_music_mode_buttons();
    if (music_current_ma && status->title[0] &&
        strcmp(status->title, music_last_cover_title) != 0) {
        snprintf(music_last_cover_title, sizeof(music_last_cover_title), "%s", status->title);
        if (music_player_art) {
            lv_obj_set_style_opa(music_player_art, LV_OPA_50, 0);
            music_cover_dimmed_at_ms = monotonic_ms();
        }
    }
    char response[XR_MUSIC_TEXT_CAP];
    const char *state_text = strcmp(status->state, "paused") == 0 ? "已暂停" :
        strcmp(status->state, "starting") == 0 ? "正在启动" :
        strcmp(status->state, "completed") == 0 ? "播放完成" :
        (strcmp(status->state, "idle") == 0 || strcmp(status->state, "stopped") == 0)
            ? "已停止" :
        strcmp(status->state, "error") == 0 ? "播放失败" : "正在播放";
    if (!status->title[0] || strcmp(status->state, "stopped") == 0 ||
        strcmp(status->state, "idle") == 0) {
        snprintf(response, sizeof(response), "当前没有正在播放的音乐");
    } else if (strcmp(status->state, "error") == 0) {
        snprintf(response, sizeof(response), "%.180s，播放失败", status->title);
    } else if (status->queue_size > 1) {
        snprintf(response, sizeof(response), "%.170s，%s（队列 %d 首）",
                 status->title, state_text, status->queue_size);
    } else {
        snprintf(response, sizeof(response), "%.210s，%s", status->title, state_text);
    }
    snprintf(current_music_status, sizeof(current_music_status), "%s", response);
    set_music_session_display(response, true);
    set_music_timeline(status);
    if (music_status_label && strcmp(status->state, "error") == 0 && status->error[0])
        lv_label_set_text(music_status_label, status->error);
    set_music_transport_status(status);
}

static bool music_seek_status_matches_current_track(
        const xr_music_status_t *status) {
    if (!status || !music_title_label || !music_home_state_label)
        return false;
    /* The backend may transiently report "starting" immediately after the
     * seek replaces its stream. The unchanged track should still take the
     * lightweight update path instead of repainting the full session card. */
    return strcmp(lv_label_get_text(music_title_label), status->title) == 0;
}

static int refresh_music_status_from_service(void) {
    xr_music_status_t local_status = {0};
    int local_result = xr_music_client_status(&local_status);
    xr_music_status_t ma_status = {0};
    bool ma_ready;
    uint64_t ma_updated_ms;
    pthread_mutex_lock(&music_ma_cache_mutex);
    ma_ready = music_ma_status_cache_ready;
    ma_updated_ms = music_ma_cache_updated_ms;
    if (ma_ready) ma_status = music_ma_cached_status;
    pthread_mutex_unlock(&music_ma_cache_mutex);
    bool ma_fresh = ma_ready && monotonic_ms() - ma_updated_ms <= 6000;
    bool use_ma = music_status_should_use_ma(&ma_status, &local_status,
                                             ma_fresh, music_current_ma);
    if (!music_status_is_active(&local_status) && local_result < 0 && ma_fresh)
        use_ma = true;
    if (use_ma && ma_fresh) {
        music_current_ma = true;
    } else if (local_result == 0) {
        music_current_ma = false;
    } else {
        return -1;
    }
    xr_music_status_t status = music_current_ma ? ma_status : local_status;
    if (music_current_ma) {
        struct timespec now;
        if (clock_gettime(CLOCK_REALTIME, &now) == 0)
            music_status_advance_position(&status,
                (double)now.tv_sec + (double)now.tv_nsec / 1000000000.0);
    }
    pthread_mutex_lock(&music_seek_mutex);
    bool resolving_seek = music_seek_uncertain;
    if (resolving_seek) music_seek_uncertain = false;
    pthread_mutex_unlock(&music_seek_mutex);
    apply_music_status_to_ui(&status);
    if (resolving_seek) {
        music_seek_set_busy_controls(false);
        if (music_status_label)
            lv_label_set_text(music_status_label, "播放状态已同步");
    }
    return 0;
}

static uint32_t visualizer_color(int index) {
    /* Warm copper -> amber -> champagne gold spectrum for Hi-Fi acoustic theme. */
    static const uint32_t stops[] = {0xc97a32, 0xe5a24c, 0xf2c98a,
                                     0xe6b56c, 0xd48942};
    const int section_width = XR_MUSIC_VIS_BARS / 4;
    int section = index / section_width;
    int offset = index % section_width;
    return mix_color(stops[section], stops[section + 1],
                     offset * 100 / (section_width - 1));
}

static const uint32_t state_palette[6] = {
    XR_COL_TEXT_MUTED, XR_COL_LISTEN, XR_COL_AMBER_SOFT,
    XR_COL_AMBER, XR_COL_AMBER_SOFT, XR_COL_DANGER
};
static const char *state_text[6] = {
    "等你说一句「小瑞小瑞」", "我在听，请说", "让我想一想", "正在回答你",
    "小瑞正在准备语音…", "语音服务异常，请稍后重试",
};
static uint64_t monotonic_ms(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return 0;
    return (uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000;
}

static bool music_status_is_active(const xr_music_status_t *status) {
    return status && status->title[0] &&
        (strcmp(status->state, "playing") == 0 ||
         strcmp(status->state, "paused") == 0);
}

static bool music_status_has_transition_track(const xr_music_status_t *status) {
    return status && status->title[0] &&
        (strcmp(status->state, "playing") == 0 ||
         strcmp(status->state, "paused") == 0 ||
         strcmp(status->state, "starting") == 0);
}

static bool music_status_should_use_ma(const xr_music_status_t *ma_status,
                                      const xr_music_status_t *local_status,
                                      bool ma_fresh, bool ma_was_selected) {
    /* Local playback owns the display while it is actually playing. A
     * paused local queue must not mask a newly playing MA session. */
    if (music_status_is_active(local_status) &&
        strcmp(local_status->state, "playing") == 0) return false;
    if (ma_fresh && music_status_is_active(ma_status)) return true;
    /* Keep a selected MA queue through its bounded empty-state hold even
     * when a paused local queue is still available underneath it. */
    if (ma_fresh && ma_was_selected &&
        music_status_has_transition_track(ma_status)) return true;
    if (music_status_is_active(local_status)) return false;
    return ma_fresh && ma_was_selected;
}

static void music_status_advance_position(xr_music_status_t *status,
                                          double now_epoch_seconds) {
    if (!status || strcmp(status->state, "playing") != 0 ||
        !status->has_position || !status->has_position_updated_at)
        return;
    double elapsed = now_epoch_seconds - status->position_updated_at;
    if (elapsed <= 0.0 || elapsed >= 30.0) return;
    status->position_seconds += elapsed;
    if (status->has_duration && status->position_seconds > status->duration_seconds)
        status->position_seconds = status->duration_seconds;
}

static xr_music_status_t music_status_hold_transition(
        const xr_music_status_t *previous, const xr_music_status_t *incoming,
        uint64_t *transition_started_ms, uint64_t now_ms) {
    if (!incoming) return (xr_music_status_t){0};
    if (music_status_is_active(incoming)) {
        if (transition_started_ms) *transition_started_ms = 0;
        return *incoming;
    }
    bool transient_empty = !incoming->title[0] &&
        (strcmp(incoming->state, "starting") == 0 ||
         strcmp(incoming->state, "idle") == 0 ||
         strcmp(incoming->state, "stopped") == 0);
    if (!transient_empty || !music_status_has_transition_track(previous) ||
        !transition_started_ms)
        return *incoming;
    if (*transition_started_ms == 0) *transition_started_ms = now_ms;
    if (now_ms - *transition_started_ms >= 4000) return *incoming;
    xr_music_status_t held = *previous;
    snprintf(held.state, sizeof(held.state), "starting");
    return held;
}

static void *music_ma_status_worker(void *unused) {
    (void)unused;
    while (true) {
        pthread_mutex_lock(&music_ma_cache_mutex);
        bool stop = music_ma_status_thread_stop;
        pthread_mutex_unlock(&music_ma_cache_mutex);
        if (stop) break;

        xr_music_status_t status;
        if (xr_music_client_ma_status(&status) == 0) {
            pthread_mutex_lock(&music_ma_cache_mutex);
            uint64_t now_ms = monotonic_ms();
            music_ma_cached_status = music_status_hold_transition(
                music_ma_status_cache_ready ? &music_ma_cached_status : NULL,
                &status, &music_ma_transition_started_ms, now_ms);
            music_ma_cache_updated_ms = now_ms;
            music_ma_status_cache_ready = true;
            pthread_mutex_unlock(&music_ma_cache_mutex);
        }
        /* MA status uses a websocket request; poll off the LVGL thread so a
         * slow auth/network round trip cannot freeze touch or animation. */
        for (int tick = 0; tick < 20; ++tick) {
            pthread_mutex_lock(&music_ma_cache_mutex);
            stop = music_ma_status_thread_stop;
            pthread_mutex_unlock(&music_ma_cache_mutex);
            if (stop) return NULL;
            const struct timespec delay = {.tv_sec = 0, .tv_nsec = 100000000};
            nanosleep(&delay, NULL);
        }
    }
    return NULL;
}

/* 两个颜色按百分比混 */
static uint32_t mix_color(uint32_t from, uint32_t to, int percent) {
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    int red = (int)(((from >> 16) & 0xff) * (100 - percent) + ((to >> 16) & 0xff) * percent) / 100;
    int green = (int)(((from >> 8) & 0xff) * (100 - percent) + ((to >> 8) & 0xff) * percent) / 100;
    int blue = (int)((from & 0xff) * (100 - percent) + (to & 0xff) * percent) / 100;
    return ((uint32_t)red << 16) | ((uint32_t)green << 8) | (uint32_t)blue;
}

/* 界面自己占多少内存 */
static int read_rss_kb(void) {
    FILE *status = fopen("/proc/self/status", "r");
    if (!status) return 0;
    char line[256];
    int kilobytes = 0;
    while (fgets(line, sizeof(line), status))
        if (!strncmp(line, "VmRSS:", 6)) { kilobytes = atoi(line + 6); break; }
    fclose(status);
    return kilobytes;
}

static void on_signal(int number) {
    if (number == SIGUSR1)
        dump_requested = 1;
    else
        interrupted = 1;
}

static lv_obj_t *panel(lv_obj_t *parent, int position_x, int position_y,
                        int width, int height, uint32_t color, int radius) {
    lv_obj_t *object = lv_obj_create(parent);
    lv_obj_remove_style_all(object);
    lv_obj_set_pos(object, position_x, position_y);
    lv_obj_set_size(object, width, height);
    lv_obj_set_style_bg_color(object, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(object, radius, 0);
    lv_obj_clear_flag(object, LV_OBJ_FLAG_SCROLLABLE);
    return object;
}

/* 用细色边和低强度光晕区分卡片，保留深色主题的安静感。 */
static void accent_card(lv_obj_t *object, uint32_t accent) {
    if (!object) return;
    lv_obj_set_style_border_width(object, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(object, lv_color_hex(accent), LV_PART_MAIN);
    lv_obj_set_style_border_opa(object, LV_OPA_50, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(object, 18, LV_PART_MAIN);
    lv_obj_set_style_shadow_color(object, lv_color_hex(accent), LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(object, LV_OPA_10, LV_PART_MAIN);
}

static void draw_music_art(lv_obj_t *canvas, lv_color32_t *buffer,
                           int width, int height) {
    lv_canvas_set_buffer(canvas, buffer, width, height, LV_IMG_CF_TRUE_COLOR_ALPHA);
    lv_obj_set_size(canvas, width, height);
    lv_obj_set_style_radius(canvas, 28, 0);
    int far_ridge[960];
    int near_ridge[960];
    const int horizon = height * 58 / 100;
    for (int x = 0; x < width; ++x) {
        float phase = (float)x * 6.28318530718f / (float)width;
        far_ridge[x] = height * 43 / 100 +
            (int)(sinf(phase * 3.0f + 0.3f) * height * 4 / 100) +
            (int)(cosf(phase * 5.0f) * height * 2 / 100);
        near_ridge[x] = height * 52 / 100 +
            (int)(sinf(phase * 2.0f + 1.7f) * height * 5 / 100) +
            (int)(cosf(phase * 4.0f + 0.4f) * height * 3 / 100);
    }

    for (int y = 0; y < height; ++y) {
        uint32_t sky = y < horizon
            ? mix_color(0x151310, 0xe58c70, y * 100 / horizon)
            : mix_color(0xe58c70, 0x191714,
                        (y - horizon) * 100 / (height - horizon));
        for (int x = 0; x < width; ++x) {
            uint32_t color = sky;
            if (y >= far_ridge[x]) color = 0x211e1a;
            if (y >= near_ridge[x]) color = 0x151310;
            if (y >= horizon) {
                int water_y = y - horizon;
                int distance = abs(x - width / 2);
                int reflection_width = width * 13 / 100 + water_y * 3 / 4;
                int ripple = (x * 17 + y * 29) % 53;
                if (distance < reflection_width && ripple < 8)
                    color = mix_color(0x211e1a, 0xf0ad82,
                                      55 + (7 - ripple) * 5);
                else
                    color = mix_color(0x191714, 0x211e1a,
                                      (ripple < 25 ? 15 : 4));
            }

            int corner = width < height ? width * 7 / 100 : height * 7 / 100;
            bool in_corner = (x < corner || x >= width - corner) &&
                             (y < corner || y >= height - corner);
            if (in_corner) {
                int cx = x < corner ? corner : width - corner - 1;
                int cy = y < corner ? corner : height - corner - 1;
                int dx = x - cx;
                int dy = y - cy;
                if (dx * dx + dy * dy > corner * corner) {
                    buffer[y * width + x].full = 0;
                    continue;
                }
            }
            buffer[y * width + x].full = lv_color_to32(lv_color_hex(color));
            buffer[y * width + x].ch.alpha = 255;
        }
    }
}

static uint32_t read_le_u32(const unsigned char *bytes) {
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static bool load_music_cover_from_path(const char *path, lv_color32_t *buffer,
                                       int width, int height) {
    if (!path || !path[0]) return false;
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    unsigned char header[54];
    bool ok = fread(header, 1, sizeof(header), file) == sizeof(header) &&
              header[0] == 'B' && header[1] == 'M' &&
              read_le_u32(header + 14) >= 40 &&
              read_le_u32(header + 18) == (uint32_t)width &&
              read_le_u32(header + 22) == (uint32_t)height &&
              header[26] == 1 && header[27] == 0 &&
              header[28] == 24 && header[29] == 0 &&
              read_le_u32(header + 30) == 0;
    if (!ok) { fclose(file); return false; }
    uint32_t data_offset = (uint32_t)header[10] |
        ((uint32_t)header[11] << 8) | ((uint32_t)header[12] << 16) |
        ((uint32_t)header[13] << 24);
    size_t row_bytes = ((size_t)width * 3u + 3u) & ~(size_t)3u;
    unsigned char *row = malloc(row_bytes);
    if (!row || fseek(file, (long)data_offset, SEEK_SET) != 0) {
        free(row); fclose(file); return false;
    }
    for (int source_y = 0; source_y < height && ok; ++source_y) {
        ok = fread(row, 1, row_bytes, file) == row_bytes;
        if (!ok) break;
        int target_y = height - 1 - source_y;
        for (int x = 0; x < width; ++x) {
            const unsigned char *pixel = row + (size_t)x * 3u;
            lv_color32_t *target = &buffer[(size_t)target_y * (size_t)width + (size_t)x];
            target->full = lv_color_to32(lv_color_make(pixel[2], pixel[1], pixel[0]));
            target->ch.alpha = 255;
        }
    }
    free(row); fclose(file);
    return ok;
}

static bool load_music_cover(lv_color32_t *buffer, int width, int height) {
    const char *path = getenv("XR_UI_MUSIC_COVER");
    if (!path || !path[0]) path = "/data/xiaorui-ui/music-cover.bmp";
    return load_music_cover_from_path(path, buffer, width, height);
}

static void apply_cover_ambient_theme(void) {
    unsigned long r_sum = 0, g_sum = 0, b_sum = 0, count = 0;
    const int crop_x = (956 - 620) / 2;
    for (int y = 20; y < 600; y += 16) {
        for (int x = crop_x + 20; x < crop_x + 600; x += 16) {
            lv_color32_t px = music_art_large[y * 956 + x];
            r_sum += px.ch.red;
            g_sum += px.ch.green;
            b_sum += px.ch.blue;
            count++;
        }
    }
    if (!count) return;
    uint32_t dom = ((uint32_t)(r_sum / count) << 16) |
                   ((uint32_t)(g_sum / count) << 8) |
                   (uint32_t)(b_sum / count);
    if (music_page) {
        uint32_t top_tint = mix_color(XR_COL_BG, dom, 26);
        lv_obj_set_style_bg_color(music_page, lv_color_hex(top_tint), 0);
        lv_obj_set_style_bg_grad_color(music_page, lv_color_hex(XR_COL_BG), 0);
        lv_obj_set_style_bg_grad_dir(music_page, LV_GRAD_DIR_VER, 0);
    }
    if (music_visualizer_glow) {
        uint32_t glow = mix_color(0x3a2c1c, dom, 55);
        lv_obj_set_style_bg_color(music_visualizer_glow, lv_color_hex(glow), 0);
    }
}

static void make_music_cover_thumbnail(void);

static void refresh_music_track_thumbs(uint64_t now_ms) {
    static uint64_t last_check_ms = 0;
    if (demo || !music_visible || !music_library_ma || music_track_count == 0)
        return;
    if (now_ms - last_check_ms < 800)
        return;
    last_check_ms = now_ms;
    int loaded_this_tick = 0;
    for (unsigned long i = 0; i < music_track_count && loaded_this_tick < 4; ++i) {
        if (music_track_thumb_loaded[i] || !music_track_thumb_canvases[i])
            continue;
        if (!music_tracks[i].thumb_path[0])
            continue;
        if (load_music_cover_from_path(music_tracks[i].thumb_path,
                                       music_track_thumb_pixels[i],
                                       XR_TRACK_THUMB_SIZE, XR_TRACK_THUMB_SIZE)) {
            lv_canvas_set_buffer(music_track_thumb_canvases[i],
                                 music_track_thumb_pixels[i],
                                 XR_TRACK_THUMB_SIZE, XR_TRACK_THUMB_SIZE,
                                 LV_IMG_CF_TRUE_COLOR_ALPHA);
            lv_obj_clear_flag(music_track_thumb_canvases[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_invalidate(music_track_thumb_canvases[i]);
            music_track_thumb_loaded[i] = true;
            loaded_this_tick++;
        }
    }
}

static void refresh_dynamic_music_cover(uint64_t now_ms) {
    static uint64_t last_check_ms = 0;
    static time_t last_mtime = 0;
    static off_t last_size = 0;
    if (demo || now_ms - last_check_ms < (music_visible ? 600ULL : 2000ULL))
        return;
    last_check_ms = now_ms;
    const char *path = getenv("XR_UI_DYNAMIC_COVER_FILE");
    if (!path || !path[0]) path = "/tmp/xiaorui-ma-cover.bmp";
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size <= 54)
        return;
    if (st.st_mtime == last_mtime && st.st_size == last_size) {
        if (music_cover_dimmed_at_ms && now_ms - music_cover_dimmed_at_ms >= 2500ULL) {
            music_cover_dimmed_at_ms = 0;
            if (music_player_art)
                lv_obj_set_style_opa(music_player_art, LV_OPA_COVER, 0);
        }
        return;
    }
    if (!load_music_cover_from_path(path, music_art_large, 956, 620))
        return;
    last_mtime = st.st_mtime;
    last_size = st.st_size;
    music_art_loaded = true;
    music_cover_dimmed_at_ms = 0;
    make_music_cover_thumbnail();
    if (music_player_art) {
        lv_canvas_set_buffer(music_player_art, music_art_large, 956, 620,
                             LV_IMG_CF_TRUE_COLOR_ALPHA);
        lv_obj_set_style_opa(music_player_art, LV_OPA_COVER, 0);
        lv_obj_invalidate(music_player_art);
    }
    if (music_home_art) {
        lv_canvas_set_buffer(music_home_art, music_art_small, 220, 220,
                             LV_IMG_CF_TRUE_COLOR_ALPHA);
        lv_obj_invalidate(music_home_art);
    }
    apply_cover_ambient_theme();
}

static void make_music_cover_thumbnail(void) {
    const int crop_x = (956 - 620) / 2;
    for (int y = 0; y < 220; ++y) {
        int source_y = y * 620 / 220;
        for (int x = 0; x < 220; ++x) {
            int source_x = crop_x + x * 620 / 220;
            music_art_small[y * 220 + x] = music_art_large[source_y * 956 + source_x];
        }
    }
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, int position_x, int position_y,
                        int width, const lv_font_t *font, uint32_t color) {
    lv_obj_t *object = lv_label_create(parent);
    lv_obj_set_pos(object, position_x, position_y);
    lv_obj_set_width(object, width);
    lv_obj_set_style_text_font(object, font, 0);
    lv_obj_set_style_text_color(object, lv_color_hex(color), 0);
    lv_label_set_long_mode(object, LV_LABEL_LONG_WRAP);
    lv_label_set_text(object, text);
    return object;
}

static void navigation(lv_event_t *event) {
    settings_visible = event && lv_event_get_user_data(event) != NULL;
    set_active_navigation(settings_visible ? 2 : 0);
    music_visible = false;
    if (connection_label)
        lv_obj_clear_flag(connection_label, LV_OBJ_FLAG_HIDDEN);
    if (app_header)
        lv_obj_clear_flag(app_header, LV_OBJ_FLAG_HIDDEN);
    if (navigation_bar)
        lv_obj_clear_flag(navigation_bar, LV_OBJ_FLAG_HIDDEN);
    if (music_page)
        lv_obj_add_flag(music_page, LV_OBJ_FLAG_HIDDEN);
    if (music_library_page)
        lv_obj_add_flag(music_library_page, LV_OBJ_FLAG_HIDDEN);
    if (settings_visible)
    {
        lv_obj_add_flag(conversation_page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(settings_page, LV_OBJ_FLAG_HIDDEN);
    }
    else
    {
        lv_obj_clear_flag(conversation_page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(settings_page, LV_OBJ_FLAG_HIDDEN);
    }
    if (connection_label)
        lv_label_set_text(connection_label, connected ? "语音在线 · 可以随时唤醒" :
                                                     "语音暂时离线 · 正在等待服务恢复");
    fprintf(stderr, "[ui] page=%s\n", settings_visible ? "settings" : "conversation");
}

static void draw_nav_icon(int index, uint32_t hex_color) {
    if (index < 0 || index >= 4 || !navigation_icons[index])
        return;
    lv_obj_t *canvas = navigation_icons[index];
    lv_color_t col = lv_color_hex(hex_color);
    lv_canvas_fill_bg(canvas, lv_color_black(), LV_OPA_TRANSP);

    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);
    ld.color = col;
    ld.width = 4;
    ld.round_start = 1;
    ld.round_end = 1;

    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.bg_color = col;
    rd.bg_opa = LV_OPA_COVER;
    rd.border_width = 0;
    rd.radius = LV_RADIUS_CIRCLE;

    if (index == 0) {
        /* 首页: 居中极简房屋图标 */
        static const lv_point_t roof[] = {{10, 31}, {32, 11}, {54, 31}};
        static const lv_point_t body[] = {{16, 28}, {16, 52}, {48, 52}, {48, 28}};
        static const lv_point_t door[] = {{27, 52}, {27, 38}, {37, 38}, {37, 52}};
        lv_canvas_draw_line(canvas, roof, 3, &ld);
        lv_canvas_draw_line(canvas, body, 4, &ld);
        lv_canvas_draw_line(canvas, door, 4, &ld);
    } else if (index == 1) {
        /* 曲库: 双音符 */
        static const lv_point_t stem1[] = {{24, 46}, {24, 16}, {48, 12}, {48, 42}};
        static const lv_point_t beam[] = {{24, 24}, {48, 20}};
        lv_canvas_draw_line(canvas, stem1, 4, &ld);
        lv_canvas_draw_line(canvas, beam, 2, &ld);
        lv_canvas_draw_rect(canvas, 13, 41, 14, 11, &rd);
        lv_canvas_draw_rect(canvas, 37, 37, 14, 11, &rd);
    } else if (index == 3) {
        /* 播放: 圆环 + 居中播放三角 */
        lv_draw_arc_dsc_t ad;
        lv_draw_arc_dsc_init(&ad);
        ad.color = col;
        ad.width = 4;
        ad.rounded = 1;
        lv_canvas_draw_arc(canvas, 32, 32, 23, 0, 360, &ad);
        static const lv_point_t tri[] = {{26, 21}, {44, 32}, {26, 43}};
        rd.radius = 0;
        lv_canvas_draw_polygon(canvas, tri, 3, &rd);
    } else if (index == 2) {
        /* 设置: 三行现代调节滑块图标 */
        static const lv_point_t r1[] = {{12, 18}, {52, 18}};
        static const lv_point_t r2[] = {{12, 32}, {52, 32}};
        static const lv_point_t r3[] = {{12, 46}, {52, 46}};
        lv_canvas_draw_line(canvas, r1, 2, &ld);
        lv_canvas_draw_line(canvas, r2, 2, &ld);
        lv_canvas_draw_line(canvas, r3, 2, &ld);
        lv_canvas_draw_rect(canvas, 19, 13, 10, 10, &rd);
        lv_canvas_draw_rect(canvas, 37, 27, 10, 10, &rd);
        lv_canvas_draw_rect(canvas, 23, 41, 10, 10, &rd);
    }
}

static void set_active_navigation(int active) {
    active_navigation = active;
    for (int index = 0; index < 4; ++index) {
        if (!navigation_items[index]) continue;
        const bool selected = index == active;
        if (xr_display_is_landscape()) {
            lv_obj_set_style_radius(navigation_items[index], 28, 0);
            lv_obj_set_style_bg_color(navigation_items[index],
                                      lv_color_hex(selected ? 0x211e1a : 0x171513), 0);
            lv_obj_set_style_bg_opa(navigation_items[index], LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(navigation_items[index], selected ? 2 : 1, 0);
            lv_obj_set_style_border_color(navigation_items[index],
                                          lv_color_hex(selected ? 0xe5a24c : 0x211e1a), 0);
        } else {
            lv_obj_set_style_radius(navigation_items[index], 18, 0);
            lv_obj_set_style_bg_opa(navigation_items[index], LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(navigation_items[index], 0, 0);
        }
        lv_obj_set_style_bg_color(navigation_items[index],
                                  lv_color_hex(0x2e2a24), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(navigation_items[index],
                                LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_border_color(navigation_items[index],
                                      lv_color_hex(0xe5a24c), LV_STATE_PRESSED);
        lv_obj_set_style_text_color(navigation_marks[index],
                                    lv_color_hex(selected ? 0xf2c98a : 0x8a8275), 0);
        draw_nav_icon(index, selected ? 0xf2c98a : 0x9b9284);
        if (navigation_captions[index])
            lv_obj_set_style_text_color(navigation_captions[index],
                                        lv_color_hex(selected ? 0xf6f4ee : 0xb5ac9e), 0);
        if (navigation_underlines[index]) {
            if (selected)
                lv_obj_clear_flag(navigation_underlines[index], LV_OBJ_FLAG_HIDDEN);
            else
                lv_obj_add_flag(navigation_underlines[index], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void open_music_page(lv_event_t *event) {
    (void)event;
    settings_visible = false;
    music_visible = true;
    set_active_navigation(3);
    if (xr_display_is_landscape()) {
        lv_obj_clear_flag(app_header, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(navigation_bar, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(app_header, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(navigation_bar, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_add_flag(settings_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(conversation_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(music_page, LV_OBJ_FLAG_HIDDEN);
    if (music_library_page)
        lv_obj_add_flag(music_library_page, LV_OBJ_FLAG_HIDDEN);
    last_music_poll_ms = monotonic_ms();
    lv_label_set_text(connection_label, "");
    lv_obj_add_flag(connection_label, LV_OBJ_FLAG_HIDDEN);
    fprintf(stderr, "[ui] page=music-native\n");
}

static void open_music_library(lv_event_t *event);

static void show_music_player(lv_event_t *event) {
    (void)event;
    open_music_page(NULL);
}

static void play_library_track(lv_event_t *event);

static int ma_track_source_bucket(const xr_music_track_t *track);

static lv_obj_t *build_music_track_row(unsigned long index) {
    static const uint32_t row_accents[] = {
        0xe5a24c, 0xe5a24c, 0xf2c98a
    };
    xr_music_track_t *track = &music_tracks[index];
    uint32_t accent = row_accents[index % 3];
    int list_w = music_library_list
        ? (int)lv_obj_get_style_width(music_library_list, LV_PART_MAIN) : 972;
    if (list_w < 600) list_w = 972;
    int row_w = list_w - 16;
    int row_h = 116;
    int y = (int)index * 128;
    lv_obj_t *row = panel(music_library_list, 0, y, row_w, row_h,
                          0x191714, 22);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_color(row, lv_color_hex(0x211e1a), 0);
    lv_obj_set_style_border_opa(row, LV_OPA_70, 0);

    lv_obj_t *badge = panel(row, 18, 20, 76, 76,
                            mix_color(0x191714, accent, 22), 20);
    lv_obj_set_style_border_width(badge, 1, 0);
    lv_obj_set_style_border_color(badge, lv_color_hex(accent), 0);
    lv_obj_set_style_border_opa(badge, LV_OPA_40, 0);
    lv_obj_t *note = label(badge, "♫", 0, 11, 76, title_font.font, accent);
    lv_obj_set_style_text_align(note, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *thumb = lv_canvas_create(row);
    lv_obj_remove_style_all(thumb);
    lv_obj_set_pos(thumb, 20, 22);
    lv_obj_set_size(thumb, XR_TRACK_THUMB_SIZE, XR_TRACK_THUMB_SIZE);
    lv_obj_set_style_radius(thumb, 18, 0);
    lv_obj_set_style_clip_corner(thumb, true, 0);
    lv_obj_clear_flag(thumb, LV_OBJ_FLAG_CLICKABLE);
    music_track_thumb_canvases[index] = thumb;
    music_track_thumb_loaded[index] = false;
    if (track->thumb_path[0] &&
        load_music_cover_from_path(track->thumb_path,
                                   music_track_thumb_pixels[index],
                                   XR_TRACK_THUMB_SIZE, XR_TRACK_THUMB_SIZE)) {
        lv_canvas_set_buffer(thumb, music_track_thumb_pixels[index],
                             XR_TRACK_THUMB_SIZE, XR_TRACK_THUMB_SIZE,
                             LV_IMG_CF_TRUE_COLOR_ALPHA);
        music_track_thumb_loaded[index] = true;
    } else {
        lv_obj_add_flag(thumb, LV_OBJ_FLAG_HIDDEN);
    }

    int text_w = row_w - 392;
    if (text_w < 260) text_w = 260;
    lv_obj_t *title = label(row, track->title, 114, 18, text_w,
                            title_font.font, 0xf3efe6);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_set_width(title, text_w);

    const char *artist = track->artist[0] ? track->artist : "歌手未知";
    const char *album = track->album[0] ? track->album : "专辑未知";
    char identity[XR_MUSIC_TEXT_CAP * 2 + 8];
    snprintf(identity, sizeof(identity), "%s  ·  %s", artist, album);
    lv_obj_t *metadata = label(row, identity, 114, 64, text_w,
                               body_font.font, 0xada496);
    lv_label_set_long_mode(metadata, LV_LABEL_LONG_DOT);
    lv_obj_set_width(metadata, text_w);

    /* Right side: compact colored source badge + duration chip */
    int src_x = row_w - 258;
    if (music_library_ma) {
        int bucket = ma_track_source_bucket(track);
        const char *src_short = bucket == 2 ? "QQ 音乐"
                              : (bucket == 3 ? "网易云"
                              : (bucket == 4 ? "本地" : "MA 曲库"));
        uint32_t src_color = bucket == 2 ? 0x4cd995
                           : (bucket == 3 ? 0xe06c65 : 0xe5a24c);
        lv_obj_t *src_chip = panel(row, src_x, 39, 112, 38,
                                   mix_color(0x171513, src_color, 18),
                                   LV_RADIUS_CIRCLE);
        lv_obj_set_style_border_width(src_chip, 1, 0);
        lv_obj_set_style_border_color(src_chip, lv_color_hex(src_color), 0);
        lv_obj_set_style_border_opa(src_chip, LV_OPA_50, 0);
        lv_obj_t *src_lbl = label(src_chip, src_short, 0, 2, 112, tag_font, src_color);
        lv_obj_set_style_text_align(src_lbl, LV_TEXT_ALIGN_CENTER, 0);
    } else if (track->format[0]) {
        lv_obj_t *fmt_chip = panel(row, src_x, 39, 112, 38,
                                   mix_color(0x171513, 0xe5a24c, 16),
                                   LV_RADIUS_CIRCLE);
        lv_obj_t *fmt_lbl = label(fmt_chip, track->format, 0, 2, 112, tag_font, 0xe5a24c);
        lv_obj_set_style_text_align(fmt_lbl, LV_TEXT_ALIGN_CENTER, 0);
    }

    char duration[16];
    if (track->duration_seconds > 0)
        snprintf(duration, sizeof(duration), "%d:%02d",
                 track->duration_seconds / 60, track->duration_seconds % 60);
    else
        snprintf(duration, sizeof(duration), "--:--");
    lv_obj_t *duration_chip = panel(row, row_w - 134, 39, 114, 38,
                                    0x211e1a, LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(duration_chip, 1, 0);
    lv_obj_set_style_border_color(duration_chip, lv_color_hex(0x2e2a24), 0);
    music_track_duration_labels[index] = label(duration_chip, duration, 0, 2,
                                                114, tag_font, 0xd6cfc2);
    lv_obj_set_style_text_align(music_track_duration_labels[index],
                                LV_TEXT_ALIGN_CENTER, 0);

    /* Playing highlight pill (shown on the active row) */
    lv_obj_t *playing_pill = panel(row, src_x, 39, 112, 38,
                                   0x4a3b26, LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(playing_pill, 1, 0);
    lv_obj_set_style_border_color(playing_pill, lv_color_hex(0xe5a24c), 0);
    lv_obj_t *playing_lbl = label(playing_pill, "♪ 播放中", 0, 2, 112, tag_font, 0xffc87a);
    lv_obj_set_style_text_align(playing_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(playing_pill, LV_OBJ_FLAG_HIDDEN);

    music_track_rows[index] = row;
    music_track_marks[index] = playing_pill;
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(row, lv_color_hex(0x2e2a24), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(row, lv_color_hex(0xe5a24c), LV_STATE_PRESSED);
    lv_obj_add_event_cb(row, play_library_track, LV_EVENT_CLICKED, track);
    return row;
}

static void play_library_track(lv_event_t *event) {
    if (music_seek_is_busy()) return;
    xr_music_track_t *track = lv_event_get_user_data(event);
    if (!track || track < music_tracks || track >= music_tracks + music_track_count)
        return;
    unsigned long selected = (unsigned long)(track - music_tracks);
    char response[XR_MUSIC_TEXT_CAP];
    if (music_library_ma) {
        if (xr_music_client_ma_play(track->id, response, sizeof(response)) == 0) {
            music_current_ma = true;
            snprintf(current_music_status, sizeof(current_music_status), "%s", response);
            set_music_library_connection(true);
            set_music_session_display(response, true);
            if (music_library_hint)
                lv_label_set_text(music_library_hint, "已发送到 Music Assistant · 队列由 MA 管理");
            show_music_player(NULL);
        } else if (music_library_hint) {
            lv_label_set_text(music_library_hint, response[0] ? response :
                              "MA 没有接受这首歌曲，请检查在线音乐源");
        }
        return;
    }
    music_current_ma = false;
    unsigned long queue_count = music_track_count < XR_MUSIC_QUEUE_CAP
        ? music_track_count : XR_MUSIC_QUEUE_CAP;
    unsigned long queue_start = selected > queue_count / 2
        ? selected - queue_count / 2 : 0;
    if (queue_start + queue_count > music_track_count)
        queue_start = music_track_count - queue_count;
    unsigned long queue_index = selected - queue_start;
    if (xr_music_client_play_queue(music_tracks + queue_start, queue_count,
                                   queue_index, response, sizeof(response)) == 0) {
        snprintf(current_music_status, sizeof(current_music_status), "%s", response);
        set_music_library_connection(true);
        set_music_session_display(response, true);
        if (music_library_hint)
            lv_label_set_text(music_library_hint, "已加入播放队列 · 最多连续播放 20 首");
        show_music_player(NULL);
    } else if (music_library_hint) {
        lv_label_set_text(music_library_hint, response[0] ? response :
                          "播放没有成功，请检查本机音乐服务");
    }
}

static void update_music_library_tabs(void) {
    lv_obj_t *tabs[] = {music_library_local_tab, music_library_ma_tab};
    for (int index = 0; index < 2; ++index) {
        if (!tabs[index]) continue;
        bool selected = (index == 1) == music_library_ma;
        lv_obj_set_style_bg_color(tabs[index],
            lv_color_hex(selected ? (index ? 0x2e2a24 : 0x3e3a35) : 0x191714), 0);
        lv_obj_set_style_border_color(tabs[index],
            lv_color_hex(selected ? (index ? 0xf2c98a : 0xe5a24c) : 0x2e2a24), 0);
        lv_obj_set_style_border_opa(tabs[index], selected ? LV_OPA_COVER : LV_OPA_50, 0);
        lv_obj_t *caption = lv_obj_get_child(tabs[index], 0);
        if (caption)
            lv_obj_set_style_text_color(caption,
                lv_color_hex(selected ? (index ? 0xf2c98a : 0xffd49a) : 0xb5ac9e), 0);
    }
}

static void open_music_library(lv_event_t *event);

static int ma_track_source_bucket(const xr_music_track_t *track) {
    if (!track) return 4;
    if (strstr(track->source, "QQ") || strstr(track->id, "qqmusic") ||
        strstr(track->id, "QQMUSIC"))
        return 2;
    if (strstr(track->source, "网易") || strstr(track->id, "netease") ||
        strstr(track->id, "cloudmusic"))
        return 3;
    if (strstr(track->source, "本地") || strstr(track->id, "filesystem") ||
        strncmp(track->id, "file:", 5) == 0)
        return 4;
    return 0;
}

static bool music_track_matches_filter(const xr_music_track_t *track) {
    if (!music_library_ma || music_library_source_filter == 0 ||
        music_library_source_filter == 1)
        return true;
    return ma_track_source_bucket(track) == music_library_source_filter;
}

static void update_music_filter_pills(void) {
    bool show_pills = music_library_ma && music_library_online;
    for (int i = 0; i < 5; ++i) {
        if (!music_library_filter_pills[i]) continue;
        if (!show_pills) {
            lv_obj_add_flag(music_library_filter_pills[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(music_library_filter_pills[i], LV_OBJ_FLAG_HIDDEN);
        bool active = (i == music_library_source_filter);
        lv_obj_set_style_bg_color(music_library_filter_pills[i],
                                  lv_color_hex(active ? 0x2e2a24 : 0x191714), 0);
        lv_obj_set_style_border_color(music_library_filter_pills[i],
                                      lv_color_hex(active ? 0xe5a24c : 0x332e27), 0);
        lv_obj_t *cap = lv_obj_get_child(music_library_filter_pills[i], 0);
        if (cap)
            lv_obj_set_style_text_color(cap, lv_color_hex(active ? 0xf3efe6 : 0xada496), 0);
    }
    if (music_library_local_tab && music_library_ma_tab) {
        if (show_pills) {
            lv_obj_add_flag(music_library_local_tab, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(music_library_ma_tab, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_clear_flag(music_library_local_tab, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(music_library_ma_tab, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void rebuild_filtered_music_rows(void);
static void load_ma_playlists_view(void);
static void load_ma_playlist_tracks_view(const char *uri, const char *name);
static lv_obj_t *button(lv_obj_t *parent, const char *text, int position_x, int position_y,
                        int width, lv_event_cb_t callback, void *user_data);

static void play_ma_playlist_uri_direct(const char *uri) {
    if (!uri || !*uri || music_seek_is_busy()) return;
    char response[XR_MUSIC_TEXT_CAP];
    if (xr_music_client_ma_play(uri, response, sizeof(response)) == 0) {
        music_current_ma = true;
        snprintf(current_music_status, sizeof(current_music_status), "%s", response);
        set_music_library_connection(true);
        set_music_session_display(response, true);
        if (music_library_hint)
            lv_label_set_text(music_library_hint, "已开始连续播放歌单 · 队列由 MA 管理");
        show_music_player(NULL);
    } else if (music_library_hint) {
        lv_label_set_text(music_library_hint, response[0] ? response
                          : "歌单播放失败，请检查 Music Assistant");
    }
}

static void play_ma_playlist_btn_clicked(lv_event_t *event) {
    lv_event_stop_bubbling(event);
    const char *uri = lv_event_get_user_data(event);
    play_ma_playlist_uri_direct(uri);
}

static void play_active_playlist_clicked(lv_event_t *event) {
    (void)event;
    play_ma_playlist_uri_direct(ma_active_playlist_uri);
}

static void open_ma_playlist_row_clicked(lv_event_t *event) {
    xr_music_track_t *pl = lv_event_get_user_data(event);
    if (!pl || pl < music_tracks || pl >= music_tracks + music_track_count)
        return;
    char uri_copy[512];
    char name_copy[XR_MUSIC_TEXT_CAP];
    snprintf(uri_copy, sizeof(uri_copy), "%s", pl->id);
    snprintf(name_copy, sizeof(name_copy), "%s", pl->title);
    music_library_page_num = 0;
    load_ma_playlist_tracks_view(uri_copy, name_copy);
}

static void back_to_ma_playlists_clicked(lv_event_t *event) {
    (void)event;
    music_library_page_num = 0;
    load_ma_playlists_view();
}

static void music_page_prev_clicked(lv_event_t *event) {
    (void)event;
    if (music_library_page_num <= 0) return;
    music_library_page_num--;
    open_music_library(NULL);
    if (music_library_list)
        lv_obj_scroll_to_y(music_library_list, 0, LV_ANIM_OFF);
}

static void music_page_next_clicked(lv_event_t *event) {
    (void)event;
    if (!music_library_has_more) return;
    music_library_page_num++;
    open_music_library(NULL);
    if (music_library_list)
        lv_obj_scroll_to_y(music_library_list, 0, LV_ANIM_OFF);
}

static void append_music_pagination_bar(int y) {
    if (!music_library_list || !music_library_ma) return;
    if (music_library_page_num == 0 && !music_library_has_more) return;
    int list_w = (int)lv_obj_get_style_width(music_library_list, LV_PART_MAIN);
    if (list_w < 600) list_w = 972;
    int bar_w = list_w - 16;
    lv_obj_t *bar = panel(music_library_list, 0, y + 6, bar_w, 72, 0x171513, 20);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_color(bar, lv_color_hex(0x332e27), 0);

    lv_obj_t *prev = button(bar, "← 上一页", 14, 10, 168,
                            music_page_prev_clicked, NULL);
    lv_obj_set_height(prev, 52);
    lv_obj_set_style_radius(prev, 18, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(prev, 0), body_font.font, 0);
    if (music_library_page_num <= 0)
        lv_obj_add_state(prev, LV_STATE_DISABLED);

    char page_text[32];
    snprintf(page_text, sizeof(page_text), "第 %d 页", music_library_page_num + 1);
    lv_obj_t *pg_lbl = label(bar, page_text, 200, 19, bar_w - 400,
                             body_font.font, 0xd6cfc2);
    lv_obj_set_style_text_align(pg_lbl, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *next = button(bar, "下一页 →", bar_w - 182, 10, 168,
                            music_page_next_clicked, NULL);
    lv_obj_set_height(next, 52);
    lv_obj_set_style_radius(next, 18, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(next, 0), body_font.font, 0);
    if (!music_library_has_more)
        lv_obj_add_state(next, LV_STATE_DISABLED);
}

static lv_obj_t *build_music_playlist_row(unsigned long index) {
    static const uint32_t pl_accents[] = { 0xf2c98a, 0x4cd995, 0xe5a24c };
    xr_music_track_t *pl = &music_tracks[index];
    uint32_t accent = pl_accents[index % 3];
    int list_w = music_library_list
        ? (int)lv_obj_get_style_width(music_library_list, LV_PART_MAIN) : 972;
    if (list_w < 600) list_w = 972;
    int row_w = list_w - 16;
    int row_h = 116;
    lv_obj_t *row = panel(music_library_list, 0, (lv_coord_t)(index * 128), row_w, row_h,
                          0x191714, 22);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_color(row, lv_color_hex(0x211e1a), 0);
    lv_obj_set_style_border_opa(row, LV_OPA_70, 0);

    lv_obj_t *badge = panel(row, 18, 20, 76, 76,
                            mix_color(0x191714, accent, 24), 20);
    lv_obj_set_style_border_width(badge, 1, 0);
    lv_obj_set_style_border_color(badge, lv_color_hex(accent), 0);
    lv_obj_set_style_border_opa(badge, LV_OPA_50, 0);
    lv_obj_t *icon = label(badge, "☰", 0, 12, 76, title_font.font, accent);
    lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *thumb = lv_canvas_create(row);
    lv_obj_remove_style_all(thumb);
    lv_obj_set_pos(thumb, 20, 22);
    lv_obj_set_size(thumb, XR_TRACK_THUMB_SIZE, XR_TRACK_THUMB_SIZE);
    lv_obj_set_style_radius(thumb, 18, 0);
    lv_obj_set_style_clip_corner(thumb, true, 0);
    lv_obj_clear_flag(thumb, LV_OBJ_FLAG_CLICKABLE);
    music_track_thumb_canvases[index] = thumb;
    music_track_thumb_loaded[index] = false;
    if (pl->thumb_path[0] &&
        load_music_cover_from_path(pl->thumb_path,
                                   music_track_thumb_pixels[index],
                                   XR_TRACK_THUMB_SIZE, XR_TRACK_THUMB_SIZE)) {
        lv_canvas_set_buffer(thumb, music_track_thumb_pixels[index],
                             XR_TRACK_THUMB_SIZE, XR_TRACK_THUMB_SIZE,
                             LV_IMG_CF_TRUE_COLOR_ALPHA);
        music_track_thumb_loaded[index] = true;
    } else {
        lv_obj_add_flag(thumb, LV_OBJ_FLAG_HIDDEN);
    }

    int text_w = row_w - 412;
    if (text_w < 240) text_w = 240;
    lv_obj_t *title = label(row, pl->title, 114, 18, text_w,
                            title_font.font, 0xf3efe6);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_set_width(title, text_w);

    char sub[XR_MUSIC_TEXT_CAP + 48];
    snprintf(sub, sizeof(sub), "%s  ·  点击查看曲目",
             pl->artist[0] ? pl->artist : "MA 歌单");
    lv_obj_t *meta = label(row, sub, 114, 64, text_w, body_font.font, 0xada496);
    lv_label_set_long_mode(meta, LV_LABEL_LONG_DOT);
    lv_obj_set_width(meta, text_w);

    int bucket = ma_track_source_bucket(pl);
    const char *src_short = bucket == 2 ? "QQ 音乐"
                          : (bucket == 3 ? "网易云"
                          : (strstr(pl->source, "智能") ? "MA 智能" : "歌单"));
    uint32_t src_color = bucket == 2 ? 0x4cd995
                       : (bucket == 3 ? 0xe06c65 : 0xf2c98a);
    lv_obj_t *src_chip = panel(row, row_w - 278, 39, 112, 38,
                               mix_color(0x171513, src_color, 18),
                               LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(src_chip, 1, 0);
    lv_obj_set_style_border_color(src_chip, lv_color_hex(src_color), 0);
    lv_obj_set_style_border_opa(src_chip, LV_OPA_50, 0);
    lv_obj_t *src_lbl = label(src_chip, src_short, 0, 2, 112, tag_font, src_color);
    lv_obj_set_style_text_align(src_lbl, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *play_btn = button(row, "▶ 播放", row_w - 152, 28, 132,
                                play_ma_playlist_btn_clicked, pl->id);
    lv_obj_set_height(play_btn, 60);
    lv_obj_set_style_radius(play_btn, 22, 0);
    lv_obj_set_style_bg_color(play_btn, lv_color_hex(0x2d2418), 0);
    lv_obj_set_style_border_color(play_btn, lv_color_hex(0xe5a24c), 0);
    lv_obj_set_style_text_font(lv_obj_get_child(play_btn, 0), body_font.font, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(play_btn, 0), lv_color_hex(0xf3efe6), 0);

    music_track_rows[index] = row;
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(row, lv_color_hex(0x2e2a24), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(row, lv_color_hex(0xe5a24c), LV_STATE_PRESSED);
    lv_obj_add_event_cb(row, open_ma_playlist_row_clicked, LV_EVENT_CLICKED, pl);
    return row;
}

static void load_ma_playlists_view(void) {
    if (!music_library_list) return;
    ma_playlist_view = 1;
    ma_active_playlist_uri[0] = '\0';
    ma_active_playlist_name[0] = '\0';
    unsigned long count = 0;
    int has_more = 0;
    char err[XR_MUSIC_TEXT_CAP] = {0};
    int rc = xr_music_client_ma_playlists_page(music_library_page_num,
                                               music_tracks, XR_MUSIC_LIBRARY_CAP,
                                               &count, &has_more, err, sizeof(err));
    clear_music_track_widgets();
    lv_obj_clean(music_library_list);
    if (rc == 0) {
        music_track_count = count;
        music_library_has_more = has_more;
        if (count == 0) {
            lv_label_set_text(music_library_hint, "MA 歌单 · 暂无歌单");
            lv_label_set_text(music_empty_title, "Music Assistant 暂无歌单");
            lv_label_set_text(music_empty_detail, "在 Music Assistant 中同步 QQ 音乐或网易云歌单后刷新。");
            lv_obj_clear_flag(music_empty_card, LV_OBJ_FLAG_HIDDEN);
        } else {
            char summary[160];
            snprintf(summary, sizeof(summary),
                     "MA 歌单 · 第 %d 页（%lu 个） · 点歌单看曲目，点播放直接顺播",
                     music_library_page_num + 1, count);
            lv_label_set_text(music_library_hint, summary);
            lv_obj_add_flag(music_empty_card, LV_OBJ_FLAG_HIDDEN);
            for (unsigned long i = 0; i < count; ++i)
                build_music_playlist_row(i);
            append_music_pagination_bar((int)(count * 128));
        }
    } else {
        music_track_count = 0;
        music_library_has_more = 0;
        lv_label_set_text(music_library_hint, err[0] ? err : "读取 MA 歌单失败");
        lv_label_set_text(music_empty_title, "暂时无法读取歌单");
        lv_label_set_text(music_empty_detail, err[0] ? err : "请检查 Music Assistant 服务连接后重试。");
        lv_obj_clear_flag(music_empty_card, LV_OBJ_FLAG_HIDDEN);
    }
}

static void load_ma_playlist_tracks_view(const char *uri, const char *name) {
    if (!music_library_list || !uri || !*uri) return;
    ma_playlist_view = 2;
    snprintf(ma_active_playlist_uri, sizeof(ma_active_playlist_uri), "%s", uri);
    snprintf(ma_active_playlist_name, sizeof(ma_active_playlist_name), "%s",
             (name && *name) ? name : "歌单");
    unsigned long count = 0;
    int has_more = 0;
    char err[XR_MUSIC_TEXT_CAP] = {0};
    int rc = xr_music_client_ma_playlist_tracks_page(ma_active_playlist_uri,
                                                     music_library_page_num,
                                                     music_tracks, XR_MUSIC_LIBRARY_CAP,
                                                     &count, &has_more, err, sizeof(err));
    clear_music_track_widgets();
    lv_obj_clean(music_library_list);
    if (rc == 0) {
        music_track_count = count;
        music_library_has_more = has_more;
        char summary[XR_MUSIC_TEXT_CAP + 128];
        snprintf(summary, sizeof(summary),
                 "歌单「%s」 · 第 %d 页（%lu 首） · 点击任意曲目自动顺播",
                 ma_active_playlist_name, music_library_page_num + 1, count);
        lv_label_set_text(music_library_hint, summary);
        lv_obj_add_flag(music_empty_card, LV_OBJ_FLAG_HIDDEN);
        rebuild_filtered_music_rows();
        if (count == 0) {
            lv_label_set_text(music_empty_title, "该歌单暂无歌曲");
            lv_label_set_text(music_empty_detail, "点击上方「← 返回歌单」切换其他歌单。");
            lv_obj_clear_flag(music_empty_card, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        music_track_count = 0;
        music_library_has_more = 0;
        lv_label_set_text(music_library_hint, err[0] ? err : "读取歌单曲目失败");
        lv_label_set_text(music_empty_title, "暂时无法读取歌单曲目");
        lv_label_set_text(music_empty_detail, err[0] ? err : "请返回歌单列表重试。");
        lv_obj_clear_flag(music_empty_card, LV_OBJ_FLAG_HIDDEN);
    }
}

static void select_music_source_filter(lv_event_t *event) {
    int filter = (int)(intptr_t)lv_event_get_user_data(event);
    if (filter < 0 || filter > 4) filter = 0;
    int prev_playlist_view = ma_playlist_view;
    music_library_source_filter = filter;
    music_library_page_num = 0;
    update_music_filter_pills();
    if (filter == 1) {
        load_ma_playlists_view();
        return;
    }
    if (prev_playlist_view != 0) {
        ma_playlist_view = 0;
        open_music_library(NULL);
        return;
    }
    rebuild_filtered_music_rows();
}

static void select_local_music_library(lv_event_t *event) {
    (void)event;
    music_library_user_selected = true;
    music_library_ma = false;
    music_library_source_filter = 0;
    ma_playlist_view = 0;
    update_music_library_tabs();
    update_music_filter_pills();
    open_music_library(NULL);
}

static void select_ma_music_library(lv_event_t *event) {
    (void)event;
    music_library_user_selected = true;
    music_library_ma = true;
    ma_playlist_view = 0;
    update_music_library_tabs();
    update_music_filter_pills();
    open_music_library(NULL);
}

static void rebuild_filtered_music_rows(void) {
    if (!music_library_list) return;
    clear_music_track_widgets();
    lv_obj_clean(music_library_list);
    int y_offset = 0;
    if (music_library_ma && ma_playlist_view == 2) {
        int list_w = (int)lv_obj_get_style_width(music_library_list, LV_PART_MAIN);
        if (list_w < 600) list_w = 972;
        int hdr_w = list_w - 16;
        lv_obj_t *hdr = panel(music_library_list, 0, 0, hdr_w, 72, 0x211e1a, 20);
        lv_obj_set_style_border_width(hdr, 1, 0);
        lv_obj_set_style_border_color(hdr, lv_color_hex(0x3d362d), 0);
        lv_obj_t *back_btn = button(hdr, "← 返回歌单", 12, 10, 176,
                                    back_to_ma_playlists_clicked, NULL);
        lv_obj_set_height(back_btn, 52);
        lv_obj_set_style_radius(back_btn, 18, 0);
        lv_obj_set_style_text_font(lv_obj_get_child(back_btn, 0), body_font.font, 0);

        int title_w = hdr_w - 392;
        if (title_w < 160) title_w = 160;
        lv_obj_t *pl_title = label(hdr, ma_active_playlist_name, 204, 18, title_w,
                                   title_font.font, 0xf3efe6);
        lv_label_set_long_mode(pl_title, LV_LABEL_LONG_DOT);
        lv_obj_set_width(pl_title, title_w);

        lv_obj_t *play_all = button(hdr, "▶ 播放歌单", hdr_w - 178, 10, 166,
                                    play_active_playlist_clicked, NULL);
        lv_obj_set_height(play_all, 52);
        lv_obj_set_style_radius(play_all, 18, 0);
        lv_obj_set_style_bg_color(play_all, lv_color_hex(0x2d2418), 0);
        lv_obj_set_style_border_color(play_all, lv_color_hex(0xe5a24c), 0);
        lv_obj_set_style_text_font(lv_obj_get_child(play_all, 0), body_font.font, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(play_all, 0), lv_color_hex(0xf3efe6), 0);
        y_offset = 84;
    }
    unsigned long shown = 0;
    for (unsigned long i = 0; i < music_track_count; ++i) {
        if (!music_track_matches_filter(&music_tracks[i]))
            continue;
        lv_obj_t *row = build_music_track_row(i);
        if (row)
            lv_obj_set_y(row, (lv_coord_t)(y_offset + (int)(shown * 128)));
        shown++;
    }
    if (shown == 0 && music_track_count > 0) {
        lv_label_set_text(music_empty_title, "当前筛选来源暂无歌曲");
        lv_label_set_text(music_empty_detail, "切换上方筛选胶囊查看其他音乐源，或点击「全部」。");
        lv_obj_clear_flag(music_empty_card, LV_OBJ_FLAG_HIDDEN);
    } else if (shown > 0) {
        lv_obj_add_flag(music_empty_card, LV_OBJ_FLAG_HIDDEN);
        append_music_pagination_bar(y_offset + (int)(shown * 128));
    }
}

static void open_music_library(lv_event_t *event) {
    (void)event;
    if (!music_library_page || music_seek_is_busy()) return;
    music_visible = true;
    set_active_navigation(1);
    settings_visible = false;
    lv_obj_clear_flag(app_header, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(navigation_bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(settings_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(conversation_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(music_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(connection_label, LV_OBJ_FLAG_HIDDEN);
    last_music_poll_ms = monotonic_ms();
    if (!music_library_user_selected) {
        pthread_mutex_lock(&music_ma_cache_mutex);
        bool ma_ready = music_ma_status_cache_ready;
        pthread_mutex_unlock(&music_ma_cache_mutex);
        if (ma_ready)
            music_library_ma = true;
    }
    unsigned long count = 0;
    char ma_library_error[XR_MUSIC_TEXT_CAP] = {0};
    update_music_library_tabs();
    update_music_filter_pills();
    if (music_library_ma && music_library_source_filter == 1) {
        set_music_library_connection(true);
        update_music_filter_pills();
        if (ma_playlist_view == 2 && ma_active_playlist_uri[0])
            load_ma_playlist_tracks_view(ma_active_playlist_uri, ma_active_playlist_name);
        else
            load_ma_playlists_view();
        lv_obj_add_flag(music_page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(music_library_page, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    ma_playlist_view = 0;
    int has_more = 0;
    int library_result = music_library_ma
        ? xr_music_client_ma_library_page(music_library_page_num, music_tracks,
                                          XR_MUSIC_LIBRARY_CAP, &count, &has_more,
                                          ma_library_error, sizeof(ma_library_error))
        : xr_music_client_library(music_tracks, XR_MUSIC_LIBRARY_CAP, &count);
    music_library_has_more = music_library_ma ? has_more : 0;
    if (library_result == 0 && count == 0 && !music_library_ma && !music_library_user_selected) {
        unsigned long ma_count = 0;
        char fallback_err[XR_MUSIC_TEXT_CAP] = {0};
        if (xr_music_client_ma_library(music_tracks, XR_MUSIC_LIBRARY_CAP, &ma_count,
                                       fallback_err, sizeof(fallback_err)) == 0 && ma_count > 0) {
            music_library_ma = true;
            count = ma_count;
            update_music_library_tabs();
            update_music_filter_pills();
        }
    }
    if (library_result == 0) {
        music_track_count = count;
        set_music_library_connection(true);
        update_music_filter_pills();
        bool has_track = strstr(current_music_status, "正在播放") != NULL ||
                         strstr(current_music_status, "已暂停") != NULL;
        set_music_controls(true, has_track);
        clear_music_track_widgets();
        lv_obj_clean(music_library_list);
        if (count == 0) {
            lv_label_set_text(music_library_hint, music_library_ma
                ? "MA 曲库 · 可在 Music Assistant 中配置 QQ 音乐、网易云等音乐源"
                : "本地曲库 · 设备文件与手机上传歌曲");
            lv_label_set_text(music_empty_title, music_library_ma
                ? "Music Assistant 曲库暂无歌曲" : "本地曲库还没有歌曲");
            lv_label_set_text(music_empty_detail, music_library_ma
                ? "先在 Music Assistant 添加并配置音乐源，\n再刷新曲库。手机端可继续管理完整曲库。"
                : "把歌曲放进本机曲库，或从手机音乐管理页上传，\n完成后刷新这里即可播放。");
            lv_obj_clear_flag(music_empty_card, LV_OBJ_FLAG_HIDDEN);
        } else {
            char summary[96];
            if (music_library_ma)
                snprintf(summary, sizeof(summary),
                         "Music Assistant · 已加载 %lu 首在线歌曲 · 队列由 MA 管理", count);
            else
                snprintf(summary, sizeof(summary),
                         "%lu 首歌曲 · 点击播放，后续曲目自动排队", count);
            lv_label_set_text(music_library_hint, summary);
            lv_obj_add_flag(music_empty_card, LV_OBJ_FLAG_HIDDEN);
            rebuild_filtered_music_rows();
        }
    } else {
        music_track_count = 0;
        set_music_library_connection(false);
        update_music_filter_pills();
        clear_music_track_widgets();
        lv_obj_clean(music_library_list);
        lv_label_set_text(music_library_hint, music_library_ma
                          ? (ma_library_error[0] ? "Music Assistant 连接需要处理"
                                                 : "Music Assistant 暂时没有响应")
                          : "本机音乐服务未连接");
        lv_label_set_text(music_empty_title, music_library_ma
                          ? (ma_library_error[0] ? "Music Assistant 连接失败"
                                                 : "暂时无法连接 Music Assistant")
                          : "暂时无法连接本地音乐服务");
        lv_label_set_text(music_empty_detail, music_library_ma
            ? (ma_library_error[0] ? ma_library_error
                                   : "检查 MA 服务、登录令牌和在线音乐源，\n再刷新曲库。小瑞语音仍可正常使用。")
            : "本机音乐服务暂时没有响应。请稍后刷新；\n小瑞语音仍可正常使用。");
        lv_obj_clear_flag(music_empty_card, LV_OBJ_FLAG_HIDDEN);
        set_music_controls(false, false);
    }
    lv_obj_add_flag(music_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(music_library_page, LV_OBJ_FLAG_HIDDEN);
}

static void music_action(const char *action, int value) {
    if (music_seek_is_busy()) return;
    char response[XR_MUSIC_TEXT_CAP];
    int result = music_current_ma
        ? xr_music_client_ma_request(action, value, response, sizeof(response))
        : xr_music_client_request(action, value, response, sizeof(response));
    if (result == 0) {
        bool track_was_loaded = music_response_has_track(current_music_status);
        bool has_track = track_was_loaded || strcmp(action, "pause") == 0 ||
                         strcmp(action, "resume") == 0 ||
                         strstr(response, "正在播放") != NULL ||
                         strstr(response, "已暂停") != NULL;
        set_music_controls(true, has_track);
        set_music_library_connection(true);
        if (strcmp(action, "pause") == 0) {
            snprintf(current_music_status, sizeof(current_music_status), "已暂停");
            if (music_status_label) lv_label_set_text(music_status_label, "音乐已暂停");
            if (music_home_state_label) lv_label_set_text(music_home_state_label, "已暂停");
            if (home_playing_status) lv_label_set_text(home_playing_status, "已暂停");
            if (home_playing_detail) lv_label_set_text(home_playing_detail,
                music_current_ma ? "Music Assistant · 等待继续播放" : "Snapcast · 等待继续播放");
            if (music_subtitle_label) lv_label_set_text(music_subtitle_label,
                music_current_ma ? "Music Assistant · 等待继续播放" : "Snapcast · 等待继续播放");
            set_music_play_icon(false);
        } else if (strcmp(action, "resume") == 0) {
            snprintf(current_music_status, sizeof(current_music_status), "正在播放");
            if (music_status_label) lv_label_set_text(music_status_label, "音乐继续播放");
            if (music_home_state_label) lv_label_set_text(music_home_state_label, "正在播放");
            if (home_playing_status) lv_label_set_text(home_playing_status, "正在播放");
            if (home_playing_detail) lv_label_set_text(home_playing_detail,
                music_current_ma ? "Music Assistant · Snapcast 多房间同步" : "Snapcast · 多房间同步播放");
            if (music_subtitle_label) lv_label_set_text(music_subtitle_label,
                music_current_ma ? "Music Assistant · Snapcast 多房间同步" : "Snapcast · 多房间同步播放");
            set_music_play_icon(true);
        } else if (strcmp(action, "next") == 0 || strcmp(action, "previous") == 0) {
            if (refresh_music_status_from_service() == 0) {
                set_music_library_connection(true);
            } else if (music_status_label) {
                lv_label_set_text(music_status_label, "曲目已切换，正在读取播放状态…");
            }
        } else if (strcmp(action, "seek") == 0) {
            char elapsed[32];
            format_music_time(value, elapsed, sizeof(elapsed));
            if (music_elapsed_label) lv_label_set_text(music_elapsed_label, elapsed);
            if (music_status_label) lv_label_set_text(music_status_label, "已跳转到所选位置");
        } else if (music_status_label) {
            lv_label_set_text(music_status_label, "音乐音量已更新");
        }
    } else if (music_status_label) {
        lv_label_set_text(music_status_label, response[0] ? response :
                          "操作未完成 · 正在重新确认音乐状态");
    }
}

static void set_music_controls(bool service_available, bool has_track) {
    lv_obj_t *transport[] = {music_previous_button, music_next_button,
                             music_toggle_button};
    for (unsigned int index = 0; index < sizeof(transport) / sizeof(transport[0]); ++index) {
        if (!transport[index]) continue;
        if (service_available && has_track)
            lv_obj_clear_state(transport[index], LV_STATE_DISABLED);
        else
            lv_obj_add_state(transport[index], LV_STATE_DISABLED);
    }
    if (music_volume_slider) {
        if (service_available)
            lv_obj_clear_state(music_volume_slider, LV_STATE_DISABLED);
        else
            lv_obj_add_state(music_volume_slider, LV_STATE_DISABLED);
    }
    update_music_transport_icons();
}

static void toggle_orientation(lv_event_t *event) {
    (void)event;
    if (demo)
        return;
    const char *script = getenv("XR_UI_ROTATE_SCRIPT");
    if (!script || !*script)
        script = "/data/xiaorui-ui/rotate-screen.sh";
    if (access(script, X_OK) != 0) {
        fprintf(stderr, "[ui] rotate script unavailable: %s\n", script);
        return;
    }
    const char *target = xr_display_is_landscape() ? "portrait" : "landscape";
    if (orientation_toggle) {
        lv_obj_t *cap = lv_obj_get_child(orientation_toggle, 0);
        if (cap)
            lv_label_set_text(cap, "正在切换…");
        lv_obj_add_state(orientation_toggle, LV_STATE_DISABLED);
    }
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        execl(script, script, target, (char *)NULL);
        _exit(127);
    }
}

static void update_settings_diagnostics_layout(void) {
    if (!settings_device_card || !memory_caption || !uptime_caption || !platform_label)
        return;
    if (xr_display_is_landscape()) {
        int card_h = diagnostics_expanded ? 484 : 382;
        lv_obj_set_height(settings_device_card, card_h);
        lv_obj_set_pos(memory_caption, 36, 322);
        lv_obj_set_pos(memory_label, 240, 322);
        lv_obj_set_pos(uptime_caption, 36, 374);
        lv_obj_set_pos(uptime_label, 240, 374);
        lv_obj_set_pos(platform_label, 36, 428);
        if (settings_exit_button)
            lv_obj_set_y(settings_exit_button, 514 + card_h + 20);
        if (settings_page)
            lv_obj_scroll_to_y(settings_page, diagnostics_expanded ? 180 : 0, LV_ANIM_OFF);
    } else {
        lv_obj_set_height(settings_device_card, 550);
        lv_obj_set_pos(memory_caption, 40, 394);
        lv_obj_set_pos(memory_label, 320, 394);
        lv_obj_set_pos(uptime_caption, 40, 446);
        lv_obj_set_pos(uptime_label, 320, 446);
        lv_obj_set_pos(platform_label, 40, 492);
        if (settings_exit_button)
            lv_obj_set_y(settings_exit_button, 2260);
    }
}

static void toggle_diagnostics(lv_event_t *event) {
    (void)event;
    diagnostics_expanded = !diagnostics_expanded;
    lv_obj_t *fields[] = {memory_caption, memory_label, uptime_caption,
                          uptime_label, platform_label};
    for (unsigned int index = 0; index < sizeof(fields) / sizeof(fields[0]); ++index) {
        if (!fields[index]) continue;
        if (diagnostics_expanded)
            lv_obj_clear_flag(fields[index], LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(fields[index], LV_OBJ_FLAG_HIDDEN);
    }
    if (diagnostics_toggle)
        lv_label_set_text(lv_obj_get_child(diagnostics_toggle, 0),
                          diagnostics_expanded ? "收起运行信息" : "显示运行信息");
    update_settings_diagnostics_layout();
}

static void music_previous(lv_event_t *event) { (void)event; music_action("previous", 0); }
static void music_next(lv_event_t *event) { (void)event; music_action("next", 0); }

static void music_shuffle_clicked(lv_event_t *event) {
    (void)event;
    if (!music_current_ma || music_seek_is_busy()) return;
    char response[XR_MUSIC_TEXT_CAP] = {0};
    if (xr_music_client_ma_request("shuffle_toggle", 0, response, sizeof(response)) == 0) {
        music_ma_shuffle_enabled = !music_ma_shuffle_enabled;
        update_music_mode_buttons();
        if (music_status_label && response[0])
            lv_label_set_text(music_status_label, response);
    }
}

static void music_repeat_clicked(lv_event_t *event) {
    (void)event;
    if (!music_current_ma || music_seek_is_busy()) return;
    char response[XR_MUSIC_TEXT_CAP] = {0};
    if (xr_music_client_ma_request("repeat_cycle", 0, response, sizeof(response)) == 0) {
        if (strcmp(music_ma_repeat_mode, "off") == 0)
            snprintf(music_ma_repeat_mode, sizeof(music_ma_repeat_mode), "all");
        else if (strcmp(music_ma_repeat_mode, "all") == 0)
            snprintf(music_ma_repeat_mode, sizeof(music_ma_repeat_mode), "one");
        else
            snprintf(music_ma_repeat_mode, sizeof(music_ma_repeat_mode), "off");
        update_music_mode_buttons();
        if (music_status_label && response[0])
            lv_label_set_text(music_status_label, response);
    }
}

static void music_toggle(lv_event_t *event) {
    (void)event;
    if (strstr(current_music_status, "已暂停"))
        music_action("resume", 0);
    else if (strstr(current_music_status, "正在播放"))
        music_action("pause", 0);
    else if (music_status_label)
        lv_label_set_text(music_status_label, "请先从手机曲库选择音乐并开始播放");
}

static void music_volume_changed(lv_event_t *event) {
    (void)event;
    if (!music_volume_slider || lv_obj_has_state(music_volume_slider, LV_STATE_DISABLED))
        return;
    music_volume = lv_slider_get_value(music_volume_slider);
    if (music_volume_percent_label) {
        char value[16];
        snprintf(value, sizeof(value), "%d%%", music_volume);
        lv_label_set_text(music_volume_percent_label, value);
    }
    music_action("volume_set", music_volume);
}

static int music_seek_target_seconds(double duration, int slider_value) {
    if (duration <= 0.0) return 0;
    if (slider_value < 0) slider_value = 0;
    if (slider_value > 1000) slider_value = 1000;
    int target = (int)(duration * (double)slider_value / 1000.0 + 0.5);
    int last_seekable_second = (int)ceil(duration) - 1;
    if (last_seekable_second < 0) last_seekable_second = 0;
    if (target > last_seekable_second) target = last_seekable_second;
    return target;
}

typedef struct {
    int target;
    bool is_ma;
} music_seek_job_t;

static void *music_seek_worker(void *argument) {
    music_seek_job_t *job = argument;
    char response[XR_MUSIC_TEXT_CAP] = {0};
    int result = job->is_ma
        ? xr_music_client_ma_request("seek", job->target, response, sizeof(response))
        : xr_music_client_request("seek", job->target, response, sizeof(response));
    xr_music_status_t status = {0};
    bool has_status = job->is_ma
        ? (xr_music_client_ma_status(&status) == 0)
        : (xr_music_client_status(&status) == 0);
    pthread_mutex_lock(&music_seek_mutex);
    music_seek_result = result;
    music_seek_has_status = has_status;
    if (has_status) music_seek_status = status;
    snprintf(music_seek_response, sizeof(music_seek_response), "%s",
             response[0] ? response : "定位失败，请稍后重试");
    music_seek_completed = true;
    pthread_mutex_unlock(&music_seek_mutex);
    free(job);
    return NULL;
}

static int music_seek_start_async(int target) {
    music_seek_job_t *job = malloc(sizeof(*job));
    if (!job) return -1;
    job->target = target;
    job->is_ma = music_current_ma;
    pthread_mutex_lock(&music_seek_mutex);
    if (music_seek_pending) {
        pthread_mutex_unlock(&music_seek_mutex);
        free(job);
        return 1;
    }
    music_seek_pending = true;
    music_seek_uncertain = false;
    music_seek_completed = false;
    music_seek_has_status = false;
    pthread_mutex_unlock(&music_seek_mutex);

    pthread_t worker;
    int result = pthread_create(&worker, NULL, music_seek_worker, job);
    if (result != 0) {
        pthread_mutex_lock(&music_seek_mutex);
        music_seek_pending = false;
        pthread_mutex_unlock(&music_seek_mutex);
        free(job);
        return -1;
    }
    (void)pthread_detach(worker);
    music_seek_set_busy_controls(true);
    if (music_progress_bar)
        lv_obj_add_state(music_progress_bar, LV_STATE_DISABLED);
    if (music_status_label)
        lv_label_set_text(music_status_label, "正在定位到所选位置…");
    return 0;
}

static void music_seek_apply_completion(void) {
    pthread_mutex_lock(&music_seek_mutex);
    if (!music_seek_completed) {
        pthread_mutex_unlock(&music_seek_mutex);
        return;
    }
    int result = music_seek_result;
    bool has_status = music_seek_has_status;
    xr_music_status_t status = music_seek_status;
    char response[XR_MUSIC_TEXT_CAP];
    snprintf(response, sizeof(response), "%s", music_seek_response);
    music_seek_completed = false;
    music_seek_pending = false;
    music_seek_uncertain = !has_status;
    pthread_mutex_unlock(&music_seek_mutex);

    music_seek_dragging = false;
    if (has_status) {
        /* A seek normally changes only the playhead. Re-applying the whole
         * session card invalidates its title, subtitle, and transport controls
         * on every seek, making the complete screen appear to refresh. */
        if (music_seek_status_matches_current_track(&status)) {
            set_music_timeline(&status);
            set_music_transport_status(&status);
            music_seek_set_busy_controls(false);
        } else {
            apply_music_status_to_ui(&status);
            music_seek_set_busy_controls(false);
        }
        set_music_library_connection(true);
        if (music_status_label)
            lv_label_set_text(music_status_label, result == 0 ? response :
                "定位响应未确认，已按实际播放状态校准");
    } else if (music_status_label) {
        lv_label_set_text(music_status_label,
                          "定位结果未确认，正在等待播放状态…");
    }
    last_music_poll_ms = monotonic_ms();
}

static void music_seek_preview(lv_event_t *event) {
    (void)event;
    if (!music_progress_bar || music_seek_duration <= 0.0) return;
    int target = music_seek_target_seconds(music_seek_duration,
                                           lv_slider_get_value(music_progress_bar));
    char elapsed[32];
    format_music_time(target, elapsed, sizeof(elapsed));
    if (music_elapsed_label) lv_label_set_text(music_elapsed_label, elapsed);
}

static void music_seek_event(lv_event_t *event) {
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        music_seek_dragging = true;
        music_seek_origin_slider_value = music_progress_bar
            ? lv_slider_get_value(music_progress_bar) : 0;
        return;
    }
    if (code == LV_EVENT_VALUE_CHANGED) {
        if (music_seek_dragging) music_seek_preview(event);
        return;
    }
    if (code != LV_EVENT_RELEASED) return;
    music_seek_dragging = false;
    if (!music_progress_bar || music_seek_duration <= 0.0 ||
        lv_obj_has_state(music_progress_bar, LV_STATE_DISABLED) ||
        music_seek_is_busy()) return;
    int target = music_seek_target_seconds(music_seek_duration,
                                           lv_slider_get_value(music_progress_bar));
    if (music_seek_start_async(target) < 0) {
        lv_slider_set_value(music_progress_bar, music_seek_origin_slider_value,
                            LV_ANIM_OFF);
        char elapsed[32];
        format_music_time(music_seek_target_seconds(music_seek_duration,
                                                     music_seek_origin_slider_value),
                          elapsed, sizeof(elapsed));
        if (music_elapsed_label) lv_label_set_text(music_elapsed_label, elapsed);
        if (music_status_label)
            lv_label_set_text(music_status_label, "无法启动定位任务，请重试");
    }
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, int position_x, int position_y,
                         int width, lv_event_cb_t callback, void *user_data) {
    lv_obj_t *object = xr_btn_create(parent);
    lv_obj_set_pos(object, position_x, position_y);
    lv_obj_set_size(object, width, 94);
    lv_obj_set_style_radius(object, 25, 0);
    lv_obj_set_style_bg_color(object, lv_color_hex(0x191714), 0);
    lv_obj_set_style_border_width(object, 1, 0);
    lv_obj_set_style_border_color(object, lv_color_hex(0x2e2a24), 0);
    lv_obj_set_style_border_color(object, lv_color_hex(0xe5a24c), LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(object, lv_color_hex(0x2e2a24), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(object, 0, 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(object, lv_color_hex(0x151310), LV_STATE_DISABLED);
    lv_obj_set_style_border_color(object, lv_color_hex(0x211e1a), LV_STATE_DISABLED);
    lv_obj_t *caption = label(object, text, 0, 0, width - 20, caption_font, 0xe8e2d7);
    lv_obj_set_style_text_color(caption, lv_color_hex(0xffffff), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(caption, lv_color_hex(0x8a8275), LV_STATE_DISABLED);
    lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(caption);
    lv_obj_add_event_cb(object, callback, LV_EVENT_CLICKED, user_data);
    return object;
}

static void stop_answer(lv_event_t *event) {
    (void)event;
    if (connected && !demo && xr_ui_client_command(XR_UI_STOP, 0) != 0)
        lv_label_set_text(connection_label, "停止请求未发送，请稍后重试");
}

static void volume_changed(lv_event_t *event) {
    (void)event;
    unsigned int value = (unsigned int)lv_slider_get_value(volume_slider);
    if (connected && !demo && xr_ui_client_command(XR_UI_VOLUME, value) != 0)
        lv_label_set_text(connection_label, "音量请求未发送，请稍后重试");
    if (!demo) {
        music_volume = (int)value;
        if (music_volume_slider)
            lv_slider_set_value(music_volume_slider, music_volume, LV_ANIM_OFF);
        if (music_volume_percent_label) {
            char text[16];
            snprintf(text, sizeof(text), "%d%%", music_volume);
            lv_label_set_text(music_volume_percent_label, text);
        }
        music_action("volume_set", music_volume);
    }
}

static void tts_volume_changed(lv_event_t *event) {
    (void)event;
    if (!tts_volume_slider) return;
    unsigned int value = (unsigned int)lv_slider_get_value(tts_volume_slider);
    if (connected && !demo && xr_ui_client_command(XR_UI_TTS_GAIN, value) != 0)
        lv_label_set_text(connection_label, "语音音量请求未发送，请稍后重试");
}

static bool settings_qr_update(lv_obj_t *canvas, lv_color_t *pixels, int size,
                               char *displayed, size_t displayed_capacity,
                               const char *payload) {
    if (!canvas || !pixels || !displayed || !displayed_capacity ||
        !payload || !*payload || strlen(payload) >= displayed_capacity)
        return false;
    uint8_t temporary[qrcodegen_BUFFER_LEN_MAX];
    uint8_t qr[qrcodegen_BUFFER_LEN_MAX];
    if (!qrcodegen_encodeText(payload, temporary, qr, qrcodegen_Ecc_MEDIUM,
                              qrcodegen_VERSION_MIN, 10, qrcodegen_Mask_AUTO, true))
        return false;
    const int modules = qrcodegen_getSize(qr);
    const int quiet = 4;
    const int total = modules + quiet * 2;
    if (modules <= 0 || total > size)
        return false;
    const int scale = size / total;
    const int drawn = total * scale;
    const int offset = (size - drawn) / 2;
    const lv_color_t white = lv_color_hex(0xffffff);
    const lv_color_t black = lv_color_hex(0x151310);
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++)
            pixels[y * size + x] = white;
    for (int y = 0; y < modules; y++) {
        for (int x = 0; x < modules; x++) {
            if (!qrcodegen_getModule(qr, x, y)) continue;
            const int left = offset + (x + quiet) * scale;
            const int top = offset + (y + quiet) * scale;
            for (int py = 0; py < scale; py++)
                for (int px = 0; px < scale; px++)
                    pixels[(top + py) * size + left + px] = black;
        }
    }
    lv_obj_invalidate(canvas);
    memcpy(displayed, payload, strlen(payload) + 1);
    return true;
}

static bool pairing_qr_update(const char *payload) {
    return settings_qr_update(pairing_qr_canvas, pairing_qr_pixels,
                              PAIRING_QR_SIZE, displayed_pairing_payload,
                              sizeof(displayed_pairing_payload), payload);
}

static void settings_update_ma_qr(const char *ip_address, bool ma_online) {
    if (!settings_ma_qr_canvas || !settings_ma_url_label) return;
    if (!ma_online) {
        settings_ma_qr_payload[0] = '\0';
        lv_obj_add_flag(settings_ma_qr_canvas, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(settings_ma_url_label, "MA 服务暂不可用，请稍后重试");
        return;
    }
    if (!ip_address || !*ip_address) {
        settings_ma_qr_payload[0] = '\0';
        lv_obj_add_flag(settings_ma_qr_canvas, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(settings_ma_url_label, "未获取到板端局域网地址");
        return;
    }
    char url[sizeof(settings_ma_qr_payload)];
    int length = snprintf(url, sizeof(url), "http://%s:8765/ma-admin", ip_address);
    if (length < 0 || (size_t)length >= sizeof(url)) {
        settings_ma_qr_payload[0] = '\0';
        lv_obj_add_flag(settings_ma_qr_canvas, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(settings_ma_url_label, "二维码生成失败，请检查网络地址");
        return;
    }
    if (strcmp(url, settings_ma_qr_payload) &&
        !settings_qr_update(settings_ma_qr_canvas, settings_ma_qr_pixels,
                            SETTINGS_MA_QR_SIZE, settings_ma_qr_payload,
                            sizeof(settings_ma_qr_payload), url)) {
        settings_ma_qr_payload[0] = '\0';
        lv_obj_add_flag(settings_ma_qr_canvas, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(settings_ma_url_label, "二维码生成失败，请检查网络地址");
        return;
    }
    lv_obj_clear_flag(settings_ma_qr_canvas, LV_OBJ_FLAG_HIDDEN);
    char label_text[160];
    snprintf(label_text, sizeof(label_text), "扫码免密直登 · http://%s:8095/", ip_address);
    lv_label_set_text(settings_ma_url_label, label_text);
}

static void pairing_set_layout(bool show_qr) {
    if (!pairing_qr_canvas || !pairing_code_label || !pairing_url_label ||
        !pairing_hint_label)
        return;
    int card_w = settings_pairing_card
        ? (int)lv_obj_get_style_width(settings_pairing_card, LV_PART_MAIN) : 952;
    if (card_w < 500) card_w = 952;
    if (show_qr) {
        int text_w = card_w - 332;
        if (text_w < 240) text_w = 240;
        lv_obj_clear_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(pairing_code_label, 290, 84);
        lv_obj_set_width(pairing_code_label, text_w);
        lv_obj_set_style_text_align(pairing_code_label, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_pos(pairing_url_label, 290, 140);
        lv_obj_set_width(pairing_url_label, text_w);
        lv_obj_set_style_text_align(pairing_url_label, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_pos(pairing_hint_label, 290, 184);
        lv_obj_set_width(pairing_hint_label, text_w);
        lv_obj_set_style_text_align(pairing_hint_label, LV_TEXT_ALIGN_LEFT, 0);
        if (pairing_refresh_button) {
            lv_obj_set_pos(pairing_refresh_button, 290, 246);
            lv_obj_set_width(pairing_refresh_button, text_w);
        }
    } else {
        int text_w = card_w - 80;
        int btn_w = card_w >= 860 ? 540 : card_w - 160;
        lv_obj_add_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(pairing_code_label, 40, 84);
        lv_obj_set_width(pairing_code_label, text_w);
        lv_obj_set_style_text_align(pairing_code_label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(pairing_url_label, 40, 140);
        lv_obj_set_width(pairing_url_label, text_w);
        lv_obj_set_style_text_align(pairing_url_label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(pairing_hint_label, 40, 184);
        lv_obj_set_width(pairing_hint_label, text_w);
        lv_obj_set_style_text_align(pairing_hint_label, LV_TEXT_ALIGN_CENTER, 0);
        if (pairing_refresh_button) {
            lv_obj_set_pos(pairing_refresh_button, (card_w - btn_w) / 2, 246);
            lv_obj_set_width(pairing_refresh_button, btn_w);
        }
    }
}

static void pairing_refresh(lv_event_t *event) {
    (void)event;
    if (!pairing_rotate_path[0]) {
        pairing_set_layout(false);
        lv_label_set_text(pairing_code_label, "音乐服务未配置配对功能");
        return;
    }
    int fd = open(pairing_rotate_path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0 && errno != EEXIST) {
        pairing_set_layout(false);
        lv_label_set_text(pairing_code_label, "刷新失败，请检查音乐服务状态");
        lv_label_set_text(pairing_url_label, "稍后点“生成扫码配对码”重试");
        return;
    }
    if (fd >= 0) {
        const ssize_t written = write(fd, "rotate\n", 7);
        close(fd);
        if (written != 7) {
            unlink(pairing_rotate_path);
            pairing_set_layout(false);
            lv_label_set_text(pairing_code_label, "刷新请求写入失败");
            return;
        }
    }
    if (!pairing_request_pending)
        snprintf(pairing_previous_payload, sizeof(pairing_previous_payload), "%s",
                 displayed_pairing_payload);
    pairing_request_pending = true;
    pairing_request_started_ms = monotonic_ms();
    displayed_pairing_payload[0] = '\0';
    pairing_set_layout(false);
    lv_label_set_text(pairing_code_label, "正在生成新的配对码…");
    lv_label_set_text(pairing_url_label, "生成后自动显示，请稍候");
}

static void pairing_show_pending(uint64_t now_ms) {
    pairing_set_layout(false);
    bool timeout = now_ms >= pairing_request_started_ms &&
                   now_ms - pairing_request_started_ms >= 15000;
    lv_label_set_text(pairing_code_label, timeout ? "生成超时，请重试" :
                                                   "正在生成新的配对码…");
    lv_label_set_text(pairing_url_label, timeout ? "点“生成扫码配对码”重试" :
                                                  "生成后自动显示，请稍候");
}

static void refresh_pairing_info(uint64_t now_ms) {
    if (!pairing_code_label || now_ms - last_pairing_refresh_ms < 1000) return;
    last_pairing_refresh_ms = now_ms;
    FILE *file = pairing_info_path[0] ? fopen(pairing_info_path, "r") : NULL;
    if (!file) {
        if (pairing_request_pending) { pairing_show_pending(now_ms); return; }
        pairing_set_layout(false);
        lv_label_set_text(pairing_code_label, "音乐服务未启动或未开启扫码配对");
        lv_label_set_text(pairing_url_label, "启动音乐服务后，此处会显示连接二维码");
        return;
    }
    char url[220] = {0}, code[32] = {0}, created_text[40] = {0};
    const bool info_valid = fgets(url, sizeof(url), file) &&
                            fgets(code, sizeof(code), file) &&
                            fgets(created_text, sizeof(created_text), file);
    fclose(file);
    if (!info_valid) {
        if (pairing_request_pending) { pairing_show_pending(now_ms); return; }
        pairing_set_layout(false);
        lv_label_set_text(pairing_code_label, "配对信息文件格式无效");
        return;
    }
    url[strcspn(url, "\r\n")] = '\0';
    code[strcspn(code, "\r\n")] = '\0';
    const double created = strtod(created_text, NULL);
    const double now = (double)time(NULL);
    if (strlen(code) != 8 || strspn(code, "0123456789") != 8 || created <= 0 ||
        now < created || now - created >= 900 || !url[0]) {
        if (pairing_request_pending) { pairing_show_pending(now_ms); return; }
        displayed_pairing_payload[0] = '\0';
        pairing_set_layout(false);
        lv_label_set_text(pairing_code_label, "当前没有有效配对码");
        lv_label_set_text(pairing_url_label, "点“生成扫码配对码”，再用手机相机扫码");
        return;
    }
    char payload[sizeof(displayed_pairing_payload)];
    snprintf(payload, sizeof(payload), "%s/?pair=%s", url, code);
    if (pairing_request_pending &&
        !strcmp(payload, pairing_previous_payload)) {
        pairing_show_pending(now_ms);
        return;
    }
    pairing_request_pending = false;
    if (strcmp(payload, displayed_pairing_payload) && !pairing_qr_update(payload)) {
        pairing_set_layout(false);
        lv_label_set_text(pairing_code_label, "二维码生成失败，请检查设备访问地址");
        return;
    }
    pairing_set_layout(true);
    char line[128];
    snprintf(line, sizeof(line), "配对码：%s（15 分钟有效）", code);
    lv_label_set_text(pairing_code_label, line);
    lv_label_set_text(pairing_url_label, url);
}

static void exit_ui(lv_event_t *event) {
    (void)event;
    if (!exit_armed || monotonic_ms() - exit_armed_at > 3000)
    {
        exit_armed = true;
        exit_armed_at = (uint32_t)monotonic_ms();
        if (exit_caption)
            lv_label_set_text(exit_caption, fonts_ready ? "确认退出？" : "CONFIRM EXIT?");
        fprintf(stderr, "[ui] exit requested (press again to confirm)\n");
        return;
    }
    interrupted = 1;
    fprintf(stderr, "[ui] exit confirmed\n");
    /* ★ 退出 UI = 退出整套小瑞(2026-11-20 用户要求): 后台音频服务
     *   (前端/网关/LLM/ASR/TTS)也一起停, 释放 NPU。setsid + & 让
     *   stop 脚本独立会话运行 —— 它会调 S99 stop 杀 UI 自己, 不能让
     *   它把正在退出的我们连带阻塞/杀掉。 */
    if (system("setsid sh /data/xiaorui-ui/xiaorui-stop.sh "
               ">/dev/null 2>&1 &") != 0)
        fprintf(stderr, "[ui] 退出脚本启动失败(后台服务可能仍在跑)\n");
}

/* 状态胶囊: 文字长度变了就重新量宽度并居中 */
static void layout_state_chip(const char *text, uint32_t color) {
    if (!state_chip) return;
    lv_point_t size;
    lv_txt_get_size(&size, text, body_font.font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int width = 48 + size.x + 24;
    lv_obj_t *parent = lv_obj_get_parent(state_chip);
    int parent_width = parent ? (int)lv_obj_get_style_width(parent, LV_PART_MAIN) : xr_display_width();
    if (parent_width <= 0)
        parent_width = parent == home_soundscape_card ? 1000 : xr_display_width();
    lv_obj_set_width(state_chip, width);
    lv_obj_set_x(state_chip, (parent_width - width) / 2);
    lv_obj_set_width(state_label, size.x);
    lv_obj_set_style_text_color(state_label, lv_color_hex(color), 0);
    lv_obj_set_style_bg_color(state_dot, lv_color_hex(color), 0);
}

static void scroll_answer_to_bottom(void) {
    if (!answer_card || !answer_follow) return;
    lv_obj_scroll_to_y(answer_card, LV_COORD_MAX, LV_ANIM_OFF);
}

/* 用户自己往上翻了就别再把他弹回底部, 回到底部才恢复跟随 */
static void answer_scrolled(lv_event_t *event) {
    lv_obj_t *card = lv_event_get_target(event);
    answer_follow = lv_obj_get_scroll_bottom(card) <= 4;
}

static const char *greeting_text(int hour) {
    if (hour < 5)  return "夜深了，早点休息";
    if (hour < 9)  return "早上好，很高兴见到你";
    if (hour < 11) return "上午好，很高兴见到你";
    if (hour < 13) return "中午好，吃点东西吧";
    if (hour < 18) return "下午好，很高兴见到你";
    return "晚上好，欢迎回来";
}

/* 顶栏的日期和问候语: 按小时换, 跟板子语音里的问候呼应 */
static void refresh_header(void) {
    time_t now = time(NULL);
    struct tm local;
    if (!localtime_r(&now, &local)) return;
    if (date_label) {
        static const char *weekdays[7] = {"日", "一", "二", "三", "四", "五", "六"};
        char date_text[32];
        snprintf(date_text, sizeof(date_text), "%d月%d日 星期%s",
                 local.tm_mon + 1, local.tm_mday, weekdays[local.tm_wday]);
        if (strcmp(lv_label_get_text(date_label), date_text))
            lv_label_set_text(date_label, date_text);
    }
    if (greeting_label && local.tm_hour != displayed_hour) {
        displayed_hour = local.tm_hour;
        const char *greeting = greeting_text(local.tm_hour);
        if (strcmp(lv_label_get_text(greeting_label), greeting))
            lv_label_set_text(greeting_label, greeting);
    }
}

static bool home_soundscape_drawn = false;
static int home_soundscape_last_level = -1;
static uint64_t home_soundscape_last_ms = 0;

static void update_home_soundscape(int level, uint64_t now_ms) {
    if (home_soundscape_drawn && level == home_soundscape_last_level &&
        (level == 0 || now_ms == home_soundscape_last_ms))
        return;
    home_soundscape_drawn = true;
    home_soundscape_last_level = level;
    home_soundscape_last_ms = now_ms;
    const float pi = 3.14159265359f;
    const int point_count = 41;
    int card_w = home_soundscape_card
        ? (int)lv_obj_get_style_width(home_soundscape_card, LV_PART_MAIN) : 1000;
    if (card_w < 400) card_w = 1000;
    const int left = card_w * 72 / 1000;
    const int span = card_w - left * 2;
    const int baseline = xr_display_is_landscape() ? 390 : 254;
    for (int line = 0; line < 3; ++line) {
        float amplitude = 7.0f + (float)level * (line == 1 ? 0.58f : 0.36f);
        float phase = (float)line * 1.25f + (float)(now_ms % 5200) * 0.0012f;
        for (int point = 0; point < point_count; ++point) {
            float x_phase = (float)point * 2.0f * pi / (float)(point_count - 1);
            float envelope = 0.45f + 0.55f * sinf(x_phase * 0.5f);
            int x = left + point * span / (point_count - 1);
            int y = baseline + line * 22 +
                (int)(sinf(x_phase * (line == 1 ? 2.0f : 1.0f) + phase) *
                      amplitude * envelope);
            home_soundscape_points[line][point] = (lv_point_t){x, y};
        }
        if (home_soundscape_lines[line])
            lv_line_set_points(home_soundscape_lines[line],
                               home_soundscape_points[line], point_count);
    }
}

static void build_conversation(lv_obj_t *screen) {
    conversation_page = panel(screen, 0, 185, 1080, 1450, 0x151310, 0);
    greeting_label = label(conversation_page, "晚上好，欢迎回来", 58, 16, 960,
                           large_font.font, 0xf3efe6);
    label(conversation_page, "叫一声「小瑞小瑞」，然后直接说出你的需要", 62, 94, 950,
          body_font.font, 0x9b9284);

    home_soundscape_card = panel(conversation_page, 40, 155, 1000, 520,
                                 0x191714, 34);
    lv_obj_set_style_bg_grad_color(home_soundscape_card, lv_color_hex(0x211e1a), 0);
    lv_obj_set_style_bg_grad_dir(home_soundscape_card, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_border_width(home_soundscape_card, 1, 0);
    lv_obj_set_style_border_color(home_soundscape_card, lv_color_hex(0x2e2a24), 0);
    lv_obj_set_style_border_opa(home_soundscape_card, LV_OPA_70, 0);
    label(home_soundscape_card, "小瑞语音空间", 38, 30, 560,
          title_font.font, 0xf3efe6);
    home_soundscape_hint = label(home_soundscape_card, "正在连接本机语音服务",
                                 40, 82, 650, tag_font, 0x9b9284);

    static const uint32_t wave_colors[] = {0xf0a76d, 0xb5ac9e, 0xe5a24c};
    for (int line = 0; line < 3; ++line) {
        home_soundscape_lines[line] = lv_line_create(home_soundscape_card);
        lv_obj_remove_style_all(home_soundscape_lines[line]);
        lv_obj_set_pos(home_soundscape_lines[line], 0, 0);
        lv_obj_set_size(home_soundscape_lines[line], 1000, 520);
        lv_line_set_points(home_soundscape_lines[line], home_soundscape_points[line], 41);
        lv_obj_set_style_line_width(home_soundscape_lines[line], line == 1 ? 4 : 3, 0);
        lv_obj_set_style_line_rounded(home_soundscape_lines[line], true, 0);
        lv_obj_set_style_line_color(home_soundscape_lines[line],
                                    lv_color_hex(wave_colors[line]), 0);
        lv_obj_set_style_line_opa(home_soundscape_lines[line],
                                  line == 1 ? LV_OPA_80 : LV_OPA_50, 0);
    }
    home_soundscape_drawn = false;
    update_home_soundscape(0, 0);

    state_chip = panel(home_soundscape_card, 0, 365, 240, 58,
                       0x211e1a, 29);
    state_dot = panel(state_chip, 18, 17, 18, 18, 0x9b9284, LV_RADIUS_CIRCLE);
    state_label = label(state_chip, "等待语音服务连接", 48, 11, 180,
                        body_font.font, 0xf2c98a);
    layout_state_chip("等待语音服务连接", state_palette[0]);
    lv_obj_set_y(state_chip, 365);
    voice_meter_caption = label(home_soundscape_card, "麦克风", 310, 458, 100,
                                tag_font, 0x9b9284);
    voice_meter_track = panel(home_soundscape_card, 420, 467, 510, 8,
                              0x2e2a24, LV_RADIUS_CIRCLE);
    voice_meter_fill = panel(voice_meter_track, 0, 0, 0, 8,
                              0xe5a24c, LV_RADIUS_CIRCLE);
    voice_env_caption = label(home_soundscape_card, "环境拾音", 40, 464, 250,
                              tag_font, 0x8a8275);

    question_card = panel(conversation_page, 64, 715, 952, 120, 0x1b1815, 26);
    accent_card(question_card, 0xe5a24c);
    label(question_card, "你说", 26, 14, 800, tag_font, 0xe5a24c);
    question_label = label(question_card, "", 26, 52, 884,
                           body_font.font, 0xf3efe6);
    answer_card = panel(conversation_page, 64, 850, 952, 180, 0x191714, 26);
    accent_card(answer_card, 0xe5a24c);
    label(answer_card, "小瑞", 26, 15, 540, tag_font, 0xf0bd83);
    answer_label = label(answer_card, "", 26, 52, 884,
                          body_font.font, 0xf3efe6);
    lv_obj_add_flag(question_card, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(answer_card, LV_OBJ_FLAG_HIDDEN);

    voice_suggestions = panel(conversation_page, 64, 715, 952, 250,
                              0x191714, 26);
    lv_obj_set_style_border_width(voice_suggestions, 1, 0);
    lv_obj_set_style_border_color(voice_suggestions, lv_color_hex(0x211e1a), 0);
    label(voice_suggestions, "你可以这样说", 28, 18, 860,
          title_font.font, 0xf3efe6);
    static const char *icons[] = {"时", "乐", "问"};
    static const char *examples[] = {"现在几点了", "播放音乐", "讲个故事"};
    static const char *hints[] = {"问问当前时间", "打开本地曲库", "和小瑞聊一聊"};
    static const uint32_t accents[] = {0xe5a24c, 0xd48942, 0xf2c98a};
    static const uint32_t card_colors[] = {0x1d1a16, 0x1d1a16, 0x1d1a16};
    for (int index = 0; index < 3; ++index) {
        lv_obj_t *suggestion = panel(voice_suggestions, 24 + index * 300, 82,
                                     280, 142, card_colors[index], 20);
        voice_suggestion_cards[index] = suggestion;
        accent_card(suggestion, accents[index]);
        lv_obj_t *badge = panel(suggestion, 18, 42, 58, 58,
                                mix_color(card_colors[index], accents[index], 22),
                                LV_RADIUS_CIRCLE);
        lv_obj_set_style_border_width(badge, 1, LV_PART_MAIN);
        lv_obj_set_style_border_color(badge, lv_color_hex(accents[index]), LV_PART_MAIN);
        lv_obj_set_style_border_opa(badge, LV_OPA_70, LV_PART_MAIN);
        lv_obj_t *icon = label(badge, icons[index], 0, 0, 58,
                               body_font.font, accents[index]);
        lv_obj_set_width(icon, 58);
        lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(icon, LV_ALIGN_CENTER, 0, 0);
        label(suggestion, examples[index], 88, 32, 180,
              body_font.font, 0xf3efe6);
        label(suggestion, hints[index], 88, 84, 180,
              tag_font, mix_color(0x9b9284, accents[index], 35));
    }

    home_playing_card = panel(conversation_page, 64, 1000, 952, 190,
                              0x191714, 26);
    accent_card(home_playing_card, 0xd09b69);
    lv_obj_add_flag(home_playing_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(home_playing_card, lv_color_hex(0x211e1a), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(home_playing_card, lv_color_hex(0xe5a24c), LV_STATE_PRESSED);
    lv_obj_add_event_cb(home_playing_card, open_music_page, LV_EVENT_CLICKED, NULL);
    lv_obj_t *music_badge = panel(home_playing_card, 24, 36, 118, 118,
                                  0x211e1a, 24);
    lv_obj_set_style_bg_grad_color(music_badge, lv_color_hex(0x6b4e4a), 0);
    lv_obj_set_style_bg_grad_dir(music_badge, LV_GRAD_DIR_VER, 0);
    lv_obj_t *music_glyph = label(music_badge, "♫", 0, 18, 118,
                                  large_font.font, 0xf2bc79);
    lv_obj_set_style_text_align(music_glyph, LV_TEXT_ALIGN_CENTER, 0);
    label(home_playing_card, "当前播放", 174, 20, 600,
          tag_font, 0xb9a88e);
    home_playing_title = label(home_playing_card, "还没有选择歌曲", 174, 54, 690,
                               title_font.font, 0xf2eee7);
    lv_label_set_long_mode(home_playing_title, LV_LABEL_LONG_DOT);
    home_playing_status = label(home_playing_card, "准备就绪", 174, 104, 290,
                                tag_font, 0xe5a24c);
    home_playing_detail = label(home_playing_card, "从本地曲库选择音乐", 455, 104,
                                390, tag_font, 0x9b9284);
    home_playing_chevron = label(home_playing_card, "›", 870, 56, 50,
                                 large_font.font, 0xd4c6b7);

    lv_obj_t *wake_card = panel(conversation_page, 64, 1220, 952, 105,
                                0x191714, 24);
    home_wake_card = wake_card;
    accent_card(wake_card, 0x9b9284);
    label(wake_card, "唤醒词", 26, 20, 150, tag_font, 0x9b9284);
    label(wake_card, "小瑞小瑞", 176, 15, 260, title_font.font, 0xf3efe6);
    home_wake_hint = label(wake_card, "听到回应后，接着说出完整指令", 480, 25, 420,
          tag_font, 0xb5ac9e);

    lv_obj_add_flag(answer_card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(answer_card, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(answer_card, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_opa(answer_card, LV_OPA_60, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(answer_card, lv_color_hex(0xe5a24c), LV_PART_SCROLLBAR);
    lv_obj_set_style_width(answer_card, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(answer_card, 2, LV_PART_SCROLLBAR);
    lv_obj_add_event_cb(answer_card, answer_scrolled, LV_EVENT_SCROLL, NULL);
    stop_button = button(answer_card, "停止回答", 708, 10, 212, stop_answer, NULL);
    lv_obj_set_height(stop_button, 58);
    lv_obj_set_style_radius(stop_button, 20, 0);
    lv_obj_set_style_bg_color(stop_button, lv_color_hex(0x573b39), 0);
    lv_obj_set_style_border_color(stop_button, lv_color_hex(0xa45f55), 0);
    lv_obj_set_style_bg_opa(stop_button, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_style_text_font(lv_obj_get_child(stop_button, 0), body_font.font, 0);
    lv_obj_add_state(stop_button, LV_STATE_DISABLED);
    lv_obj_add_flag(stop_button, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(stop_button);
    lv_obj_set_pos(answer_label, 26, 52);
    lv_obj_set_width(answer_label, 884);
}
static bool settings_is_lan_ipv4(const struct ifaddrs *entry) {
    /* Container-only interfaces do not establish phone LAN reachability. */
    if (!entry || (entry->ifa_name &&
        (!strncmp(entry->ifa_name, "docker", 6) ||
         !strncmp(entry->ifa_name, "veth", 4) ||
         !strncmp(entry->ifa_name, "br-", 3)))) return false;
    if (!entry->ifa_addr || entry->ifa_addr->sa_family != AF_INET ||
        !(entry->ifa_flags & IFF_UP) || !(entry->ifa_flags & IFF_RUNNING) ||
        (entry->ifa_flags & IFF_LOOPBACK)) return false;
    const struct sockaddr_in *address = (const struct sockaddr_in *)entry->ifa_addr;
    uint32_t host = ntohl(address->sin_addr.s_addr);
    return host && (host >> 24) != 127 && (host >> 16) != 0xa9fe;
}

static bool settings_read_default_route_interface(FILE *routes, char *output,
                                                   size_t output_capacity) {
    if (!routes || !output || !output_capacity) return false;
    output[0] = '\0';
    char line[256];
    if (!fgets(line, sizeof(line), routes)) return false;
    unsigned long best_metric = ULONG_MAX;
    bool found = false;
    while (fgets(line, sizeof(line), routes)) {
        char interface_name[IFNAMSIZ];
        unsigned long destination, gateway, flags, ref_count, use, metric, mask;
        int parsed = sscanf(line, "%15s %lx %lx %lx %lu %lu %lu %lx",
                            interface_name, &destination, &gateway, &flags,
                            &ref_count, &use, &metric, &mask);
        (void)gateway;
        (void)ref_count;
        (void)use;
        (void)mask;
        if (parsed != 8 || destination != 0 || !(flags & 0x1) ||
            metric >= best_metric || strlen(interface_name) >= output_capacity)
            continue;
        memcpy(output, interface_name, strlen(interface_name) + 1);
        best_metric = metric;
        found = true;
    }
    return found;
}

static bool settings_find_lan_ipv4(const struct ifaddrs *interfaces,
                                   const char *preferred_interface,
                                   char *output, size_t output_capacity) {
    if (!output || !output_capacity) return false;
    output[0] = '\0';
    if (preferred_interface && *preferred_interface) {
        for (const struct ifaddrs *entry = interfaces; entry; entry = entry->ifa_next) {
            if (!entry->ifa_name || strcmp(entry->ifa_name, preferred_interface) ||
                !settings_is_lan_ipv4(entry)) continue;
            const struct sockaddr_in *address = (const struct sockaddr_in *)entry->ifa_addr;
            return inet_ntop(AF_INET, &address->sin_addr, output,
                             (socklen_t)output_capacity) != NULL;
        }
    }
    /* Fall back to the board's wired LAN, then Wi-Fi; ignore container bridges. */
    static const char *preferred[] = {"eth0", "wlan0"};
    for (size_t priority = 0; priority < sizeof(preferred) / sizeof(preferred[0]);
         ++priority) {
        for (const struct ifaddrs *entry = interfaces; entry; entry = entry->ifa_next) {
            if (!entry->ifa_name || strcmp(entry->ifa_name, preferred[priority]) ||
                !settings_is_lan_ipv4(entry)) continue;
            const struct sockaddr_in *address = (const struct sockaddr_in *)entry->ifa_addr;
            return inet_ntop(AF_INET, &address->sin_addr, output,
                             (socklen_t)output_capacity) != NULL;
        }
    }
    for (const struct ifaddrs *entry = interfaces; entry; entry = entry->ifa_next) {
        if (!settings_is_lan_ipv4(entry)) continue;
        const struct sockaddr_in *address = (const struct sockaddr_in *)entry->ifa_addr;
        return inet_ntop(AF_INET, &address->sin_addr, output,
                         (socklen_t)output_capacity) != NULL;
    }
    return false;
}

static bool settings_has_lan_address(const struct ifaddrs *interfaces) {
    char address[INET_ADDRSTRLEN];
    return settings_find_lan_ipv4(interfaces, "", address, sizeof(address));
}

static void refresh_settings_network(uint64_t now_ms) {
    if (!settings_network_status || !settings_visible ||
        (settings_network_checked_ms && now_ms - settings_network_checked_ms < 5000))
        return;
    settings_network_checked_ms = now_ms;
    struct ifaddrs *interfaces = NULL;
    int result = getifaddrs(&interfaces);
    char lan_address[INET_ADDRSTRLEN] = {0};
    bool online = result == 0 && settings_has_lan_address(interfaces);
    if (online) {
        char route_interface[IFNAMSIZ] = {0};
        FILE *routes = fopen("/proc/net/route", "r");
        if (routes) {
            (void)settings_read_default_route_interface(routes, route_interface,
                                                        sizeof(route_interface));
            fclose(routes);
        }
        (void)settings_find_lan_ipv4(interfaces, route_interface, lan_address,
                                     sizeof(lan_address));
    }
    if (interfaces) freeifaddrs(interfaces);
    const char *text = result != 0 ? "暂时无法读取网络状态" :
                       online ? "已接入局域网" : "未接入局域网，请检查连接";
    if (strcmp(lv_label_get_text(settings_network_status), text))
        lv_label_set_text(settings_network_status, text);
    lv_obj_set_style_text_color(settings_network_status,
        lv_color_hex(online ? 0xd99b4a : 0xe5a24c), 0);
    pthread_mutex_lock(&music_ma_cache_mutex);
    bool ma_online = music_ma_status_cache_ready &&
                     now_ms - music_ma_cache_updated_ms <= 6000;
    pthread_mutex_unlock(&music_ma_cache_mutex);
    settings_update_ma_qr(lan_address, ma_online);
}

static void *ma_login_worker(void *unused) {
    (void)unused;
    char domain[32] = {0}, method[16] = {0};
    pthread_mutex_lock(&ma_login_mutex);
    snprintf(domain, sizeof(domain), "%s", ma_login_domain);
    snprintf(method, sizeof(method), "%s", ma_login_method);
    pthread_mutex_unlock(&ma_login_mutex);

    char flow_id[128] = {0}, qr_bmp[160] = {0}, err[160] = {0};
    if (xr_music_client_ma_source_login_start(domain, method, flow_id, sizeof(flow_id),
                                              qr_bmp, sizeof(qr_bmp), err, sizeof(err)) != 0) {
        pthread_mutex_lock(&ma_login_mutex);
        snprintf(ma_login_status_text, sizeof(ma_login_status_text),
                 "获取二维码失败：%.120s", err[0] ? err : "请确认网络正常");
        ma_login_dirty = true;
        ma_login_active = false;
        pthread_mutex_unlock(&ma_login_mutex);
        return NULL;
    }
    pthread_mutex_lock(&ma_login_mutex);
    if (qr_bmp[0]) {
        snprintf(ma_login_qr_path, sizeof(ma_login_qr_path), "%s", qr_bmp);
        ma_login_has_qr = true;
    }
    snprintf(ma_login_status_text, sizeof(ma_login_status_text),
             "请使用手机 App 扫一扫确认登录…");
    ma_login_dirty = true;
    pthread_mutex_unlock(&ma_login_mutex);

    for (int i = 0; i < 90 && flow_id[0]; ++i) {
        for (int t = 0; t < 20; ++t) {
            pthread_mutex_lock(&ma_login_mutex);
            bool cancel = ma_login_cancel;
            pthread_mutex_unlock(&ma_login_mutex);
            if (cancel) {
                pthread_mutex_lock(&ma_login_mutex);
                ma_login_active = false;
                pthread_mutex_unlock(&ma_login_mutex);
                return NULL;
            }
            const struct timespec d = {.tv_sec = 0, .tv_nsec = 100000000};
            nanosleep(&d, NULL);
        }
        char stype[32] = {0}, poll_bmp[160] = {0}, reason[128] = {0};
        if (xr_music_client_ma_source_login_poll(flow_id, stype, sizeof(stype),
                                                 poll_bmp, sizeof(poll_bmp),
                                                 reason, sizeof(reason)) != 0)
            continue;
        pthread_mutex_lock(&ma_login_mutex);
        if (poll_bmp[0]) {
            snprintf(ma_login_qr_path, sizeof(ma_login_qr_path), "%s", poll_bmp);
            ma_login_has_qr = true;
            ma_login_dirty = true;
        }
        if (strcmp(stype, "finish") == 0) {
            snprintf(ma_login_status_text, sizeof(ma_login_status_text),
                     "绑定成功！正在同步曲库，可以直接听歌了");
            ma_login_succeeded = true;
            ma_login_dirty = true;
            ma_login_active = false;
            pthread_mutex_unlock(&ma_login_mutex);
            return NULL;
        }
        if (strcmp(stype, "abort") == 0 || strcmp(stype, "error") == 0) {
            snprintf(ma_login_status_text, sizeof(ma_login_status_text),
                     "%.140s", reason[0] ? reason : "登录已取消或超时，请关闭后重试");
            ma_login_dirty = true;
            ma_login_active = false;
            pthread_mutex_unlock(&ma_login_mutex);
            return NULL;
        }
        pthread_mutex_unlock(&ma_login_mutex);
    }
    pthread_mutex_lock(&ma_login_mutex);
    ma_login_active = false;
    pthread_mutex_unlock(&ma_login_mutex);
    return NULL;
}

static void close_ma_login_overlay(lv_event_t *event) {
    (void)event;
    pthread_mutex_lock(&ma_login_mutex);
    ma_login_cancel = true;
    pthread_mutex_unlock(&ma_login_mutex);
    if (ma_login_overlay)
        lv_obj_add_flag(ma_login_overlay, LV_OBJ_FLAG_HIDDEN);
}

static void open_ma_login_modal(const char *domain, const char *method, const char *title) {
    if (!ma_login_overlay) {
        ma_login_overlay = lv_obj_create(lv_scr_act());
        lv_obj_set_size(ma_login_overlay, LV_PCT(100), LV_PCT(100));
        lv_obj_set_pos(ma_login_overlay, 0, 0);
        lv_obj_set_style_bg_color(ma_login_overlay, lv_color_hex(0x0e0d0b), 0);
        lv_obj_set_style_bg_opa(ma_login_overlay, LV_OPA_80, 0);
        lv_obj_set_style_border_width(ma_login_overlay, 0, 0);
        lv_obj_clear_flag(ma_login_overlay, LV_OBJ_FLAG_SCROLLABLE);

        ma_login_card = panel(ma_login_overlay, 0, 0, 560, 580, 0x1d1a16, 28);
        lv_obj_center(ma_login_card);
        accent_card(ma_login_card, 0xe5a24c);
        ma_login_title_label = label(ma_login_card, "", 40, 26, 480, title_font.font, 0xf2c98a);
        lv_obj_set_style_text_align(ma_login_title_label, LV_TEXT_ALIGN_CENTER, 0);

        lv_obj_t *qr_frame = panel(ma_login_card, 130, 92, 300, 300, 0xffffff, 18);
        ma_login_qr_canvas = lv_canvas_create(qr_frame);
        lv_canvas_set_buffer(ma_login_qr_canvas, ma_login_qr_pixels,
                             MA_LOGIN_QR_SIZE, MA_LOGIN_QR_SIZE,
                             LV_IMG_CF_TRUE_COLOR_ALPHA);
        lv_obj_center(ma_login_qr_canvas);
        lv_obj_add_flag(ma_login_qr_canvas, LV_OBJ_FLAG_HIDDEN);

        ma_login_status_label = label(ma_login_card, "正在获取登录二维码…", 28, 408, 504,
                                      tag_font, 0xd99b4a);
        lv_obj_set_style_text_align(ma_login_status_label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_t *close_btn = button(ma_login_card, "关闭", 180, 496, 200,
                                     close_ma_login_overlay, NULL);
        lv_obj_set_height(close_btn, 58);
    }
    lv_obj_center(ma_login_card);
    lv_label_set_text(ma_login_title_label, title);
    lv_label_set_text(ma_login_status_label, "正在获取登录二维码…");
    lv_obj_add_flag(ma_login_qr_canvas, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ma_login_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(ma_login_overlay);

    pthread_mutex_lock(&ma_login_mutex);
    if (ma_login_active) {
        pthread_mutex_unlock(&ma_login_mutex);
        return;
    }
    ma_login_active = true;
    ma_login_cancel = false;
    ma_login_dirty = false;
    ma_login_has_qr = false;
    ma_login_succeeded = false;
    ma_login_auto_close_ms = 0;
    ma_login_qr_path[0] = '\0';
    snprintf(ma_login_domain, sizeof(ma_login_domain), "%s", domain);
    snprintf(ma_login_method, sizeof(ma_login_method), "%s", method ? method : "");
    pthread_mutex_unlock(&ma_login_mutex);

    pthread_t tid;
    if (pthread_create(&tid, NULL, ma_login_worker, NULL) == 0)
        pthread_detach(tid);
}

static void open_qq_wx_login_clicked(lv_event_t *e) {
    (void)e;
    open_ma_login_modal("qqmusic", "wx", "微信扫码登录 QQ 音乐");
}
static void open_qq_qq_login_clicked(lv_event_t *e) {
    (void)e;
    open_ma_login_modal("qqmusic", "qq", "QQ 扫码登录 QQ 音乐");
}
static void open_netease_login_clicked(lv_event_t *e) {
    (void)e;
    open_ma_login_modal("neteasecloudmusic", "", "网易云 App 扫码登录");
}

static void refresh_ma_login_overlay(void) {
    if (!ma_login_overlay || lv_obj_has_flag(ma_login_overlay, LV_OBJ_FLAG_HIDDEN))
        return;
    if (ma_login_auto_close_ms && monotonic_ms() >= ma_login_auto_close_ms) {
        ma_login_auto_close_ms = 0;
        lv_obj_add_flag(ma_login_overlay, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    bool dirty = false, has_qr = false, succeeded = false;
    char qr_path[160] = {0}, text[160] = {0};
    pthread_mutex_lock(&ma_login_mutex);
    dirty = ma_login_dirty;
    if (dirty) {
        ma_login_dirty = false;
        has_qr = ma_login_has_qr;
        succeeded = ma_login_succeeded;
        snprintf(qr_path, sizeof(qr_path), "%s", ma_login_qr_path);
        snprintf(text, sizeof(text), "%s", ma_login_status_text);
    }
    pthread_mutex_unlock(&ma_login_mutex);
    if (!dirty) return;
    if (text[0] && ma_login_status_label) {
        lv_label_set_text(ma_login_status_label, text);
        bool is_err = strstr(text, "失败") || strstr(text, "取消") || strstr(text, "超限");
        lv_obj_set_style_text_color(ma_login_status_label,
            lv_color_hex(is_err ? 0xf0a060 : 0xd99b4a), 0);
    }
    if (succeeded)
        ma_login_auto_close_ms = monotonic_ms() + 1500ULL;
    if (has_qr && qr_path[0] && ma_login_qr_canvas) {
        if (load_music_cover_from_path(qr_path, ma_login_qr_pixels,
                                       MA_LOGIN_QR_SIZE, MA_LOGIN_QR_SIZE)) {
            lv_canvas_set_buffer(ma_login_qr_canvas, ma_login_qr_pixels,
                                 MA_LOGIN_QR_SIZE, MA_LOGIN_QR_SIZE,
                                 LV_IMG_CF_TRUE_COLOR_ALPHA);
            lv_obj_clear_flag(ma_login_qr_canvas, LV_OBJ_FLAG_HIDDEN);
            lv_obj_invalidate(ma_login_qr_canvas);
        }
    }
}

static void refresh_settings_ma_admin(uint64_t now_ms) {
    if (!settings_ma_admin_label) return;
    if (settings_ma_admin_checked_ms && now_ms - settings_ma_admin_checked_ms < 3000)
        return;
    settings_ma_admin_checked_ms = now_ms;
    const char *path = getenv("XR_UI_MA_ADMIN_FILE");
    if (!path || !*path) path = "/data/xiaorui/snapcast/music-state/ma-admin-display.txt";
    char user[64] = {0}, pass[96] = {0}, text[240] = {0};
    FILE *file = fopen(path, "r");
    if (file) {
        if (fgets(user, sizeof(user), file) && fgets(pass, sizeof(pass), file)) {
            user[strcspn(user, "\r\n")] = '\0';
            pass[strcspn(pass, "\r\n")] = '\0';
            if (user[0] && pass[0])
                snprintf(text, sizeof(text),
                         "MA 管理账号：%s    密码：%s", user, pass);
        }
        fclose(file);
    }
    if (strcmp(lv_label_get_text(settings_ma_admin_label), text))
        lv_label_set_text(settings_ma_admin_label, text);
}

static void refresh_settings_ma(uint64_t now_ms) {
    if (!settings_ma_status) return;
    refresh_settings_ma_admin(now_ms);
    pthread_mutex_lock(&music_ma_cache_mutex);
    bool online = music_ma_status_cache_ready &&
                  now_ms - music_ma_cache_updated_ms <= 6000;
    pthread_mutex_unlock(&music_ma_cache_mutex);
    const char *text = online ? "已连接 · 板端 Music Assistant 在线"
                              : "暂不可用 · 等待 Music Assistant 连接";
    if (strcmp(lv_label_get_text(settings_ma_status), text)) {
        lv_label_set_text(settings_ma_status, text);
        lv_obj_set_style_text_color(settings_ma_status,
            lv_color_hex(online ? 0xd99b4a : 0xe5a24c), 0);
    }
}

static void build_settings(lv_obj_t *screen) {
    settings_page = panel(screen, 0, 185, 1080, 1450, 0x151310, 0);
    lv_obj_add_flag(settings_page, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(settings_page, LV_DIR_VER);
    lv_obj_set_style_pad_bottom(settings_page, 32, 0);
    settings_heading_label = label(settings_page, "把小瑞调到刚刚好", 74, 16, 950, large_font.font, 0xf3efe6);
    settings_subtitle_label = label(settings_page, "连接手机、调整声音，查看设备状态",
          76, 105, 920, body_font.font, 0x9b9284);
    lv_obj_t *card = panel(settings_page, 64, 960, 952, 590, 0x1d1a16, 28);
    settings_sound_card = card;
    accent_card(card, 0xe5a24c);
    label(card, "声音", 40, 22, 850, title_font.font, 0xe8e2d7);
    lv_obj_t *master_section = panel(card, 20, 76, 912, 248, 0x191714, 22);
    settings_master_section = master_section;
    accent_card(master_section, 0xe5a24c);
    label(master_section, "音乐音量", 24, 12, 840,
          body_font.font, 0xf2c98a);
    label(master_section, "调整当前设备的音乐播放音量", 24, 58,
          840, tag_font, 0xb5ac9e);
    volume_label = label(master_section, "等待连接", 24, 100, 800,
                         body_font.font, 0xd99b4a);
    volume_slider = lv_slider_create(master_section);
    lv_obj_set_pos(volume_slider, 28, 154);
    lv_obj_set_size(volume_slider, 820, 20);
    lv_slider_set_range(volume_slider, 10, 100);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(0x211e1a), LV_PART_MAIN);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(0xe5a24c), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_color(volume_slider, lv_color_hex(0xe5a24c), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_dir(volume_slider, LV_GRAD_DIR_HOR, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(0xf2c98a), LV_PART_KNOB);
    lv_obj_add_event_cb(volume_slider, volume_changed, LV_EVENT_RELEASED, NULL);
    lv_obj_add_state(volume_slider, LV_STATE_DISABLED);
    settings_master_min_label = label(master_section, "10", 28, 194, 120, tag_font, 0x9b9284);
    settings_master_mid_label = label(master_section, "50", 430, 194, 120, tag_font, 0x9b9284);
    settings_master_max_label = label(master_section, "100", 790, 194, 120, tag_font, 0x9b9284);

    lv_obj_t *voice_section = panel(card, 20, 334, 912, 248, 0x191714, 22);
    settings_voice_section = voice_section;
    accent_card(voice_section, 0xf2c98a);
    label(voice_section, "小瑞语音音量", 24, 12, 840,
          body_font.font, 0xf2c98a);
    label(voice_section, "单独调整唤醒回应、语音回答和提示音", 24, 58,
          840, tag_font, 0xb5ac9e);
    tts_volume_label = label(voice_section, "读取语音音量…", 24, 100, 800,
                             body_font.font, 0xe4cb91);
    tts_volume_slider = lv_slider_create(voice_section);
    lv_obj_set_pos(tts_volume_slider, 28, 154);
    lv_obj_set_size(tts_volume_slider, 820, 20);
    lv_slider_set_range(tts_volume_slider, 10, 100);
    lv_obj_set_style_bg_color(tts_volume_slider, lv_color_hex(0x211e1a), LV_PART_MAIN);
    lv_obj_set_style_bg_color(tts_volume_slider, lv_color_hex(0xf2c98a), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_color(tts_volume_slider, lv_color_hex(0xf2c98a), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_dir(tts_volume_slider, LV_GRAD_DIR_HOR, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(tts_volume_slider, lv_color_hex(0xffedbd), LV_PART_KNOB);
    lv_obj_add_event_cb(tts_volume_slider, tts_volume_changed, LV_EVENT_RELEASED, NULL);
    lv_obj_add_state(tts_volume_slider, LV_STATE_DISABLED);
    settings_voice_min_label = label(voice_section, "10", 28, 194, 120, tag_font, 0x9b9284);
    settings_voice_mid_label = label(voice_section, "55", 430, 194, 120, tag_font, 0x9b9284);
    settings_voice_max_label = label(voice_section, "100", 790, 194, 120, tag_font, 0x9b9284);
    lv_obj_t *pairing = panel(settings_page, 64, 180, 952, 360, 0x191714, 28);
    settings_pairing_card = pairing;
    accent_card(pairing, 0xe5a24c);
    label(pairing, "手机连接与控制", 40, 24, 800, title_font.font, 0xe8e2d7);
    pairing_qr_canvas = lv_canvas_create(pairing);
    lv_canvas_set_buffer(pairing_qr_canvas, pairing_qr_pixels, PAIRING_QR_SIZE,
                         PAIRING_QR_SIZE, LV_IMG_CF_TRUE_COLOR);
    lv_obj_set_pos(pairing_qr_canvas, 40, 88);
    lv_obj_add_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN);
    pairing_code_label = label(pairing, "正在读取音乐服务配对状态…", 290, 84,
                               620, body_font.font, 0xd99b4a);
    pairing_url_label = label(pairing, "", 290, 140, 620, tag_font, 0x9b9284);
    pairing_hint_label = label(pairing,
          "扫码进入小瑞音乐；手机需与设备同网。",
          290, 184, 620, tag_font, 0x9b9284);
    pairing_refresh_button = button(pairing, "生成扫码配对码", 290, 246, 620,
                                     pairing_refresh, NULL);
    pairing_set_layout(false);
    (void)pairing_refresh_button;

    settings_ma_card = panel(settings_page, 64, 560, 952, 430, 0x211e1a, 28);
    accent_card(settings_ma_card, 0xe5a24c);
    label(settings_ma_card, "音乐账号与曲库", 36, 22, 320,
          title_font.font, 0xf2c98a);
    settings_ma_status = label(settings_ma_card, "正在检查板端服务…", 356, 28,
                               500, body_font.font, 0xd99b4a);
    qq_wx_login_button = button(settings_ma_card, "QQ音乐(微信)", 36, 82, 260,
                                open_qq_wx_login_clicked, NULL);
    lv_obj_set_height(qq_wx_login_button, 64);
    lv_obj_set_style_bg_color(qq_wx_login_button, lv_color_hex(0x211e1a), 0);
    lv_obj_set_style_border_color(qq_wx_login_button, lv_color_hex(0x52c48c), 0);
    qq_qq_login_button = button(settings_ma_card, "QQ音乐(QQ)", 312, 82, 260,
                                open_qq_qq_login_clicked, NULL);
    lv_obj_set_height(qq_qq_login_button, 64);
    lv_obj_set_style_bg_color(qq_qq_login_button, lv_color_hex(0x211e1a), 0);
    lv_obj_set_style_border_color(qq_qq_login_button, lv_color_hex(0xe5a24c), 0);
    netease_login_button = button(settings_ma_card, "网易云音乐", 588, 82, 260,
                                  open_netease_login_clicked, NULL);
    lv_obj_set_height(netease_login_button, 64);
    lv_obj_set_style_bg_color(netease_login_button, lv_color_hex(0x52252a), 0);
    lv_obj_set_style_border_color(netease_login_button, lv_color_hex(0xe57373), 0);
    settings_ma_qr_canvas = lv_canvas_create(settings_ma_card);
    lv_canvas_set_buffer(settings_ma_qr_canvas, settings_ma_qr_pixels,
                         SETTINGS_MA_QR_SIZE, SETTINGS_MA_QR_SIZE,
                         LV_IMG_CF_TRUE_COLOR);
    lv_obj_set_pos(settings_ma_qr_canvas, 36, 174);
    lv_obj_add_flag(settings_ma_qr_canvas, LV_OBJ_FLAG_HIDDEN);
    label(settings_ma_card,
          "专业用户可扫码免密进入 MA 后台，\n"
          "管理更多音乐源与曲库（需同局域网）。",
          278, 178, 580, tag_font, 0xb5ac9e);
    settings_ma_url_label = label(settings_ma_card, "等待服务和局域网就绪…",
                                   278, 266, 580, tag_font, 0xe5a24c);
    settings_ma_admin_label = label(settings_ma_card, "", 278, 330, 580,
                                     tag_font, 0xf2c98a);
    refresh_settings_ma(monotonic_ms());

    lv_obj_t *details = panel(settings_page, 64, 1580, 952, 460, 0x1d1a16, 28);
    settings_device_card = details;
    accent_card(details, 0xf2c98a);
    settings_dev_title = label(details, "设备与网络", 40, 32, 800, title_font.font, 0xe8e2d7);
    settings_dev_net_cap = label(details, "网络连接", 40, 110, 280, body_font.font, 0x9b9284);
    settings_network_status = label(details, "正在检查网络…", 320, 110, 560, body_font.font, 0xd99b4a);
    settings_dev_svc_cap = label(details, "语音服务", 40, 180, 280, body_font.font, 0x9b9284);
    service_label = label(details, "未连接", 320, 180, 560, body_font.font, 0xd99b4a);
    settings_dev_state_cap = label(details, "语音状态", 40, 245, 280, body_font.font, 0x9b9284);
    detail_volume = label(details, "--", 320, 245, 560, body_font.font, 0xd99b4a);
    wifi_settings_button = button(details, "Wi-Fi 设置", 40, 312, 276,
                                  open_wifi_overlay_clicked, NULL);
    lv_obj_set_height(wifi_settings_button, 72);
    lv_obj_set_style_bg_color(wifi_settings_button, lv_color_hex(0x211e1a), 0);
    lv_obj_set_style_border_color(wifi_settings_button, lv_color_hex(0xe5a24c), 0);
    orientation_toggle = button(details,
                                xr_display_is_landscape() ? "切换竖屏" : "切换横屏",
                                338, 312, 276, toggle_orientation, NULL);
    lv_obj_set_height(orientation_toggle, 72);
    diagnostics_toggle = button(details, "运行信息", 636, 312, 276,
                                toggle_diagnostics, NULL);
    lv_obj_add_flag(diagnostics_toggle, LV_OBJ_FLAG_HIDDEN);
    memory_caption = label(details, "界面内存", 40, 394, 280, body_font.font, 0x9b9284);
    memory_label = label(details, "--", 320, 394, 560, body_font.font, 0xd99b4a);
    /* 将技术指标收在可选详情中，普通使用时设置页只显示服务状态。 */
    uptime_caption = label(details, "运行时长", 40, 446, 280, body_font.font, 0x9b9284);
    uptime_label = label(details, "--", 320, 446, 560, body_font.font, 0xd99b4a);
    platform_label = label(details, "RK3562 · LVGL / Wayland",
                           40, 492, 880, tag_font, 0x8a8275);
    lv_obj_add_flag(memory_caption, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(memory_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(uptime_caption, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(uptime_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(platform_label, LV_OBJ_FLAG_HIDDEN);
    settings_notice_label = label(settings_page, "连接中断时控制会自动禁用，"
          "不影响语音程序继续运行。",
          76, 2160, 900, body_font.font, 0x9b9284);
    lv_obj_t *exit = button(settings_page, "退出小瑞", 64, 2260, 952, exit_ui, NULL);
    settings_exit_button = exit;
    exit_caption = lv_obj_get_child(exit, 0);
    settings_exit_hint = label(settings_page, "退出后回到系统界面，语音服务与 NPU 一并释放。",
          76, 2370, 900, body_font.font, 0x9b9284);
    lv_obj_add_flag(settings_exit_button, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(settings_exit_hint, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(settings_page, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *create_transport_icon(lv_obj_t *parent, lv_color32_t *pixels,
                                       int x, int y) {
    lv_obj_t *icon = lv_canvas_create(parent);
    lv_obj_remove_style_all(icon);
    lv_obj_set_pos(icon, x, y);
    lv_obj_set_size(icon, XR_TRANSPORT_ICON_SIZE, XR_TRANSPORT_ICON_SIZE);
    lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    lv_canvas_set_buffer(icon, pixels, XR_TRANSPORT_ICON_SIZE,
                         XR_TRANSPORT_ICON_SIZE, LV_IMG_CF_TRUE_COLOR_ALPHA);
    lv_canvas_fill_bg(icon, lv_color_black(), LV_OPA_TRANSP);
    return icon;
}

static void build_music_page(lv_obj_t *screen) {
    music_page = panel(screen, 0, 0, 1080, 1920, 0x0e0d0b, 0);
    lv_obj_add_flag(music_page, LV_OBJ_FLAG_HIDDEN);
    label(music_page, "♫", 42, 19, 42, title_font.font, 0xe5a24c);
    label(music_page, "小瑞音乐", 91, 17, 330, title_font.font, 0xf3efe6);
    music_back_button = button(music_page, "‹", 42, 77, 78,
                               open_music_library, NULL);
    lv_obj_set_style_bg_opa(music_back_button, LV_OPA_0, 0);
    lv_obj_set_style_border_width(music_back_button, 0, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(music_back_button, 0),
                               large_font.font, 0);
    music_library_return_button = music_back_button;
    music_player_heading = label(music_page, "正在播放", 326, 82, 428,
                                 title_font.font, 0xf3efe6);
    lv_obj_set_style_text_align(music_player_heading, LV_TEXT_ALIGN_CENTER, 0);
    music_more_button = label(music_page, "•••", 948, 93, 90,
                              title_font.font, 0xe4e2df);
    lv_obj_set_style_text_align(music_more_button, LV_TEXT_ALIGN_CENTER, 0);
    music_status_label = label(music_page, "已连接 · Snapcast", 108, 160,
                               440, body_font.font, 0xf0c17b);
    music_sync_badge = label(music_page, "▱  多房间同步播放  ›", 574, 160, 270,
          body_font.font, 0xd6cfc2);
    music_tempo_pill = panel(music_page, 864, 157, 150, 40,
                             0x211e1a, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(music_tempo_pill, LV_OPA_80, 0);
    lv_obj_set_style_border_width(music_tempo_pill, 0, 0);
    music_tempo_label = label(music_tempo_pill, "-- BPM", 0, 4, 150,
                              tag_font, 0xf4d3a1);
    lv_obj_set_style_text_align(music_tempo_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(music_tempo_pill, LV_OBJ_FLAG_HIDDEN);

    music_visualizer_glow = panel(music_page, 52, 870, 976, 92,
                                  0x211e1a, 36);
    lv_obj_set_style_bg_opa(music_visualizer_glow, LV_OPA_0, 0);
    lv_obj_set_style_border_width(music_visualizer_glow, 0, 0);
    for (int index = 0; index < XR_MUSIC_VIS_BARS; ++index) {
        music_visualizer_bars[index] = lv_line_create(music_page);
        lv_obj_remove_style_all(music_visualizer_bars[index]);
        lv_obj_set_pos(music_visualizer_bars[index], 0, 0);
        lv_obj_set_size(music_visualizer_bars[index], 1080, 1920);
        lv_obj_clear_flag(music_visualizer_bars[index], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_line_width(music_visualizer_bars[index], 7, 0);
        lv_obj_set_style_line_rounded(music_visualizer_bars[index], true, 0);
        lv_obj_set_style_line_opa(music_visualizer_bars[index], LV_OPA_0, 0);
        lv_obj_set_style_line_color(music_visualizer_bars[index],
                                    lv_color_hex(visualizer_color(index)), 0);
    }
    music_vis_idle_settled = false;
    update_music_visualizer(NULL, 0, false);
    music_art_frame = panel(music_page, 62, 240, 956, 620, 0x0e0d0b, 34);
    lv_obj_set_style_clip_corner(music_art_frame, true, 0);
    lv_obj_set_style_border_width(music_art_frame, 1, 0);
    lv_obj_set_style_border_color(music_art_frame, lv_color_hex(0x2e2a24), 0);
    lv_obj_set_style_border_opa(music_art_frame, LV_OPA_50, 0);
    music_player_art = lv_canvas_create(music_art_frame);
    lv_obj_set_pos(music_player_art, 0, 0);
    lv_obj_set_size(music_player_art, 956, 620);
    draw_music_art(music_player_art, music_art_large, 956, 620);
    music_art_loaded = load_music_cover(music_art_large, 956, 620);
    if (music_art_loaded)
        lv_canvas_set_buffer(music_player_art, music_art_large, 956, 620,
                             LV_IMG_CF_TRUE_COLOR_ALPHA);
    lv_obj_set_width(music_player_art, 956);
    lv_obj_move_foreground(music_visualizer_bars[0]);
    for (int index = 1; index < XR_MUSIC_VIS_BARS; ++index)
        lv_obj_move_foreground(music_visualizer_bars[index]);
    lv_obj_move_foreground(music_tempo_pill);

    music_title_label = label(music_page, "还没有选择歌曲", 68, 977,
                              944, title_font.font, 0xf3efe6);
    lv_obj_set_style_text_align(music_title_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(music_title_label, LV_LABEL_LONG_DOT);
    lv_obj_set_width(music_title_label, 944);
    music_subtitle_label = label(music_page, "从曲库选择音乐开始播放", 68, 1040, 944,
                                 body_font.font, 0x9b9284);
    lv_obj_set_style_text_align(music_subtitle_label, LV_TEXT_ALIGN_CENTER, 0);
    music_elapsed_label = label(music_page, "0:00", 64, 1139, 180,
                                tag_font, 0xb5ac9e);
    music_duration_label = label(music_page, "--:--", 836, 1139, 180,
                                 tag_font, 0xb5ac9e);
    lv_obj_set_style_text_align(music_duration_label, LV_TEXT_ALIGN_RIGHT, 0);
    music_progress_bar = lv_slider_create(music_page);
    lv_obj_set_pos(music_progress_bar, 64, 1110);
    lv_obj_set_size(music_progress_bar, 952, 22);
    lv_slider_set_range(music_progress_bar, 0, 1000);
    lv_slider_set_value(music_progress_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(music_progress_bar, lv_color_hex(0x2e2a24), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(music_progress_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(music_progress_bar, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(music_progress_bar, lv_color_hex(0xe5a24c), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(music_progress_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(music_progress_bar, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(music_progress_bar, lv_color_hex(0xffe8ca), LV_PART_KNOB);
    lv_obj_set_style_radius(music_progress_bar, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_bg_color(music_progress_bar, lv_color_hex(0x211e1a), LV_PART_MAIN | LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(music_progress_bar, lv_color_hex(0x3d362d), LV_PART_INDICATOR | LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(music_progress_bar, lv_color_hex(0x8a8275), LV_PART_KNOB | LV_STATE_DISABLED);
    lv_obj_add_event_cb(music_progress_bar, music_seek_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(music_progress_bar, music_seek_event, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(music_progress_bar, music_seek_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_state(music_progress_bar, LV_STATE_DISABLED);
    music_previous_button = button(music_page, "", 190, 1224, 180,
                                   music_previous, NULL);
    lv_obj_set_style_pad_all(music_previous_button, 0, 0);
    lv_obj_set_style_bg_opa(music_previous_button, LV_OPA_0, 0);
    lv_obj_set_style_border_width(music_previous_button, 0, 0);
    lv_obj_set_style_bg_opa(music_previous_button, LV_OPA_0, LV_STATE_DISABLED);
    lv_obj_set_style_border_width(music_previous_button, 0, LV_STATE_DISABLED);
    lv_obj_add_flag(lv_obj_get_child(music_previous_button, 0), LV_OBJ_FLAG_HIDDEN);
    music_previous_icon = create_transport_icon(music_previous_button,
        music_previous_icon_pixels, 58, 15);
    music_toggle_button = button(music_page, "", 462, 1197, 156,
                                 music_toggle, NULL);
    lv_obj_set_style_pad_all(music_toggle_button, 0, 0);
    lv_obj_add_flag(lv_obj_get_child(music_toggle_button, 0), LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_size(music_toggle_button, 156, 156);
    lv_obj_set_style_radius(music_toggle_button, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(music_toggle_button, lv_color_hex(0xffc36a), 0);
    lv_obj_set_style_bg_grad_color(music_toggle_button, lv_color_hex(0xec934a), 0);
    lv_obj_set_style_bg_grad_dir(music_toggle_button, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(music_toggle_button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(music_toggle_button, lv_color_hex(0xe5a24c),
                              LV_STATE_DISABLED);
    lv_obj_set_style_bg_grad_color(music_toggle_button, lv_color_hex(0xe8904a),
                                   LV_STATE_DISABLED);
    lv_obj_set_style_bg_opa(music_toggle_button, LV_OPA_COVER,
                            LV_STATE_DISABLED);
    lv_obj_set_style_border_color(music_toggle_button, lv_color_hex(0xffca88),
                                  LV_STATE_DISABLED);
    lv_obj_set_style_border_width(music_toggle_button, 2, LV_STATE_DISABLED);
    lv_obj_set_style_border_color(music_toggle_button, lv_color_hex(0xffd799), 0);
    lv_obj_set_style_border_width(music_toggle_button, 2, 0);
    lv_obj_set_style_shadow_width(music_toggle_button, 30, 0);
    lv_obj_set_style_shadow_color(music_toggle_button, lv_color_hex(0xffa74c), 0);
    lv_obj_set_style_shadow_opa(music_toggle_button, LV_OPA_40, 0);
    music_play_icon = create_transport_icon(music_toggle_button,
        music_play_icon_pixels, 46, 46);
    set_music_play_icon(false);
    music_next_button = button(music_page, "", 710, 1224, 180,
                               music_next, NULL);
    lv_obj_set_style_pad_all(music_next_button, 0, 0);
    lv_obj_set_style_bg_opa(music_next_button, LV_OPA_0, 0);
    lv_obj_set_style_border_width(music_next_button, 0, 0);
    lv_obj_set_style_bg_opa(music_next_button, LV_OPA_0, LV_STATE_DISABLED);
    lv_obj_set_style_border_width(music_next_button, 0, LV_STATE_DISABLED);
    lv_obj_add_flag(lv_obj_get_child(music_next_button, 0), LV_OBJ_FLAG_HIDDEN);
    music_next_icon = create_transport_icon(music_next_button,
        music_next_icon_pixels, 58, 15);
    update_music_transport_icons();

    music_shuffle_button = button(music_page, "随机", 44, 1262, 128,
                                  music_shuffle_clicked, NULL);
    lv_obj_set_height(music_shuffle_button, 56);
    lv_obj_set_style_radius(music_shuffle_button, 22, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(music_shuffle_button, 0), body_font.font, 0);
    lv_obj_add_flag(music_shuffle_button, LV_OBJ_FLAG_HIDDEN);

    music_repeat_button = button(music_page, "顺序", 908, 1262, 128,
                                 music_repeat_clicked, NULL);
    lv_obj_set_height(music_repeat_button, 56);
    lv_obj_set_style_radius(music_repeat_button, 22, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(music_repeat_button, 0), body_font.font, 0);
    lv_obj_add_flag(music_repeat_button, LV_OBJ_FLAG_HIDDEN);
    update_music_mode_buttons();
    lv_obj_t *output_card = panel(music_page, 38, 1430, 1004, 108,
                                  0x191714, 28);
    music_output_card = output_card;
    lv_obj_set_style_bg_opa(output_card, LV_OPA_80, 0);
    lv_obj_set_style_border_width(output_card, 1, 0);
    lv_obj_set_style_border_color(output_card, lv_color_hex(0x2e2a24), 0);
    label(output_card, "◉", 34, 27, 58, title_font.font, 0xffbd67);
    lv_obj_t *divider = panel(output_card, 128, 24, 2, 60, 0x3d362d, 0);
    (void)divider;
    label(output_card, "Snapcast  ·  多房间同步播放", 162, 26, 760,
          body_font.font, 0xf3efe6);
    label(output_card, "›", 930, 24, 40, title_font.font, 0xb5ac9e);

    music_volume_label = label(music_page, "音量", 56, 1586,
                               92, body_font.font, 0xe4d8c9);
    music_volume_percent_label = label(music_page, "35%", 948, 1586,
                                       72, body_font.font, 0xd6cfc2);
    music_volume_slider = lv_slider_create(music_page);
    lv_obj_set_pos(music_volume_slider, 166, 1601);
    lv_obj_set_size(music_volume_slider, 744, 24);
    lv_slider_set_range(music_volume_slider, 0, 100);
    lv_slider_set_value(music_volume_slider, music_volume, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(music_volume_slider, lv_color_hex(0x2e2a24), LV_PART_MAIN);
    lv_obj_set_style_bg_color(music_volume_slider, lv_color_hex(0xe5a24c), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(music_volume_slider, lv_color_hex(0xffe3c0), LV_PART_KNOB);
    lv_obj_set_style_bg_color(music_volume_slider, lv_color_hex(0x211e1a), LV_PART_MAIN | LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(music_volume_slider, lv_color_hex(0x2e2a24), LV_PART_INDICATOR | LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(music_volume_slider, lv_color_hex(0x8a8275), LV_PART_KNOB | LV_STATE_DISABLED);
    lv_obj_add_event_cb(music_volume_slider, music_volume_changed, LV_EVENT_RELEASED, NULL);
    set_music_controls(false, false);
    music_vol_min_label = label(music_page, "0", 164, 1641, 80, tag_font, 0x8a8275);
    music_vol_max_label = label(music_page, "100", 840, 1641, 88, tag_font, 0x8a8275);
}

static void build_music_library_page(lv_obj_t *screen) {
    music_library_page = panel(screen, 0, 185, 1080, 1450, 0x151310, 0);
    lv_obj_add_flag(music_library_page, LV_OBJ_FLAG_HIDDEN);
    music_library_heading_label = label(music_library_page, "小瑞音乐", 54, 32, 620, large_font.font, 0xf3efe6);
    music_library_status_dot = panel(music_library_page, 754, 53, 18, 18,
                                     0xe5a24c, LV_RADIUS_CIRCLE);
    music_library_status_label = label(music_library_page, "本地曲库 · 未连接",
                                       782, 35, 250, body_font.font, 0xada496);

    lv_obj_t *now = panel(music_library_page, 28, 112, 1024, 300, 0x191714, 30);
    music_library_now_card = now;
    lv_obj_set_style_border_width(now, 1, 0);
    lv_obj_set_style_border_color(now, lv_color_hex(0x2e2a24), 0);
    music_home_art = lv_canvas_create(now);
    lv_obj_set_pos(music_home_art, 28, 28);
    lv_obj_set_style_radius(music_home_art, 24, 0);
    lv_obj_set_style_clip_corner(music_home_art, true, 0);
    draw_music_art(music_home_art, music_art_small, 220, 220);
    if (music_art_loaded) {
        make_music_cover_thumbnail();
        lv_canvas_set_buffer(music_home_art, music_art_small, 220, 220,
                             LV_IMG_CF_TRUE_COLOR_ALPHA);
    }
    music_home_state_label = label(now, "准备就绪", 280, 28, 500,
                                   body_font.font, 0xe5a24c);
    music_now_label = label(now, "正在读取播放状态…", 280, 76, 690,
                            title_font.font, 0xf3efe6);
    lv_label_set_long_mode(music_now_label, LV_LABEL_LONG_DOT);
    lv_obj_set_width(music_now_label, 690);
    music_library_now_sub = label(now, "Snapcast · 多房间同步播放", 282, 136, 700,
          body_font.font, 0xada496);
    music_library_open_btn = button(now, "打开播放页", 280, 184, 300, show_music_player, NULL);
    music_lib_prev_btn = button(now, "‹", 604, 184, 108, music_previous, NULL);
    music_lib_toggle_btn = button(now, "播放", 726, 184, 140, music_toggle, NULL);
    music_lib_next_btn = button(now, "›", 880, 184, 108, music_next, NULL);
    lv_obj_set_style_bg_color(music_lib_toggle_btn, lv_color_hex(0x211e1a), 0);
    lv_obj_set_style_border_color(music_lib_toggle_btn, lv_color_hex(0xe5a24c), 0);

    music_library_local_tab = button(music_library_page, "本地音乐", 54, 444, 444,
                                     select_local_music_library, NULL);
    music_library_ma_tab = button(music_library_page, "Music Assistant", 520, 444, 444,
                                  select_ma_music_library, NULL);
    for (int index = 0; index < 2; ++index) {
        lv_obj_t *tab = index ? music_library_ma_tab : music_library_local_tab;
        lv_obj_set_height(tab, 58);
        lv_obj_set_style_radius(tab, 24, 0);
        lv_obj_set_style_border_width(tab, 1, 0);
        lv_obj_set_style_bg_opa(tab, LV_OPA_COVER, 0);
        lv_obj_set_style_shadow_width(tab, 12, 0);
        lv_obj_set_style_shadow_opa(tab, LV_OPA_20, 0);
    }
    update_music_library_tabs();
    music_library_hint = label(music_library_page, "设备中的音乐 · 点击即可播放", 58, 518, 720,
                               body_font.font, 0x9b9284);
    music_library_refresh_btn = button(music_library_page, "刷新曲库", 810, 510, 210,
                                       open_music_library, NULL);
    lv_obj_set_height(music_library_refresh_btn, 56);
    lv_obj_set_style_radius(music_library_refresh_btn, 22, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(music_library_refresh_btn, 0), body_font.font, 0);

    static const char *filter_labels[5] = {"全部", "歌单", "QQ 音乐", "网易云", "本地"};
    for (int i = 0; i < 5; ++i) {
        music_library_filter_pills[i] = button(music_library_page, filter_labels[i],
                                               0, 0, 180, select_music_source_filter,
                                               (void *)(intptr_t)i);
        lv_obj_set_height(music_library_filter_pills[i], 76);
        lv_obj_set_style_radius(music_library_filter_pills[i], 30, 0);
        lv_obj_set_ext_click_area(music_library_filter_pills[i], 12);
        lv_obj_set_style_text_font(lv_obj_get_child(music_library_filter_pills[i], 0),
                                   title_font.font, 0);
        lv_obj_add_flag(music_library_filter_pills[i], LV_OBJ_FLAG_HIDDEN);
    }
    update_music_filter_pills();
    music_library_list = lv_obj_create(music_library_page);
    lv_obj_remove_style_all(music_library_list);
    lv_obj_set_pos(music_library_list, 54, 586);
    lv_obj_set_size(music_library_list, 972, 820);
    lv_obj_set_style_bg_opa(music_library_list, LV_OPA_TRANSP, 0);
    lv_obj_set_scrollbar_mode(music_library_list, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_scroll_dir(music_library_list, LV_DIR_VER);
    lv_obj_clear_flag(music_library_list, LV_OBJ_FLAG_SCROLL_ELASTIC);
    music_empty_card = panel(music_library_page, 54, 586, 972, 500,
                             0x191714, 30);
    accent_card(music_empty_card, 0xe5a24c);
    lv_obj_set_style_border_width(music_empty_card, 1, 0);
    lv_obj_set_style_border_color(music_empty_card, lv_color_hex(0x211e1a), 0);
    music_empty_title = label(music_empty_card, "正在读取本地曲库…", 42, 66,
                              880, title_font.font, 0xf3efe6);
    music_empty_detail = label(music_empty_card,
          "添加歌曲后会显示在这里。也可以从手机或电脑的音乐管理页上传，\n"
          "完成后点下方刷新。",
          42, 136, 880, body_font.font, 0x9b9284);
    button(music_empty_card, "刷新曲库", 42, 264, 340, open_music_library, NULL);
    lv_obj_clear_flag(music_empty_card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_move_foreground(music_empty_card);
}

static void refresh_music(uint64_t now_ms) {
    music_seek_apply_completion();
    if (!music_visible)
        return;
    if (beat_client.fd < 0 && now_ms - last_beat_retry_ms >= 1000) {
        last_beat_retry_ms = now_ms;
        (void)xr_beat_client_open(&beat_client, NULL);
    }
    int beat_state = beat_client.fd >= 0
        ? xr_beat_client_read(&beat_client, &last_beat_frame)
        : XR_BEAT_FRAME_INACTIVE;
    if (beat_state == XR_BEAT_FRAME_REPLACED) {
        /* A PCM reopen replaces the plugin's named shm object. Re-map it now
         * instead of holding the old, unlinked inode until the UI restarts. */
        xr_beat_client_close(&beat_client);
        if (xr_beat_client_open(&beat_client, NULL) == 0)
            beat_state = xr_beat_client_read(&beat_client, &last_beat_frame);
        else
            beat_state = XR_BEAT_FRAME_INACTIVE;
    }
    if (music_refresh_updates_allowed()) {
        if (beat_state == XR_BEAT_FRAME_READY) {
            update_music_visualizer(last_beat_frame.bands,
                                    last_beat_frame.energy, true);
            update_music_center(&last_beat_frame, true, now_ms);
        } else {
            update_music_visualizer(NULL, 0, false);
            update_music_center(NULL, false, now_ms);
        }
    }
    if (music_refresh_updates_allowed() && now_ms - last_music_poll_ms >= 1800) {
        last_music_poll_ms = now_ms;
        if (refresh_music_status_from_service() == 0) {
            set_music_library_connection(true);
            for (unsigned long index = 0; index < XR_MUSIC_LIBRARY_CAP; ++index) {
                bool current = music_tracks[index].title[0] &&
                               strstr(current_music_status, music_tracks[index].title) != NULL;
                if (music_track_marks[index]) {
                    if (current) lv_obj_clear_flag(music_track_marks[index], LV_OBJ_FLAG_HIDDEN);
                    else lv_obj_add_flag(music_track_marks[index], LV_OBJ_FLAG_HIDDEN);
                }
                if (music_track_rows[index]) {
                    lv_obj_set_style_bg_color(music_track_rows[index],
                        lv_color_hex(current ? 0x211e1a : 0x191714), 0);
                    lv_obj_set_style_border_color(music_track_rows[index],
                        lv_color_hex(current ? 0x9b8058 : 0x2e2a24), 0);
                }
            }
        } else if (music_seek_is_busy()) {
            if (music_status_label)
                lv_label_set_text(music_status_label,
                                  "定位结果未确认，正在等待播放状态…");
        } else {
            current_music_status[0] = '\0';
            set_music_session_display(NULL, false);
            xr_music_status_t unavailable = {0};
            snprintf(unavailable.state, sizeof(unavailable.state), "stopped");
            set_music_timeline(&unavailable);
            set_music_library_connection(false);
            if (music_empty_detail)
                lv_label_set_text(music_empty_detail,
                                  "本机音乐服务暂时没有响应。请稍后刷新；\n小瑞语音仍可正常使用。");
            set_music_play_icon(false);
        }
    }
}

static void build_degraded_ui(lv_obj_t *screen) {
    int h = xr_display_height();
    label(screen, "X I A O R U I", 74, 57, 500, &lv_font_montserrat_28, 0xe5a24c);
    label(screen, "CHINESE FONT MISSING", 74, h > 1200 ? 420 : 220, 900, &lv_font_montserrat_28, 0xf3efe6);
    label(screen, "The panel runs in degraded mode.", 74, h > 1200 ? 500 : 300, 900, &lv_font_montserrat_20, 0x9b9284);
    label(screen, "Expected:", 74, h > 1200 ? 600 : 400, 300, &lv_font_montserrat_20, 0x857d70);
    label(screen, font_path_used ? font_path_used : "(unset)", 74, h > 1200 ? 640 : 440, 930, &lv_font_montserrat_20, 0x857d70);
    label(screen, "Voice assistant keeps working.", 74, h > 1200 ? 740 : 540, 900, &lv_font_montserrat_20, 0x9b9284);
    lv_obj_t *exit = button(screen, "EXIT", 64, h - 170, 285, exit_ui, NULL);
    exit_caption = lv_obj_get_child(exit, 0);
}

static void layout_standby(void) {
    if (!standby_overlay)
        return;
    int W = xr_display_width();
    int H = xr_display_height();
    bool landscape = xr_display_is_landscape();
    lv_obj_set_pos(standby_overlay, 0, 0);
    lv_obj_set_size(standby_overlay, W, H);
    int cy = landscape ? H * 36 / 100 : H * 34 / 100;
    lv_obj_set_pos(standby_clock_label, 40, cy - 110);
    lv_obj_set_width(standby_clock_label, W - 80);
    lv_obj_set_pos(standby_date_label, 40, cy + 72);
    lv_obj_set_width(standby_date_label, W - 80);
    lv_obj_set_pos(standby_divider, (W - 140) / 2, cy + 144);
    lv_obj_set_pos(standby_media_label, 80, cy + 186);
    lv_obj_set_width(standby_media_label, W - 160);
    lv_obj_set_pos(standby_hint_label, 40, H - 88);
    lv_obj_set_width(standby_hint_label, W - 80);
    if (standby_night_btn) {
        lv_obj_set_pos(standby_night_btn, W - 176, 36);
        lv_obj_set_size(standby_night_btn, 140, 52);
    }
}

static bool standby_is_night_mode(int hour) {
    if (standby_night_override >= 0)
        return standby_night_override != 0;
    return hour >= 22 || hour < 7;
}

static void apply_standby_palette(bool night) {
    if (!standby_overlay) return;
    lv_obj_set_style_bg_color(standby_overlay, lv_color_hex(night ? 0x0e0d0b : 0x0e0d0b), 0);
    lv_obj_set_style_bg_grad_color(standby_overlay, lv_color_hex(night ? 0x0e0d0b : 0x151310), 0);
    lv_obj_set_style_text_color(standby_clock_label, lv_color_hex(night ? 0x7d6c56 : 0xf3efe6), 0);
    lv_obj_set_style_text_color(standby_date_label, lv_color_hex(night ? 0x3d362d : 0xe5a24c), 0);
    lv_obj_set_style_bg_color(standby_divider, lv_color_hex(night ? 0x191714 : 0xe5a24c), 0);
    lv_obj_set_style_text_color(standby_media_label, lv_color_hex(night ? 0x3d362d : 0xd6cfc2), 0);
    lv_obj_set_style_text_color(standby_hint_label, lv_color_hex(night ? 0x211e1a : 0x3d362d), 0);
    if (standby_night_btn) {
        lv_obj_set_style_bg_color(standby_night_btn, lv_color_hex(night ? 0x151310 : 0x191714), 0);
        lv_obj_set_style_border_color(standby_night_btn, lv_color_hex(night ? 0x3b3528 : 0x3a342c), 0);
        lv_obj_t *lbl = lv_obj_get_child(standby_night_btn, 0);
        if (lbl) {
            lv_label_set_text(lbl, night ? "🌙 夜间" : "☀ 正常");
            lv_obj_set_style_text_color(lbl, lv_color_hex(night ? 0x9c886b : 0xada496), 0);
        }
    }
}

static void toggle_standby_night(lv_event_t *event) {
    lv_event_stop_bubbling(event);
    time_t now = time(NULL);
    struct tm local;
    int hour = localtime_r(&now, &local) ? local.tm_hour : 12;
    bool next = !standby_is_night_mode(hour);
    standby_night_override = next ? 1 : 0;
    apply_standby_palette(next);
}

static void refresh_standby(void) {
    if (!standby_overlay || !standby_visible)
        return;
    time_t now = time(NULL);
    struct tm local;
    if (localtime_r(&now, &local) && local.tm_min != standby_displayed_min) {
        standby_displayed_min = local.tm_min;
        char clk[16];
        snprintf(clk, sizeof(clk), "%02d:%02d", local.tm_hour, local.tm_min);
        lv_label_set_text(standby_clock_label, clk);
        static const char *weekdays[7] = {"日", "一", "二", "三", "四", "五", "六"};
        char dt[48];
        snprintf(dt, sizeof(dt), "%d月%d日  星期%s",
                 local.tm_mon + 1, local.tm_mday, weekdays[local.tm_wday]);
        lv_label_set_text(standby_date_label, dt);
        apply_standby_palette(standby_is_night_mode(local.tm_hour));
    }
    const char *media = (home_playing_title &&
                         strcmp(lv_label_get_text(home_playing_title), "还没有选择歌曲") != 0)
        ? lv_label_get_text(home_playing_title) : NULL;
    char media_line[XR_MUSIC_TEXT_CAP + 32];
    if (media && *media)
        snprintf(media_line, sizeof(media_line), "♫  %s", media);
    else
        snprintf(media_line, sizeof(media_line), "叫一声「小瑞小瑞」随时唤醒");
    if (strcmp(lv_label_get_text(standby_media_label), media_line) != 0)
        lv_label_set_text(standby_media_label, media_line);
}

static void show_standby(void) {
    if (!standby_overlay || standby_visible)
        return;
    standby_visible = true;
    standby_displayed_min = -1;
    layout_standby();
    refresh_standby();
    lv_obj_clear_flag(standby_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(standby_overlay);
}

static void hide_standby(lv_event_t *event) {
    (void)event;
    last_activity_ms = monotonic_ms();
    if (!standby_overlay || !standby_visible)
        return;
    standby_visible = false;
    lv_obj_add_flag(standby_overlay, LV_OBJ_FLAG_HIDDEN);
}

static void clock_clicked(lv_event_t *event) {
    (void)event;
    show_standby();
}

static void build_standby_overlay(lv_obj_t *screen) {
    standby_overlay = panel(screen, 0, 0, xr_display_width(), xr_display_height(),
                            0x0e0d0b, 0);
    lv_obj_set_style_bg_grad_color(standby_overlay, lv_color_hex(0x151310), 0);
    lv_obj_set_style_bg_grad_dir(standby_overlay, LV_GRAD_DIR_VER, 0);
    lv_obj_add_flag(standby_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(standby_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(standby_overlay, hide_standby, LV_EVENT_CLICKED, NULL);

    const lv_font_t *hero_font = standby_clock_font.font ? standby_clock_font.font : large_font.font;
    standby_clock_label = label(standby_overlay, "--:--", 40, 260, 1000, hero_font, 0xf3efe6);
    lv_obj_set_style_text_align(standby_clock_label, LV_TEXT_ALIGN_CENTER, 0);
    standby_date_label = label(standby_overlay, "", 40, 440, 1000, title_font.font, 0xe5a24c);
    lv_obj_set_style_text_align(standby_date_label, LV_TEXT_ALIGN_CENTER, 0);
    standby_divider = panel(standby_overlay, 470, 510, 140, 4, 0xe5a24c, LV_RADIUS_CIRCLE);
    standby_media_label = label(standby_overlay, "叫一声「小瑞小瑞」随时唤醒", 80, 550, 920,
                                title_font.font, 0xd6cfc2);
    lv_obj_set_style_text_align(standby_media_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(standby_media_label, LV_LABEL_LONG_DOT);
    standby_hint_label = label(standby_overlay, "轻点屏幕返回主界面", 40, 980, 1000,
                               tag_font, 0x3d362d);
    lv_obj_set_style_text_align(standby_hint_label, LV_TEXT_ALIGN_CENTER, 0);
    standby_night_btn = button(standby_overlay, "☀ 正常", 0, 36, 140,
                               toggle_standby_night, NULL);
    lv_obj_set_height(standby_night_btn, 52);
    lv_obj_set_style_radius(standby_night_btn, 22, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(standby_night_btn, 0), tag_font, 0);
    layout_standby();
}

static void wifi_start_scan_async(void);
static void wifi_start_connect_async(const char *ssid, const char *password);
static void wifi_show_list_view(void);

typedef struct {
    char ssid[96];
    char password[96];
} wifi_connect_job_t;

static void *wifi_scan_worker(void *arg) {
    (void)arg;
    xr_wifi_network_t nets[XR_WIFI_NETWORK_CAP];
    unsigned long cnt = 0;
    char err[XR_MUSIC_TEXT_CAP] = {0};
    xr_wifi_status_t st = {0};
    bool st_ok = (xr_wifi_client_status(&st) == 0);
    int rc = xr_wifi_client_scan(nets, XR_WIFI_NETWORK_CAP, &cnt, err, sizeof(err));
    pthread_mutex_lock(&wifi_async_mutex);
    wifi_status_cache = st;
    wifi_status_cache_ok = st_ok;
    wifi_scan_rc = rc;
    wifi_scan_buf_count = (rc == 0) ? cnt : 0;
    if (rc == 0 && cnt > 0)
        memcpy(wifi_scan_buf, nets, cnt * sizeof(nets[0]));
    snprintf(wifi_scan_err, sizeof(wifi_scan_err), "%s", err);
    wifi_scan_busy = false;
    wifi_scan_done = true;
    pthread_mutex_unlock(&wifi_async_mutex);
    return NULL;
}

static void wifi_start_scan_async(void) {
    pthread_mutex_lock(&wifi_async_mutex);
    if (wifi_scan_busy) {
        pthread_mutex_unlock(&wifi_async_mutex);
        return;
    }
    wifi_scan_busy = true;
    wifi_scan_done = false;
    pthread_mutex_unlock(&wifi_async_mutex);
    if (wifi_modal_status)
        lv_label_set_text(wifi_modal_status, "正在扫描附近 Wi-Fi…");
    if (wifi_scan_btn)
        lv_obj_add_state(wifi_scan_btn, LV_STATE_DISABLED);
    pthread_t th;
    if (pthread_create(&th, NULL, wifi_scan_worker, NULL) == 0) {
        pthread_detach(th);
    } else {
        pthread_mutex_lock(&wifi_async_mutex);
        wifi_scan_busy = false;
        pthread_mutex_unlock(&wifi_async_mutex);
        if (wifi_scan_btn)
            lv_obj_clear_state(wifi_scan_btn, LV_STATE_DISABLED);
    }
}

static void *wifi_connect_worker(void *arg) {
    wifi_connect_job_t *job = arg;
    char resp[XR_MUSIC_TEXT_CAP] = {0};
    int rc = xr_wifi_client_connect(job->ssid, job->password, resp, sizeof(resp));
    xr_wifi_status_t st = {0};
    bool st_ok = (xr_wifi_client_status(&st) == 0);
    pthread_mutex_lock(&wifi_async_mutex);
    wifi_connect_rc = rc;
    snprintf(wifi_connect_msg, sizeof(wifi_connect_msg), "%s",
             resp[0] ? resp : (rc == 0 ? "Wi-Fi 已连接" : "连接失败，请检查密码或信号"));
    wifi_status_cache = st;
    wifi_status_cache_ok = st_ok;
    wifi_connect_busy = false;
    wifi_connect_done = true;
    pthread_mutex_unlock(&wifi_async_mutex);
    memset(job->password, 0, sizeof(job->password));
    free(job);
    return NULL;
}

static void wifi_start_connect_async(const char *ssid, const char *password) {
    if (!ssid || !*ssid) return;
    wifi_connect_job_t *job = calloc(1, sizeof(*job));
    if (!job) return;
    snprintf(job->ssid, sizeof(job->ssid), "%s", ssid);
    snprintf(job->password, sizeof(job->password), "%s", password ? password : "");
    pthread_mutex_lock(&wifi_async_mutex);
    if (wifi_connect_busy) {
        pthread_mutex_unlock(&wifi_async_mutex);
        memset(job->password, 0, sizeof(job->password));
        free(job);
        return;
    }
    wifi_connect_busy = true;
    wifi_connect_done = false;
    pthread_mutex_unlock(&wifi_async_mutex);
    if (wifi_pwd_feedback) {
        lv_label_set_text(wifi_pwd_feedback, "正在连接并获取 IP，请稍候…");
        lv_obj_set_style_text_color(wifi_pwd_feedback, lv_color_hex(0xe5a24c), 0);
    }
    if (wifi_modal_status)
        lv_label_set_text(wifi_modal_status, "正在连接 Wi-Fi…");
    if (wifi_pwd_connect_btn)
        lv_obj_add_state(wifi_pwd_connect_btn, LV_STATE_DISABLED);
    pthread_t th;
    if (pthread_create(&th, NULL, wifi_connect_worker, job) == 0) {
        pthread_detach(th);
    } else {
        pthread_mutex_lock(&wifi_async_mutex);
        wifi_connect_busy = false;
        pthread_mutex_unlock(&wifi_async_mutex);
        memset(job->password, 0, sizeof(job->password));
        free(job);
        if (wifi_pwd_connect_btn)
            lv_obj_clear_state(wifi_pwd_connect_btn, LV_STATE_DISABLED);
    }
}

static void wifi_show_list_view(void) {
    wifi_pwd_visible = false;
    if (wifi_list_container) lv_obj_clear_flag(wifi_list_container, LV_OBJ_FLAG_HIDDEN);
    if (wifi_pwd_panel) lv_obj_add_flag(wifi_pwd_panel, LV_OBJ_FLAG_HIDDEN);
    if (wifi_keyboard) lv_obj_add_flag(wifi_keyboard, LV_OBJ_FLAG_HIDDEN);
}

static void wifi_show_password_view(const char *ssid) {
    snprintf(wifi_selected_ssid, sizeof(wifi_selected_ssid), "%s", ssid ? ssid : "");
    wifi_pwd_visible = true;
    if (wifi_list_container) lv_obj_add_flag(wifi_list_container, LV_OBJ_FLAG_HIDDEN);
    if (wifi_pwd_panel) lv_obj_clear_flag(wifi_pwd_panel, LV_OBJ_FLAG_HIDDEN);
    if (wifi_keyboard) lv_obj_clear_flag(wifi_keyboard, LV_OBJ_FLAG_HIDDEN);
    if (wifi_pwd_ssid_label) {
        char heading[160];
        snprintf(heading, sizeof(heading), "连接 Wi-Fi：%s", wifi_selected_ssid);
        lv_label_set_text(wifi_pwd_ssid_label, heading);
    }
    if (wifi_pwd_textarea) {
        lv_textarea_set_text(wifi_pwd_textarea, "");
        lv_textarea_set_password_mode(wifi_pwd_textarea, true);
    }
    if (wifi_pwd_eye_btn) {
        lv_obj_t *cap = lv_obj_get_child(wifi_pwd_eye_btn, 0);
        if (cap) lv_label_set_text(cap, "显示");
    }
    if (wifi_pwd_feedback)
        lv_label_set_text(wifi_pwd_feedback, "请输入 8 位以上 Wi-Fi 密码");
    if (wifi_pwd_connect_btn)
        lv_obj_clear_state(wifi_pwd_connect_btn, LV_STATE_DISABLED);
}

static void wifi_network_row_clicked(lv_event_t *event) {
    xr_wifi_network_t *net = lv_event_get_user_data(event);
    if (!net || net < wifi_networks || net >= wifi_networks + wifi_network_count)
        return;
    if (!net->secured) {
        wifi_start_connect_async(net->ssid, "");
    } else {
        wifi_show_password_view(net->ssid);
    }
}

static void wifi_rebuild_network_rows(void) {
    if (!wifi_list_container) return;
    lv_obj_clean(wifi_list_container);
    int list_w = (int)lv_obj_get_style_width(wifi_list_container, LV_PART_MAIN);
    if (list_w < 500) list_w = 880;
    int row_w = list_w - 12;
    if (wifi_network_count == 0) {
        lv_obj_t *empty = label(wifi_list_container,
                                "暂未扫描到可用 Wi-Fi，请点击右上角「刷新扫描」",
                                20, 40, row_w - 40, body_font.font, 0xada496);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        return;
    }
    for (unsigned long i = 0; i < wifi_network_count; ++i) {
        xr_wifi_network_t *net = &wifi_networks[i];
        lv_obj_t *row = panel(wifi_list_container, 0, (lv_coord_t)(i * 102),
                              row_w, 90, net->connected ? 0x211e1a : 0x191714, 20);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_color(row,
            lv_color_hex(net->connected ? 0xe5a24c : 0x332e27), 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(0x211e1a), LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, wifi_network_row_clicked, LV_EVENT_CLICKED, net);

        int text_w = row_w - 300;
        if (text_w < 200) text_w = 200;
        lv_obj_t *ssid_lbl = label(row, net->ssid, 24, 14, text_w,
                                   title_font.font, 0xf3efe6);
        lv_label_set_long_mode(ssid_lbl, LV_LABEL_LONG_DOT);
        lv_obj_set_width(ssid_lbl, text_w);

        const char *sig_txt = net->rssi >= -55 ? "信号强"
                            : (net->rssi >= -70 ? "信号良" : "信号弱");
        char sub[64];
        snprintf(sub, sizeof(sub), "%s (%ddBm)  ·  %s",
                 sig_txt, net->rssi, net->secured ? "WPA 加密" : "开放网络");
        label(row, sub, 24, 52, text_w, tag_font, 0x9b9284);

        lv_obj_t *pill = panel(row, row_w - 156, 23, 134, 44,
                               net->connected ? 0x2d2418 : 0x211e1a,
                               LV_RADIUS_CIRCLE);
        lv_obj_set_style_border_width(pill, 1, 0);
        lv_obj_set_style_border_color(pill,
            lv_color_hex(net->connected ? 0xe5a24c : 0x3d362d), 0);
        lv_obj_t *plbl = label(pill, net->connected ? "✓ 已连接" : "连接",
                               0, 5, 134, tag_font,
                               net->connected ? 0xe5a24c : 0xe8e2d7);
        lv_obj_set_style_text_align(plbl, LV_TEXT_ALIGN_CENTER, 0);
    }
}

static void wifi_close_clicked(lv_event_t *event) {
    (void)event;
    wifi_overlay_visible = false;
    wifi_show_list_view();
    if (wifi_overlay) lv_obj_add_flag(wifi_overlay, LV_OBJ_FLAG_HIDDEN);
}

static void wifi_scan_btn_clicked(lv_event_t *event) {
    (void)event;
    wifi_show_list_view();
    wifi_start_scan_async();
}

static void wifi_pwd_back_clicked(lv_event_t *event) {
    (void)event;
    wifi_show_list_view();
}

static void wifi_pwd_eye_clicked(lv_event_t *event) {
    (void)event;
    if (!wifi_pwd_textarea) return;
    bool cur = lv_textarea_get_password_mode(wifi_pwd_textarea);
    lv_textarea_set_password_mode(wifi_pwd_textarea, !cur);
    if (wifi_pwd_eye_btn) {
        lv_obj_t *cap = lv_obj_get_child(wifi_pwd_eye_btn, 0);
        if (cap) lv_label_set_text(cap, cur ? "隐藏" : "显示");
    }
}

static void wifi_pwd_connect_clicked(lv_event_t *event) {
    (void)event;
    const char *pwd = wifi_pwd_textarea ? lv_textarea_get_text(wifi_pwd_textarea) : "";
    if (!pwd || strlen(pwd) < 8) {
        if (wifi_pwd_feedback) {
            lv_label_set_text(wifi_pwd_feedback, "密码长度至少需要 8 位");
            lv_obj_set_style_text_color(wifi_pwd_feedback, lv_color_hex(0xe06c65), 0);
        }
        return;
    }
    wifi_start_connect_async(wifi_selected_ssid, pwd);
}

static void wifi_keyboard_event(lv_event_t *event) {
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_READY) {
        wifi_pwd_connect_clicked(NULL);
    } else if (code == LV_EVENT_CANCEL) {
        wifi_show_list_view();
    }
}

static void layout_wifi_overlay(void) {
    if (!wifi_overlay || !wifi_modal) return;
    int W = xr_display_width();
    int H = xr_display_height();
    bool landscape = xr_display_is_landscape();
    lv_obj_set_pos(wifi_overlay, 0, 0);
    lv_obj_set_size(wifi_overlay, W, H);

    int mw = landscape ? (W - 220) : (W - 72);
    int mh = landscape ? (H - 96) : (H - 220);
    int mx = (W - mw) / 2;
    int my = (H - mh) / 2;
    lv_obj_set_pos(wifi_modal, mx, my);
    lv_obj_set_size(wifi_modal, mw, mh);

    lv_obj_set_pos(wifi_modal_title, 36, 26);
    lv_obj_set_pos(wifi_modal_status, 36, 74);
    lv_obj_set_width(wifi_modal_status, mw - 380);
    lv_obj_set_pos(wifi_scan_btn, mw - 320, 26);
    lv_obj_set_size(wifi_scan_btn, 152, 60);
    lv_obj_set_pos(wifi_close_btn, mw - 152, 26);
    lv_obj_set_size(wifi_close_btn, 120, 60);

    int content_y = 124;
    int content_w = mw - 72;
    int content_h = mh - content_y - 28;
    lv_obj_set_pos(wifi_list_container, 36, content_y);
    lv_obj_set_size(wifi_list_container, content_w, content_h);

    int kb_h = landscape ? 360 : 440;
    int pwd_h = content_h - kb_h - 16;
    if (pwd_h < 220) pwd_h = 220;
    lv_obj_set_pos(wifi_pwd_panel, 36, content_y);
    lv_obj_set_size(wifi_pwd_panel, content_w, pwd_h);
    lv_obj_set_pos(wifi_pwd_ssid_label, 24, 18);
    lv_obj_set_width(wifi_pwd_ssid_label, content_w - 48);
    lv_obj_set_pos(wifi_pwd_textarea, 24, 68);
    lv_obj_set_size(wifi_pwd_textarea, content_w - 172, 68);
    lv_obj_set_pos(wifi_pwd_eye_btn, content_w - 136, 72);
    lv_obj_set_size(wifi_pwd_eye_btn, 112, 60);
    lv_obj_set_pos(wifi_pwd_feedback, 24, 146);
    lv_obj_set_width(wifi_pwd_feedback, content_w - 48);
    lv_obj_set_pos(wifi_pwd_back_btn, 24, pwd_h - 74);
    lv_obj_set_size(wifi_pwd_back_btn, 180, 60);
    lv_obj_set_pos(wifi_pwd_connect_btn, content_w - 224, pwd_h - 74);
    lv_obj_set_size(wifi_pwd_connect_btn, 200, 60);

    lv_obj_set_align(wifi_keyboard, LV_ALIGN_TOP_LEFT);
    lv_obj_set_pos(wifi_keyboard, 20, mh - kb_h - 18);
    lv_obj_set_size(wifi_keyboard, mw - 40, kb_h);
}

static void open_wifi_overlay_clicked(lv_event_t *event) {
    (void)event;
    if (!wifi_overlay) return;
    wifi_overlay_visible = true;
    layout_wifi_overlay();
    wifi_show_list_view();
    lv_obj_clear_flag(wifi_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(wifi_overlay);
    wifi_start_scan_async();
}

static void poll_wifi_async(void) {
    bool scan_finished = false;
    int scan_rc = -1;
    unsigned long scan_cnt = 0;
    xr_wifi_network_t scan_copy[XR_WIFI_NETWORK_CAP];
    char scan_err[XR_MUSIC_TEXT_CAP] = {0};
    xr_wifi_status_t st_copy = {0};
    bool st_ok = false;

    bool conn_finished = false;
    int conn_rc = -1;
    char conn_msg[XR_MUSIC_TEXT_CAP] = {0};

    pthread_mutex_lock(&wifi_async_mutex);
    if (wifi_scan_done) {
        scan_finished = true;
        wifi_scan_done = false;
        scan_rc = wifi_scan_rc;
        scan_cnt = wifi_scan_buf_count;
        if (scan_cnt > 0)
            memcpy(scan_copy, wifi_scan_buf, scan_cnt * sizeof(scan_copy[0]));
        snprintf(scan_err, sizeof(scan_err), "%s", wifi_scan_err);
        st_copy = wifi_status_cache;
        st_ok = wifi_status_cache_ok;
    }
    if (wifi_connect_done) {
        conn_finished = true;
        wifi_connect_done = false;
        conn_rc = wifi_connect_rc;
        snprintf(conn_msg, sizeof(conn_msg), "%s", wifi_connect_msg);
        st_copy = wifi_status_cache;
        st_ok = wifi_status_cache_ok;
    }
    pthread_mutex_unlock(&wifi_async_mutex);

    if (scan_finished) {
        if (wifi_scan_btn)
            lv_obj_clear_state(wifi_scan_btn, LV_STATE_DISABLED);
        if (scan_rc == 0) {
            wifi_network_count = scan_cnt;
            if (scan_cnt > 0)
                memcpy(wifi_networks, scan_copy, scan_cnt * sizeof(wifi_networks[0]));
            if (wifi_modal_status) {
                char line[192];
                if (st_ok && st_copy.connected && st_copy.ssid[0])
                    snprintf(line, sizeof(line), "已连接：%s  ·  %s", st_copy.ssid, st_copy.ip);
                else
                    snprintf(line, sizeof(line), "已发现 %lu 个可用 Wi-Fi，点击选择连接", scan_cnt);
                lv_label_set_text(wifi_modal_status, line);
            }
            wifi_rebuild_network_rows();
        } else {
            wifi_network_count = 0;
            if (wifi_modal_status)
                lv_label_set_text(wifi_modal_status,
                                  scan_err[0] ? scan_err : "扫描 Wi-Fi 失败，请检查无线网卡");
            wifi_rebuild_network_rows();
        }
    }

    if (conn_finished) {
        if (wifi_pwd_connect_btn)
            lv_obj_clear_state(wifi_pwd_connect_btn, LV_STATE_DISABLED);
        if (wifi_pwd_feedback) {
            lv_label_set_text(wifi_pwd_feedback, conn_msg);
            lv_obj_set_style_text_color(wifi_pwd_feedback,
                lv_color_hex(conn_rc == 0 ? 0xe5a24c : 0xe06c65), 0);
        }
        if (wifi_modal_status)
            lv_label_set_text(wifi_modal_status, conn_msg);
        if (conn_rc == 0) {
            wifi_show_list_view();
            wifi_start_scan_async();
        }
    }
}

static void build_wifi_overlay(lv_obj_t *screen) {
    wifi_overlay = panel(screen, 0, 0, xr_display_width(), xr_display_height(),
                         0x0e0d0b, 0);
    lv_obj_set_style_bg_opa(wifi_overlay, LV_OPA_80, 0);
    lv_obj_add_flag(wifi_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(wifi_overlay, LV_OBJ_FLAG_HIDDEN);

    wifi_modal = panel(wifi_overlay, 60, 60, 960, 960, 0x151310, 28);
    lv_obj_set_style_border_width(wifi_modal, 2, 0);
    lv_obj_set_style_border_color(wifi_modal, lv_color_hex(0x3d362d), 0);

    wifi_modal_title = label(wifi_modal, "Wi-Fi 网络设置", 36, 26, 420,
                             title_font.font, 0xf3efe6);
    wifi_modal_status = label(wifi_modal, "点击「刷新扫描」搜索附近热点", 36, 74, 520,
                              body_font.font, 0xe5a24c);
    lv_label_set_long_mode(wifi_modal_status, LV_LABEL_LONG_DOT);

    wifi_scan_btn = button(wifi_modal, "刷新扫描", 640, 26, 152,
                           wifi_scan_btn_clicked, NULL);
    lv_obj_set_height(wifi_scan_btn, 60);
    lv_obj_set_style_radius(wifi_scan_btn, 20, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(wifi_scan_btn, 0), body_font.font, 0);

    wifi_close_btn = button(wifi_modal, "关闭", 808, 26, 120,
                            wifi_close_clicked, NULL);
    lv_obj_set_height(wifi_close_btn, 60);
    lv_obj_set_style_radius(wifi_close_btn, 20, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(wifi_close_btn, 0), body_font.font, 0);

    wifi_list_container = lv_obj_create(wifi_modal);
    lv_obj_remove_style_all(wifi_list_container);
    lv_obj_set_style_bg_opa(wifi_list_container, LV_OPA_TRANSP, 0);
    lv_obj_set_scrollbar_mode(wifi_list_container, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_scroll_dir(wifi_list_container, LV_DIR_VER);
    lv_obj_clear_flag(wifi_list_container, LV_OBJ_FLAG_SCROLL_ELASTIC);

    wifi_pwd_panel = panel(wifi_modal, 36, 124, 888, 280, 0x191714, 22);
    lv_obj_set_style_border_width(wifi_pwd_panel, 1, 0);
    lv_obj_set_style_border_color(wifi_pwd_panel, lv_color_hex(0x2e2a24), 0);
    lv_obj_add_flag(wifi_pwd_panel, LV_OBJ_FLAG_HIDDEN);

    wifi_pwd_ssid_label = label(wifi_pwd_panel, "连接 Wi-Fi", 24, 18, 800,
                                title_font.font, 0xf3efe6);
    wifi_pwd_textarea = lv_textarea_create(wifi_pwd_panel);
    lv_textarea_set_one_line(wifi_pwd_textarea, true);
    lv_textarea_set_password_mode(wifi_pwd_textarea, true);
    lv_textarea_set_max_length(wifi_pwd_textarea, 63);
    lv_textarea_set_placeholder_text(wifi_pwd_textarea, "请输入 Wi-Fi 密码…");
    lv_obj_set_style_bg_color(wifi_pwd_textarea, lv_color_hex(0x151310), 0);
    lv_obj_set_style_text_color(wifi_pwd_textarea, lv_color_hex(0xf3efe6), 0);
    lv_obj_set_style_border_color(wifi_pwd_textarea, lv_color_hex(0xe5a24c), 0);
    lv_obj_set_style_border_width(wifi_pwd_textarea, 2, 0);
    lv_obj_set_style_radius(wifi_pwd_textarea, 16, 0);
    lv_obj_set_style_text_font(wifi_pwd_textarea, title_font.font, 0);

    wifi_pwd_eye_btn = button(wifi_pwd_panel, "显示", 740, 72, 112,
                              wifi_pwd_eye_clicked, NULL);
    lv_obj_set_height(wifi_pwd_eye_btn, 60);
    lv_obj_set_style_radius(wifi_pwd_eye_btn, 18, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(wifi_pwd_eye_btn, 0), body_font.font, 0);

    wifi_pwd_feedback = label(wifi_pwd_panel, "请输入 8 位以上 Wi-Fi 密码",
                              24, 146, 800, body_font.font, 0xada496);

    wifi_pwd_back_btn = button(wifi_pwd_panel, "← 返回列表", 24, 200, 180,
                               wifi_pwd_back_clicked, NULL);
    lv_obj_set_height(wifi_pwd_back_btn, 60);
    lv_obj_set_style_radius(wifi_pwd_back_btn, 20, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(wifi_pwd_back_btn, 0), body_font.font, 0);

    wifi_pwd_connect_btn = button(wifi_pwd_panel, "连接 Wi-Fi", 664, 200, 200,
                                  wifi_pwd_connect_clicked, NULL);
    lv_obj_set_height(wifi_pwd_connect_btn, 60);
    lv_obj_set_style_radius(wifi_pwd_connect_btn, 20, 0);
    lv_obj_set_style_bg_color(wifi_pwd_connect_btn, lv_color_hex(0x2d2418), 0);
    lv_obj_set_style_border_color(wifi_pwd_connect_btn, lv_color_hex(0xe5a24c), 0);
    lv_obj_set_style_text_font(lv_obj_get_child(wifi_pwd_connect_btn, 0), body_font.font, 0);

    wifi_keyboard = lv_keyboard_create(wifi_modal);
    lv_keyboard_set_textarea(wifi_keyboard, wifi_pwd_textarea);
    lv_obj_set_style_bg_color(wifi_keyboard, lv_color_hex(0x151310), 0);
    lv_obj_set_style_radius(wifi_keyboard, 18, 0);
    lv_obj_set_style_bg_color(wifi_keyboard, lv_color_hex(0x211e1a), LV_PART_ITEMS);
    lv_obj_set_style_text_color(wifi_keyboard, lv_color_hex(0xf3efe6), LV_PART_ITEMS);
    lv_obj_set_style_text_font(wifi_keyboard, &lv_font_montserrat_28, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(wifi_keyboard, lv_color_hex(0x2e2a24),
                              LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_add_event_cb(wifi_keyboard, wifi_keyboard_event, LV_EVENT_ALL, NULL);
    lv_obj_add_flag(wifi_keyboard, LV_OBJ_FLAG_HIDDEN);

    layout_wifi_overlay();
}

static void build_ui(void) {
    xr_init_press_style();
    lv_obj_t *screen = lv_scr_act();
    lv_obj_set_style_bg_color(screen, lv_color_hex(XR_COL_BG), 0);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    if (!fonts_ready) {
        build_degraded_ui(screen);
        return;
    }
    app_header = panel(screen, 0, 0, 1080, 185, XR_COL_BG, 0);
    header_brand_label = label(app_header, "XIAORUI", 74, 57, 500, &lv_font_montserrat_28, XR_COL_AMBER);
    clock_label = label(app_header, "--:--", 814, 49, 200, &lv_font_montserrat_32, XR_COL_TEXT);
    lv_obj_add_flag(clock_label, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(clock_label, clock_clicked, LV_EVENT_CLICKED, NULL);
    date_label = label(app_header, "", 740, 95, 274, tag_font, XR_COL_TEXT_MUTED);
    lv_obj_set_style_text_align(date_label, LV_TEXT_ALIGN_RIGHT, 0);
    header_subtitle_label = label(app_header, "小瑞 · 桌面声学助手", 74, 109, 900, body_font.font, XR_COL_TEXT_MUTED);
    build_conversation(screen);
    build_settings(screen);
    build_music_page(screen);
    build_music_library_page(screen);
    connection_label = label(screen, "语音服务尚未连接", 76, 1650, 930,
                             body_font.font, 0x9b9284);
    navigation_bar = panel(screen, 0, 1700, 1080, 158, 0x151310, 34);
    lv_obj_set_style_border_width(navigation_bar, 1, 0);
    lv_obj_set_style_border_color(navigation_bar, lv_color_hex(0x2e2a24), 0);
    static const char *icons[] = {"", "♫", "•••", "▶"};
    static const char *titles[] = {"首页", "曲库", "设置", "播放"};
    for (int index = 0; index < 4; ++index) {
        lv_obj_t *item = xr_btn_create(navigation_bar);
        navigation_items[index] = item;
        lv_obj_set_pos(item, (index < 3 ? index : 0) * 360, 0);
        lv_obj_set_size(item, 360, 142);
        lv_obj_set_style_radius(item, 0, 0);
        lv_obj_set_style_bg_opa(item, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(item, 0, 0);
        lv_obj_set_style_shadow_width(item, 0, 0);
        lv_obj_t *mark = label(item, icons[index], 0, 10, 360, title_font.font,
                               0x8a8275);
        navigation_marks[index] = mark;
        lv_obj_set_style_text_align(mark, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_add_flag(mark, LV_OBJ_FLAG_HIDDEN);
        navigation_icons[index] = lv_canvas_create(item);
        lv_obj_remove_style_all(navigation_icons[index]);
        lv_obj_set_size(navigation_icons[index], XR_NAV_ICON_SIZE, XR_NAV_ICON_SIZE);
        lv_obj_clear_flag(navigation_icons[index], LV_OBJ_FLAG_CLICKABLE);
        lv_canvas_set_buffer(navigation_icons[index], navigation_icon_pixels[index],
                             XR_NAV_ICON_SIZE, XR_NAV_ICON_SIZE,
                             LV_IMG_CF_TRUE_COLOR_ALPHA);
        draw_nav_icon(index, 0x9b9284);
        lv_obj_t *caption = label(item, titles[index], 0, 76, 360, body_font.font,
                                  0xe8e2d7);
        navigation_captions[index] = caption;
        lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
        navigation_underlines[index] = panel(item, 130, 132, 100, 6,
                                             0xe5a24c, LV_RADIUS_CIRCLE);
        lv_obj_add_flag(navigation_underlines[index], LV_OBJ_FLAG_HIDDEN);
        lv_event_cb_t handler = index == 1 ? open_music_library
                              : (index == 3 ? show_music_player : navigation);
        lv_obj_add_event_cb(item, handler,
                            LV_EVENT_CLICKED, index == 2 ? (void *)1 : NULL);
    }
    build_standby_overlay(screen);
    build_wifi_overlay(screen);
    apply_layout();
    set_active_navigation(0);
}

static void apply_layout(void) {
    if (!fonts_ready)
        return;
    bool landscape = xr_display_is_landscape();
    int W = xr_display_width();
    int H = xr_display_height();
    if (!landscape) {
        lv_obj_set_pos(app_header, 0, 0);
        lv_obj_set_size(app_header, 1080, 185);
        lv_obj_set_pos(header_brand_label, 74, 57);
        lv_obj_set_width(header_brand_label, 500);
        lv_obj_set_pos(clock_label, 814, 49);
        lv_obj_set_width(clock_label, 200);
        lv_obj_set_pos(date_label, 740, 95);
        lv_obj_set_width(date_label, 274);
        lv_obj_set_pos(header_subtitle_label, 74, 109);
        lv_obj_set_width(header_subtitle_label, 900);

        lv_obj_set_pos(connection_label, 76, 1650);
        lv_obj_set_width(connection_label, 930);
        lv_obj_set_style_text_align(connection_label, LV_TEXT_ALIGN_LEFT, 0);

        lv_obj_set_pos(navigation_bar, 0, 1700);
        lv_obj_set_size(navigation_bar, 1080, 158);
        lv_obj_set_style_radius(navigation_bar, 34, 0);
        /* Portrait bottom bar: 4 evenly spaced tabs in order 首页 / 曲库 / 播放 / 设置 */
        static const int portrait_nav_order[4] = {0, 1, 3, 2};
        for (int slot = 0; slot < 4; ++slot) {
            int i = portrait_nav_order[slot];
            lv_obj_clear_flag(navigation_items[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_pos(navigation_items[i], slot * 270, 0);
            lv_obj_set_size(navigation_items[i], 270, 142);
            lv_obj_set_pos(navigation_icons[i], (270 - XR_NAV_ICON_SIZE) / 2, 10);
            lv_obj_set_pos(navigation_captions[i], 0, 78);
            lv_obj_set_width(navigation_captions[i], 270);
            lv_obj_set_style_text_font(navigation_captions[i], body_font.font, 0);
            lv_obj_set_pos(navigation_underlines[i], 95, 132);
            lv_obj_set_size(navigation_underlines[i], 80, 6);
        }

        /* Conversation page (portrait) */
        lv_obj_set_pos(conversation_page, 0, 185);
        lv_obj_set_size(conversation_page, 1080, 1450);
        lv_obj_set_pos(greeting_label, 58, 16);
        lv_obj_set_width(greeting_label, 960);
        lv_obj_set_pos(home_soundscape_card, 40, 155);
        lv_obj_set_size(home_soundscape_card, 1000, 520);
        for (int line = 0; line < 3; ++line)
            lv_obj_set_size(home_soundscape_lines[line], 1000, 520);
        lv_obj_set_y(state_chip, 365);
        lv_obj_set_pos(voice_env_caption, 40, 464);
        lv_obj_set_pos(voice_meter_caption, 310, 458);
        lv_obj_set_pos(voice_meter_track, 420, 467);
        lv_obj_set_size(voice_meter_track, 510, 8);

        lv_obj_set_pos(question_card, 64, 715);
        lv_obj_set_size(question_card, 952, 120);
        lv_obj_set_width(question_label, 884);
        lv_obj_set_pos(answer_card, 64, 850);
        lv_obj_set_size(answer_card, 952, 180);
        lv_obj_set_width(answer_label, 884);
        lv_obj_set_pos(stop_button, 708, 10);

        lv_obj_set_pos(voice_suggestions, 64, 715);
        lv_obj_set_size(voice_suggestions, 952, 250);
        for (int i = 0; i < 3; ++i) {
            lv_obj_set_pos(voice_suggestion_cards[i], 24 + i * 300, 82);
            lv_obj_set_size(voice_suggestion_cards[i], 280, 142);
        }
        lv_obj_set_pos(home_playing_card, 64, 1000);
        lv_obj_set_size(home_playing_card, 952, 190);
        lv_obj_set_width(home_playing_title, 690);
        lv_obj_set_pos(home_playing_detail, 455, 104);
        lv_obj_set_width(home_playing_detail, 390);
        lv_obj_set_pos(home_playing_chevron, 870, 56);
        lv_obj_set_pos(home_wake_card, 64, 1220);
        lv_obj_set_size(home_wake_card, 952, 105);
        lv_obj_set_pos(home_wake_hint, 480, 25);
        lv_obj_set_width(home_wake_hint, 420);

        /* Music library page (portrait) */
        lv_obj_set_pos(music_library_page, 0, 185);
        lv_obj_set_size(music_library_page, 1080, 1450);
        lv_obj_set_pos(music_library_heading_label, 54, 32);
        lv_obj_set_pos(music_library_status_dot, 754, 53);
        lv_obj_set_pos(music_library_status_label, 782, 35);
        lv_obj_set_pos(music_library_now_card, 28, 112);
        lv_obj_set_size(music_library_now_card, 1024, 300);
        lv_obj_set_pos(music_home_state_label, 280, 28);
        lv_obj_set_pos(music_now_label, 280, 76);
        lv_obj_set_width(music_now_label, 690);
        lv_obj_set_pos(music_library_now_sub, 282, 136);
        lv_obj_set_width(music_library_now_sub, 700);
        lv_obj_set_pos(music_library_open_btn, 280, 184);
        lv_obj_set_size(music_library_open_btn, 300, 94);
        lv_obj_set_pos(music_lib_prev_btn, 604, 184);
        lv_obj_set_size(music_lib_prev_btn, 108, 94);
        lv_obj_set_pos(music_lib_toggle_btn, 726, 184);
        lv_obj_set_size(music_lib_toggle_btn, 140, 94);
        lv_obj_set_pos(music_lib_next_btn, 880, 184);
        lv_obj_set_size(music_lib_next_btn, 108, 94);
        lv_obj_set_pos(music_library_local_tab, 54, 434);
        lv_obj_set_width(music_library_local_tab, 444);
        lv_obj_set_pos(music_library_ma_tab, 520, 434);
        lv_obj_set_width(music_library_ma_tab, 444);
        {
            int p_gap = 12;
            int p_w = (972 - p_gap * 4) / 5;
            for (int i = 0; i < 5; ++i) {
                lv_obj_set_pos(music_library_filter_pills[i],
                               54 + i * (p_w + p_gap), 432);
                lv_obj_set_size(music_library_filter_pills[i], p_w, 66);
            }
        }
        lv_obj_set_pos(music_library_hint, 58, 518);
        lv_obj_set_width(music_library_hint, 720);
        lv_obj_set_pos(music_library_refresh_btn, 810, 510);
        lv_obj_set_size(music_library_refresh_btn, 210, 56);
        lv_obj_set_pos(music_library_list, 54, 586);
        lv_obj_set_size(music_library_list, 972, 820);
        lv_obj_set_pos(music_empty_card, 54, 586);
        lv_obj_set_size(music_empty_card, 972, 500);
        update_music_filter_pills();

        /* Music player page (portrait) */
        lv_obj_set_pos(music_page, 0, 0);
        lv_obj_set_size(music_page, 1080, 1920);
        lv_obj_set_pos(music_back_button, 42, 77);
        lv_obj_set_pos(music_player_heading, 326, 82);
        lv_obj_set_pos(music_more_button, 948, 93);
        lv_obj_set_pos(music_status_label, 108, 160);
        lv_obj_set_pos(music_sync_badge, 574, 160);
        lv_obj_set_pos(music_tempo_pill, 864, 157);
        lv_obj_set_pos(music_visualizer_glow, 52, 870);
        lv_obj_set_size(music_visualizer_glow, 976, 92);
        for (int i = 0; i < XR_MUSIC_VIS_BARS; ++i)
            lv_obj_set_size(music_visualizer_bars[i], 1080, 1920);
        lv_obj_set_pos(music_art_frame, 62, 240);
        lv_obj_set_size(music_art_frame, 956, 620);
        lv_obj_set_pos(music_player_art, 0, 0);
        lv_obj_set_size(music_player_art, 956, 620);
        lv_obj_set_pos(music_title_label, 68, 977);
        lv_obj_set_width(music_title_label, 944);
        lv_obj_set_style_text_align(music_title_label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(music_subtitle_label, 68, 1040);
        lv_obj_set_width(music_subtitle_label, 944);
        lv_obj_set_style_text_align(music_subtitle_label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(music_progress_bar, 64, 1110);
        lv_obj_set_size(music_progress_bar, 952, 22);
        lv_obj_set_pos(music_elapsed_label, 64, 1139);
        lv_obj_set_pos(music_duration_label, 836, 1139);
        lv_obj_set_pos(music_previous_button, 190, 1224);
        lv_obj_set_pos(music_toggle_button, 462, 1197);
        lv_obj_set_pos(music_next_button, 710, 1224);
        if (music_shuffle_button) {
            lv_obj_set_pos(music_shuffle_button, 44, 1262);
            lv_obj_set_size(music_shuffle_button, 128, 56);
        }
        if (music_repeat_button) {
            lv_obj_set_pos(music_repeat_button, 908, 1262);
            lv_obj_set_size(music_repeat_button, 128, 56);
        }
        lv_obj_set_pos(music_output_card, 38, 1430);
        lv_obj_set_size(music_output_card, 1004, 108);
        lv_obj_set_pos(music_volume_label, 56, 1586);
        lv_obj_set_pos(music_volume_slider, 166, 1601);
        lv_obj_set_size(music_volume_slider, 744, 24);
        lv_obj_set_pos(music_volume_percent_label, 948, 1586);
        lv_obj_set_pos(music_vol_min_label, 164, 1641);
        lv_obj_set_pos(music_vol_max_label, 840, 1641);

        /* Settings page (portrait) */
        lv_obj_set_pos(settings_page, 0, 185);
        lv_obj_set_size(settings_page, 1080, 1450);
        lv_obj_set_style_pad_bottom(settings_page, 32, 0);
        lv_obj_set_pos(settings_heading_label, 74, 16);
        lv_obj_set_pos(settings_subtitle_label, 76, 105);
        lv_obj_set_pos(settings_pairing_card, 64, 180);
        lv_obj_set_size(settings_pairing_card, 952, 360);
        lv_obj_set_pos(settings_ma_card, 64, 560);
        lv_obj_set_size(settings_ma_card, 952, 430);
        lv_obj_set_pos(settings_sound_card, 64, 1014);
        lv_obj_set_size(settings_sound_card, 952, 590);
        lv_obj_set_pos(settings_master_section, 20, 76);
        lv_obj_set_size(settings_master_section, 912, 248);
        lv_obj_set_pos(volume_label, 24, 100);
        lv_obj_set_width(volume_label, 800);
        lv_obj_set_style_text_align(volume_label, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_pos(volume_slider, 28, 154);
        lv_obj_set_size(volume_slider, 820, 20);
        lv_obj_set_pos(settings_master_min_label, 28, 194);
        lv_obj_set_pos(settings_master_mid_label, 430, 194);
        lv_obj_set_pos(settings_master_max_label, 790, 194);
        lv_obj_set_pos(settings_voice_section, 20, 334);
        lv_obj_set_size(settings_voice_section, 912, 248);
        lv_obj_set_pos(tts_volume_label, 24, 100);
        lv_obj_set_width(tts_volume_label, 800);
        lv_obj_set_style_text_align(tts_volume_label, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_pos(tts_volume_slider, 28, 154);
        lv_obj_set_size(tts_volume_slider, 820, 20);
        lv_obj_set_pos(settings_voice_min_label, 28, 194);
        lv_obj_set_pos(settings_voice_mid_label, 430, 194);
        lv_obj_set_pos(settings_voice_max_label, 790, 194);
        lv_obj_set_pos(settings_device_card, 64, 1628);
        lv_obj_set_size(settings_device_card, 952, 550);
        lv_obj_set_pos(settings_dev_title, 40, 38);
        lv_obj_set_pos(settings_dev_net_cap, 40, 110);
        lv_obj_set_pos(settings_network_status, 320, 110);
        lv_obj_set_pos(settings_dev_svc_cap, 40, 180);
        lv_obj_set_pos(service_label, 320, 180);
        lv_obj_set_pos(settings_dev_state_cap, 40, 245);
        lv_obj_set_pos(detail_volume, 320, 245);
        if (wifi_settings_button) {
            lv_obj_set_pos(wifi_settings_button, 40, 312);
            lv_obj_set_size(wifi_settings_button, 276, 72);
        }
        if (orientation_toggle) {
            lv_obj_set_pos(orientation_toggle, 338, 312);
            lv_obj_set_size(orientation_toggle, 276, 72);
            lv_obj_t *cap = lv_obj_get_child(orientation_toggle, 0);
            if (cap) lv_label_set_text(cap, "切换横屏");
        }
        lv_obj_set_pos(diagnostics_toggle, 636, 312);
        lv_obj_set_size(diagnostics_toggle, 276, 72);
        lv_obj_set_pos(settings_notice_label, 76, 2160);
        lv_obj_set_pos(settings_exit_button, 64, 2260);
        lv_obj_set_width(settings_exit_button, 952);
        lv_obj_set_pos(settings_exit_hint, 76, 2370);
    } else {
        /* Landscape: 240px left navigation rail + 96px top bar + dual-column workspace */
        const int rail_w = 240;
        const int top_h = 96;
        const int work_x = rail_w;
        const int work_y = top_h;
        const int work_w = W - rail_w;
        const int work_h = H - top_h;

        lv_obj_set_pos(app_header, 0, 0);
        lv_obj_set_size(app_header, W, top_h);
        lv_obj_set_pos(header_brand_label, 24, 30);
        lv_obj_set_width(header_brand_label, 210);
        lv_obj_set_pos(header_subtitle_label, work_x + 36, 30);
        lv_obj_set_width(header_subtitle_label, 520);
        lv_obj_set_pos(clock_label, W - 260, 14);
        lv_obj_set_width(clock_label, 220);
        lv_obj_set_pos(date_label, W - 300, 56);
        lv_obj_set_width(date_label, 260);

        lv_obj_set_pos(connection_label, W - 1080, 32);
        lv_obj_set_width(connection_label, 760);
        lv_obj_set_style_text_align(connection_label, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_move_foreground(connection_label);

        lv_obj_set_pos(navigation_bar, 0, top_h);
        lv_obj_set_size(navigation_bar, rail_w, work_h);
        lv_obj_set_style_radius(navigation_bar, 0, 0);
        /* Landscape left rail: 4 large cards in order 首页 / 曲库 / 播放 / 设置 */
        static const int nav_order[4] = {0, 1, 3, 2};
        int nav_item_h = 196;
        int nav_gap = 28;
        int nav_total_h = nav_item_h * 4 + nav_gap * 3;
        int nav_start_y = (work_h - nav_total_h) / 2;
        if (nav_start_y < 20) nav_start_y = 20;
        int nav_item_w = rail_w - 36;
        for (int slot = 0; slot < 4; ++slot) {
            int i = nav_order[slot];
            lv_obj_clear_flag(navigation_items[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_pos(navigation_items[i], 18, nav_start_y + slot * (nav_item_h + nav_gap));
            lv_obj_set_size(navigation_items[i], nav_item_w, nav_item_h);
            lv_obj_set_pos(navigation_icons[i], (nav_item_w - XR_NAV_ICON_SIZE) / 2, 34);
            lv_obj_set_pos(navigation_captions[i], 0, 118);
            lv_obj_set_width(navigation_captions[i], nav_item_w);
            lv_obj_set_style_text_font(navigation_captions[i], title_font.font, 0);
            lv_obj_set_pos(navigation_underlines[i], (nav_item_w - 108) / 2, nav_item_h - 18);
            lv_obj_set_size(navigation_underlines[i], 108, 6);
        }

        /* Conversation page (landscape dual-column, balanced bottom alignment) */
        lv_obj_set_pos(conversation_page, work_x, work_y);
        lv_obj_set_size(conversation_page, work_w, work_h);
        int left_w = work_w * 46 / 100;
        if (left_w > 780) left_w = 780;
        int right_x = 36 + left_w + 32;
        int right_w = work_w - right_x - 36;
        int col_bottom = work_h - 36;

        lv_obj_set_pos(greeting_label, 36, 16);
        lv_obj_set_width(greeting_label, left_w);
        int sound_h = col_bottom - 96;
        lv_obj_set_pos(home_soundscape_card, 36, 96);
        lv_obj_set_size(home_soundscape_card, left_w, sound_h);
        for (int line = 0; line < 3; ++line)
            lv_obj_set_size(home_soundscape_lines[line], left_w, sound_h);
        lv_obj_set_y(state_chip, sound_h - 230);
        lv_obj_set_pos(voice_env_caption, 36, sound_h - 86);
        lv_obj_set_pos(voice_meter_caption, 204, sound_h - 92);
        lv_obj_set_pos(voice_meter_track, 300, sound_h - 83);
        lv_obj_set_size(voice_meter_track, left_w - 340, 8);

        /* Right column: top = suggestions (idle) or Q&A (active),
         * middle = Now Playing card, bottom = Wake-word card */
        int top_card_h = 480;
        lv_obj_set_pos(voice_suggestions, right_x, 28);
        lv_obj_set_size(voice_suggestions, right_w, top_card_h);
        for (int i = 0; i < 3; ++i) {
            lv_obj_set_pos(voice_suggestion_cards[i], 24, 92 + i * 124);
            lv_obj_set_size(voice_suggestion_cards[i], right_w - 48, 112);
        }

        lv_obj_set_pos(question_card, right_x, 28);
        lv_obj_set_size(question_card, right_w, 148);
        lv_obj_set_width(question_label, right_w - 56);
        lv_obj_set_pos(answer_card, right_x, 196);
        lv_obj_set_size(answer_card, right_w, top_card_h - 168);
        lv_obj_set_width(answer_label, right_w - 56);
        lv_obj_set_pos(stop_button, right_w - 238, 10);

        int play_y = 28 + top_card_h + 28;
        int play_h = 224;
        lv_obj_set_pos(home_playing_card, right_x, play_y);
        lv_obj_set_size(home_playing_card, right_w, play_h);
        lv_obj_set_width(home_playing_title, right_w - 250);
        lv_obj_set_pos(home_playing_detail, 400, 104);
        lv_obj_set_width(home_playing_detail, right_w - 470);
        lv_obj_set_pos(home_playing_chevron, right_w - 64, 68);

        int wake_y = play_y + play_h + 28;
        int wake_h = col_bottom - wake_y;
        if (wake_h < 104) wake_h = 104;
        lv_obj_set_pos(home_wake_card, right_x, wake_y);
        lv_obj_set_size(home_wake_card, right_w, wake_h);
        lv_obj_set_pos(home_wake_hint, 396, 25);
        lv_obj_set_width(home_wake_hint, right_w - 420);

        /* Music library page (landscape: left control + right wide list) */
        lv_obj_set_pos(music_library_page, work_x, work_y);
        lv_obj_set_size(music_library_page, work_w, work_h);
        int lib_left_w = 590;
        int lib_right_x = 32 + lib_left_w + 32;
        int lib_right_w = work_w - lib_right_x - 32;

        lv_obj_set_pos(music_library_heading_label, 36, 12);
        lv_obj_set_pos(music_library_status_dot, 36, 108);
        lv_obj_set_pos(music_library_status_label, 64, 90);
        lv_obj_set_pos(music_library_now_card, 32, 146);
        lv_obj_set_size(music_library_now_card, lib_left_w, 590);
        lv_obj_set_pos(music_home_state_label, 266, 36);
        lv_obj_set_pos(music_now_label, 266, 86);
        lv_obj_set_width(music_now_label, lib_left_w - 294);
        lv_obj_set_pos(music_library_now_sub, 266, 162);
        lv_obj_set_width(music_library_now_sub, lib_left_w - 294);
        /* Middle row inside left card: 3 large transport buttons */
        lv_obj_set_pos(music_lib_prev_btn, 28, 326);
        lv_obj_set_size(music_lib_prev_btn, 164, 92);
        lv_obj_set_pos(music_lib_toggle_btn, 208, 326);
        lv_obj_set_size(music_lib_toggle_btn, 174, 92);
        lv_obj_set_pos(music_lib_next_btn, 398, 326);
        lv_obj_set_size(music_lib_next_btn, 164, 92);
        /* Bottom row inside left card: full-width Open Player button */
        lv_obj_set_pos(music_library_open_btn, 28, 456);
        lv_obj_set_size(music_library_open_btn, lib_left_w - 56, 92);

        lv_obj_set_pos(music_library_local_tab, 32, 756);
        lv_obj_set_width(music_library_local_tab, (lib_left_w - 16) / 2);
        lv_obj_set_pos(music_library_ma_tab, 32 + (lib_left_w - 16) / 2 + 16, 756);
        lv_obj_set_width(music_library_ma_tab, (lib_left_w - 16) / 2);
        lv_obj_set_pos(music_library_hint, 36, 764);
        lv_obj_set_width(music_library_hint, lib_left_w - 8);
        lv_obj_set_pos(music_library_refresh_btn, 32, 856);
        lv_obj_set_size(music_library_refresh_btn, lib_left_w, 76);

        int pill_gap = 14;
        int pill_w = (lib_right_w - pill_gap * 4) / 5;
        for (int i = 0; i < 5; ++i) {
            lv_obj_set_pos(music_library_filter_pills[i],
                           lib_right_x + i * (pill_w + pill_gap), 22);
            lv_obj_set_size(music_library_filter_pills[i], pill_w, 76);
        }
        update_music_filter_pills();

        lv_obj_set_pos(music_library_list, lib_right_x, 114);
        lv_obj_set_size(music_library_list, lib_right_w, work_h - 142);
        lv_obj_set_pos(music_empty_card, lib_right_x, 114);
        lv_obj_set_size(music_empty_card, lib_right_w, 500);

        /* Music player page (landscape workspace: keeps 4-tab left rail visible) */
        lv_obj_set_pos(music_page, work_x, work_y);
        lv_obj_set_size(music_page, work_w, work_h);
        lv_obj_set_pos(music_back_button, 24, 18);
        lv_obj_set_pos(music_player_heading, (work_w - 428) / 2, 24);
        lv_obj_set_pos(music_more_button, work_w - 110, 32);

        int mp_art_w = 660;
        int mp_art_h = 620;
        int mp_art_x = 56;
        int mp_art_y = (work_h - mp_art_h) / 2;
        if (mp_art_y < 84) mp_art_y = 84;
        int mp_right_x = mp_art_x + mp_art_w + 52;
        int mp_right_w = work_w - mp_right_x - 44;
        lv_obj_set_pos(music_art_frame, mp_art_x, mp_art_y);
        lv_obj_set_size(music_art_frame, mp_art_w, mp_art_h);
        lv_obj_set_pos(music_player_art, -(956 - mp_art_w) / 2, 0);
        lv_obj_set_size(music_player_art, 956, 620);
        lv_obj_set_pos(music_visualizer_glow, mp_art_x, mp_art_y + mp_art_h + 24);
        lv_obj_set_size(music_visualizer_glow, mp_art_w, 110);
        for (int i = 0; i < XR_MUSIC_VIS_BARS; ++i)
            lv_obj_set_size(music_visualizer_bars[i], work_w, work_h);
        lv_obj_set_pos(music_tempo_pill, mp_art_x + mp_art_w - 166, mp_art_y + 18);

        lv_obj_set_pos(music_status_label, mp_right_x, 108);
        lv_obj_set_pos(music_sync_badge, work_w - 310, 108);
        lv_obj_set_pos(music_title_label, mp_right_x, 188);
        lv_obj_set_width(music_title_label, mp_right_w);
        lv_obj_set_style_text_align(music_title_label, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_pos(music_subtitle_label, mp_right_x, 258);
        lv_obj_set_width(music_subtitle_label, mp_right_w);
        lv_obj_set_style_text_align(music_subtitle_label, LV_TEXT_ALIGN_LEFT, 0);

        lv_obj_set_pos(music_progress_bar, mp_right_x, 386);
        lv_obj_set_size(music_progress_bar, mp_right_w, 22);
        lv_obj_set_pos(music_elapsed_label, mp_right_x, 422);
        lv_obj_set_pos(music_duration_label, work_w - 40 - 180, 422);

        int transport_cx = mp_right_x + mp_right_w / 2;
        lv_obj_set_pos(music_previous_button, transport_cx - 260, 514);
        lv_obj_set_pos(music_toggle_button, transport_cx - 78, 488);
        lv_obj_set_pos(music_next_button, transport_cx + 80, 514);
        if (music_shuffle_button) {
            lv_obj_set_pos(music_shuffle_button, mp_right_x, 552);
            lv_obj_set_size(music_shuffle_button, 132, 56);
        }
        if (music_repeat_button) {
            lv_obj_set_pos(music_repeat_button, mp_right_x + mp_right_w - 132, 552);
            lv_obj_set_size(music_repeat_button, 132, 56);
        }

        lv_obj_set_pos(music_output_card, mp_right_x, 686);
        lv_obj_set_size(music_output_card, mp_right_w, 102);

        lv_obj_set_pos(music_volume_label, mp_right_x, 830);
        lv_obj_set_pos(music_volume_slider, mp_right_x + 104, 844);
        lv_obj_set_size(music_volume_slider, mp_right_w - 204, 24);
        lv_obj_set_pos(music_volume_percent_label, work_w - 40 - 76, 830);
        lv_obj_set_pos(music_vol_min_label, mp_right_x + 104, 880);
        lv_obj_set_pos(music_vol_max_label, work_w - 40 - 176, 880);

        /* Settings page (landscape: single-screen compact dual-column, zero scroll) */
        lv_obj_set_pos(settings_page, work_x, work_y);
        lv_obj_set_size(settings_page, work_w, work_h);
        lv_obj_set_style_pad_bottom(settings_page, 16, 0);
        int set_col_w = (work_w - 40 - 40 - 32) / 2;
        int set_right_x = 40 + set_col_w + 32;
        int sec_w = set_col_w - 40;
        int slider_w = sec_w - 56;

        lv_obj_set_pos(settings_heading_label, 40, 12);
        lv_obj_set_pos(settings_subtitle_label, 520, 38);

        /* Left Top: Sound card (430px tall -> 92..522) */
        lv_obj_clear_flag(settings_page, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(settings_sound_card, 40, 92);
        lv_obj_set_size(settings_sound_card, set_col_w, 430);

        lv_obj_set_pos(settings_master_section, 20, 74);
        lv_obj_set_size(settings_master_section, sec_w, 162);
        lv_obj_set_pos(volume_label, sec_w - 360, 14);
        lv_obj_set_width(volume_label, 336);
        lv_obj_set_style_text_align(volume_label, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(volume_slider, 28, 102);
        lv_obj_set_size(volume_slider, slider_w, 18);
        lv_obj_set_pos(settings_master_min_label, 28, 126);
        lv_obj_set_pos(settings_master_mid_label, 28 + slider_w / 2 - 20, 126);
        lv_obj_set_pos(settings_master_max_label, sec_w - 76, 126);

        lv_obj_set_pos(settings_voice_section, 20, 248);
        lv_obj_set_size(settings_voice_section, sec_w, 162);
        lv_obj_set_pos(tts_volume_label, sec_w - 360, 14);
        lv_obj_set_width(tts_volume_label, 336);
        lv_obj_set_style_text_align(tts_volume_label, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(tts_volume_slider, 28, 102);
        lv_obj_set_size(tts_volume_slider, slider_w, 18);
        lv_obj_set_pos(settings_voice_min_label, 28, 126);
        lv_obj_set_pos(settings_voice_mid_label, 28 + slider_w / 2 - 20, 126);
        lv_obj_set_pos(settings_voice_max_label, sec_w - 76, 126);

        /* Left Bottom: Device & Network card (382px tall -> 542..924) */
        lv_obj_set_pos(settings_device_card, 40, 542);
        lv_obj_set_size(settings_device_card, set_col_w, 382);
        lv_obj_set_pos(settings_dev_title, 36, 24);
        lv_obj_set_pos(settings_dev_net_cap, 36, 86);
        lv_obj_set_pos(settings_network_status, 240, 86);
        lv_obj_set_pos(settings_dev_svc_cap, 36, 142);
        lv_obj_set_pos(service_label, 240, 142);
        lv_obj_set_pos(settings_dev_state_cap, 36, 198);
        lv_obj_set_pos(detail_volume, 240, 198);
        {
            int btn_gap = 20;
            int btn_w = (set_col_w - 72 - btn_gap) / 2;
            if (wifi_settings_button) {
                lv_obj_set_pos(wifi_settings_button, 36, 274);
                lv_obj_set_size(wifi_settings_button, btn_w, 72);
            }
            if (orientation_toggle) {
                lv_obj_set_pos(orientation_toggle, 36 + btn_w + btn_gap, 274);
                lv_obj_set_size(orientation_toggle, btn_w, 72);
                lv_obj_t *cap = lv_obj_get_child(orientation_toggle, 0);
                if (cap) lv_label_set_text(cap, "切换竖屏");
            }
            lv_obj_add_flag(diagnostics_toggle, LV_OBJ_FLAG_HIDDEN);
            int m_gap = 16;
            int m_w = (set_col_w - 72 - m_gap * 2) / 3;
            if (qq_wx_login_button) {
                lv_obj_set_pos(qq_wx_login_button, 36, 82);
                lv_obj_set_size(qq_wx_login_button, m_w, 64);
            }
            if (qq_qq_login_button) {
                lv_obj_set_pos(qq_qq_login_button, 36 + m_w + m_gap, 82);
                lv_obj_set_size(qq_qq_login_button, m_w, 64);
            }
            if (netease_login_button) {
                lv_obj_clear_flag(netease_login_button, LV_OBJ_FLAG_HIDDEN);
                lv_obj_set_pos(netease_login_button, 36 + (m_w + m_gap) * 2, 82);
                lv_obj_set_size(netease_login_button, m_w, 64);
            }
        }

        /* Right Top: Music Accounts & Library (92..522, h=430) */
        lv_obj_set_pos(settings_ma_card, set_right_x, 92);
        lv_obj_set_size(settings_ma_card, set_col_w, 430);
        /* Right Bottom: Phone Pairing & Control (542..924, h=382) */
        lv_obj_set_pos(settings_pairing_card, set_right_x, 542);
        lv_obj_set_size(settings_pairing_card, set_col_w, 382);

        lv_obj_add_flag(settings_notice_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(settings_exit_button, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(settings_exit_hint, LV_OBJ_FLAG_HIDDEN);
    }

    home_soundscape_drawn = false;
    update_home_soundscape(0, 0);
    music_vis_idle_settled = false;
    update_music_visualizer(NULL, 0, false);
    if (state_label)
        layout_state_chip(lv_label_get_text(state_label), state_palette[0]);
    if (pairing_qr_canvas)
        pairing_set_layout(!lv_obj_has_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN));
    update_settings_diagnostics_layout();
    layout_standby();
    layout_wifi_overlay();
}

static void on_display_resized(int width, int height) {
    (void)width;
    (void)height;
    apply_layout();
    if (music_track_count > 0 && music_library_list) {
        /* Rebuild track rows to match the new list width. */
        clear_music_track_widgets();
        for (unsigned long index = 0; index < music_track_count; ++index)
            build_music_track_row(index);
    }
}

static void refresh(lv_timer_t *timer) {
    (void)timer;
    uint64_t now_ms = monotonic_ms();
    xr_ui_client_tick(now_ms);
    if (exit_armed && (uint32_t)now_ms - exit_armed_at > 3000)
    {
        exit_armed = false;
        if (exit_caption)
            lv_label_set_text(exit_caption, fonts_ready ? "退出小瑞" : "EXIT");
    }
    if (!fonts_ready)
        return;
    refresh_music(now_ms);
    refresh_dynamic_music_cover(now_ms);
    refresh_music_track_thumbs(now_ms);
    refresh_header();
    refresh_pairing_info(now_ms);
    refresh_settings_ma(now_ms);
    refresh_ma_login_overlay();
    refresh_settings_network(now_ms);
    bool available = !demo && xr_ui_client_connected(now_ms);
    if (available != connected)
    {
        connected = available;
        displayed_state = UINT32_MAX;
        displayed_speaking = -1;
        const char *connection = connected ? "语音在线 · 可以随时唤醒" :
                                            "语音暂时离线 · 正在等待服务恢复";
        lv_label_set_text(connection_label, connection);
        if (connected)
        {
            /* IPC 断过 >2.5s 再连上: 第一帧 STATUS 仍可能是断线前的旧
             * 文本, 跟启动一样忽略一帧(2026-11-20 review)。 */
            first_status_seen = false;
            lv_obj_clear_state(volume_slider, LV_STATE_DISABLED);
            lv_obj_add_state(tts_volume_slider, LV_STATE_DISABLED);
            lv_label_set_text(tts_volume_label, "读取语音音量…");
        }
        else
        {
            lv_obj_add_state(volume_slider, LV_STATE_DISABLED);
            lv_obj_add_state(tts_volume_slider, LV_STATE_DISABLED);
            lv_obj_add_state(stop_button, LV_STATE_DISABLED);
            lv_label_set_text(state_label, "等待语音服务连接");
            layout_state_chip("等待语音服务连接", state_palette[0]);
            lv_label_set_text(volume_label, "等待连接");
            lv_label_set_text(tts_volume_label, "等待连接");
            displayed_volume = -1;
            displayed_tts_gain = -1;
        }
    }
    const xr_ui_message_t *status = xr_ui_client_status();
    uint32_t state = demo ? (uint32_t)((now_ms / 5000) % 4) : status->state;
    if (state > XR_UI_VOICE_ERROR) state = XR_UI_READY;
    if (home_soundscape_hint) {
        const char *hint = demo ? "预览模式 · 语音服务未连接" :
            connected ? "语音在线 · 本地唤醒已就绪" : "等待本机语音服务连接";
        if (strcmp(lv_label_get_text(home_soundscape_hint), hint))
            lv_label_set_text(home_soundscape_hint, hint);
    }
    /* ★ 启动后先显示 1.5 秒"等待语音服务连接"再切真实状态(2026-11-20
     *   用户反馈: UI 秒连上前端时这句一闪而过, 根本看不到)。用
     *   displayed_state 的特殊值锁住, 等宽限期结束再按真实状态刷新;
     *   若这期间 IPC 真没连上, 原逻辑本来就会显示这句, 无缝衔接。 */
#define XR_UI_BOOT_HINT_MS 1500
    /* 至少保持 15 帧: UI 初始化(wayland/字体)慢时, 第一次 refresh 可能
     * 已经过了 1.5 秒墙钟窗口, 那"等待语音服务连接"就一帧都没显示,
     * 用户会先看到"等你说一句"再看到断链提示 —— 顺序反了。 */
    static int boot_hint_frames = 15;
    bool booting = !demo && (boot_hint_frames > 0 ||
                             (now_ms - started_ms) < XR_UI_BOOT_HINT_MS);
    if (booting) {
        if (boot_hint_frames > 0) boot_hint_frames--;
        if (displayed_state != UINT32_MAX - 1) {
            lv_label_set_text(state_label, "等待语音服务连接");
            layout_state_chip("等待语音服务连接", state_palette[0]);
            displayed_state = UINT32_MAX - 1;
        }
    } else if ((connected || demo) && state != displayed_state)
    {
        /* demo 模式的状态胶囊必须自报"预览": 否则它循环播放"我在听，请说"
         * / "正在回答你"这些**真实样式**的状态, 一眼看过去像真的在应答
         * (底部横幅虽然标了预览, 但截图/瞥一眼都可能被误读)。 */
        if (demo) {
            char preview[64];
            snprintf(preview, sizeof(preview), "预览 · %s", state_text[state]);
            lv_label_set_text(state_label, preview);
            layout_state_chip(preview, state_palette[state]);
        } else {
            lv_label_set_text(state_label, state_text[state]);
            layout_state_chip(state_text[state], state_palette[state]);
        }
        displayed_state = state;
    }
    /* 停止按钮只在 TTS 正在输出时出现，避免待机页长期摆着不可用控件。 */
    int speaking = (connected && state == XR_UI_SPEAKING) ? 1 : 0;
    if (speaking != displayed_speaking)
    {
        displayed_speaking = speaking;
        if (speaking) {
            lv_obj_clear_flag(stop_button, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_state(stop_button, LV_STATE_DISABLED);
        } else {
            lv_obj_add_flag(stop_button, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_state(stop_button, LV_STATE_DISABLED);
        }
    }
    if (connected)
    {
        /* ★ UI 刚连上时的第一帧 STATUS 里是"上一轮"的问答(前端还没来
         *   得及清空), 忽略这一帧，保留待机引导。RESET 信令已让
         *   前端清空, 但网关若紧接着又发事件会把文本填回来 —— 这层
         *   兜底保证"重开 app 时文本框一定是干净的"(2026-11-20)。 */
        if (!first_status_seen)
            first_status_seen = true;
        else
        {
        if (strcmp(displayed_question, status->question))
        {
            memcpy(displayed_question, status->question, sizeof(displayed_question));
            lv_label_set_text(question_label, displayed_question);
            if (displayed_question[0])
                lv_obj_clear_flag(question_card, LV_OBJ_FLAG_HIDDEN);
            else
                lv_obj_add_flag(question_card, LV_OBJ_FLAG_HIDDEN);
        }
        if (strcmp(displayed_answer, status->answer))
        {
            memcpy(displayed_answer, status->answer, sizeof(displayed_answer));
            lv_label_set_text(answer_label, displayed_answer);
            if (displayed_answer[0])
                lv_obj_clear_flag(answer_card, LV_OBJ_FLAG_HIDDEN);
            else
                lv_obj_add_flag(answer_card, LV_OBJ_FLAG_HIDDEN);
            if (!displayed_answer[0])
                answer_follow = true;   /* 新一轮: 重新从头跟随 */
            scroll_answer_to_bottom();
        }
        }
        if (displayed_question[0] || displayed_answer[0])
            lv_obj_add_flag(voice_suggestions, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_clear_flag(voice_suggestions, LV_OBJ_FLAG_HIDDEN);
        if (((int)status->volume != displayed_volume ||
             lv_slider_get_value(volume_slider) != (int)status->volume) &&
            !lv_obj_has_state(volume_slider, LV_STATE_PRESSED))
        {
            char value[32];
            displayed_volume = (int)status->volume;
            snprintf(value, sizeof(value), "%d%%", displayed_volume);
            lv_label_set_text(volume_label, value);
            lv_slider_set_value(volume_slider, displayed_volume, LV_ANIM_OFF);
        }
        int gain = demo ? -1 : xr_ui_client_tts_gain();
        if (gain >= 10 && gain <= 100)
        {
            if (((int)gain != displayed_tts_gain ||
                 lv_slider_get_value(tts_volume_slider) != gain) &&
                !lv_obj_has_state(tts_volume_slider, LV_STATE_PRESSED))
            {
                char value[48];
                displayed_tts_gain = gain;
                snprintf(value, sizeof(value), "当前语音音量 %d%%", gain);
                lv_label_set_text(tts_volume_label, value);
                lv_slider_set_value(tts_volume_slider, gain, LV_ANIM_OFF);
            }
            lv_obj_clear_state(tts_volume_slider, LV_STATE_DISABLED);
        }
        else
        {
            lv_obj_add_state(tts_volume_slider, LV_STATE_DISABLED);
            if (!demo) lv_label_set_text(tts_volume_label, "前端不支持独立语音音量，请更新语音服务");
        }
    }
    /* 麦克风电平驱动首页声场；静音时停在低幅度的静态波形。 */
    int target_level = connected ? (int)status->level : 0;
    int level_delta = target_level - ui_level;
    if (level_delta) {
        int step = level_delta / 4;
        if (step == 0) step = level_delta > 0 ? 1 : -1;
        ui_level += step;
    }
    if (ui_level < 0) ui_level = 0;
    if (ui_level > 100) ui_level = 100;
    uint32_t accent = connected || demo ? state_palette[state] : 0x3d362d;
    if (voice_meter_fill) {
        static uint32_t displayed_meter_color = UINT32_MAX;
        int track_w = voice_meter_track ? (int)lv_obj_get_width(voice_meter_track) : 510;
        if (track_w < 100) track_w = 510;
        int meter_width = connected ? ui_level * track_w / 100 : 0;
        if (ui_level > 0 && meter_width < 4) meter_width = 4;
        if (lv_obj_get_width(voice_meter_fill) != meter_width)
            lv_obj_set_width(voice_meter_fill, meter_width);
        uint32_t meter_color = connected ? accent : 0x3d362d;
        if (meter_color != displayed_meter_color) {
            displayed_meter_color = meter_color;
            lv_obj_set_style_bg_color(voice_meter_fill,
                                      lv_color_hex(meter_color), 0);
        }
    }
    int wave_level = connected || demo ? ui_level : 0;
    if (state == XR_UI_SPEAKING && wave_level < 22) wave_level = 22;
    if (conversation_page &&
        !lv_obj_has_flag(conversation_page, LV_OBJ_FLAG_HIDDEN))
        update_home_soundscape(wave_level, wave_level > 0 ? now_ms : 0);
    poll_wifi_async();
    if (standby_visible) {
        if (!demo && state != XR_UI_READY)
            hide_standby(NULL);
        else
            refresh_standby();
    } else if (!demo && !wifi_overlay_visible && connected && state == XR_UI_READY &&
               lv_disp_get_inactive_time(NULL) >= XR_STANDBY_IDLE_MS &&
               now_ms - last_activity_ms >= XR_STANDBY_IDLE_MS) {
        show_standby();
    }
    if (service_label) {
        const char *service = connected ? "已连接 · 可以随时唤醒" : "未连接 · 正在重试";
        if (strcmp(lv_label_get_text(service_label), service))
            lv_label_set_text(service_label, service);
    }
    if (detail_volume) {
        const char *phase = connected ? state_text[state] : "--";
        if (strcmp(lv_label_get_text(detail_volume), phase))
            lv_label_set_text(detail_volume, phase);
    }
    if (uptime_label) {
        char value[32];
        snprintf(value, sizeof(value), "%u 分钟", (unsigned int)((now_ms - started_ms) / 60000));
        if (strcmp(lv_label_get_text(uptime_label), value))
            lv_label_set_text(uptime_label, value);
    }
    if (memory_label && now_ms - last_memory_ms > 5000) {
        last_memory_ms = now_ms;
        char value[32];
        snprintf(value, sizeof(value), "%d MB", read_rss_kb() / 1024);
        if (strcmp(lv_label_get_text(memory_label), value))
            lv_label_set_text(memory_label, value);
    }
    time_t timestamp = time(NULL);
    struct tm local;
    char clock_text[16];
    if (localtime_r(&timestamp, &local) &&
        strftime(clock_text, sizeof(clock_text), "%H:%M", &local))
    {
        if (strcmp(lv_label_get_text(clock_label), clock_text))
            lv_label_set_text(clock_label, clock_text);
    }
}

static int load_font(lv_ft_info_t *font, const char *path, unsigned int size) {
    font->name = path;
    font->weight = (uint16_t)size;
    font->style = FT_FONT_STYLE_NORMAL;
    return lv_ft_font_init(font) ? 0 : -1;
}

int main(int argc, char **argv) {
    const char *snapshot = NULL;
    bool show_music = false;
    bool show_library = false;
    const char *font_path = getenv("XR_UI_FONT");
    const char *socket_path = getenv("XR_UI_SOCKET");
    const char *pairing_info = getenv("XR_UI_PAIRING_INFO_FILE");
    const char *pairing_rotate = getenv("XR_UI_PAIRING_ROTATE_REQUEST_FILE");
    if (!font_path)
        font_path = "/usr/share/fonts/source-han-sans-cn/SourceHanSansCN-Regular.otf";
    if (!socket_path)
        socket_path = "/run/xiaorui/frontend.sock";
    if (pairing_info)
        snprintf(pairing_info_path, sizeof(pairing_info_path), "%s", pairing_info);
    else
        snprintf(pairing_info_path, sizeof(pairing_info_path),
                 "/data/xiaorui/snapcast/music-state/pairing-display.txt");
    if (pairing_rotate)
        snprintf(pairing_rotate_path, sizeof(pairing_rotate_path), "%s", pairing_rotate);
    else
        snprintf(pairing_rotate_path, sizeof(pairing_rotate_path),
                 "/data/xiaorui/snapcast/music-state/pairing-rotate.request");
    const char *orientation = getenv("XR_UI_ORIENTATION");
    if (orientation && !strcmp(orientation, "landscape"))
        xr_display_set_initial_size(XR_UI_LANDSCAPE_WIDTH, XR_UI_LANDSCAPE_HEIGHT);
    else if (orientation && !strcmp(orientation, "portrait"))
        xr_display_set_initial_size(XR_UI_WIDTH, XR_UI_HEIGHT);
    for (int index = 1; index < argc; index++)
    {
        if (!strcmp(argv[index], "--demo"))
            demo = true;
        else if (!strcmp(argv[index], "--settings"))
            settings_visible = true;
        else if (!strcmp(argv[index], "--music"))
            show_music = true;
        else if (!strcmp(argv[index], "--library"))
            show_library = true;
        else if (!strcmp(argv[index], "--landscape"))
            xr_display_set_initial_size(XR_UI_LANDSCAPE_WIDTH, XR_UI_LANDSCAPE_HEIGHT);
        else if (!strcmp(argv[index], "--portrait"))
            xr_display_set_initial_size(XR_UI_WIDTH, XR_UI_HEIGHT);
        else if (!strcmp(argv[index], "--snapshot") && index + 1 < argc)
            snapshot = argv[++index];
        else
        {
            fprintf(stderr, "usage: %s [--demo] [--settings] [--music] [--library] [--landscape|--portrait] [--snapshot output.ppm]\n", argv[0]);
            return 2;
        }
    }
    font_path_used = font_path;
    started_ms = monotonic_ms();
    last_activity_ms = started_ms;
    xr_display_set_resize_cb(on_display_resized);
    if (xr_display_open(snapshot != NULL) != 0)
    {
        fprintf(stderr, "[ui] cannot initialize Wayland/LVGL display\n");
        return 1;
    }
    int result = 1;
    fonts_ready = access(font_path, R_OK) == 0;
    if (fonts_ready && !lv_freetype_init(4, 4, 4 * 1024 * 1024))
        fonts_ready = false;
    if (fonts_ready && (load_font(&body_font, font_path, 28) ||
                        load_font(&title_font, font_path, 34) ||
                        load_font(&large_font, font_path, 58)))
        fonts_ready = false;
    if (fonts_ready)
    {
        /* 小字号只用于卡片标签, 加载失败就退回正文, 不因此退出 */
        tag_font = load_font(&small_font, font_path, 22) == 0 ? small_font.font : body_font.font;
        (void)load_font(&standby_clock_font, font_path, 148);
        caption_font = title_font.font;
    }
    else
    {
        /* 没有中文字体不再黑屏退出: 退化成纯 ASCII 界面, 语音照常跑 */
        tag_font = &lv_font_montserrat_20;
        caption_font = &lv_font_montserrat_28;
        fprintf(stderr, "[ui] Chinese font unavailable (%s), degraded ASCII UI\n", font_path);
    }
    if (!snapshot && !demo && xr_ui_client_open(socket_path) != 0)
    {
        fprintf(stderr, "[ui] cannot initialize IPC client\n");
        goto cleanup;
    }
    /* ★ 启动即通知前端"新会话开始": 清掉上一轮问答文本(2026-11-20
     *   用户反馈, 快速重启时旧内容残留在文本框里)。不依赖时间阈值。 */
    if (!snapshot && !demo && xr_ui_client_reset() != 0)
        fprintf(stderr, "[ui] IPC reset 未送达(前端可能还没起, 不影响显示)\n");
    struct sigaction action = {.sa_handler = on_signal};
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, NULL) != 0 ||
        sigaction(SIGTERM, &action, NULL) != 0 ||
        sigaction(SIGUSR1, &action, NULL) != 0)
        goto cleanup;
    build_ui();
    if (fonts_ready && settings_visible)
    {
        lv_obj_add_flag(conversation_page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(settings_page, LV_OBJ_FLAG_HIDDEN);
        set_active_navigation(2);
    }
    if (fonts_ready && show_music)
        open_music_page(NULL);
    if (fonts_ready && show_library)
        open_music_library(NULL);
    if (fonts_ready && demo)
    {
        lv_label_set_text(connection_label,
                          "界面预览模式 · 非真实语音状态 · 控制已禁用");
        lv_label_set_text(question_label, "你叫什么名字？");
        lv_label_set_text(answer_label,
                          "我叫小瑞，是运行在开发板上的语音助手。"
                          "很高兴认识你。");
        lv_obj_clear_flag(question_card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(answer_card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(voice_suggestions, LV_OBJ_FLAG_HIDDEN);
    }
    lv_timer_create(refresh, 50, NULL);
    refresh(NULL);
    lv_refr_now(NULL);
    if (snapshot)
    {
        result = xr_display_dump(snapshot) == 0 ? 0 : 1;
        goto cleanup;
    }
    if (!demo && pthread_create(&music_ma_status_thread, NULL,
                                music_ma_status_worker, NULL) == 0)
        music_ma_status_thread_started = true;
    fprintf(stderr, "[ui] ready: %dx%d (%s), Wayland touch, demo=%d\n",
            xr_display_width(), xr_display_height(),
            xr_display_is_landscape() ? "landscape" : "portrait", demo);
    result = 0;
    while (!interrupted)
    {
        uint32_t idle_ms = lv_timer_handler();
        if (dump_requested)
        {
            dump_requested = 0;
            const char *dump_path = getenv("XR_UI_DUMP");
            if (dump_path && xr_display_dump(dump_path) != 0)
                fprintf(stderr, "[ui] screenshot write failed\n");
        }
        /* 等 wayland 事件, 最多等下一个 LVGL 定时器: 原来固定 10ms 空转
           (100Hz 唤醒), 现在 ~30Hz, 触摸照样即时(有事件 poll 立刻返回) */
        int wait = idle_ms > 50 ? 50 : (int)idle_ms;
        if (wait < 1) wait = 1;
        if (xr_display_pump(wait) != 0)
        {
            result = 1;
            break;
        }
    }
cleanup:
    if (music_ma_status_thread_started) {
        pthread_mutex_lock(&music_ma_cache_mutex);
        music_ma_status_thread_stop = true;
        pthread_mutex_unlock(&music_ma_cache_mutex);
        pthread_join(music_ma_status_thread, NULL);
        music_ma_status_thread_started = false;
    }
    xr_beat_client_close(&beat_client);
    xr_ui_client_close();
    xr_display_close();
    return result;
}
