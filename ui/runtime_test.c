#define main xr_ui_main
#include "main.c"
#undef main

#include <assert.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static int delayed_seek_listener;

static void *delayed_seek_server(void *unused) {
    (void)unused;
    int client = accept(delayed_seek_listener, NULL, NULL);
    assert(client >= 0);
    char request[1024];
    assert(recv(client, request, sizeof(request) - 1, 0) > 0);
    struct timespec delay = {.tv_sec = 0, .tv_nsec = 500000000};
    nanosleep(&delay, NULL);
    const char body[] = "{\"ok\":true,\"response\":\"已定位到所选位置\"}";
    char response[512];
    int length = snprintf(response, sizeof(response),
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
        "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
        strlen(body), body);
    assert(length > 0 && (size_t)length < sizeof(response));
    assert(send(client, response, (size_t)length, 0) == length);
    close(client);

    client = accept(delayed_seek_listener, NULL, NULL);
    assert(client >= 0);
    assert(recv(client, request, sizeof(request) - 1, 0) > 0);
    const char status_body[] = "{\"ok\":true,\"queue\":{"
        "\"state\":\"playing\",\"current_title\":\"晨光\","
        "\"current_artist\":\"小瑞\",\"current_album\":\"清晨\","
        "\"position_seconds\":75,\"duration_seconds\":125.5,"
        "\"index\":1,\"queue_size\":2}}";
    length = snprintf(response, sizeof(response),
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
        "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
        strlen(status_body), status_body);
    assert(length > 0 && (size_t)length < sizeof(response));
    assert(send(client, response, (size_t)length, 0) == length);
    close(client);
    return NULL;
}

static void *seek_timeout_server(void *unused) {
    (void)unused;
    int client = accept(delayed_seek_listener, NULL, NULL);
    assert(client >= 0);
    char request[1024];
    assert(recv(client, request, sizeof(request) - 1, 0) > 0);
    struct timespec delay = {.tv_sec = 5, .tv_nsec = 300000000};
    nanosleep(&delay, NULL);
    close(client);

    client = accept(delayed_seek_listener, NULL, NULL);
    assert(client >= 0);
    assert(recv(client, request, sizeof(request) - 1, 0) > 0);
    const char status_body[] = "{\"ok\":true,\"queue\":{"
        "\"state\":\"playing\",\"current_title\":\"晨光\","
        "\"current_artist\":\"小瑞\",\"current_album\":\"清晨\","
        "\"position_seconds\":38,\"duration_seconds\":125.5,"
        "\"index\":0,\"queue_size\":2}}";
    char response[512];
    int length = snprintf(response, sizeof(response),
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
        "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
        strlen(status_body), status_body);
    assert(length > 0 && (size_t)length < sizeof(response));
    assert(send(client, response, (size_t)length, 0) == length);
    close(client);
    return NULL;
}

static uint64_t elapsed_ms(struct timespec start, struct timespec end) {
    return (uint64_t)(end.tv_sec - start.tv_sec) * 1000 +
           (uint64_t)(end.tv_nsec - start.tv_nsec) / 1000000;
}

static bool home_contains_label(lv_obj_t *root, const char *text) {
    if (!root) return false;
    if (lv_obj_check_type(root, &lv_label_class) &&
        strcmp(lv_label_get_text(root), text) == 0)
        return true;
    uint32_t count = lv_obj_get_child_cnt(root);
    for (uint32_t index = 0; index < count; ++index)
        if (home_contains_label(lv_obj_get_child(root, index), text))
            return true;
    return false;
}

static lv_obj_t *find_label(lv_obj_t *root, const char *text) {
    if (!root) return NULL;
    if (lv_obj_check_type(root, &lv_label_class) &&
        strcmp(lv_label_get_text(root), text) == 0)
        return root;
    uint32_t count = lv_obj_get_child_cnt(root);
    for (uint32_t index = 0; index < count; ++index) {
        lv_obj_t *found = find_label(lv_obj_get_child(root, index), text);
        if (found) return found;
    }
    return NULL;
}

static void test_home_voice_first_layout(void) {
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
    lv_obj_update_layout(conversation_page);
    assert(home_contains_label(conversation_page, "小瑞语音空间"));
    assert(home_contains_label(conversation_page, "当前播放"));
    assert(lv_obj_get_height(voice_suggestions) == 250);
    assert(lv_obj_get_parent(home_playing_card) == conversation_page);
    int idle_point = home_soundscape_points[1][15].y;
    update_home_soundscape(80, 4000);
    assert(home_soundscape_points[1][15].y != idle_point);
    set_music_session_display("夜空中最亮的星，正在播放（队列 2 首）", true);
    assert(!strcmp(lv_label_get_text(home_playing_title), "夜空中最亮的星"));
    assert(!strcmp(lv_label_get_text(home_playing_status), "正在播放"));
    const char *snapshot = getenv("XR_UI_HOME_SNAPSHOT");
    if (snapshot) {
        lv_refr_now(NULL);
        assert(xr_display_dump(snapshot) == 0);
    }
    lv_event_send(home_playing_card, LV_EVENT_CLICKED, NULL);
    assert(music_visible);
    assert(!lv_obj_has_flag(music_page, LV_OBJ_FLAG_HIDDEN));
}

static void test_transport_icons_have_balanced_visual_weight(void) {
    assert(lv_obj_get_width(music_play_icon) >= 64);
    assert(lv_obj_get_width(music_previous_icon) >= 64);
    assert(lv_obj_get_width(music_next_icon) >= 64);
    assert(lv_obj_get_style_pad_left(music_toggle_button, LV_PART_MAIN) == 0);
    assert(lv_obj_get_style_pad_top(music_toggle_button, LV_PART_MAIN) == 0);
    assert(lv_obj_get_style_pad_left(music_previous_button, LV_PART_MAIN) == 0);
    assert(lv_obj_get_style_pad_left(music_next_button, LV_PART_MAIN) == 0);
    lv_obj_add_state(music_toggle_button, LV_STATE_DISABLED);
    lv_obj_add_state(music_previous_button, LV_STATE_DISABLED);
    lv_obj_add_state(music_next_button, LV_STATE_DISABLED);
    assert(lv_obj_get_style_bg_opa(music_toggle_button, LV_PART_MAIN) == LV_OPA_COVER);
    assert(lv_obj_get_style_bg_opa(music_previous_button, LV_PART_MAIN) == 0);
    assert(lv_obj_get_style_bg_opa(music_next_button, LV_PART_MAIN) == 0);
}

static void test_music_seek_suppresses_background_refresh(void) {
    music_seek_dragging = false;
    assert(music_refresh_updates_allowed());
    music_seek_dragging = true;
    assert(!music_refresh_updates_allowed());
    music_seek_dragging = false;
    music_seek_pending = true;
    assert(!music_refresh_updates_allowed());
    music_seek_pending = false;
    assert(music_refresh_updates_allowed());
}

