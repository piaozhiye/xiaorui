#define _POSIX_C_SOURCE 200809L
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <lvgl/src/widgets/lv_arc.h>

#include <lvgl/src/extra/libs/freetype/lv_freetype.h>
#include "third_party/lvgl/include/lvgl/src/extra/libs/qrcode/qrcodegen.h"

#include "ui_client.h"
#include "wayland_port.h"
#include "beat_client.h"
#include "music_client.h"

static volatile sig_atomic_t interrupted;
static volatile sig_atomic_t dump_requested;
static lv_ft_info_t body_font;
static lv_ft_info_t title_font;
static lv_ft_info_t large_font;
static lv_ft_info_t small_font;
static const lv_font_t *tag_font;
static lv_obj_t *conversation_page;
static lv_obj_t *settings_page;
static lv_obj_t *music_page;
static lv_obj_t *music_library_page;
static lv_obj_t *music_library_list;
static lv_obj_t *music_library_hint;
static lv_obj_t *music_empty_card;
static lv_obj_t *music_empty_title;
static lv_obj_t *music_empty_detail;
static lv_obj_t *music_now_label;
static lv_obj_t *music_home_art;
static lv_obj_t *music_player_art;
static lv_obj_t *music_track_rows[XR_MUSIC_LIBRARY_CAP];
static lv_obj_t *music_track_marks[XR_MUSIC_LIBRARY_CAP];
static xr_music_track_t music_tracks[XR_MUSIC_LIBRARY_CAP];
static unsigned long music_track_count;
static lv_obj_t *music_status_label;
static lv_obj_t *music_library_status_dot;
static lv_obj_t *music_library_status_label;
static lv_obj_t *music_home_state_label;
static lv_obj_t *music_title_label;
static lv_obj_t *music_subtitle_label;
static lv_obj_t *music_play_caption;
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
static bool music_seek_saved_controls[4];
static bool music_seek_saved_library_navigation;
static bool music_seek_saved_return_disabled;
static char music_seek_response[XR_MUSIC_TEXT_CAP];
static xr_music_status_t music_seek_status;
static lv_obj_t *music_volume_label;
static lv_obj_t *music_volume_slider;
static lv_obj_t *music_previous_button;
static lv_obj_t *music_next_button;
static lv_obj_t *music_toggle_button;
static lv_obj_t *music_library_return_button;
#define XR_MUSIC_VIS_BARS 64
#define XR_MUSIC_WAVE_LINES 48
static lv_obj_t *music_visualizer_bars[XR_MUSIC_VIS_BARS];
static lv_point_t music_visualizer_points[XR_MUSIC_VIS_BARS][2];
static float music_visualizer_levels[XR_MUSIC_VIS_BARS];
static float music_visualizer_unit_x[XR_MUSIC_VIS_BARS];
static float music_visualizer_unit_y[XR_MUSIC_VIS_BARS];
static lv_obj_t *music_visualizer_glow;
static lv_obj_t *music_center_pulse;
static lv_obj_t *music_center_arc;
static lv_obj_t *music_tempo_pill;
static lv_obj_t *music_tempo_label;
static lv_obj_t *music_inner_wave_lines[XR_MUSIC_WAVE_LINES];
static lv_point_t music_inner_wave_points[XR_MUSIC_WAVE_LINES][2];
static float music_inner_wave_levels[XR_MUSIC_WAVE_LINES];
static float music_inner_wave_unit_x[XR_MUSIC_WAVE_LINES];
static float music_inner_wave_unit_y[XR_MUSIC_WAVE_LINES];
static lv_color32_t music_art_large[500 * 500];
static lv_color32_t music_art_small[220 * 220];
static xr_beat_client_t beat_client = {.fd = -1, .wire = NULL};
static xr_beat_frame_t last_beat_frame;
static uint64_t last_music_poll_ms;
static uint64_t last_beat_retry_ms;
static int music_volume = 35;
static uint32_t music_last_beat_seq;
static uint64_t music_beat_started_ms;
static float music_beat_strength;
static bool music_visible;
static bool music_library_online;
static char current_music_status[XR_MUSIC_TEXT_CAP];
static lv_obj_t *state_label;
static lv_obj_t *state_dot;
static lv_obj_t *state_chip;
static lv_obj_t *connection_label;
static lv_obj_t *question_label;
static lv_obj_t *answer_label;
static lv_obj_t *question_card;
static lv_obj_t *voice_suggestions;
static lv_obj_t *clock_label;
static lv_obj_t *volume_slider;
static lv_obj_t *volume_label;
static lv_obj_t *tts_volume_slider;
static lv_obj_t *tts_volume_label;
static lv_obj_t *stop_button;
static lv_obj_t *answer_card;
static lv_obj_t *navigation_items[3];
static lv_obj_t *navigation_marks[3];
static int active_navigation = 0;
static lv_obj_t *greeting_label;
static lv_obj_t *date_label;
static lv_obj_t *exit_caption;
static lv_obj_t *halo;
static lv_obj_t *voice_face;
static lv_obj_t *voice_mouth;
static lv_obj_t *voice_meter_fill;
static lv_obj_t *service_label;
static lv_obj_t *detail_volume;
static lv_obj_t *memory_label;
static lv_obj_t *memory_caption;
static lv_obj_t *pairing_qr_canvas;
static lv_obj_t *pairing_code_label;
static lv_obj_t *pairing_url_label;
static lv_obj_t *pairing_refresh_button;
static lv_obj_t *uptime_label;
static lv_obj_t *uptime_caption;
static lv_obj_t *platform_label;
static lv_obj_t *diagnostics_toggle;
static lv_obj_t *eyes[2];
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
static uint32_t displayed_eye_color;
static uint32_t displayed_ring_color;
static uint32_t displayed_face_color;
static uint32_t displayed_mouth_color;
static int displayed_mouth_height = -1;
static uint64_t started_ms;
static uint64_t last_memory_ms;
static uint64_t last_pairing_refresh_ms;
static int displayed_volume = -1;
static int displayed_tts_gain = -1;
static int displayed_speaking = -1;
static char displayed_question[256];
static char displayed_answer[XR_UI_ANSWER_CAPACITY];
#define PAIRING_QR_SIZE 260
static lv_color_t pairing_qr_pixels[PAIRING_QR_SIZE * PAIRING_QR_SIZE];
static char displayed_pairing_payload[320];
static char pairing_info_path[512];
static char pairing_rotate_path[512];

static void set_active_navigation(int active);
static void set_music_controls(bool service_available, bool has_track);
static uint32_t mix_color(uint32_t from, uint32_t to, int percent);
static uint32_t visualizer_color(int index);

static void clear_music_track_widgets(void) {
    for (unsigned long index = 0; index < XR_MUSIC_LIBRARY_CAP; ++index) {
        music_track_rows[index] = NULL;
        music_track_marks[index] = NULL;
    }
}

static void update_music_visualizer(const uint32_t *bands, uint32_t energy,
                                    bool active) {
    const int center_x = 540;
    const int center_y = 560;
    const float inner_radius = 300.0f;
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
            target = 7.0f + raw * 86.0f / 255.0f;
        }
        /* 快速响应瞬态，较慢回落，既跟随节拍又避免频谱抖成噪点。 */
        float smoothing = target > music_visualizer_levels[index] ? 0.72f : 0.18f;
        music_visualizer_levels[index] +=
            (target - music_visualizer_levels[index]) * smoothing;
        float outer_radius = inner_radius + music_visualizer_levels[index];
        music_visualizer_points[index][0] = (lv_point_t){
            center_x + (int)(music_visualizer_unit_x[index] * inner_radius),
            center_y + (int)(music_visualizer_unit_y[index] * inner_radius)};
        music_visualizer_points[index][1] = (lv_point_t){
            center_x + (int)(music_visualizer_unit_x[index] * outer_radius),
            center_y + (int)(music_visualizer_unit_y[index] * outer_radius)};
        if (music_visualizer_bars[index]) {
            lv_line_set_points(music_visualizer_bars[index],
                               music_visualizer_points[index], 2);
            lv_obj_set_style_line_opa(music_visualizer_bars[index],
                                      active ? (lv_opa_t)(100 + raw * 155.0f / 255.0f) : LV_OPA_0,
                                      0);
        }
    }
    if (music_visualizer_glow) {
        int opacity = active ? 28 + (int)(energy * 112 / 255) : 10;
        lv_obj_set_style_bg_opa(music_visualizer_glow, (lv_opa_t)opacity, 0);
    }
}

/* Turn the plugin's beat marker, tempo, tonal balance, and waveform into a
 * restrained center-label animation. The EQ bars remain driven by bands. */
