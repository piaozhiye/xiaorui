#define main xr_ui_main
#include "main.c"
#undef main

#include <assert.h>

static void test_answer_scroll(void) {
    const char *font_path = getenv("XR_UI_TEST_FONT");
    assert(font_path);
    assert(lv_freetype_init(4, 4, 4 * 1024 * 1024));
    assert(load_font(&body_font, font_path, 28) == 0);
    assert(load_font(&title_font, font_path, 34) == 0);
    assert(load_font(&large_font, font_path, 58) == 0);
    fonts_ready = true;
    caption_font = title_font.font;
    tag_font = body_font.font;
    build_ui();
    assert(lv_obj_has_flag(answer_card, LV_OBJ_FLAG_SCROLLABLE));
    assert(lv_obj_has_flag(question_card, LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_has_flag(answer_card, LV_OBJ_FLAG_HIDDEN));
    assert(voice_suggestions &&
           !lv_obj_has_flag(voice_suggestions, LV_OBJ_FLAG_HIDDEN));
    lv_obj_clear_flag(answer_card, LV_OBJ_FLAG_HIDDEN);
    char text[4096] = {0};
    for (int index = 0; index < 40; index++)
        strcat(text, "这是一段可以向上翻阅的回答。\n");
    lv_label_set_text(answer_label, text);
    lv_obj_update_layout(answer_card);
    assert(lv_obj_get_scroll_bottom(answer_card) > 0);
    scroll_answer_to_bottom();
    assert(lv_obj_get_scroll_y(answer_card) > 0);
    assert(lv_obj_get_scroll_bottom(answer_card) <= 4);
    lv_obj_scroll_to_y(answer_card, 0, LV_ANIM_OFF);
    assert(!answer_follow);
    scroll_answer_to_bottom();
    assert(lv_obj_get_scroll_y(answer_card) == 0);
    lv_obj_scroll_to_y(answer_card, LV_COORD_MAX, LV_ANIM_OFF);
    assert(answer_follow);
}

static void test_settings_stays_inside_navigation_footer(void) {
    const char *font_path = getenv("XR_UI_TEST_FONT");
    assert(font_path);
    assert(lv_freetype_init(4, 4, 4 * 1024 * 1024));
    assert(load_font(&body_font, font_path, 28) == 0);
    assert(load_font(&title_font, font_path, 34) == 0);
    assert(load_font(&large_font, font_path, 58) == 0);
    fonts_ready = true;
    caption_font = title_font.font;
    tag_font = body_font.font;
    build_ui();
    lv_obj_clear_flag(settings_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(settings_page);
    /* The settings page is a 1450px viewport above fixed bottom navigation;
     * its longer contents scroll internally instead of expanding underneath. */
    assert(lv_obj_get_height(settings_page) == 1450);
    assert(lv_obj_has_flag(settings_page, LV_OBJ_FLAG_SCROLLABLE));
    assert(lv_obj_get_scroll_bottom(settings_page) > 0);
    lv_obj_scroll_to_y(settings_page, LV_COORD_MAX, LV_ANIM_OFF);
    assert(lv_obj_get_scroll_y(settings_page) > 0);
}

static void test_degraded_exit(void) {
    caption_font = &lv_font_montserrat_28;
    fonts_ready = false;
    build_ui();
    exit_ui(NULL);
    assert(!interrupted && exit_armed);
    assert(!strcmp(lv_label_get_text(exit_caption), "CONFIRM EXIT?"));
    exit_armed_at = (uint32_t)(monotonic_ms() - 3001);
    refresh(NULL);
    assert(!exit_armed);
    assert(!strcmp(lv_label_get_text(exit_caption), "EXIT"));
    exit_ui(NULL);
    assert(!interrupted);
    exit_ui(NULL);
    assert(interrupted);
}

static void test_native_music_page(void) {
    const char *font_path = getenv("XR_UI_TEST_FONT");
    assert(font_path);
    assert(lv_freetype_init(4, 4, 4 * 1024 * 1024));
    assert(load_font(&body_font, font_path, 28) == 0);
    assert(load_font(&title_font, font_path, 34) == 0);
    assert(load_font(&large_font, font_path, 58) == 0);
    fonts_ready = true;
    caption_font = title_font.font;
    tag_font = body_font.font;
    build_ui();
    assert(music_page && lv_obj_has_flag(music_page, LV_OBJ_FLAG_HIDDEN));
    open_music_page(NULL);
    assert(music_visible);
    assert(!lv_obj_has_flag(music_page, LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_has_flag(conversation_page, LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_has_flag(connection_label, LV_OBJ_FLAG_HIDDEN));
    assert(lv_canvas_get_img(music_player_art)->header.cf == LV_IMG_CF_TRUE_COLOR_ALPHA);
    assert(music_title_label && music_status_label && music_volume_slider);
    assert(music_subtitle_label && music_home_state_label);
    assert(music_previous_button && music_next_button && music_toggle_button);
    assert(music_elapsed_label && music_duration_label && music_progress_bar);
    assert(lv_obj_check_type(music_progress_bar, &lv_slider_class));
    assert(music_seek_target_seconds(125.5, 522) == 66);
    assert(music_seek_target_seconds(125.5, -20) == 0);
    assert(music_seek_target_seconds(125.5, 1000) == 125);
    assert(music_seek_target_seconds(125.5, 1200) == 125);
    assert(music_seek_target_seconds(180.0, 1000) == 179);
    lv_obj_update_layout(music_page);
    assert(lv_obj_get_width(music_player_art) == 500);
    assert(lv_canvas_get_img(music_player_art)->header.cf == LV_IMG_CF_TRUE_COLOR_ALPHA);
    assert(music_art_large[0].ch.alpha == 0);
    assert(music_art_large[(250 * 500) + 250].ch.alpha == 255);
    assert(music_art_large[(250 * 500) + 250].ch.red < 64);
    assert(lv_obj_has_state(music_previous_button, LV_STATE_DISABLED));
    assert(lv_obj_has_state(music_next_button, LV_STATE_DISABLED));
    assert(lv_obj_has_state(music_toggle_button, LV_STATE_DISABLED));
    assert(lv_obj_has_state(music_volume_slider, LV_STATE_DISABLED));
    set_music_controls(true, false);
    assert(lv_obj_has_state(music_previous_button, LV_STATE_DISABLED));
    assert(lv_obj_has_state(music_toggle_button, LV_STATE_DISABLED));
    assert(!lv_obj_has_state(music_volume_slider, LV_STATE_DISABLED));
    set_music_controls(true, true);
    assert(!lv_obj_has_state(music_previous_button, LV_STATE_DISABLED));
    assert(!lv_obj_has_state(music_toggle_button, LV_STATE_DISABLED));
    set_music_controls(false, false);
    assert(lv_obj_has_state(music_previous_button, LV_STATE_DISABLED));
    assert(lv_obj_has_state(music_toggle_button, LV_STATE_DISABLED));
    assert(lv_obj_has_state(music_volume_slider, LV_STATE_DISABLED));
    set_music_session_display("当前没有正在播放的音乐", true);
    lv_obj_update_layout(lv_scr_act());
    assert(!strcmp(lv_label_get_text(music_title_label), "还没有选择歌曲"));
    assert(!strcmp(lv_label_get_text(music_home_state_label), "准备就绪"));
    assert(lv_obj_has_state(music_toggle_button, LV_STATE_DISABLED));
    assert(!lv_obj_has_state(music_volume_slider, LV_STATE_DISABLED));
    xr_music_status_t now_playing = {
        .state = "playing", .title = "晨光", .artist = "小瑞", .album = "清晨",
        .position_seconds = 65.5, .duration_seconds = 125.5,
        .has_position = 1, .has_duration = 1,
        .queue_index = 1, .queue_size = 2,
    };
    set_music_timeline(&now_playing);
    assert(!strcmp(lv_label_get_text(music_elapsed_label), "1:05"));
    assert(!strcmp(lv_label_get_text(music_duration_label), "2:05"));
    assert(lv_slider_get_value(music_progress_bar) == 522);
    assert(!lv_obj_has_state(music_progress_bar, LV_STATE_DISABLED));
    assert(!strcmp(lv_label_get_text(music_subtitle_label), "小瑞  ·  清晨"));
    now_playing.has_position = 0;
    set_music_timeline(&now_playing);
    assert(!strcmp(lv_label_get_text(music_elapsed_label), "--:--"));
    now_playing.has_position = 1;
    set_music_session_display("夜空中最亮的星，正在播放", true);
    assert(!strcmp(lv_label_get_text(music_title_label), "夜空中最亮的星"));
    assert(!strcmp(lv_label_get_text(music_home_state_label), "正在播放"));
    assert(!strcmp(lv_label_get_text(music_subtitle_label),
                   "Snapcast · 多房间同步播放"));
    assert(!lv_obj_has_state(music_toggle_button, LV_STATE_DISABLED));
    set_music_session_display("夜空中最亮的星，已暂停", true);
    assert(!strcmp(lv_label_get_text(music_home_state_label), "已暂停"));
    assert(!strcmp(lv_label_get_text(music_status_label), "Snapcast · 已暂停"));
    set_music_session_display(NULL, false);
    assert(!strcmp(lv_label_get_text(music_title_label), "音乐服务暂不可用"));
    assert(!strcmp(lv_label_get_text(music_home_state_label), "服务离线"));
    assert(lv_obj_has_state(music_toggle_button, LV_STATE_DISABLED));
    set_music_session_display("当前没有正在播放的音乐", true);
    assert(lv_obj_has_flag(question_card, LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_has_flag(answer_card, LV_OBJ_FLAG_HIDDEN));
    assert(music_empty_card && music_empty_title);
    assert(music_library_status_dot && music_library_status_label);
    set_music_library_connection(true);
    assert(music_library_online);
    assert(!strcmp(lv_label_get_text(music_library_status_label), "本地曲库 · 在线"));
    set_music_library_connection(false);
    assert(!music_library_online);
    assert(!strcmp(lv_label_get_text(music_library_status_label), "本地曲库 · 未连接"));
    music_track_rows[0] = (lv_obj_t *)1;
    music_track_marks[0] = (lv_obj_t *)1;
    clear_music_track_widgets();
    assert(music_track_rows[0] == NULL && music_track_marks[0] == NULL);
    lv_obj_update_layout(lv_scr_act());
    for (int index = 0; index < 3; ++index)
        assert(navigation_items[index] && navigation_marks[index]);
    assert(lv_obj_get_height(navigation_items[0]) >= 90);
    assert(active_navigation == 1);
    lv_event_send(navigation_items[2], LV_EVENT_CLICKED, NULL);
    assert(settings_visible && active_navigation == 2);
    lv_event_send(navigation_items[0], LV_EVENT_CLICKED, NULL);
    assert(!settings_visible && active_navigation == 0);
    for (int index = 0; index < XR_BEAT_N_BANDS; ++index)
        assert(music_visualizer_bars[index] != NULL &&
               lv_obj_check_type(music_visualizer_bars[index], &lv_line_class));
    assert(XR_MUSIC_VIS_BARS == 64);
    for (int index = XR_BEAT_N_BANDS; index < XR_MUSIC_VIS_BARS; ++index)
        assert(music_visualizer_bars[index] != NULL &&
               lv_obj_check_type(music_visualizer_bars[index], &lv_line_class));
    assert(music_center_pulse && music_center_arc && music_tempo_pill && music_tempo_label);
    assert(lv_obj_check_type(music_center_arc, &lv_arc_class));
    for (int index = 0; index < XR_MUSIC_WAVE_LINES; ++index)
        assert(music_inner_wave_lines[index] != NULL &&
               lv_obj_check_type(music_inner_wave_lines[index], &lv_line_class));
    uint32_t strong_bands[XR_BEAT_N_BANDS];
    for (int index = 0; index < XR_BEAT_N_BANDS; ++index)
        strong_bands[index] = 230;
    update_music_visualizer(strong_bands, 200, true);
    assert(music_visualizer_levels[32] > 40.0f);
    xr_beat_frame_t beat = {.beat_seq = 1, .bpm_x10 = 1200, .energy = 190,
                            .bass = 210, .mid = 140, .treble = 90};
    for (int index = 0; index < XR_BEAT_WAVE_N; ++index)
        beat.wave[index] = (index % 2 ? 1 : -1) * (int16_t)(12000 + index * 20);
    update_music_center(&beat, true, 1000);
    assert(lv_obj_get_style_transform_zoom(music_center_pulse, 0) > 256);
    assert(lv_obj_get_style_arc_opa(music_center_arc, LV_PART_INDICATOR) > 0);
    assert(strstr(lv_label_get_text(music_tempo_label), "120 BPM"));
    assert(music_inner_wave_levels[0] > 5.0f);
    update_music_center(&beat, false, 1600);
    assert(lv_obj_get_style_transform_zoom(music_center_pulse, 0) == 256);
    assert(lv_obj_has_flag(music_center_arc, LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_has_flag(music_tempo_label, LV_OBJ_FLAG_HIDDEN));
    const char *screenshot = getenv("XR_UI_TEST_SNAPSHOT");
    if (screenshot) {
        open_music_page(NULL);
        lv_label_set_text(music_status_label, "视觉预览 · 使用合成频带数据");
        lv_label_set_text(music_title_label, "夜空中最亮的星");
        lv_label_set_text(music_play_caption, "暂停");
        set_music_controls(true, true);
        for (int frame = 0; frame < 12; ++frame) {
            for (int band = 0; band < XR_BEAT_N_BANDS; ++band) {
                float phase = (float)band * 0.62f + (float)frame * 0.42f;
                strong_bands[band] = (uint32_t)(40.0f +
                    (sinf(phase) + 1.0f) * (35.0f + band * 3.0f));
            }
            update_music_visualizer(strong_bands, 190, true);
            beat.beat_seq = (uint32_t)(2 + frame / 3);
            beat.bpm_x10 = 964;
            beat.bass = 190;
            beat.mid = 160;
            beat.treble = 115;
            for (int sample = 0; sample < XR_BEAT_WAVE_N; ++sample)
                beat.wave[sample] = (int16_t)(sinf(sample * 0.2f + frame) * 18000.0f);
            update_music_center(&beat, true, 2000 + frame * 40);
        }
        lv_refr_now(NULL);
        assert(xr_display_dump(screenshot) == 0);
    }
    /* Stop is a contextual voice action, never a permanent bottom-tab item. */
    assert(lv_obj_get_parent(stop_button) == answer_card);
    assert(lv_obj_get_height(stop_button) <= 64);
    assert(lv_obj_has_flag(stop_button, LV_OBJ_FLAG_HIDDEN));
    navigation(NULL);
    assert(!music_visible);
    assert(lv_obj_has_flag(music_page, LV_OBJ_FLAG_HIDDEN));
}

static void test_settings_diagnostics_collapsed(void) {
    const char *font_path = getenv("XR_UI_TEST_FONT");
    assert(font_path);
    assert(lv_freetype_init(4, 4, 4 * 1024 * 1024));
    assert(load_font(&body_font, font_path, 28) == 0);
    assert(load_font(&title_font, font_path, 34) == 0);
    assert(load_font(&large_font, font_path, 58) == 0);
    fonts_ready = true;
    caption_font = title_font.font;
    tag_font = body_font.font;
    build_ui();
    assert(diagnostics_toggle && memory_caption && memory_label &&
           uptime_caption && uptime_label && platform_label);
    assert(lv_obj_has_flag(memory_caption, LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_has_flag(memory_label, LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_has_flag(uptime_label, LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_has_flag(platform_label, LV_OBJ_FLAG_HIDDEN));
    lv_event_send(diagnostics_toggle, LV_EVENT_CLICKED, NULL);
    assert(!lv_obj_has_flag(memory_label, LV_OBJ_FLAG_HIDDEN));
    assert(!lv_obj_has_flag(memory_caption, LV_OBJ_FLAG_HIDDEN));
    assert(!lv_obj_has_flag(uptime_label, LV_OBJ_FLAG_HIDDEN));
    assert(!lv_obj_has_flag(platform_label, LV_OBJ_FLAG_HIDDEN));
    assert(!strcmp(lv_label_get_text(lv_obj_get_child(diagnostics_toggle, 0)),
                   "收起运行信息"));
    lv_event_send(diagnostics_toggle, LV_EVENT_CLICKED, NULL);
    assert(lv_obj_has_flag(memory_label, LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_has_flag(memory_caption, LV_OBJ_FLAG_HIDDEN));
}

int main(int argc, char **argv) {
    assert(argc == 2);
    assert(xr_display_open(true) == 0);
    if (!strcmp(argv[1], "scroll"))
        test_answer_scroll();
    else if (!strcmp(argv[1], "settings-scroll"))
        test_settings_stays_inside_navigation_footer();
    else if (!strcmp(argv[1], "music-page"))
        test_native_music_page();
    else if (!strcmp(argv[1], "settings-diagnostics"))
        test_settings_diagnostics_collapsed();
    else {
        assert(!strcmp(argv[1], "degraded-exit"));
        test_degraded_exit();
    }
    xr_display_close();
    puts("UI runtime regression passed");
    return 0;
}