static void test_seek_status_reuses_same_track_display(void) {
    xr_music_status_t status = {.state = "playing", .title = "晨光",
        .artist = "小瑞", .album = "清晨", .position_seconds = 65.5,
        .duration_seconds = 125.5, .has_position = 1, .has_duration = 1};
    apply_music_status_to_ui(&status);
    assert(music_seek_status_matches_current_track(&status));
    snprintf(status.title, sizeof(status.title), "另一首歌");
    assert(!music_seek_status_matches_current_track(&status));
    snprintf(status.title, sizeof(status.title), "晨光");
    snprintf(status.state, sizeof(status.state), "paused");
    assert(music_seek_status_matches_current_track(&status));
    set_music_transport_status(&status);
    assert(!music_transport_icon_playing);
    snprintf(status.state, sizeof(status.state), "playing");
    set_music_transport_status(&status);
    assert(music_transport_icon_playing);
    apply_music_status_to_ui(&status);
}

static void test_seek_busy_state_only_changes_progress_control(void) {
    set_music_controls(true, true);
    lv_obj_clear_state(music_progress_bar, LV_STATE_DISABLED);
    bool previous_disabled = lv_obj_has_state(music_previous_button, LV_STATE_DISABLED);
    bool next_disabled = lv_obj_has_state(music_next_button, LV_STATE_DISABLED);
    bool toggle_disabled = lv_obj_has_state(music_toggle_button, LV_STATE_DISABLED);
    bool volume_disabled = lv_obj_has_state(music_volume_slider, LV_STATE_DISABLED);
    music_seek_set_busy_controls(true);
    assert(lv_obj_has_state(music_progress_bar, LV_STATE_DISABLED));
    assert(lv_obj_has_state(music_previous_button, LV_STATE_DISABLED) == previous_disabled);
    assert(lv_obj_has_state(music_next_button, LV_STATE_DISABLED) == next_disabled);
    assert(lv_obj_has_state(music_toggle_button, LV_STATE_DISABLED) == toggle_disabled);
    assert(lv_obj_has_state(music_volume_slider, LV_STATE_DISABLED) == volume_disabled);
    music_seek_set_busy_controls(false);
    assert(!lv_obj_has_state(music_progress_bar, LV_STATE_DISABLED));
}

static void test_music_seek_event_is_nonblocking(void) {
    delayed_seek_listener = socket(AF_INET, SOCK_STREAM, 0);
    assert(delayed_seek_listener >= 0);
    struct sockaddr_in address = {.sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_LOOPBACK), .sin_port = 0};
    assert(bind(delayed_seek_listener, (struct sockaddr *)&address, sizeof(address)) == 0);
    assert(listen(delayed_seek_listener, 1) == 0);
    socklen_t address_length = sizeof(address);
    assert(getsockname(delayed_seek_listener, (struct sockaddr *)&address,
                       &address_length) == 0);
    char port[16];
    snprintf(port, sizeof(port), "%u", ntohs(address.sin_port));
    assert(setenv("XR_MUSIC_CONTROL_PORT", port, 1) == 0);
    pthread_t server;
    assert(pthread_create(&server, NULL, delayed_seek_server, NULL) == 0);

    set_music_controls(true, true);
    lv_slider_set_value(music_progress_bar, 600, LV_ANIM_OFF);
    lv_event_send(music_progress_bar, LV_EVENT_PRESSED, NULL);
    lv_event_send(music_progress_bar, LV_EVENT_VALUE_CHANGED, NULL);
    struct timespec start, end;
    assert(clock_gettime(CLOCK_MONOTONIC, &start) == 0);
    lv_event_send(music_progress_bar, LV_EVENT_RELEASED, NULL);
    assert(clock_gettime(CLOCK_MONOTONIC, &end) == 0);
    assert(elapsed_ms(start, end) < 150);
    assert(music_seek_is_pending());
    assert(lv_obj_has_state(music_progress_bar, LV_STATE_DISABLED));
    assert(!lv_obj_has_state(music_previous_button, LV_STATE_DISABLED));
    assert(!lv_obj_has_state(music_next_button, LV_STATE_DISABLED));
    assert(!lv_obj_has_state(music_toggle_button, LV_STATE_DISABLED));
    assert(!lv_obj_has_state(music_volume_slider, LV_STATE_DISABLED));
    assert(!lv_obj_has_state(music_library_return_button, LV_STATE_DISABLED));
    assert(!lv_obj_has_state(navigation_items[1], LV_STATE_DISABLED));
    assert(strstr(lv_label_get_text(music_status_label), "定位") != NULL);
    lv_event_send(music_progress_bar, LV_EVENT_RELEASED, NULL);
    assert(music_seek_is_pending());
    xr_music_status_t timeline = {.state = "playing", .title = "晨光",
        .position_seconds = 65.5, .duration_seconds = 125.5,
        .has_position = 1, .has_duration = 1};
    set_music_timeline(&timeline);
    assert(lv_obj_has_state(music_progress_bar, LV_STATE_DISABLED));
    for (int attempt = 0; attempt < 100 && music_seek_is_pending(); ++attempt) {
        struct timespec tick = {.tv_sec = 0, .tv_nsec = 10000000};
        nanosleep(&tick, NULL);
        music_seek_apply_completion();
    }
    assert(!music_seek_is_pending());
    assert(!lv_obj_has_state(music_progress_bar, LV_STATE_DISABLED));
    assert(!strcmp(lv_label_get_text(music_status_label), "已定位到所选位置"));
    assert(!strcmp(lv_label_get_text(music_elapsed_label), "1:15"));
    assert(lv_slider_get_value(music_progress_bar) == 598);
    assert(strstr(current_music_status, "晨光") != NULL);
    assert(!lv_obj_has_state(music_previous_button, LV_STATE_DISABLED));
    assert(lv_obj_has_state(music_next_button, LV_STATE_DISABLED));
    assert(!lv_obj_has_state(music_toggle_button, LV_STATE_DISABLED));
    assert(!lv_obj_has_state(music_library_return_button, LV_STATE_DISABLED));
    assert(!lv_obj_has_state(navigation_items[1], LV_STATE_DISABLED));
    assert(pthread_join(server, NULL) == 0);
    close(delayed_seek_listener);
    delayed_seek_listener = socket(AF_INET, SOCK_STREAM, 0);
    assert(delayed_seek_listener >= 0);
    address.sin_port = 0;
    assert(bind(delayed_seek_listener, (struct sockaddr *)&address, sizeof(address)) == 0);
    address_length = sizeof(address);
    assert(getsockname(delayed_seek_listener, (struct sockaddr *)&address,
                       &address_length) == 0);
    snprintf(port, sizeof(port), "%u", ntohs(address.sin_port));
    assert(setenv("XR_MUSIC_CONTROL_PORT", port, 1) == 0);
    assert(lv_slider_get_value(music_progress_bar) == 598);
    lv_slider_set_value(music_progress_bar, 598, LV_ANIM_OFF);
    lv_event_send(music_progress_bar, LV_EVENT_PRESSED, NULL);
    lv_slider_set_value(music_progress_bar, 400, LV_ANIM_OFF);
    lv_event_send(music_progress_bar, LV_EVENT_VALUE_CHANGED, NULL);
    lv_event_send(music_progress_bar, LV_EVENT_RELEASED, NULL);
    for (int attempt = 0; attempt < 100 && music_seek_is_pending(); ++attempt) {
        struct timespec tick = {.tv_sec = 0, .tv_nsec = 10000000};
        nanosleep(&tick, NULL);
        music_seek_apply_completion();
    }
    assert(!music_seek_is_pending());
    assert(music_seek_uncertain);
    assert(lv_obj_has_state(music_progress_bar, LV_STATE_DISABLED));
    assert(lv_slider_get_value(music_progress_bar) == 400);
    assert(lv_obj_has_state(music_next_button, LV_STATE_DISABLED));
    assert(strstr(lv_label_get_text(music_status_label), "确认") != NULL);
    /* Clear the unresolved state here to isolate the following timeout case. */
    music_seek_uncertain = false;
    music_seek_set_busy_controls(false);
    lv_obj_clear_state(music_progress_bar, LV_STATE_DISABLED);
    close(delayed_seek_listener);

    delayed_seek_listener = socket(AF_INET, SOCK_STREAM, 0);
    assert(delayed_seek_listener >= 0);
    address.sin_port = 0;
    assert(bind(delayed_seek_listener, (struct sockaddr *)&address, sizeof(address)) == 0);
    address_length = sizeof(address);
    assert(getsockname(delayed_seek_listener, (struct sockaddr *)&address,
                       &address_length) == 0);
    assert(listen(delayed_seek_listener, 1) == 0);
    snprintf(port, sizeof(port), "%u", ntohs(address.sin_port));
    assert(setenv("XR_MUSIC_CONTROL_PORT", port, 1) == 0);
    assert(pthread_create(&server, NULL, seek_timeout_server, NULL) == 0);
    lv_event_send(music_progress_bar, LV_EVENT_PRESSED, NULL);
    lv_slider_set_value(music_progress_bar, 300, LV_ANIM_OFF);
    lv_event_send(music_progress_bar, LV_EVENT_VALUE_CHANGED, NULL);
    assert(clock_gettime(CLOCK_MONOTONIC, &start) == 0);
    lv_event_send(music_progress_bar, LV_EVENT_RELEASED, NULL);
    assert(clock_gettime(CLOCK_MONOTONIC, &end) == 0);
    assert(elapsed_ms(start, end) < 150);
    assert(music_seek_is_pending());
    assert(lv_obj_has_state(music_progress_bar, LV_STATE_DISABLED));
    for (int attempt = 0; attempt < 600 && music_seek_is_pending(); ++attempt) {
        struct timespec tick = {.tv_sec = 0, .tv_nsec = 10000000};
        nanosleep(&tick, NULL);
        music_seek_apply_completion();
    }
    assert(!music_seek_is_pending());
    assert(!music_seek_uncertain);
    assert(!lv_obj_has_state(music_progress_bar, LV_STATE_DISABLED));
    assert(lv_slider_get_value(music_progress_bar) == 303);
    assert(!strcmp(lv_label_get_text(music_elapsed_label), "0:38"));
    assert(strstr(lv_label_get_text(music_status_label), "实际播放状态") != NULL);
    assert(!lv_obj_has_state(music_next_button, LV_STATE_DISABLED));
    assert(pthread_join(server, NULL) == 0);
    close(delayed_seek_listener);
    assert(unsetenv("XR_MUSIC_CONTROL_PORT") == 0);
}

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
    assert(voice_suggestion_cards[0] && voice_suggestion_cards[1] &&
           voice_suggestion_cards[2]);
    lv_color_t warm = lv_obj_get_style_border_color(
        voice_suggestion_cards[0], LV_PART_MAIN);
    lv_color_t cool = lv_obj_get_style_border_color(
        voice_suggestion_cards[1], LV_PART_MAIN);
    lv_color_t violet = lv_obj_get_style_border_color(
        voice_suggestion_cards[2], LV_PART_MAIN);
    assert(warm.full != cool.full && cool.full != violet.full &&
           warm.full != violet.full);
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