static void update_music_center(const xr_beat_frame_t *frame, bool active,
                                uint64_t now_ms) {
    if (!music_center_pulse)
        return;
    if (!active || !frame) {
        lv_obj_add_flag(music_center_pulse, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_transform_zoom(music_center_pulse, 256, 0);
        if (music_center_arc)
            lv_obj_add_flag(music_center_arc, LV_OBJ_FLAG_HIDDEN);
        if (music_tempo_pill)
            lv_obj_add_flag(music_tempo_pill, LV_OBJ_FLAG_HIDDEN);
        if (music_tempo_label)
            lv_obj_add_flag(music_tempo_label, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(music_center_pulse, LV_OBJ_FLAG_HIDDEN);
        if (music_center_arc)
            lv_obj_clear_flag(music_center_arc, LV_OBJ_FLAG_HIDDEN);
        if (music_tempo_label) {
            char tempo[24];
            if (frame->bpm_x10 >= 300 && frame->bpm_x10 <= 3000) {
                if (frame->bpm_x10 % 10)
                    snprintf(tempo, sizeof(tempo), "%.1f BPM",
                             frame->bpm_x10 / 10.0);
                else
                    snprintf(tempo, sizeof(tempo), "%u BPM", frame->bpm_x10 / 10);
                lv_label_set_text(music_tempo_label, tempo);
                if (music_tempo_pill)
                    lv_obj_clear_flag(music_tempo_pill, LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(music_tempo_label, LV_OBJ_FLAG_HIDDEN);
            } else {
                if (music_tempo_pill)
                    lv_obj_add_flag(music_tempo_pill, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(music_tempo_label, LV_OBJ_FLAG_HIDDEN);
            }
        }

        if (frame->beat_seq != music_last_beat_seq) {
            music_last_beat_seq = frame->beat_seq;
            music_beat_started_ms = now_ms;
            music_beat_strength = 0.22f + (float)frame->bass * 0.78f / 255.0f;
        }
        uint64_t pulse_duration = frame->bpm_x10
            ? UINT64_C(168000) / frame->bpm_x10 : UINT64_C(180);
        if (pulse_duration < 90) pulse_duration = 90;
        if (pulse_duration > 360) pulse_duration = 360;
        uint64_t age = now_ms >= music_beat_started_ms
            ? now_ms - music_beat_started_ms : pulse_duration;
        float envelope = age < pulse_duration
            ? 1.0f - (float)age / (float)pulse_duration : 0.0f;

        int wave_peak = 0;
        for (int index = 0; index < XR_BEAT_WAVE_N; ++index) {
            int sample = frame->wave[index];
            if (sample < 0) sample = -sample;
            if (sample > wave_peak) wave_peak = sample;
        }
        int wave_level = wave_peak * 255 / 32767;
        int zoom = 256 + (int)(envelope * music_beat_strength *
                                  (24.0f + (float)frame->bass * 24.0f / 255.0f)) +
                   wave_level * 5 / 255;
        lv_obj_set_style_transform_zoom(music_center_pulse, zoom, 0);
        uint32_t ring_color = mix_color(0x68cfc4, 0xf0b96f,
                                        (int)frame->treble * 100 / 255);
        lv_obj_set_style_border_color(music_center_pulse,
                                      lv_color_hex(ring_color), 0);
        lv_obj_set_style_border_opa(music_center_pulse,
                                     (lv_opa_t)(80 + frame->mid * 150 / 255), 0);
        if (music_center_arc) {
            /* The short orbit chases continuously and receives a phase nudge
             * on each beat, adding motion without filling the center disk. */
            uint16_t rotation = (uint16_t)((now_ms * 24 / 1000 +
                                             (uint64_t)frame->beat_seq * 31) % 360);
            lv_arc_set_rotation(music_center_arc, rotation);
            lv_arc_set_angles(music_center_arc, 0,
                              (uint16_t)(54 + frame->bass * 68 / 255));
            lv_obj_set_style_arc_color(music_center_arc,
                                       lv_color_hex(ring_color), LV_PART_INDICATOR);
            lv_obj_set_style_arc_opa(music_center_arc,
                (lv_opa_t)(132 + frame->energy * 123 / 255), LV_PART_INDICATOR);
            lv_obj_set_style_arc_width(music_center_arc,
                (uint8_t)(4 + frame->mid * 4 / 255), LV_PART_INDICATOR);
        }

        for (int index = 0; index < XR_MUSIC_WAVE_LINES; ++index) {
            int sample = frame->wave[index * XR_BEAT_WAVE_N /
                                      XR_MUSIC_WAVE_LINES];
            if (sample < 0) sample = -sample;
            float target = 2.0f + (float)sample * 22.0f / 32767.0f;
            float smoothing = target > music_inner_wave_levels[index] ? 0.72f : 0.2f;
            music_inner_wave_levels[index] +=
                (target - music_inner_wave_levels[index]) * smoothing;
            const float inner_radius = 107.0f;
            float outer_radius = inner_radius + music_inner_wave_levels[index];
            music_inner_wave_points[index][0] = (lv_point_t){
                540 + (int)(music_inner_wave_unit_x[index] * inner_radius),
                560 + (int)(music_inner_wave_unit_y[index] * inner_radius)};
            music_inner_wave_points[index][1] = (lv_point_t){
                540 + (int)(music_inner_wave_unit_x[index] * outer_radius),
                560 + (int)(music_inner_wave_unit_y[index] * outer_radius)};
            if (music_inner_wave_lines[index]) {
                lv_line_set_points(music_inner_wave_lines[index],
                                   music_inner_wave_points[index], 2);
                lv_obj_set_style_line_width(music_inner_wave_lines[index],
                                            1 + (int)frame->mid * 2 / 255, 0);
                lv_obj_set_style_line_opa(music_inner_wave_lines[index],
                    (lv_opa_t)(40 + sample * 140 / 32767 + frame->mid * 55 / 255), 0);
                lv_obj_set_style_line_color(music_inner_wave_lines[index],
                    lv_color_hex(visualizer_color(index * XR_MUSIC_VIS_BARS /
                                                  XR_MUSIC_WAVE_LINES)), 0);
            }
        }
    }
    if (!active || !frame) {
        for (int index = 0; index < XR_MUSIC_WAVE_LINES; ++index) {
            music_inner_wave_levels[index] *= 0.45f;
            if (music_inner_wave_lines[index])
                lv_obj_set_style_line_opa(music_inner_wave_lines[index], LV_OPA_0, 0);
        }
    }
}

static void set_music_library_connection(bool online) {
    music_library_online = online;
    if (music_library_status_dot)
        lv_obj_set_style_bg_color(music_library_status_dot,
                                  lv_color_hex(online ? 0x31d4c1 : 0xe2a66f), 0);
    if (music_library_status_label)
        lv_label_set_text(music_library_status_label,
                          online ? "本地曲库 · 在线" : "本地曲库 · 未连接");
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
    const char *subtitle = "从本地曲库选一首开始播放";
    char queue_subtitle[80];

    if (!service_online) {
        snprintf(title, sizeof(title), "音乐服务暂不可用");
        state = "服务离线";
        subtitle = "检查本机音乐服务后重试";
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
            subtitle = "Snapcast · 等待继续播放";
        } else if (completed) {
            state = "播放完成";
            subtitle = "队列已播放完毕";
        } else if (failed) {
            state = "播放异常";
            subtitle = "请从音乐曲库重新播放";
        } else if (starting) {
            state = "正在启动";
            subtitle = "Snapcast · 正在连接播放设备";
        } else if (playing) {
            state = "正在播放";
            subtitle = "Snapcast · 多房间同步播放";
            const char *queued = strstr(response, "队列 ");
            const char *end = queued ? strstr(queued, " 首") : NULL;
            if (queued && end) {
                int length = (int)(end + strlen(" 首") - queued);
                if (length < (int)sizeof(queue_subtitle)) {
                    snprintf(queue_subtitle, sizeof(queue_subtitle), "Snapcast · %.*s",
                             length, queued);
                    subtitle = queue_subtitle;
                }
            }
        }
    }

    if (music_home_state_label) lv_label_set_text(music_home_state_label, state);
    if (music_now_label) lv_label_set_text(music_now_label, title);
    if (music_title_label) lv_label_set_text(music_title_label, title);
    if (music_subtitle_label) lv_label_set_text(music_subtitle_label, subtitle);
    if (music_status_label) {
        const char *status = !service_online ? "音乐服务未连接" :
            paused ? "Snapcast · 已暂停" :
            completed ? "播放完成" :
            failed ? "播放异常" :
            starting ? "Snapcast · 正在启动" :
            playing ? "Snapcast · 播放中" : "Snapcast · 等待播放";
        lv_label_set_text(music_status_label, status);
    }
    if (service_online)
        set_music_controls(true, has_track);
    else
        set_music_controls(false, false);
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

static void music_seek_set_busy_controls(bool busy, bool restore_transport) {
    lv_obj_t *controls[] = {music_previous_button, music_next_button,
                            music_toggle_button, music_volume_slider};
    if (busy) {
        for (size_t index = 0; index < sizeof(controls) / sizeof(controls[0]); ++index) {
            music_seek_saved_controls[index] = controls[index] &&
                lv_obj_has_state(controls[index], LV_STATE_DISABLED);
            if (controls[index]) lv_obj_add_state(controls[index], LV_STATE_DISABLED);
        }
        music_seek_saved_library_navigation = navigation_items[1] &&
            lv_obj_has_state(navigation_items[1], LV_STATE_DISABLED);
        if (navigation_items[1])
            lv_obj_add_state(navigation_items[1], LV_STATE_DISABLED);
        if (music_library_return_button) {
            music_seek_saved_return_disabled =
                lv_obj_has_state(music_library_return_button, LV_STATE_DISABLED);
            lv_obj_add_state(music_library_return_button, LV_STATE_DISABLED);
        }
        return;
    }
    if (navigation_items[1]) {
        if (music_seek_saved_library_navigation)
            lv_obj_add_state(navigation_items[1], LV_STATE_DISABLED);
        else
            lv_obj_clear_state(navigation_items[1], LV_STATE_DISABLED);
    }
    if (music_library_return_button) {
        if (music_seek_saved_return_disabled)
            lv_obj_add_state(music_library_return_button, LV_STATE_DISABLED);
        else
            lv_obj_clear_state(music_library_return_button, LV_STATE_DISABLED);
    }
    if (music_volume_slider) {
        if (music_seek_saved_controls[3])
            lv_obj_add_state(music_volume_slider, LV_STATE_DISABLED);
        else
            lv_obj_clear_state(music_volume_slider, LV_STATE_DISABLED);
    }
    if (restore_transport) {
        for (size_t index = 0; index < 3; ++index) {
            if (!controls[index]) continue;
            if (music_seek_saved_controls[index])
                lv_obj_add_state(controls[index], LV_STATE_DISABLED);
            else
                lv_obj_clear_state(controls[index], LV_STATE_DISABLED);
        }
    }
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
    if (music_subtitle_label && (status->artist[0] || status->album[0])) {
        char metadata[XR_MUSIC_TEXT_CAP];
        if (status->artist[0] && status->album[0])
            snprintf(metadata, sizeof(metadata), "%.110s  ·  %.110s",
                     status->artist, status->album);
        else
            snprintf(metadata, sizeof(metadata), "%s", status->artist[0] ? status->artist : status->album);
        lv_label_set_text(music_subtitle_label, metadata);
    }
}

static void apply_music_status_to_ui(const xr_music_status_t *status) {
    if (!status) return;
    char response[XR_MUSIC_TEXT_CAP];
    const char *state_text = strcmp(status->state, "paused") == 0 ? "已暂停" :
        strcmp(status->state, "starting") == 0 ? "正在启动" :
        strcmp(status->state, "completed") == 0 ? "播放完成" :
        strcmp(status->state, "error") == 0 ? "播放失败" : "正在播放";
    if (!status->title[0] || strcmp(status->state, "stopped") == 0) {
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
    if (music_previous_button)
        lv_obj_clear_state(music_previous_button, LV_STATE_DISABLED);
    if (music_next_button) {
        if (status->queue_size > 0 && status->queue_index + 1 < status->queue_size &&
            (strcmp(status->state, "playing") == 0 || strcmp(status->state, "paused") == 0))
            lv_obj_clear_state(music_next_button, LV_STATE_DISABLED);
        else
            lv_obj_add_state(music_next_button, LV_STATE_DISABLED);
    }
    if (music_play_caption) {
        lv_label_set_text(music_play_caption,
            strcmp(status->state, "paused") == 0 ? "继续" :
            strcmp(status->state, "playing") == 0 ? "暂停" :
            strcmp(status->state, "starting") == 0 ? "准备中…" :
            strcmp(status->state, "completed") == 0 ? "已完成" :
            strcmp(status->state, "error") == 0 ? "播放异常" : "暂无曲目");
        if (strcmp(status->state, "completed") == 0 || strcmp(status->state, "error") == 0)
            lv_obj_add_state(music_toggle_button, LV_STATE_DISABLED);
        else if (status->title[0])
            lv_obj_clear_state(music_toggle_button, LV_STATE_DISABLED);
    }
}

static int refresh_music_status_from_service(void) {
    xr_music_status_t status;
    if (xr_music_client_status(&status) < 0) return -1;
    pthread_mutex_lock(&music_seek_mutex);
    bool resolving_seek = music_seek_uncertain;
    if (resolving_seek) music_seek_uncertain = false;
    pthread_mutex_unlock(&music_seek_mutex);
    apply_music_status_to_ui(&status);
    if (resolving_seek) {
        music_seek_set_busy_controls(false, false);
        if (music_status_label)
            lv_label_set_text(music_status_label, "播放状态已同步");
    }
    return 0;
}

static uint32_t visualizer_color(int index) {
    /* Music identity: a warm sunrise passing through coral, violet, and ice
     * blue. Mint remains reserved for transport controls and voice activity. */
    static const uint32_t stops[] = {0xf0b96f, 0xe88985, 0xa194dc,
                                     0x68bbd5, 0xf0b96f};
    const int section_width = XR_MUSIC_VIS_BARS / 4;
    int section = index / section_width;
    int offset = index % section_width;
    return mix_color(stops[section], stops[section + 1],
                     offset * 100 / (section_width - 1));
}

static const uint32_t state_palette[6] = {0x8ca5aa, 0x8fe3c3, 0xf0d38a, 0xa8d8f0, 0xf0d38a, 0xe87070};
static const char *state_text[6] = {
    "等你说一句「小瑞小瑞」", "我在听，请说", "让我想一想", "正在回答你",
    "小瑞正在准备语音…", "语音服务异常，请稍后重试",
};
/* 静音时保留的待机微光(%)。纯电平为 0 时脸是全暗的, 观感偏死;
   15 与之前被整数除法钉住的亮度一致, 说话时在此之上叠加。 */
#define IDLE_GLOW 15

static uint64_t monotonic_ms(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return 0;
    return (uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000;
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

static void draw_music_art(lv_obj_t *canvas, lv_color32_t *buffer, int size) {
    lv_canvas_set_buffer(canvas, buffer, size, size, LV_IMG_CF_TRUE_COLOR_ALPHA);
    const int center = size / 2;
    /* Draw the record as actual pixel circles. Rounded rectangles looked like
     * a square sleeve covering the disc on some LVGL canvas backends. */
    lv_color_t vinyl = lv_color_hex(0x151c2a);
    lv_color_t groove_a = lv_color_hex(0x293247);
    lv_color_t groove_b = lv_color_hex(0x20293a);
    /* Keep the label cool and understated: a bright warm center reads like a
     * sun emblem at this scale. The spindle is a small dark bore with a fine
     * muted-metal rim, as on a real record. */
    lv_color_t label = lv_color_hex(0x536b72);
    lv_color_t label_edge = lv_color_hex(0x34464f);
    lv_color_t label_ring = lv_color_hex(0x71858a);
    lv_color_t spindle_rim = lv_color_hex(0x899895);
    lv_color_t spindle_hole = lv_color_hex(0x101925);
    int disc_radius = size * 47 / 100;
    int label_radius = size * 17 / 100;
    int spindle_rim_radius = size * 3 / 100;
    int spindle_hole_radius = size * 12 / 1000;
    for (int y = 0; y < size; ++y) {
        int dy = y - center;
        for (int x = 0; x < size; ++x) {
            int dx = x - center;
            int distance2 = dx * dx + dy * dy;
            double radius = sqrt((double)distance2);
            lv_color_t color = vinyl;
            if (radius > disc_radius + 0.5) {
                buffer[y * size + x].full = 0;
                continue;
            }
            int ring = (int)(radius / (size * 0.035));
            if (ring % 2 == 0 && distance2 > label_radius * label_radius)
                color = groove_a;
            else if (distance2 > label_radius * label_radius)
                color = groove_b;
            if (radius >= disc_radius - 10 && radius < disc_radius - 2)
                color = radius >= disc_radius - 5
                    ? lv_color_hex(0x626273) : lv_color_hex(0x252c3a);
            if (distance2 <= label_radius * label_radius)
                color = label_edge;
            if (distance2 <= (label_radius * 78 / 100) *
                             (label_radius * 78 / 100))
                color = label;
            int inner_ring_radius = label_radius * 70 / 100;
            if (distance2 <= inner_ring_radius * inner_ring_radius &&
                distance2 >= (inner_ring_radius - size / 150) *
                             (inner_ring_radius - size / 150))
                color = label_ring;
            if (distance2 <= spindle_rim_radius * spindle_rim_radius)
                color = spindle_rim;
            if (distance2 <= spindle_hole_radius * spindle_hole_radius)
                color = spindle_hole;
            buffer[y * size + x].full = lv_color_to32(color);
            if (radius > disc_radius - 0.5) {
                double coverage = disc_radius + 0.5 - radius;
                if (coverage < 0.0) coverage = 0.0;
                if (coverage > 1.0) coverage = 1.0;
                buffer[y * size + x].ch.alpha = (uint8_t)(coverage * 255.0);
            }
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

static void set_active_navigation(int active) {
    active_navigation = active;
    for (int index = 0; index < 3; ++index) {
        if (!navigation_items[index]) continue;
        const bool selected = index == active;
        lv_obj_set_style_bg_color(navigation_items[index],
                                  lv_color_hex(selected ? 0x183b3d : 0x111c2b), 0);
        lv_obj_set_style_border_color(navigation_items[index],
                                      lv_color_hex(selected ? 0x368a83 : 0x27384a), 0);
        lv_obj_set_style_text_color(navigation_marks[index],
                                    lv_color_hex(selected ? 0x73e2ca : 0x82979a), 0);
    }
}

static void open_music_page(lv_event_t *event) {
    (void)event;
    settings_visible = false;
    music_visible = true;
    set_active_navigation(1);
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
    if (music_library_page) lv_obj_add_flag(music_library_page, LV_OBJ_FLAG_HIDDEN);
    if (music_page) lv_obj_clear_flag(music_page, LV_OBJ_FLAG_HIDDEN);
}

static void play_library_track(lv_event_t *event) {
    if (music_seek_is_busy()) return;
    xr_music_track_t *track = lv_event_get_user_data(event);
    if (!track || track < music_tracks || track >= music_tracks + music_track_count)
        return;
    unsigned long selected = (unsigned long)(track - music_tracks);
    unsigned long queue_count = music_track_count < XR_MUSIC_QUEUE_CAP
        ? music_track_count : XR_MUSIC_QUEUE_CAP;
    unsigned long queue_start = selected > queue_count / 2
        ? selected - queue_count / 2 : 0;
    if (queue_start + queue_count > music_track_count)
        queue_start = music_track_count - queue_count;
    unsigned long queue_index = selected - queue_start;
    char response[XR_MUSIC_TEXT_CAP];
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

static void open_music_library(lv_event_t *event) {
    (void)event;
    if (!music_library_page || music_seek_is_busy()) return;
    music_visible = true;
    set_active_navigation(1);
    settings_visible = false;
    lv_obj_add_flag(settings_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(conversation_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(music_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(connection_label, LV_OBJ_FLAG_HIDDEN);
    last_music_poll_ms = monotonic_ms();
    unsigned long count = 0;
    if (xr_music_client_library(music_tracks, XR_MUSIC_LIBRARY_CAP, &count) == 0) {
        music_track_count = count;
        set_music_library_connection(true);
        bool has_track = strstr(current_music_status, "正在播放") != NULL ||
                         strstr(current_music_status, "已暂停") != NULL;
        set_music_controls(true, has_track);
        clear_music_track_widgets();
        lv_obj_clean(music_library_list);
        if (count == 0) {
            lv_label_set_text(music_library_hint, "本地曲库还没有歌曲");
            lv_label_set_text(music_empty_title, "这里还没有歌曲");
            lv_label_set_text(music_empty_detail,
                              "把喜欢的歌曲放进本机曲库，\n就可以在这里播放并同步到音箱。");
            lv_obj_clear_flag(music_empty_card, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_label_set_text(music_library_hint, "点击歌曲开始播放，并自动排入后续曲目");
            lv_obj_add_flag(music_empty_card, LV_OBJ_FLAG_HIDDEN);
            for (unsigned long i = 0; i < count; ++i) {
                int y = (int)i * 148;
                lv_obj_t *row = panel(music_library_list, 0, y, 920, 132,
                                      0x142235, 24);
                lv_obj_set_style_border_width(row, 1, 0);
                lv_obj_set_style_border_color(row, lv_color_hex(0x2b3e52), 0);
                lv_obj_t *badge = panel(row, 20, 24, 72, 72, 0x1b4146, 22);
                lv_obj_t *note = label(badge, "♫", 0, 10, 72, title_font.font, 0x72dcc5);
                lv_obj_set_style_text_align(note, LV_TEXT_ALIGN_CENTER, 0);
                lv_obj_t *title = label(row, music_tracks[i].title, 116, 12, 700,
                                        title_font.font, 0xf2f0e8);
                lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
                lv_obj_set_width(title, 700);
                int seconds = music_tracks[i].duration_seconds;
                const char *artist = music_tracks[i].artist[0]
                    ? music_tracks[i].artist : "歌手未知";
                const char *album = music_tracks[i].album[0]
                    ? music_tracks[i].album : "专辑未知";
                char identity[XR_MUSIC_TEXT_CAP * 2 + 8];
                snprintf(identity, sizeof(identity), "%s  ·  %s", artist, album);
                lv_obj_t *metadata = label(row, identity, 118, 57, 690,
                                           body_font.font, 0xa9bac3);
                lv_label_set_long_mode(metadata, LV_LABEL_LONG_DOT);
                lv_obj_set_width(metadata, 690);
                const char *folder = music_tracks[i].folder[0]
                    ? music_tracks[i].folder : "音乐库根目录";
                char format[12] = "音频";
                if (music_tracks[i].format[0])
                    snprintf(format, sizeof(format), "%s", music_tracks[i].format);
                char duration[16];
                if (seconds > 0)
                    snprintf(duration, sizeof(duration), "%d:%02d", seconds / 60, seconds % 60);
                else
                    snprintf(duration, sizeof(duration), "时长未知");
                char size[20];
                if (music_tracks[i].size_bytes > 0)
                    snprintf(size, sizeof(size), "%.1f MB",
                             (double)music_tracks[i].size_bytes / (1024.0 * 1024.0));
                else
                    snprintf(size, sizeof(size), "大小未知");
                char detail[XR_MUSIC_TEXT_CAP + 72];
                snprintf(detail, sizeof(detail), "%s  ·  %s  ·  %s  ·  %s",
                         folder, format, duration, size);
                lv_obj_t *file_info = label(row, detail, 118, 94, 690,
                                            small_font.font, 0x8299a5);
                lv_label_set_long_mode(file_info, LV_LABEL_LONG_DOT);
                lv_obj_set_width(file_info, 690);
                music_track_rows[i] = row;
                music_track_marks[i] = label(row, "♪", 842, 38, 48,
                                             title_font.font, 0x45d8c4);
                lv_obj_add_flag(music_track_marks[i], LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_add_event_cb(row, play_library_track, LV_EVENT_CLICKED,
                                    &music_tracks[i]);
            }
        }
    } else {
        music_track_count = 0;
        set_music_library_connection(false);
        clear_music_track_widgets();
        lv_obj_clean(music_library_list);
        lv_label_set_text(music_library_hint, "本机音乐服务未连接");
        lv_label_set_text(music_empty_title, "暂时无法连接音乐服务");
        lv_label_set_text(music_empty_detail,
                          "本机音乐服务暂时没有响应。请稍后刷新；\n小瑞语音仍可正常使用。");
        lv_obj_clear_flag(music_empty_card, LV_OBJ_FLAG_HIDDEN);
        set_music_controls(false, false);
    }
    lv_obj_add_flag(music_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(music_library_page, LV_OBJ_FLAG_HIDDEN);
}

static void music_action(const char *action, int value) {
    if (music_seek_is_busy()) return;
    char response[XR_MUSIC_TEXT_CAP];
    if (xr_music_client_request(action, value, response, sizeof(response)) == 0) {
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
            if (music_subtitle_label) lv_label_set_text(music_subtitle_label,
                                                         "Snapcast · 等待继续播放");
            lv_label_set_text(music_play_caption, "继续");
        } else if (strcmp(action, "resume") == 0) {
            snprintf(current_music_status, sizeof(current_music_status), "正在播放");
            if (music_status_label) lv_label_set_text(music_status_label, "音乐继续播放");
            if (music_home_state_label) lv_label_set_text(music_home_state_label, "正在播放");
            if (music_subtitle_label) lv_label_set_text(music_subtitle_label,
                                                         "Snapcast · 多房间同步播放");
            lv_label_set_text(music_play_caption, "暂停");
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
        if (music_volume_label && strcmp(action, "volume_set") == 0) {
            char text[48];
            snprintf(text, sizeof(text), "音乐音量  %d%%", value);
            lv_label_set_text(music_volume_label, text);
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
    if (music_play_caption && !service_available)
        lv_label_set_text(music_play_caption, "暂不可用");
    else if (music_play_caption && service_available && !has_track)
        lv_label_set_text(music_play_caption, "暂无曲目");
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
}

static void music_previous(lv_event_t *event) { (void)event; music_action("previous", 0); }
static void music_next(lv_event_t *event) { (void)event; music_action("next", 0); }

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
} music_seek_job_t;

static void *music_seek_worker(void *argument) {
    music_seek_job_t *job = argument;
    char response[XR_MUSIC_TEXT_CAP] = {0};
    int result = xr_music_client_request("seek", job->target, response,
                                         sizeof(response));
    xr_music_status_t status = {0};
    bool has_status = xr_music_client_status(&status) == 0;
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
    music_seek_set_busy_controls(true, false);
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
        apply_music_status_to_ui(&status);
        set_music_library_connection(true);
        music_seek_set_busy_controls(false, false);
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
    lv_obj_t *object = lv_btn_create(parent);
    lv_obj_set_pos(object, position_x, position_y);
    lv_obj_set_size(object, width, 94);
    lv_obj_set_style_radius(object, 25, 0);
    lv_obj_set_style_bg_color(object, lv_color_hex(0x1b2b3d), 0);
    lv_obj_set_style_border_width(object, 1, 0);
    lv_obj_set_style_border_color(object, lv_color_hex(0x30455a), 0);
    lv_obj_set_style_border_color(object, lv_color_hex(0x8fe3c3), LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(object, lv_color_hex(0x2f5a5f), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(object, 0, 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(object, lv_color_hex(0x141f2c), LV_STATE_DISABLED);
    lv_obj_set_style_border_color(object, lv_color_hex(0x273548), LV_STATE_DISABLED);
    lv_obj_t *caption = label(object, text, 0, 0, width - 20, caption_font, 0xd9e9e7);
    lv_obj_set_style_text_color(caption, lv_color_hex(0xffffff), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(caption, lv_color_hex(0x71868b), LV_STATE_DISABLED);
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
}

static void tts_volume_changed(lv_event_t *event) {
    (void)event;
    if (!tts_volume_slider) return;
    unsigned int value = (unsigned int)lv_slider_get_value(tts_volume_slider);
    if (connected && !demo && xr_ui_client_command(XR_UI_TTS_GAIN, value) != 0)
        lv_label_set_text(connection_label, "语音音量请求未发送，请稍后重试");
}

static bool pairing_qr_update(const char *payload) {
    if (!payload || !*payload || strlen(payload) >= sizeof(displayed_pairing_payload))
        return false;
    uint8_t temporary[qrcodegen_BUFFER_LEN_MAX];
    uint8_t qr[qrcodegen_BUFFER_LEN_MAX];
    if (!qrcodegen_encodeText(payload, temporary, qr, qrcodegen_Ecc_MEDIUM,
                              qrcodegen_VERSION_MIN, 10, qrcodegen_Mask_AUTO, true))
        return false;
    const int modules = qrcodegen_getSize(qr);
    const int quiet = 4;
    const int total = modules + quiet * 2;
    if (modules <= 0 || total > PAIRING_QR_SIZE)
        return false;
    const int scale = PAIRING_QR_SIZE / total;
    const int drawn = total * scale;
    const int offset = (PAIRING_QR_SIZE - drawn) / 2;
    const lv_color_t white = lv_color_hex(0xffffff);
    const lv_color_t black = lv_color_hex(0x10151d);
    for (int y = 0; y < PAIRING_QR_SIZE; y++)
        for (int x = 0; x < PAIRING_QR_SIZE; x++)
            pairing_qr_pixels[y * PAIRING_QR_SIZE + x] = white;
    for (int y = 0; y < modules; y++) {
        for (int x = 0; x < modules; x++) {
            if (!qrcodegen_getModule(qr, x, y)) continue;
            const int left = offset + (x + quiet) * scale;
            const int top = offset + (y + quiet) * scale;
            for (int py = 0; py < scale; py++)
                for (int px = 0; px < scale; px++)
                    pairing_qr_pixels[(top + py) * PAIRING_QR_SIZE + left + px] = black;
        }
    }
    lv_obj_invalidate(pairing_qr_canvas);
    memcpy(displayed_pairing_payload, payload, strlen(payload) + 1);
    return true;
}

static void pairing_refresh(lv_event_t *event) {
    (void)event;
    if (!pairing_rotate_path[0]) {
        lv_label_set_text(pairing_code_label, "音乐服务未配置配对功能");
        return;
    }
    int fd = open(pairing_rotate_path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0 && errno != EEXIST) {
        lv_label_set_text(pairing_code_label, "刷新失败，请检查音乐服务状态");
        return;
    }
    if (fd >= 0) {
        const ssize_t written = write(fd, "rotate\n", 7);
        close(fd);
        if (written != 7) {
            unlink(pairing_rotate_path);
            lv_label_set_text(pairing_code_label, "刷新请求写入失败");
            return;
        }
    }
    displayed_pairing_payload[0] = '\0';
    lv_label_set_text(pairing_code_label, "正在生成新的配对码…");
}

static void refresh_pairing_info(uint64_t now_ms) {
    if (!pairing_code_label || now_ms - last_pairing_refresh_ms < 1000) return;
    last_pairing_refresh_ms = now_ms;
    FILE *file = pairing_info_path[0] ? fopen(pairing_info_path, "r") : NULL;
    if (!file) {
        lv_obj_add_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN);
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
        lv_obj_add_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(pairing_code_label, "配对信息文件格式无效");
        return;
    }
    url[strcspn(url, "\r\n")] = '\0';
    code[strcspn(code, "\r\n")] = '\0';
    const double created = strtod(created_text, NULL);
    const double now = (double)time(NULL);
    if (strlen(code) != 8 || strspn(code, "0123456789") != 8 || created <= 0 ||
        now < created || now - created >= 900 || !url[0]) {
        displayed_pairing_payload[0] = '\0';
        lv_obj_add_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(pairing_code_label, "当前没有有效配对码");
        lv_label_set_text(pairing_url_label, "点“生成扫码配对码”，再用手机相机扫码");
        return;
    }
    char payload[sizeof(displayed_pairing_payload)];
    snprintf(payload, sizeof(payload), "%s/?pair=%s", url, code);
    if (strcmp(payload, displayed_pairing_payload) && !pairing_qr_update(payload)) {
        lv_label_set_text(pairing_code_label, "二维码生成失败，请检查设备访问地址");
        return;
    }
    lv_obj_clear_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN);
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
    lv_txt_get_size(&size, text, title_font.font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int width = 48 + size.x + 24;
    lv_obj_set_width(state_chip, width);
    lv_obj_set_x(state_chip, (XR_UI_WIDTH - width) / 2);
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

/* 眨眼: 5 秒一轮, 闭眼 170ms, 用 smoothstep 睁开; 说话时轻微律动 */
static int eye_height_at(uint64_t now_ms, int speaking) {
    const int closed = 12, open = 86;
    uint32_t phase = (uint32_t)(now_ms % 5000);
    if (phase < 170)
        return closed;
    if (phase < 310) {
        float t = (float)(phase - 170) / 140.0f;
        t = t * t * (3.0f - 2.0f * t);
        return closed + (int)((open - closed) * t);
    }
    if (speaking) {
        float wave = (float)((now_ms % 700) / 700.0f);
        int offset = (int)(6.0f * (wave < 0.5f ? wave : 1.0f - wave));
        return open - offset;
    }
    return open;
}

static void build_conversation(lv_obj_t *screen) {
    conversation_page = panel(screen, 0, 185, 1080, 1450, 0x101925, 0);
    greeting_label = label(conversation_page, "很高兴见到你", 74, 16, 900,
                           large_font.font, 0xf2f0e8);
    label(conversation_page, "一句「小瑞小瑞」，开始我们的对话", 76, 101, 920,
          body_font.font, 0x8ca5aa);
    halo = panel(conversation_page, 239, 238, 602, 602, 0x152431, LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(halo, 2, 0);
    lv_obj_set_style_border_color(halo, lv_color_hex(0x3a5365), 0);
    lv_obj_set_style_bg_opa(halo, LV_OPA_70, 0);
    lv_obj_set_style_shadow_width(halo, 42, 0);
    lv_obj_set_style_shadow_color(halo, lv_color_hex(0x274b60), 0);
    lv_obj_set_style_shadow_opa(halo, LV_OPA_30, 0);
    voice_face = panel(halo, 61, 61, 476, 476, 0x263047, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_grad_color(voice_face, lv_color_hex(0x182a3b), 0);
    lv_obj_set_style_bg_grad_dir(voice_face, LV_GRAD_DIR_VER, 0);
    for (int index = 0; index < 2; index++)
        eyes[index] = panel(voice_face, 130 + index * 155, 178, 44, 90, 0x8fe3c3, 22);
    voice_mouth = panel(voice_face, 209, 310, 58, 10, 0x8fe3c3, 6);
    state_chip = panel(conversation_page, 0, 852, 240, 52, 0x172536, 26);
    state_dot = panel(state_chip, 18, 17, 18, 18, 0x8ca5aa, LV_RADIUS_CIRCLE);
    state_label = label(state_chip, "等待语音服务连接", 48, 8, 180,
                        title_font.font, 0xc8e8dc);
    /* ★ 初始状态必须也走自适应布局(2026-11-20 用户反馈: "等待语音服务
     *   连接"跑到胶囊外面, 不在中间)。上面给的 180px 是硬编码, 而这行
     *   字在 title_font(34px) 下要 ~240px, LV_LABEL_LONG_WRAP 会换行,
     *   两行 68px 超出胶囊的 52px 高 -> 文字溢出到胶囊外。
     *   layout_state_chip 按文字实际宽度算胶囊宽并居中, 与后续状态一致。 */
    layout_state_chip("等待语音服务连接", state_palette[0]);
    label(conversation_page, "本机拾音", 330, 914, 170, tag_font, 0x8295a8);
    lv_obj_t *voice_meter_track = panel(conversation_page, 490, 922, 260, 8,
                                         0x28394a, LV_RADIUS_CIRCLE);
    voice_meter_fill = panel(voice_meter_track, 0, 0, 0, 8,
                              0x8fe3c3, LV_RADIUS_CIRCLE);
    question_card = panel(conversation_page, 64, 980, 952, 170, 0x1a2636, 28);
    label(question_card, "你说", 30, 22, 800, tag_font, 0x6a9499);
    question_label = label(question_card, "", 30, 77, 884,
                           title_font.font, 0xdce5e4);
    answer_card = panel(conversation_page, 64, 1172, 952, 255, 0x1d2a3a, 28);
    label(answer_card, "小瑞", 30, 22, 800, tag_font, 0x82c6b0);
    answer_label = label(answer_card, "",
                          30, 60, 884, title_font.font, 0xe6eeea);
    lv_obj_add_flag(question_card, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(answer_card, LV_OBJ_FLAG_HIDDEN);
    voice_suggestions = panel(conversation_page, 64, 980, 952, 440,
                              0x182536, 28);
    lv_obj_set_style_border_width(voice_suggestions, 1, 0);
    lv_obj_set_style_border_color(voice_suggestions, lv_color_hex(0x2a3b4c), 0);
    label(voice_suggestions, "试试这样说", 30, 24, 860,
          title_font.font, 0xdce5e4);
    static const char *examples[] = {"现在几点了", "播放音乐", "声音小一点"};
    for (int index = 0; index < 3; ++index) {
        lv_obj_t *suggestion = panel(voice_suggestions, 28 + index * 300, 100,
                                     280, 250, 0x202e40, 22);
        lv_obj_t *example = label(suggestion, examples[index], 16, 100, 248,
                                  body_font.font, 0x8fe3c3);
        lv_obj_set_style_text_align(example, LV_TEXT_ALIGN_CENTER, 0);
    }
    /* 长回答要能往下翻: 卡片竖向可滚, 文字自然高度 */
    lv_obj_add_flag(answer_card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(answer_card, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(answer_card, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_opa(answer_card, LV_OPA_60, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(answer_card, lv_color_hex(0x8fe3c3), LV_PART_SCROLLBAR);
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
    lv_obj_set_pos(answer_label, 30, 82);
    lv_obj_set_width(answer_label, 884);
}

static void build_settings(lv_obj_t *screen) {
    settings_page = panel(screen, 0, 185, 1080, 1450, 0x131b28, 0);
    lv_obj_add_flag(settings_page, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(settings_page, LV_DIR_VER);
    label(settings_page, "把小瑞调到刚刚好", 74, 16, 950, large_font.font, 0xf2f0e8);
    label(settings_page, "触摸控制与语音主链路相互独立",
          76, 105, 920, body_font.font, 0x8ca5aa);
    lv_obj_t *card = panel(settings_page, 64, 240, 952, 560, 0x1b2939, 28);
    label(card, "本机总音量（音乐 + 语音）", 40, 28, 850, title_font.font, 0xdce5e4);
    volume_label = label(card, "等待连接", 40, 110, 800, body_font.font, 0x82c6b0);
    volume_slider = lv_slider_create(card);
    lv_obj_set_pos(volume_slider, 55, 200);
    lv_obj_set_size(volume_slider, 835, 22);
    lv_slider_set_range(volume_slider, 10, 100);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(0x274346), LV_PART_MAIN);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(0x8fe3c3), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_color(volume_slider, lv_color_hex(0x8fe3c3), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_dir(volume_slider, LV_GRAD_DIR_HOR, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(0xc9f7e7), LV_PART_KNOB);
    lv_obj_add_event_cb(volume_slider, volume_changed, LV_EVENT_RELEASED, NULL);
    lv_obj_add_state(volume_slider, LV_STATE_DISABLED);
    label(card, "10", 52, 240, 120, tag_font, 0x6a9499);
    label(card, "50", 450, 240, 120, tag_font, 0x6a9499);
    label(card, "100", 800, 240, 120, tag_font, 0x6a9499);
    label(card, "小瑞语音 / TTS", 40, 292, 700, title_font.font, 0xdce5e4);
    label(card, "只影响“我在”、回答和提示音，不改变音乐音量。", 40, 350,
          850, body_font.font, 0x8ca5aa);
    tts_volume_label = label(card, "读取语音音量…", 40, 395, 800,
                             body_font.font, 0x82c6b0);
    tts_volume_slider = lv_slider_create(card);
    lv_obj_set_pos(tts_volume_slider, 55, 465);
    lv_obj_set_size(tts_volume_slider, 835, 22);
    lv_slider_set_range(tts_volume_slider, 10, 100);
    lv_obj_set_style_bg_color(tts_volume_slider, lv_color_hex(0x274346), LV_PART_MAIN);
    lv_obj_set_style_bg_color(tts_volume_slider, lv_color_hex(0xf0d38a), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_color(tts_volume_slider, lv_color_hex(0xf0d38a), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_dir(tts_volume_slider, LV_GRAD_DIR_HOR, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(tts_volume_slider, lv_color_hex(0xffedbd), LV_PART_KNOB);
    lv_obj_add_event_cb(tts_volume_slider, tts_volume_changed, LV_EVENT_RELEASED, NULL);
    lv_obj_add_state(tts_volume_slider, LV_STATE_DISABLED);
    label(card, "10", 52, 500, 120, tag_font, 0x6a9499);
    label(card, "55", 450, 500, 120, tag_font, 0x6a9499);
    label(card, "100", 800, 500, 120, tag_font, 0x6a9499);
    lv_obj_t *pairing = panel(settings_page, 64, 830, 952, 470, 0x202c3c, 28);
    label(pairing, "手机扫码连接音乐", 40, 24, 800, title_font.font, 0xdce5e4);
    pairing_qr_canvas = lv_canvas_create(pairing);
    lv_canvas_set_buffer(pairing_qr_canvas, pairing_qr_pixels, PAIRING_QR_SIZE,
                         PAIRING_QR_SIZE, LV_IMG_CF_TRUE_COLOR);
    lv_obj_set_pos(pairing_qr_canvas, 40, 92);
    lv_obj_add_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN);
    pairing_code_label = label(pairing, "正在读取音乐服务配对状态…", 340, 102,
                               560, body_font.font, 0x82c6b0);
    pairing_url_label = label(pairing, "", 340, 166, 560, tag_font, 0x8ca5aa);
    label(pairing, "手机连接同一局域网后扫码；确认绑定即可控制音乐。",
          340, 220, 560, tag_font, 0x8ca5aa);
    pairing_refresh_button = button(pairing, "生成扫码配对码", 340, 300, 540,
                                     pairing_refresh, NULL);
    (void)pairing_refresh_button;

    lv_obj_t *details = panel(settings_page, 64, 1330, 952, 470, 0x1b2939, 28);
    label(details, "设备与连接", 40, 38, 800, title_font.font, 0xdce5e4);
    label(details, "语音服务", 40, 120, 280, body_font.font, 0x8ca5aa);
    service_label = label(details, "未连接", 320, 120, 560, body_font.font, 0x82c6b0);
    label(details, "语音状态", 40, 185, 280, body_font.font, 0x8ca5aa);
    detail_volume = label(details, "--", 320, 185, 560, body_font.font, 0x82c6b0);
    diagnostics_toggle = button(details, "显示运行信息", 40, 252, 360,
                                toggle_diagnostics, NULL);
    lv_obj_set_height(diagnostics_toggle, 72);
    memory_caption = label(details, "界面内存", 40, 334, 280, body_font.font, 0x8ca5aa);
    memory_label = label(details, "--", 320, 334, 560, body_font.font, 0x82c6b0);
    /* 将技术指标收在可选详情中，普通使用时设置页只显示服务状态。 */
    uptime_caption = label(details, "运行时长", 40, 386, 280, body_font.font, 0x8ca5aa);
    uptime_label = label(details, "--", 320, 386, 560, body_font.font, 0x82c6b0);
    platform_label = label(details, "RK3562 · LVGL / Wayland",
                           40, 432, 880, tag_font, 0x7f9ea0);
    lv_obj_add_flag(memory_caption, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(memory_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(uptime_caption, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(uptime_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(platform_label, LV_OBJ_FLAG_HIDDEN);
    label(settings_page, "连接中断时控制会自动禁用，"
          "不影响语音程序继续运行。",
          76, 1830, 900, body_font.font, 0x8ca5aa);
    lv_obj_t *exit = button(settings_page, "退出小瑞", 64, 1890, 952, exit_ui, NULL);
    exit_caption = lv_obj_get_child(exit, 0);
    label(settings_page, "退出后回到系统界面，语音服务与 NPU 一并释放。",
          76, 2000, 900, body_font.font, 0x8ca5aa);
    lv_obj_add_flag(settings_page, LV_OBJ_FLAG_HIDDEN);
}

static void build_music_page(lv_obj_t *screen) {
    music_page = panel(screen, 0, 185, 1080, 1450, 0x101625, 0);
    lv_obj_add_flag(music_page, LV_OBJ_FLAG_HIDDEN);
    label(music_page, "正在播放", 64, 30, 650, large_font.font, 0xf2f0e8);
    music_library_return_button = button(music_page, "返回曲库", 820, 18,
                                         196, open_music_library, NULL);
    music_status_label = label(music_page, "正在连接本机音乐服务…", 68, 108,
                               700, body_font.font, 0x8fe3c3);
    music_tempo_pill = panel(music_page, 814, 112, 194, 48,
                             0x24343f, LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(music_tempo_pill, 1, 0);
    lv_obj_set_style_border_color(music_tempo_pill, lv_color_hex(0x51616a), 0);
    music_tempo_label = label(music_tempo_pill, "-- BPM", 0, 6, 194,
                              tag_font, 0xc0d5d0);
    lv_obj_set_style_text_align(music_tempo_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(music_tempo_pill, LV_OBJ_FLAG_HIDDEN);

    /* A thin bezel plus 64 interpolated radial bars forms a continuous ring.
     * The ring is driven only by the vendor beat plugin's shared-memory data. */
    lv_obj_t *ring_back = panel(music_page, 160, 180, 760, 760,
                                0x1a2133, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(ring_back, LV_OPA_20, 0);
    lv_obj_set_style_border_width(ring_back, 1, 0);
    lv_obj_set_style_border_color(ring_back, lv_color_hex(0x41445c), 0);
    music_visualizer_glow = panel(music_page, 350, 370, 380, 380,
                                  0x2b293b, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(music_visualizer_glow, LV_OPA_20, 0);
    lv_obj_set_style_border_width(music_visualizer_glow, 2, 0);
    lv_obj_set_style_border_color(music_visualizer_glow, lv_color_hex(0x51465a), 0);
    for (int index = 0; index < XR_MUSIC_VIS_BARS; ++index) {
        float angle = (float)index * 6.28318530718f / XR_MUSIC_VIS_BARS -
                      1.57079632679f;
        music_visualizer_unit_x[index] = cosf(angle);
        music_visualizer_unit_y[index] = sinf(angle);
        music_visualizer_bars[index] = lv_line_create(music_page);
        lv_obj_remove_style_all(music_visualizer_bars[index]);
        lv_obj_set_pos(music_visualizer_bars[index], 0, 0);
        lv_obj_set_size(music_visualizer_bars[index], 1080, 1450);
        lv_obj_clear_flag(music_visualizer_bars[index], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_line_width(music_visualizer_bars[index], 5, 0);
        lv_obj_set_style_line_rounded(music_visualizer_bars[index], true, 0);
        lv_obj_set_style_line_opa(music_visualizer_bars[index], LV_OPA_0, 0);
        lv_obj_set_style_line_color(music_visualizer_bars[index],
                                    lv_color_hex(visualizer_color(index)), 0);
    }
    update_music_visualizer(NULL, 0, false);
    music_player_art = lv_canvas_create(music_page);
    lv_obj_set_pos(music_player_art, 290, 310);
    lv_obj_set_size(music_player_art, 500, 500);
    /* The larger transparent disc sits close to, but does not cover, the live ring. */
    draw_music_art(music_player_art, music_art_large, 500);

    /* A beat-synced halo and a fine waveform sit around the record label.
     * Both use vendor analysis data; no audio samples are copied to the UI. */
    for (int index = 0; index < XR_MUSIC_WAVE_LINES; ++index) {
        float angle = (float)index * 6.28318530718f / XR_MUSIC_WAVE_LINES -
                      1.57079632679f;
        music_inner_wave_unit_x[index] = cosf(angle);
        music_inner_wave_unit_y[index] = sinf(angle);
        music_inner_wave_lines[index] = lv_line_create(music_page);
        lv_obj_remove_style_all(music_inner_wave_lines[index]);
        lv_obj_set_pos(music_inner_wave_lines[index], 0, 0);
        lv_obj_set_size(music_inner_wave_lines[index], 1080, 1450);
        lv_obj_clear_flag(music_inner_wave_lines[index], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_line_width(music_inner_wave_lines[index], 1, 0);
        lv_obj_set_style_line_rounded(music_inner_wave_lines[index], true, 0);
        lv_obj_set_style_line_color(music_inner_wave_lines[index],
            lv_color_hex(visualizer_color(index * XR_MUSIC_VIS_BARS /
                                          XR_MUSIC_WAVE_LINES)), 0);
        lv_obj_set_style_line_opa(music_inner_wave_lines[index], LV_OPA_0, 0);
    }
    music_center_pulse = lv_obj_create(music_page);
    lv_obj_remove_style_all(music_center_pulse);
    lv_obj_set_pos(music_center_pulse, 442, 462);
    lv_obj_set_size(music_center_pulse, 196, 196);
    lv_obj_set_style_radius(music_center_pulse, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(music_center_pulse, LV_OPA_0, 0);
    lv_obj_set_style_border_width(music_center_pulse, 3, 0);
    lv_obj_set_style_border_color(music_center_pulse,
                                  lv_color_hex(0x68cfc4), 0);
    lv_obj_set_style_border_opa(music_center_pulse, LV_OPA_0, 0);
    lv_obj_set_style_transform_zoom(music_center_pulse, 256, 0);
    lv_obj_clear_flag(music_center_pulse, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(music_center_pulse, LV_OBJ_FLAG_HIDDEN);

    /* A moving spectral orbit sits between the record label and its radial
     * waveform. It is drawn last so the bright segment stays visible above
     * the fine waveform rather than disappearing beneath it. */
    music_center_arc = lv_arc_create(music_page);
    lv_obj_remove_style_all(music_center_arc);
    lv_obj_set_pos(music_center_arc, 426, 446);
    lv_obj_set_size(music_center_arc, 228, 228);
    lv_arc_set_bg_angles(music_center_arc, 0, 360);
    lv_arc_set_angles(music_center_arc, 0, 82);
    lv_obj_set_style_arc_width(music_center_arc, 2, LV_PART_MAIN);
    lv_obj_set_style_arc_color(music_center_arc, lv_color_hex(0x607580), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(music_center_arc, LV_OPA_20, LV_PART_MAIN);
    lv_obj_set_style_arc_width(music_center_arc, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(music_center_arc, lv_color_hex(0x68cfc4), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(music_center_arc, LV_OPA_0, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(music_center_arc, LV_OPA_0, LV_PART_KNOB);
    lv_obj_clear_flag(music_center_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(music_center_arc, LV_OBJ_FLAG_HIDDEN);

    music_title_label = label(music_page, "还没有选择歌曲", 68, 1015,
                              944, title_font.font, 0xf2f0e8);
    lv_obj_set_style_text_align(music_title_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(music_title_label, LV_LABEL_LONG_DOT);
    lv_obj_set_width(music_title_label, 944);
    music_subtitle_label = label(music_page, "从本地曲库选一首开始播放", 68, 1066, 944,
                                 tag_font, 0x9db4bd);
    lv_obj_set_style_text_align(music_subtitle_label, LV_TEXT_ALIGN_CENTER, 0);
    music_elapsed_label = label(music_page, "0:00", 80, 1102, 180,
                                tag_font, 0xb7c5cb);
    music_duration_label = label(music_page, "--:--", 820, 1102, 180,
                                 tag_font, 0x8999a4);
    lv_obj_set_style_text_align(music_duration_label, LV_TEXT_ALIGN_RIGHT, 0);
    music_progress_bar = lv_slider_create(music_page);
    lv_obj_set_pos(music_progress_bar, 82, 1138);
    lv_obj_set_size(music_progress_bar, 916, 24);
    lv_slider_set_range(music_progress_bar, 0, 1000);
    lv_slider_set_value(music_progress_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(music_progress_bar, lv_color_hex(0x303b4c), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(music_progress_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(music_progress_bar, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(music_progress_bar, lv_color_hex(0xe5ae73), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(music_progress_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(music_progress_bar, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(music_progress_bar, lv_color_hex(0xffe4b6), LV_PART_KNOB);
    lv_obj_set_style_radius(music_progress_bar, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_bg_color(music_progress_bar, lv_color_hex(0x252f3e), LV_PART_MAIN | LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(music_progress_bar, lv_color_hex(0x52606d), LV_PART_INDICATOR | LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(music_progress_bar, lv_color_hex(0x77868e), LV_PART_KNOB | LV_STATE_DISABLED);
    lv_obj_add_event_cb(music_progress_bar, music_seek_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(music_progress_bar, music_seek_event, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(music_progress_bar, music_seek_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_state(music_progress_bar, LV_STATE_DISABLED);
    music_previous_button = button(music_page, "上一首", 76, 1190, 250,
                                   music_previous, NULL);
    lv_obj_set_style_bg_opa(music_previous_button, LV_OPA_0, 0);
    lv_obj_set_style_border_width(music_previous_button, 0, 0);
    music_toggle_button = button(music_page, "暂无曲目", 374, 1178, 332,
                                 music_toggle, NULL);
    lv_obj_set_height(music_toggle_button, 112);
    lv_obj_set_style_radius(music_toggle_button, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(music_toggle_button, lv_color_hex(0x23a99b), 0);
    lv_obj_set_style_bg_grad_color(music_toggle_button, lv_color_hex(0x176d69), 0);
    lv_obj_set_style_bg_grad_dir(music_toggle_button, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(music_toggle_button, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(music_toggle_button, lv_color_hex(0x65dfc7), 0);
    lv_obj_set_style_border_width(music_toggle_button, 2, 0);
    lv_obj_set_style_shadow_width(music_toggle_button, 26, 0);
    lv_obj_set_style_shadow_color(music_toggle_button, lv_color_hex(0x168f87), 0);
    lv_obj_set_style_shadow_opa(music_toggle_button, LV_OPA_50, 0);
    music_play_caption = lv_obj_get_child(music_toggle_button, 0);
    lv_obj_set_style_text_font(music_play_caption, title_font.font, 0);
    music_next_button = button(music_page, "下一首", 754, 1190, 250,
                               music_next, NULL);
    lv_obj_set_style_bg_opa(music_next_button, LV_OPA_0, 0);
    lv_obj_set_style_border_width(music_next_button, 0, 0);
    music_volume_label = label(music_page, "音乐音量  35%", 76, 1324,
                               900, tag_font, 0xa5bdb9);
    music_volume_slider = lv_slider_create(music_page);
    lv_obj_set_pos(music_volume_slider, 82, 1374);
    lv_obj_set_size(music_volume_slider, 916, 26);
    lv_slider_set_range(music_volume_slider, 0, 100);
    lv_slider_set_value(music_volume_slider, music_volume, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(music_volume_slider, lv_color_hex(0x344052), LV_PART_MAIN);
    lv_obj_set_style_bg_color(music_volume_slider, lv_color_hex(0x8fe3c3), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(music_volume_slider, lv_color_hex(0xd7fff0), LV_PART_KNOB);
    lv_obj_set_style_bg_color(music_volume_slider, lv_color_hex(0x252f3e), LV_PART_MAIN | LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(music_volume_slider, lv_color_hex(0x465365), LV_PART_INDICATOR | LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(music_volume_slider, lv_color_hex(0x71868b), LV_PART_KNOB | LV_STATE_DISABLED);
    lv_obj_add_event_cb(music_volume_slider, music_volume_changed, LV_EVENT_RELEASED, NULL);
    set_music_controls(false, false);
    label(music_page, "0", 80, 1418, 80, tag_font, 0x66868a);
    label(music_page, "100", 908, 1418, 88, tag_font, 0x66868a);
}

static void build_music_library_page(lv_obj_t *screen) {
    music_library_page = panel(screen, 0, 185, 1080, 1450, 0x111b29, 0);
    lv_obj_add_flag(music_library_page, LV_OBJ_FLAG_HIDDEN);
    label(music_library_page, "小瑞音乐", 54, 32, 620, large_font.font, 0xf2f0e8);
    music_library_status_dot = panel(music_library_page, 754, 53, 18, 18,
                                     0xe2a66f, LV_RADIUS_CIRCLE);
    music_library_status_label = label(music_library_page, "本地曲库 · 未连接",
                                       782, 35, 250, body_font.font, 0x9db4bd);

    lv_obj_t *now = panel(music_library_page, 28, 112, 1024, 300, 0x202c3c, 30);
    lv_obj_set_style_border_width(now, 1, 0);
    lv_obj_set_style_border_color(now, lv_color_hex(0x30445a), 0);
    music_home_art = lv_canvas_create(now);
    lv_obj_set_pos(music_home_art, 28, 28);
    lv_obj_set_style_radius(music_home_art, 24, 0);
    lv_obj_set_style_clip_corner(music_home_art, true, 0);
    draw_music_art(music_home_art, music_art_small, 220);
    music_home_state_label = label(now, "准备就绪", 280, 28, 500,
                                   body_font.font, 0x8fe3c3);
    music_now_label = label(now, "正在读取播放状态…", 280, 76, 690,
                            title_font.font, 0xf2f0e8);
    lv_label_set_long_mode(music_now_label, LV_LABEL_LONG_DOT);
    lv_obj_set_width(music_now_label, 690);
    label(now, "Snapcast · 多房间同步播放", 282, 136, 700,
          body_font.font, 0x9db4bd);
    button(now, "打开播放页", 280, 184, 300, show_music_player, NULL);

    label(music_library_page, "本地曲库", 54, 450, 600, large_font.font, 0xf2f0e8);
    music_library_hint = label(music_library_page, "设备中的音乐 · 点击即可播放", 58, 518, 880,
                               body_font.font, 0x91a7b0);
    music_library_list = lv_obj_create(music_library_page);
    lv_obj_remove_style_all(music_library_list);
    lv_obj_set_pos(music_library_list, 54, 586);
    lv_obj_set_size(music_library_list, 972, 820);
    lv_obj_set_style_bg_opa(music_library_list, LV_OPA_TRANSP, 0);
    lv_obj_set_scrollbar_mode(music_library_list, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_scroll_dir(music_library_list, LV_DIR_VER);
    lv_obj_clear_flag(music_library_list, LV_OBJ_FLAG_SCROLL_ELASTIC);
    music_empty_card = panel(music_library_page, 54, 586, 972, 500,
                             0x1a2737, 30);
    lv_obj_set_style_border_width(music_empty_card, 1, 0);
    lv_obj_set_style_border_color(music_empty_card, lv_color_hex(0x2a3c50), 0);
    music_empty_title = label(music_empty_card, "正在读取本地曲库…", 42, 66,
                              880, title_font.font, 0xe4ecea);
    music_empty_detail = label(music_empty_card,
          "添加歌曲后会显示在这里。也可以从手机或电脑的音乐管理页上传，\n"
          "完成后点下方刷新。",
          42, 136, 880, body_font.font, 0x91a7b0);
    button(music_empty_card, "刷新曲库", 42, 264, 340, open_music_library, NULL);
    lv_obj_clear_flag(music_empty_card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_move_foreground(music_empty_card);
    button(music_library_page, "正在播放", 748, 1378, 250, show_music_player, NULL);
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
    if (beat_state == XR_BEAT_FRAME_READY) {
        update_music_visualizer(last_beat_frame.bands,
                                last_beat_frame.energy, true);
        update_music_center(&last_beat_frame, true, now_ms);
    } else {
        update_music_visualizer(NULL, 0, false);
        update_music_center(NULL, false, now_ms);
    }
    if (!music_seek_is_pending() && now_ms - last_music_poll_ms >= 1800) {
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
                        lv_color_hex(current ? 0x2b3548 : 0x1a2737), 0);
                    lv_obj_set_style_border_color(music_track_rows[index],
                        lv_color_hex(current ? 0x9b8058 : 0x344357), 0);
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
            lv_label_set_text(music_play_caption, "播放");
        }
    }
}

static void build_degraded_ui(lv_obj_t *screen) {
    label(screen, "X I A O R U I", 74, 57, 500, &lv_font_montserrat_28, 0x8fe3c3);
    label(screen, "CHINESE FONT MISSING", 74, 420, 900, &lv_font_montserrat_28, 0xf2f0e8);
    label(screen, "The panel runs in degraded mode.", 74, 500, 900, &lv_font_montserrat_20, 0x8ca5aa);
    label(screen, "Expected:", 74, 600, 300, &lv_font_montserrat_20, 0x7b989e);
    label(screen, font_path_used ? font_path_used : "(unset)", 74, 640, 930, &lv_font_montserrat_20, 0x7b989e);
    label(screen, "Voice assistant keeps working.", 74, 740, 900, &lv_font_montserrat_20, 0x8ca5aa);
    lv_obj_t *exit = button(screen, "EXIT", 64, 1750, 285, exit_ui, NULL);
    exit_caption = lv_obj_get_child(exit, 0);
}

static void build_ui(void) {
    lv_obj_t *screen = lv_scr_act();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x0b111a), 0);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    if (!fonts_ready) {
        build_degraded_ui(screen);
        return;
    }
    label(screen, "X I A O R U I", 74, 57, 500, &lv_font_montserrat_28, 0x8fe3c3);
    clock_label = label(screen, "--:--", 814, 49, 200, &lv_font_montserrat_32, 0xf2f0e8);
    date_label = label(screen, "", 740, 95, 274, tag_font, 0x6a9499);
    lv_obj_set_style_text_align(date_label, LV_TEXT_ALIGN_RIGHT, 0);
    label(screen, "小瑞 · 你的端侧语音伙伴", 74, 109, 900, body_font.font, 0x7f9ea0);
    build_conversation(screen);
    build_settings(screen);
    build_music_page(screen);
    build_music_library_page(screen);
    connection_label = label(screen, "语音服务尚未连接", 76, 1650, 930,
                             body_font.font, 0x8ca5aa);
    lv_obj_t *navigation_bar = panel(screen, 24, 1700, 1032, 158, 0x111c2b, 34);
    lv_obj_set_style_border_width(navigation_bar, 1, 0);
    lv_obj_set_style_border_color(navigation_bar, lv_color_hex(0x27384a), 0);
    static const char *icons[] = {"◉", "♫", "•••"};
    static const char *titles[] = {"语音", "音乐", "设置"};
    for (int index = 0; index < 3; ++index) {
        lv_obj_t *item = lv_btn_create(navigation_bar);
        navigation_items[index] = item;
        lv_obj_set_pos(item, 12 + index * 336, 10);
        lv_obj_set_size(item, 320, 138);
        lv_obj_set_style_radius(item, 26, 0);
        lv_obj_set_style_bg_color(item, lv_color_hex(0x111c2b), 0);
        lv_obj_set_style_border_width(item, 1, 0);
        lv_obj_set_style_border_color(item, lv_color_hex(0x27384a), 0);
        lv_obj_set_style_shadow_width(item, 0, 0);
        lv_obj_t *mark = label(item, icons[index], 0, 16, 300, title_font.font,
                               0x82979a);
        navigation_marks[index] = mark;
        lv_obj_set_style_text_align(mark, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_t *caption = label(item, titles[index], 0, 78, 300, body_font.font,
                                  0xd9e9e7);
        lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_add_event_cb(item, index == 1 ? open_music_library : navigation,
                            LV_EVENT_CLICKED, index == 2 ? (void *)1 : NULL);
    }
    set_active_navigation(0);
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
    refresh_header();
    refresh_pairing_info(now_ms);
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
    /* 麦克风电平: 眼睛和光圈跟着人说话亮起来 */
    int target_level = connected ? (int)status->level : 0;
    /* 整数除法在差值 <4 时得 0, 直接加会停在离目标 3 的地方(和前端同款坑),
       保证每次至少走 1, 静音时才能真的回到待机微光 */
    int level_delta = target_level - ui_level;
    if (level_delta)
    {
        int step = level_delta / 4;
        if (step == 0) step = level_delta > 0 ? 1 : -1;
        ui_level += step;
    }
    if (ui_level < 0) ui_level = 0;
    if (ui_level > 100) ui_level = 100;
    int glow = ui_level + IDLE_GLOW;
    if (glow > 100) glow = 100;
    uint32_t accent = connected || demo ? state_palette[state] : 0x506369;
    uint32_t eye_color = mix_color(0x203e3e, accent, 22 + glow * 58 / 100);
    uint32_t ring_color = mix_color(0x182c31, accent, 18 + glow * 52 / 100);
    uint32_t face_color = mix_color(0x142b31, accent, 10 + glow * 24 / 100);
    if (voice_meter_fill) {
        int meter_width = connected ? ui_level * 260 / 100 : 0;
        if (ui_level > 0 && meter_width < 4) meter_width = 4;
        if (lv_obj_get_width(voice_meter_fill) != meter_width)
            lv_obj_set_width(voice_meter_fill, meter_width);
        lv_obj_set_style_bg_color(voice_meter_fill,
                                  lv_color_hex(connected ? accent : 0x536273), 0);
    }
    if (eye_color != displayed_eye_color)
    {
        displayed_eye_color = eye_color;
        for (int index = 0; index < 2; index++)
            lv_obj_set_style_bg_color(eyes[index], lv_color_hex(eye_color), 0);
    }
    if (ring_color != displayed_ring_color)
    {
        displayed_ring_color = ring_color;
        if (halo) {
            lv_obj_set_style_border_color(halo, lv_color_hex(ring_color), 0);
            lv_obj_set_style_shadow_color(halo, lv_color_hex(mix_color(ring_color,
                                                    0x168f87, glow / 2)), 0);
            lv_obj_set_style_shadow_width(halo, 16 + glow / 2, 0);
            lv_obj_set_style_shadow_opa(halo, (lv_opa_t)(18 + glow / 2), 0);
        }
    }
    if (face_color != displayed_face_color)
    {
        displayed_face_color = face_color;
        if (voice_face) lv_obj_set_style_bg_color(voice_face, lv_color_hex(face_color), 0);
    }
    uint32_t mouth_color = connected || demo ? accent : 0x506369;
    if (mouth_color != displayed_mouth_color)
    {
        displayed_mouth_color = mouth_color;
        if (voice_mouth) lv_obj_set_style_bg_color(voice_mouth,
                                                   lv_color_hex(mouth_color), 0);
    }
    if (service_label)
    {
        const char *service = connected ? "已连接 · 本机 IPC" : "未连接";
        if (strcmp(lv_label_get_text(service_label), service))
            lv_label_set_text(service_label, service);
    }
    if (detail_volume)
    {
        const char *phase = connected ? state_text[state] : "--";
        if (strcmp(lv_label_get_text(detail_volume), phase))
            lv_label_set_text(detail_volume, phase);
    }
    if (uptime_label)
    {
        char value[32];
        snprintf(value, sizeof(value), "%u 分钟", (unsigned int)((now_ms - started_ms) / 60000));
        if (strcmp(lv_label_get_text(uptime_label), value))
            lv_label_set_text(uptime_label, value);
    }
    if (memory_label && now_ms - last_memory_ms > 5000)
    {
        last_memory_ms = now_ms;
        char value[32];
        snprintf(value, sizeof(value), "%d MB", read_rss_kb() / 1024);
        if (strcmp(lv_label_get_text(memory_label), value))
            lv_label_set_text(memory_label, value);
    }
    int eye_height = eye_height_at(now_ms, state == XR_UI_SPEAKING);
    for (int index = 0; index < 2; index++)
    {
        if (lv_obj_get_height(eyes[index]) != eye_height)
        {
            lv_obj_set_height(eyes[index], eye_height);
            lv_obj_set_y(eyes[index], 163 + (86 - eye_height) / 2);
        }
    }
    int mouth_height = state == XR_UI_SPEAKING
        ? 12 + (int)((now_ms / 160) % 2) * 9 : 10;
    if (voice_mouth && displayed_mouth_height != mouth_height) {
        displayed_mouth_height = mouth_height;
        lv_obj_set_height(voice_mouth, mouth_height);
        lv_obj_set_y(voice_mouth, 310 + (10 - mouth_height) / 2);
        lv_obj_set_style_radius(voice_mouth, mouth_height / 2, 0);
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
        else if (!strcmp(argv[index], "--snapshot") && index + 1 < argc)
            snapshot = argv[++index];
        else
        {
            fprintf(stderr, "usage: %s [--demo] [--settings] [--music] [--library] [--snapshot output.ppm]\n", argv[0]);
            return 2;
        }
    }
    font_path_used = font_path;
    started_ms = monotonic_ms();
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
    }
    if (fonts_ready && show_music)
        open_music_page(NULL);
    if (fonts_ready && show_library)
    {
        music_visible = true;
        set_active_navigation(1);
        lv_obj_add_flag(conversation_page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(music_page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(connection_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(music_library_page, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(music_library_hint, "设备中的音乐 · 点击即可播放");
        lv_label_set_text(music_now_label, "夜空中最亮的星");
    }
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
    fprintf(stderr, "[ui] ready: 1080x1920, Wayland touch, demo=%d\n", demo);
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
    xr_beat_client_close(&beat_client);
    xr_ui_client_close();
    xr_display_close();
    return result;
}