static void test_settings_network_addresses(void) {
    union { struct sockaddr address; struct sockaddr_in ipv4; } ip = {
        .ipv4 = {.sin_family = AF_INET}};
    struct ifaddrs entry = {.ifa_addr = &ip.address,
        .ifa_flags = IFF_UP | IFF_RUNNING};
    ip.ipv4.sin_addr.s_addr = htonl(0xc0000201); /* RFC 5737 fixture, never a device URL. */
    assert(settings_has_lan_address(&entry));
    entry.ifa_name = "docker0";
    assert(!settings_has_lan_address(&entry));
    entry.ifa_name = "veth-fixture";
    assert(!settings_has_lan_address(&entry));
    entry.ifa_name = "br-container";
    assert(!settings_has_lan_address(&entry));
    entry.ifa_name = "wlan0";
    assert(settings_has_lan_address(&entry));
    entry.ifa_flags |= IFF_LOOPBACK;
    assert(!settings_has_lan_address(&entry));
    entry.ifa_flags = IFF_UP;
    assert(!settings_has_lan_address(&entry));
    entry.ifa_flags |= IFF_RUNNING;
    ip.ipv4.sin_addr.s_addr = htonl(0x7f000001);
    assert(!settings_has_lan_address(&entry));
    ip.ipv4.sin_addr.s_addr = htonl(0xa9fe0101);
    assert(!settings_has_lan_address(&entry));
    ip.ipv4.sin_addr.s_addr = 0;
    assert(!settings_has_lan_address(&entry));
    assert(!settings_has_lan_address(NULL));

    union { struct sockaddr address; struct sockaddr_in ipv4; } wired = {
        .ipv4 = {.sin_family = AF_INET}}, wireless = {
        .ipv4 = {.sin_family = AF_INET}};
    wired.ipv4.sin_addr.s_addr = htonl(0xc0000228);
    wireless.ipv4.sin_addr.s_addr = htonl(0xc0000229);
    struct ifaddrs ethernet = {.ifa_name = "eth0", .ifa_addr = &wired.address,
        .ifa_flags = IFF_UP | IFF_RUNNING};
    struct ifaddrs wifi = {.ifa_name = "wlan0", .ifa_addr = &wireless.address,
        .ifa_flags = IFF_UP | IFF_RUNNING, .ifa_next = &ethernet};
    char selected[INET_ADDRSTRLEN];
    assert(settings_find_lan_ipv4(&wifi, "", selected, sizeof(selected)));
    assert(!strcmp(selected, "192.0.2.40"));

    FILE *routes = tmpfile();
    assert(routes);
    fputs("Iface Destination Gateway Flags RefCnt Use Metric Mask\n"
          "eth0 00000000 010200C0 0003 0 0 100 00000000\n"
          "wlan0 00000000 010200C0 0003 0 0 20 00000000\n"
          "wlan0 000200C0 00000000 0001 0 0 1 00FFFFFF\n", routes);
    rewind(routes);
    char route_interface[IFNAMSIZ];
    assert(settings_read_default_route_interface(routes, route_interface,
                                                  sizeof(route_interface)));
    assert(!strcmp(route_interface, "wlan0"));
    fclose(routes);
    assert(settings_find_lan_ipv4(&wifi, route_interface, selected, sizeof(selected)));
    assert(!strcmp(selected, "192.0.2.41"));
}

static void test_settings_ma_web_qr(void) {
    assert(settings_ma_qr_canvas && settings_ma_url_label);
    settings_update_ma_qr("192.0.2.15", true);
    assert(!lv_obj_has_flag(settings_ma_qr_canvas, LV_OBJ_FLAG_HIDDEN));
    assert(!strcmp(settings_ma_qr_payload, "http://192.0.2.15:8095/"));
    assert(!strcmp(lv_label_get_text(settings_ma_url_label),
                   "http://192.0.2.15:8095/"));
    lv_obj_update_layout(settings_page);
    lv_area_t qr, status, instructions, url, card;
    lv_obj_get_coords(settings_ma_qr_canvas, &qr);
    lv_obj_get_coords(settings_ma_status, &status);
    lv_obj_t *instruction_label = find_label(settings_ma_card,
        "手机扫码打开 MA 网页曲库与音乐源管理，\n"
        "请让手机和小瑞连接同一局域网。");
    assert(instruction_label);
    lv_obj_get_coords(instruction_label, &instructions);
    lv_obj_get_coords(settings_ma_url_label, &url);
    lv_obj_get_coords(settings_ma_card, &card);
    assert(qr.x2 < url.x1);
    assert(status.y2 < instructions.y1 && instructions.y2 < url.y1);
    assert(qr.y2 < card.y2 && url.y2 < card.y2);
    settings_update_ma_qr("192.0.2.15", false);
    assert(lv_obj_has_flag(settings_ma_qr_canvas, LV_OBJ_FLAG_HIDDEN));
    assert(strstr(lv_label_get_text(settings_ma_url_label), "MA 服务暂不可用"));
}

static void write_pairing_fixture(const char *code, long age) {
    FILE *file = fopen(pairing_info_path, "w");
    assert(file);
    fprintf(file, "https://xiaorui-fixture.invalid:8765\n%s\n%ld\n",
            code, (long)time(NULL) - age);
    assert(fclose(file) == 0);
}

static void test_settings_pairing_lifecycle(void) {
    char directory[] = "/tmp/xr-settings-pairing-XXXXXX";
    assert(mkdtemp(directory));
    snprintf(pairing_info_path, sizeof(pairing_info_path), "%s/info", directory);
    snprintf(pairing_rotate_path, sizeof(pairing_rotate_path), "%s/rotate", directory);
    write_pairing_fixture("12345678", 0);
    last_pairing_refresh_ms = 0;
    refresh_pairing_info(20000);
    assert(!lv_obj_has_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN));
    assert(strstr(displayed_pairing_payload, ".invalid:8765/?pair=12345678"));
    lv_obj_update_layout(settings_page);
    lv_area_t qr, text, hint, refresh;
    lv_obj_get_coords(pairing_qr_canvas, &qr);
    lv_obj_get_coords(pairing_code_label, &text);
    lv_obj_get_coords(pairing_hint_label, &hint);
    lv_obj_get_coords(pairing_refresh_button, &refresh);
    assert(qr.x2 + 24 < text.x1);
    assert(hint.y2 < refresh.y1);
    assert(lv_obj_get_width(pairing_refresh_button) >= 72);
    assert(lv_obj_get_height(pairing_refresh_button) >= 72);
    lv_point_t point = {.x = (refresh.x1 + refresh.x2) / 2,
                        .y = (refresh.y1 + refresh.y2) / 2};
    assert(lv_obj_hit_test(pairing_refresh_button, &point));
    music_ma_status_cache_ready = true;
    music_ma_cache_updated_ms = 20000;
    refresh_settings_ma(20001);
    const char *valid_snapshot = getenv("XR_UI_SETTINGS_VALID_SNAPSHOT");
    if (valid_snapshot) {
        lv_refr_now(NULL);
        assert(xr_display_dump(valid_snapshot) == 0);
    }
    unsigned children = lv_obj_get_child_cnt(settings_page);
    lv_event_send(pairing_refresh_button, LV_EVENT_CLICKED, NULL);
    assert(pairing_request_pending);
    assert(lv_obj_has_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN));
    assert(strstr(lv_label_get_text(pairing_code_label), "正在生成"));
    assert(!strstr(lv_label_get_text(pairing_url_label), ".invalid"));
    const char *pending_snapshot = getenv("XR_UI_SETTINGS_PENDING_SNAPSHOT");
    if (pending_snapshot) {
        lv_refr_now(NULL);
        assert(xr_display_dump(pending_snapshot) == 0);
    }
    uint64_t request = pairing_request_started_ms;
    last_pairing_refresh_ms = 0;
    refresh_pairing_info(request + 1000);
    assert(lv_obj_has_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN));
    assert(strstr(lv_label_get_text(pairing_code_label), "正在生成"));
    /* The old code may expire while its replacement is still pending. */
    write_pairing_fixture("12345678", 901);
    refresh_pairing_info(request + 2000);
    assert(pairing_request_pending);
    assert(strstr(lv_label_get_text(pairing_code_label), "正在生成"));
    assert(lv_obj_has_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN));
    refresh_pairing_info(request + 16000);
    assert(strstr(lv_label_get_text(pairing_code_label), "超时"));
    assert(lv_obj_has_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN));
    lv_event_send(pairing_refresh_button, LV_EVENT_CLICKED, NULL);
    assert(strstr(lv_label_get_text(pairing_code_label), "正在生成"));
    write_pairing_fixture("87654321", 0);
    last_pairing_refresh_ms = 0;
    refresh_pairing_info(pairing_request_started_ms + 1000);
    assert(!pairing_request_pending);
    assert(!lv_obj_has_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN));
    assert(strstr(displayed_pairing_payload, "87654321"));
    write_pairing_fixture("87654321", 901);
    last_pairing_refresh_ms = 0;
    refresh_pairing_info(30000);
    assert(lv_obj_has_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN));
    assert(strstr(lv_label_get_text(pairing_code_label), "没有有效"));
    assert(!strstr(lv_label_get_text(pairing_url_label), ".invalid"));
    refresh_settings_ma(27001);
    const char *expired_snapshot = getenv("XR_UI_SETTINGS_EXPIRED_SNAPSHOT");
    if (expired_snapshot) {
        lv_refr_now(NULL);
        assert(xr_display_dump(expired_snapshot) == 0);
    }
    assert(children == lv_obj_get_child_cnt(settings_page));
    assert(unlink(pairing_info_path) == 0);
    assert(unlink(pairing_rotate_path) == 0);
    assert(rmdir(directory) == 0);
}

static void test_settings_stays_inside_navigation_footer(void) {
    test_settings_network_addresses();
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
    assert(volume_label && tts_volume_label);
    set_active_navigation(2);
    assert(lv_obj_get_y(volume_label) + lv_obj_get_height(volume_label) <
           lv_obj_get_y(volume_slider));
    assert(lv_obj_get_y(tts_volume_label) + lv_obj_get_height(tts_volume_label) <
           lv_obj_get_y(tts_volume_slider));

    assert(settings_network_status && settings_exit_button && settings_exit_hint);
    assert(settings_pairing_card && settings_ma_card && settings_sound_card &&
           settings_device_card && settings_ma_status);
    assert(lv_obj_get_width(pairing_qr_canvas) ==
           lv_obj_get_width(settings_ma_qr_canvas));
    assert(lv_obj_get_height(pairing_qr_canvas) ==
           lv_obj_get_height(settings_ma_qr_canvas));
    assert(lv_obj_get_height(settings_pairing_card) ==
           lv_obj_get_height(settings_ma_card));
    lv_area_t pairing_qr_area, ma_qr_area, pairing_card_area, ma_card_area;
    lv_obj_get_coords(pairing_qr_canvas, &pairing_qr_area);
    lv_obj_get_coords(settings_ma_qr_canvas, &ma_qr_area);
    lv_obj_get_coords(settings_pairing_card, &pairing_card_area);
    lv_obj_get_coords(settings_ma_card, &ma_card_area);
    assert(pairing_qr_area.x1 - pairing_card_area.x1 ==
           ma_qr_area.x1 - ma_card_area.x1);
    assert(pairing_qr_area.y1 - pairing_card_area.y1 ==
           ma_qr_area.y1 - ma_card_area.y1);
    test_settings_ma_web_qr();
    assert(!strcmp(lv_label_get_text(lv_obj_get_child(settings_pairing_card, 0)),
                   "手机连接与控制"));
    assert(lv_obj_get_y(settings_pairing_card) < lv_obj_get_y(settings_ma_card));
    assert(lv_obj_get_y(settings_ma_card) < lv_obj_get_y(settings_sound_card));
    assert(lv_obj_get_y(settings_sound_card) < lv_obj_get_y(settings_device_card));
    assert(lv_obj_get_y(settings_pairing_card) + lv_obj_get_height(settings_pairing_card)
           <= lv_obj_get_y(settings_ma_card));
    assert(lv_obj_get_y(settings_ma_card) + lv_obj_get_height(settings_ma_card)
           <= lv_obj_get_y(settings_sound_card));
    assert(lv_obj_get_y(settings_sound_card) + lv_obj_get_height(settings_sound_card)
           <= lv_obj_get_y(settings_device_card));
    assert(lv_obj_get_width(volume_slider) == lv_obj_get_width(tts_volume_slider));
    assert(lv_obj_get_height(volume_slider) == lv_obj_get_height(tts_volume_slider));
    assert(lv_obj_get_height(lv_obj_get_parent(volume_label)) ==
           lv_obj_get_height(lv_obj_get_parent(tts_volume_label)));
    music_ma_status_cache_ready = false;
    refresh_settings_ma(10000);
    assert(strstr(lv_label_get_text(settings_ma_status), "暂不可用"));
    music_ma_status_cache_ready = true;
    music_ma_cache_updated_ms = 10000;
    refresh_settings_ma(10001);
    assert(strstr(lv_label_get_text(settings_ma_status), "已连接"));
    refresh_settings_ma(17001);
    assert(strstr(lv_label_get_text(settings_ma_status), "暂不可用"));
    snprintf(pairing_info_path, sizeof(pairing_info_path),
             "/missing-xr-settings-test/pairing-info");
    last_pairing_refresh_ms = 0;
    refresh_pairing_info(10000);
    assert(strstr(lv_label_get_text(pairing_code_label), "未启动"));
    assert(lv_obj_has_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN));
    snprintf(pairing_rotate_path, sizeof(pairing_rotate_path),
             "/missing-xr-settings-test/rotate-request");
    pairing_refresh(NULL);
    assert(strstr(lv_label_get_text(pairing_code_label), "刷新失败"));
    assert(lv_obj_has_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN));
    test_settings_pairing_lifecycle();

    assert(lv_obj_get_parent(volume_label) != lv_obj_get_parent(tts_volume_label));
    lv_obj_clear_flag(settings_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(settings_page);
    /* The settings page is a 1450px viewport above fixed bottom navigation;
     * its longer contents scroll internally instead of expanding underneath. */
    assert(lv_obj_get_height(settings_page) == 1450);
    assert(lv_obj_has_flag(settings_page, LV_OBJ_FLAG_SCROLLABLE));
    assert(lv_obj_get_scroll_bottom(settings_page) > 0);
    lv_area_t viewport, footer;
    lv_obj_get_coords(settings_page, &viewport);
    lv_obj_get_coords(navigation_bar, &footer);
    assert(viewport.y2 < footer.y1);
    const char *ma_snapshot = getenv("XR_UI_SETTINGS_MA_QR_SNAPSHOT");
    if (ma_snapshot) {
        music_ma_status_cache_ready = true;
        music_ma_cache_updated_ms = monotonic_ms();
        refresh_settings_ma(music_ma_cache_updated_ms);
        settings_update_ma_qr("192.0.2.15", true);
        lv_obj_scroll_to_y(settings_page, 0, LV_ANIM_OFF);
        lv_obj_update_layout(settings_page);
        lv_refr_now(NULL);
        assert(xr_display_dump(ma_snapshot) == 0);
    }
    const char *snapshot = getenv("XR_UI_SETTINGS_SNAPSHOT");
    if (snapshot) {
        lv_obj_scroll_to_y(settings_page, 0, LV_ANIM_OFF);
        lv_obj_update_layout(settings_page);
        lv_refr_now(NULL);
        assert(xr_display_dump(snapshot) == 0);
    }

    lv_obj_scroll_to_y(settings_page, LV_COORD_MAX, LV_ANIM_OFF);
    assert(lv_obj_get_scroll_y(settings_page) > 0);
    lv_area_t device;
    lv_obj_get_coords(settings_device_card, &device);
    assert(device.y2 <= viewport.y2);
    lv_area_t exit_area, exit_hint;
    lv_obj_get_coords(settings_exit_button, &exit_area);
    lv_obj_get_coords(settings_exit_hint, &exit_hint);
    assert(exit_area.y1 >= viewport.y1 && exit_area.y2 < viewport.y2);
    assert(exit_hint.y1 > exit_area.y2 && exit_hint.y2 <= viewport.y2 - 24);
    assert(exit_hint.y2 < footer.y1);
    assert(lv_obj_get_height(settings_exit_button) >= 72);
    assert(lv_obj_has_flag(settings_exit_button, LV_OBJ_FLAG_CLICKABLE));
    lv_point_t exit_point = {.x = (exit_area.x1 + exit_area.x2) / 2,
                            .y = (exit_area.y1 + exit_area.y2) / 2};
    assert(lv_obj_hit_test(settings_exit_button, &exit_point));
    const char *bottom_snapshot = getenv("XR_UI_SETTINGS_BOTTOM_SNAPSHOT");
    if (bottom_snapshot) {
        lv_refr_now(NULL);
        assert(xr_display_dump(bottom_snapshot) == 0);
    }

}

static void *library_response_server(void *unused) {
    (void)unused;
    for (int turn = 0; turn < 3; ++turn) {
        int client = accept(delayed_seek_listener, NULL, 0);
        assert(client >= 0);
        char request[512] = {0};
        assert(recv(client, request, sizeof(request) - 1, 0) > 0);
        const char *body = turn == 0
            ? "{\"tracks\":[{\"id\":\"demo-1\",\"title\":\"晨光\","
              "\"artist\":\"小瑞\",\"album\":\"清晨\",\"folder\":\"轻音乐\","
              "\"format\":\"mp3\",\"duration_seconds\":225,\"size_bytes\":1048576}]}"
            : turn == 1
            ? "{\"ok\":true,\"source\":\"music_assistant\",\"total\":1,"
              "\"tracks\":[{\"id\":\"qqmusic://track/1\",\"title\":\"晴天\","
              "\"artist\":\"周杰伦\",\"album\":\"叶惠美\","
              "\"duration_seconds\":269,\"size_bytes\":0}]}"
            : "{\"ok\":false,\"error\":\"访问令牌无效或已过期，请联系管理员更新设备连接配置。\"}";
        if (turn >= 1)
            assert(strstr(request, "GET /api/ma/library") != NULL);
        char response[2048];
        int length = snprintf(response, sizeof(response),
            "HTTP/1.1 %d %s\r\nContent-Type: application/json\r\n"
            "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
            turn == 2 ? 503 : 200, turn == 2 ? "Service Unavailable" : "OK",
            strlen(body), body);
        assert(length > 0 && (size_t)length < sizeof(response));
        assert(send(client, response, (size_t)length, 0) == length);
        close(client);
    }
    return NULL;
}

static void test_library_surfaces_track_duration_and_count(void) {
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
    assert(!find_label(music_library_page, "正在播放"));

    delayed_seek_listener = socket(AF_INET, SOCK_STREAM, 0);
    assert(delayed_seek_listener >= 0);
    struct sockaddr_in address = {.sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_LOOPBACK), .sin_port = 0};
    assert(bind(delayed_seek_listener, (struct sockaddr *)&address,
                sizeof(address)) == 0);
    assert(listen(delayed_seek_listener, 1) == 0);
    socklen_t address_length = sizeof(address);
    assert(getsockname(delayed_seek_listener, (struct sockaddr *)&address,
                       &address_length) == 0);
    char port[16];
    snprintf(port, sizeof(port), "%u", ntohs(address.sin_port));
    assert(setenv("XR_MUSIC_CONTROL_PORT", port, 1) == 0);
    pthread_t server;
    assert(pthread_create(&server, NULL, library_response_server, NULL) == 0);
    open_music_library(NULL);
    assert(music_track_count == 1);
    assert(find_label(music_library_page, "3:45"));
    assert(!strcmp(lv_label_get_text(music_library_hint),
                   "1 首歌曲 · 点击播放，后续曲目自动排队"));
    assert(music_library_local_tab && music_library_ma_tab);
    assert(!music_library_ma);
    select_ma_music_library(NULL);
    assert(music_library_ma);
    assert(music_track_count == 1);
    assert(!strcmp(music_tracks[0].title, "晴天"));
    assert(!strcmp(music_tracks[0].id, "qqmusic://track/1"));
    assert(find_label(music_library_page, "4:29"));
    assert(strstr(lv_label_get_text(music_library_hint), "Music Assistant") != NULL);
    select_ma_music_library(NULL);
    assert(music_track_count == 0);
    assert(!strcmp(lv_label_get_text(music_empty_title), "Music Assistant 连接失败"));
    assert(!strcmp(lv_label_get_text(music_empty_detail),
                   "访问令牌无效或已过期，请联系管理员更新设备连接配置。"));
    assert(pthread_join(server, NULL) == 0);
    close(delayed_seek_listener);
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

static int ma_timeout_listener;

static void *ma_timeout_server(void *unused) {
    (void)unused;
    int client = accept(ma_timeout_listener, NULL, NULL);
    assert(client >= 0);
    char request[1024] = {0};
    assert(recv(client, request, sizeof(request) - 1, 0) > 0);
    assert(strstr(request, "GET /api/ma/status "));
    /* Exceed the production MA client's 500 ms read timeout. */
    const struct timespec delay = {.tv_sec = 0, .tv_nsec = 650000000};
    nanosleep(&delay, NULL);
    pthread_mutex_lock(&music_ma_cache_mutex);
    music_ma_status_thread_stop = true;
    pthread_mutex_unlock(&music_ma_cache_mutex);
    close(client);
    return NULL;
}

static void test_ma_timeout_preserves_fresh_cache(void) {
    ma_timeout_listener = socket(AF_INET, SOCK_STREAM, 0);
    assert(ma_timeout_listener >= 0);
    struct sockaddr_in address = {.sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_LOOPBACK), .sin_port = 0};
    assert(bind(ma_timeout_listener, (struct sockaddr *)&address, sizeof(address)) == 0);
    assert(listen(ma_timeout_listener, 1) == 0);
    socklen_t length = sizeof(address);
    assert(getsockname(ma_timeout_listener, (struct sockaddr *)&address, &length) == 0);
    char port[16];
    snprintf(port, sizeof(port), "%u", ntohs(address.sin_port));
    assert(setenv("XR_MUSIC_CONTROL_PORT", port, 1) == 0);
    music_ma_status_thread_stop = false;
    music_ma_status_cache_ready = true;
    music_ma_cached_status = (xr_music_status_t){.state = "playing",
        .title = "缓存中的 MA 歌曲"};
    music_ma_cache_updated_ms = monotonic_ms();
    uint64_t original_update = music_ma_cache_updated_ms;
    pthread_t server, worker;
    assert(pthread_create(&server, NULL, ma_timeout_server, NULL) == 0);
    assert(pthread_create(&worker, NULL, music_ma_status_worker, NULL) == 0);
    assert(pthread_join(server, NULL) == 0);
    assert(pthread_join(worker, NULL) == 0);
    assert(music_ma_status_cache_ready);
    assert(music_ma_cache_updated_ms == original_update);
    assert(!strcmp(music_ma_cached_status.title, "缓存中的 MA 歌曲"));
    xr_music_status_t empty_local = {.state = "idle"};
    bool fresh = monotonic_ms() - music_ma_cache_updated_ms <= 6000;
    assert(fresh);
    assert(music_status_should_use_ma(&music_ma_cached_status, &empty_local, fresh, true));
    assert(!music_status_should_use_ma(&music_ma_cached_status, &empty_local, false, true));
    close(ma_timeout_listener);
    unsetenv("XR_MUSIC_CONTROL_PORT");
    music_ma_status_thread_stop = false;
    music_ma_status_cache_ready = false;
    music_ma_cache_updated_ms = 0;
}

static void test_ma_empty_transition_sequences(void) {
    static const char *empty_states[] = {"idle", "starting", "stopped"};
    for (size_t index = 0; index < sizeof(empty_states) / sizeof(empty_states[0]); ++index) {
        xr_music_status_t empty = {0};
        snprintf(empty.state, sizeof(empty.state), "%s", empty_states[index]);
        uint64_t started = 0;
        xr_music_status_t first = music_status_hold_transition(NULL, &empty, &started, 1000);
        assert(!first.title[0] && started == 0);
        xr_music_status_t previous = {.state = "playing", .title = "上一首",
            .artist = "原歌手", .position_seconds = 42, .has_position = 1};
        xr_music_status_t held = music_status_hold_transition(&previous, &empty, &started, 2000);
        assert(!strcmp(held.title, "上一首") && !strcmp(held.artist, "原歌手"));
        assert(!strcmp(held.state, "starting") && held.position_seconds == 42);
        held = music_status_hold_transition(&held, &empty, &started, 5999);
        assert(!strcmp(held.title, "上一首"));
        xr_music_status_t next = {.state = "playing", .title = "新歌曲"};
        xr_music_status_t switched = music_status_hold_transition(&held, &next, &started, 6000);
        assert(!strcmp(switched.title, "新歌曲") && started == 0);
        held = music_status_hold_transition(&switched, &empty, &started, 7000);
        held = music_status_hold_transition(&held, &empty, &started, 11000);
        assert(!held.title[0] && !strcmp(held.state, empty.state));
    }
}

static void test_native_music_page(void) {
    test_ma_timeout_preserves_fresh_cache();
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
    assert(app_header && navigation_bar);
    open_music_page(NULL);
    assert(music_visible);
    assert(lv_obj_has_flag(app_header, LV_OBJ_FLAG_HIDDEN));
    assert(!lv_obj_has_flag(navigation_bar, LV_OBJ_FLAG_HIDDEN));
    lv_obj_update_layout(music_page);
    assert(lv_obj_get_x(music_page) == 0 && lv_obj_get_y(music_page) == 0);
    assert(lv_obj_get_width(music_page) == 1080 &&
           lv_obj_get_height(music_page) == 1920);
    assert(!lv_obj_has_flag(music_page, LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_has_flag(conversation_page, LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_has_flag(connection_label, LV_OBJ_FLAG_HIDDEN));
    assert(lv_canvas_get_img(music_player_art)->header.cf == LV_IMG_CF_TRUE_COLOR_ALPHA);
    assert(music_title_label && music_status_label && music_volume_slider);
    assert(music_subtitle_label && music_home_state_label);
    assert(music_previous_button && music_next_button && music_toggle_button);
    assert(music_previous_icon && music_next_icon && music_play_icon);
    assert(lv_obj_check_type(music_previous_icon, &lv_canvas_class));
    assert(lv_obj_check_type(music_next_icon, &lv_canvas_class));
    assert(lv_obj_check_type(music_play_icon, &lv_canvas_class));
    test_transport_icons_have_balanced_visual_weight();
    assert(!strcmp(lv_label_get_text(lv_obj_get_child(music_toggle_button, 0)), ""));
    assert(music_elapsed_label && music_duration_label && music_progress_bar);
    assert(lv_obj_check_type(music_progress_bar, &lv_slider_class));
    assert(music_seek_target_seconds(125.5, 522) == 66);
    assert(music_seek_target_seconds(125.5, -20) == 0);
    assert(music_seek_target_seconds(125.5, 1000) == 125);
    assert(music_seek_target_seconds(125.5, 1200) == 125);
    assert(music_seek_target_seconds(180.0, 1000) == 179);
    lv_obj_update_layout(music_page);
    assert(lv_obj_get_x(music_art_frame) == 62);
    assert(lv_obj_get_y(music_art_frame) == 240);
    assert(lv_obj_get_width(music_art_frame) == 956);
    assert(lv_obj_get_height(music_art_frame) == 620);
    assert(lv_obj_get_width(music_player_art) == 956);
    assert(lv_obj_get_height(music_player_art) == 620);
    assert(lv_canvas_get_img(music_player_art)->header.cf == LV_IMG_CF_TRUE_COLOR_ALPHA);
    assert(music_art_loaded);
    assert(music_art_small[110 * 220 + 110].full ==
           music_art_large[310 * 956 + 478].full);
    assert(music_art_small[110 * 220 + 110].ch.alpha == 255);
    assert(music_art_large[(310 * 956) + 478].ch.alpha == 255);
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
    music_current_ma = true;
    xr_music_status_t old_ma = {.state = "playing", .title = "切歌前"};
    uint64_t ma_transition = 0;
    static const char *ma_empty_states[] = {"idle", "starting", "stopped"};
    for (size_t index = 0; index < 3; ++index) {
        xr_music_status_t empty = {0};
        snprintf(empty.state, sizeof(empty.state), "%s", ma_empty_states[index]);
        xr_music_status_t held = music_status_hold_transition(&old_ma, &empty,
                                                              &ma_transition, 1000);
        xr_music_status_t paused_local = {.state = "paused", .title = "本地暂停曲目"};
        bool use_ma = music_status_should_use_ma(&held, &paused_local, true, true);
        assert(use_ma);
        apply_music_status_to_ui(use_ma ? &held : &paused_local);
        assert(!strcmp(lv_label_get_text(music_title_label), "切歌前"));
        assert(!strcmp(lv_label_get_text(music_home_state_label), "正在启动"));
    }
    xr_music_status_t new_ma = {.state = "playing", .title = "切歌后"};
    new_ma = music_status_hold_transition(&old_ma, &new_ma, &ma_transition, 2000);
    apply_music_status_to_ui(&new_ma);
    assert(!strcmp(lv_label_get_text(music_title_label), "切歌后"));
    xr_music_status_t stopped_ma = {.state = "stopped"};
    old_ma = music_status_hold_transition(&new_ma, &stopped_ma, &ma_transition, 3000);
    stopped_ma = music_status_hold_transition(&old_ma, &stopped_ma, &ma_transition, 7000);
    apply_music_status_to_ui(&stopped_ma);
    assert(!strcmp(lv_label_get_text(music_title_label), "还没有选择歌曲"));
    music_current_ma = false;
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
    test_music_seek_suppresses_background_refresh();
    test_seek_status_reuses_same_track_display();
    test_seek_busy_state_only_changes_progress_control();
    test_music_seek_event_is_nonblocking();
    xr_music_status_t completed = {.state = "completed", .title = "晨光",
        .position_seconds = 125.5, .duration_seconds = 125.5,
        .has_position = 1, .has_duration = 1};
    apply_music_status_to_ui(&completed);
    assert(lv_obj_has_state(music_progress_bar, LV_STATE_DISABLED));
    assert(!music_transport_icon_playing);
    assert(strstr(current_music_status, "播放完成") != NULL);
    assert(!strcmp(lv_label_get_text(music_status_label), "播放完成"));
    apply_music_status_to_ui(&now_playing);
    assert(!lv_obj_has_state(music_progress_bar, LV_STATE_DISABLED));
    assert(!strcmp(lv_label_get_text(music_subtitle_label), "小瑞  ·  清晨"));
    music_current_ma = true;
    xr_music_status_t ma_without_artist = {
        .state = "playing", .title = "Friends", .album = "Friends",
        .source = "QQ 音乐",
    };
    set_music_session_display("Friends，正在播放", true);
    set_music_timeline(&ma_without_artist);
    assert(!strcmp(lv_label_get_text(music_subtitle_label), "QQ 音乐"));
    music_current_ma = false;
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
    for (int index = 0; index < 4; ++index)
        assert(navigation_items[index] && navigation_marks[index]);
    assert(lv_obj_get_height(navigation_items[0]) >= 90);
    assert(active_navigation == 3);
    lv_event_send(navigation_items[2], LV_EVENT_CLICKED, NULL);
    assert(settings_visible && active_navigation == 2);
    lv_event_send(navigation_items[3], LV_EVENT_CLICKED, NULL);
    assert(music_visible && active_navigation == 3);
    lv_event_send(navigation_items[0], LV_EVENT_CLICKED, NULL);
    assert(!settings_visible && active_navigation == 0);
    for (int index = 0; index < XR_BEAT_N_BANDS; ++index)
        assert(music_visualizer_bars[index] != NULL &&
               lv_obj_check_type(music_visualizer_bars[index], &lv_line_class));
    assert(XR_MUSIC_VIS_BARS == 64);
    for (int index = XR_BEAT_N_BANDS; index < XR_MUSIC_VIS_BARS; ++index)
        assert(music_visualizer_bars[index] != NULL &&
               lv_obj_check_type(music_visualizer_bars[index], &lv_line_class));
    assert(music_back_button && music_player_heading && music_more_button);
    assert(lv_obj_get_width(music_toggle_button) ==
           lv_obj_get_height(music_toggle_button));
    assert(music_art_large[(310 * 956) + 478].ch.alpha == 255);
    for (int index = 0; index < 4; ++index)
        assert(navigation_icons[index] != NULL);
    assert(standby_overlay && standby_clock_label);
    assert(music_volume_label &&
           !strcmp(lv_label_get_text(music_volume_label), "音量"));
    assert(music_tempo_pill && music_tempo_label);
    uint32_t strong_bands[XR_BEAT_N_BANDS];
    for (int index = 0; index < XR_BEAT_N_BANDS; ++index)
        strong_bands[index] = 230;
    update_music_visualizer(strong_bands, 200, true);
    assert(music_visualizer_levels[32] > 30.0f);
    assert(music_visualizer_points[0][0].x == music_visualizer_points[0][1].x);
    assert(music_visualizer_points[0][0].x < music_visualizer_points[1][0].x);
    xr_beat_frame_t beat = {.beat_seq = 1, .bpm_x10 = 1200, .energy = 190,
                            .bass = 210, .mid = 140, .treble = 90};
    for (int index = 0; index < XR_BEAT_WAVE_N; ++index)
        beat.wave[index] = (index % 2 ? 1 : -1) * (int16_t)(12000 + index * 20);
    update_music_center(&beat, true, 1000);
    assert(strstr(lv_label_get_text(music_tempo_label), "120 BPM"));
    assert(!lv_obj_has_flag(music_tempo_pill, LV_OBJ_FLAG_HIDDEN));
    update_music_center(&beat, false, 1600);
    assert(lv_obj_has_flag(music_tempo_pill, LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_has_flag(music_tempo_label, LV_OBJ_FLAG_HIDDEN));
    const char *screenshot = getenv("XR_UI_TEST_SNAPSHOT");
    if (screenshot) {
        open_music_page(NULL);
        lv_label_set_text(music_status_label, "已连接 · 客厅 + 卧室");
        lv_label_set_text(music_title_label, "夜空中最亮的星");
        lv_label_set_text(music_subtitle_label, "逃跑计划");
        set_music_play_icon(true);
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
        xr_music_status_t preview_status = {
            .state = "playing", .position_seconds = 84,
            .duration_seconds = 252, .has_position = 1, .has_duration = 1,
        };
        snprintf(preview_status.title, sizeof(preview_status.title),
                 "夜空中最亮的星");
        set_music_timeline(&preview_status);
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
    lv_obj_clear_flag(settings_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(settings_page);
    pairing_set_layout(false);
    assert(lv_obj_get_x(pairing_code_label) == 40);
    assert(lv_obj_get_width(pairing_code_label) == 872);
    assert(lv_obj_has_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN));
    pairing_set_layout(true);
    lv_obj_update_layout(settings_page);
    assert(lv_obj_get_x(pairing_code_label) == 290);
    assert(lv_obj_get_width(pairing_code_label) == 620);
    assert(!lv_obj_has_flag(pairing_qr_canvas, LV_OBJ_FLAG_HIDDEN));
    pairing_set_layout(false);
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
    test_ma_empty_transition_sequences();
    xr_music_status_t ma_status = {.state = "playing", .title = "MA 歌曲"};
    xr_music_status_t local_status = {.state = "playing", .title = "旧本地歌曲"};
    assert(!music_status_should_use_ma(&ma_status, &local_status, true, false));
    snprintf(local_status.state, sizeof(local_status.state), "paused");
    assert(music_status_should_use_ma(&ma_status, &local_status, true, false));
    assert(!music_status_should_use_ma(&ma_status, &local_status, false, true));
    xr_music_status_t empty_ma = {.state = "idle"};
    uint64_t held_transition_started = 0;
    xr_music_status_t held_transition = music_status_hold_transition(
        &ma_status, &empty_ma, &held_transition_started, 1000);
    assert(music_status_should_use_ma(&held_transition, &local_status, true, true));
    assert(!music_status_should_use_ma(&held_transition, &local_status, false, true));
    assert(!music_status_should_use_ma(&held_transition, &local_status, true, false));
    snprintf(local_status.state, sizeof(local_status.state), "playing");
    assert(!music_status_should_use_ma(&held_transition, &local_status, true, true));
    ma_status.state[0] = 'i';
    ma_status.state[1] = 'd';
    ma_status.state[2] = 'l';
    ma_status.state[3] = 'e';
    ma_status.state[4] = '\0';
    assert(!music_status_should_use_ma(&ma_status, &local_status, true, true));
    local_status.state[0] = 'i';
    local_status.state[1] = 'd';
    local_status.state[2] = 'l';
    local_status.state[3] = 'e';
    local_status.state[4] = '\0';
    assert(music_status_should_use_ma(&ma_status, &local_status, true, true));
    assert(!music_status_should_use_ma(&ma_status, &local_status, false, true));
    xr_music_status_t previous_ma = {.state = "playing", .title = "刚播的歌",
        .artist = "歌手", .position_seconds = 41.0, .has_position = 1};
    xr_music_status_t transient_ma = {.state = "idle"};
    uint64_t transition_started_ms = 0;
    xr_music_status_t held_ma = music_status_hold_transition(
        &previous_ma, &transient_ma, &transition_started_ms, 1000);
    assert(!strcmp(held_ma.state, "starting"));
    assert(!strcmp(held_ma.title, "刚播的歌"));
    assert(held_ma.position_seconds == 41.0);
    held_ma = music_status_hold_transition(&held_ma, &transient_ma,
                                            &transition_started_ms, 2500);
    assert(!strcmp(held_ma.title, "刚播的歌"));
    held_ma = music_status_hold_transition(&previous_ma, &transient_ma,
                                            &transition_started_ms, 5500);
    assert(!strcmp(held_ma.state, "idle") && !held_ma.title[0]);
    xr_music_status_t next_ma = {.state = "playing", .title = "下一首"};
    held_ma = music_status_hold_transition(&previous_ma, &next_ma,
                                            &transition_started_ms, 6000);
    assert(!strcmp(held_ma.title, "下一首"));
    assert(transition_started_ms == 0);
    xr_music_status_t timeline_status = {.state = "playing", .title = "MA 歌曲",
        .position_seconds = 35.0, .position_updated_at = 1796040910.45,
        .duration_seconds = 269.0, .has_position = 1,
        .has_position_updated_at = 1, .has_duration = 1};
    music_status_advance_position(&timeline_status, 1796040912.20);
    assert(fabs(timeline_status.position_seconds - 36.75) < 0.001);
    snprintf(timeline_status.state, sizeof(timeline_status.state), "paused");
    music_status_advance_position(&timeline_status, 1796040915.20);
    assert(fabs(timeline_status.position_seconds - 36.75) < 0.001);
    assert(xr_display_open(true) == 0);
    if (!strcmp(argv[1], "scroll"))
        test_answer_scroll();
    else if (!strcmp(argv[1], "home-layout"))
        test_home_voice_first_layout();
    else if (!strcmp(argv[1], "settings-scroll"))
        test_settings_stays_inside_navigation_footer();
    else if (!strcmp(argv[1], "library-catalog"))
        test_library_surfaces_track_duration_and_count();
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
