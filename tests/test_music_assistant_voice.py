#!/usr/bin/env python3
"""Behavior tests for routing voice playback commands to Music Assistant."""
import json
import sys
import asyncio
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "board-server" / "pkg"))

from core.utils.music_assistant import (browse, control, create_long_lived_token,
                                        play_media, status_snapshot,
                                        _get_config)  # noqa: E402
from core.utils.snapcast_music import control as route_control, control_async  # noqa: E402


class FakeMAWebSocket:
    def __init__(self, *, many_players=False):
        self.sent = []
        self.responses = []
        self.recv_timeouts = []
        self.many_players = many_players
        self.queue_elapsed_time = 35
        self.queue_elapsed_updated = None
        self.active_queue = None

    def __enter__(self):
        return self

    def __exit__(self, *_args):
        return False

    def close(self):
        return None

    def send(self, raw):
        command = json.loads(raw)
        self.sent.append(command)
        name = command["command"]
        args = command.get("args", {})
        if name == "auth/login":
            result = {"access_token": "ephemeral-test-token"}
        elif name == "auth/token/create":
            result = "long-lived-test-token"
        elif name == "players/all":
            result = [{"player_id": "snap-1", "provider": "snapcast", "name": "小瑞",
                       "available": True, "volume_level": 50}]
            if self.many_players:
                result.append({"player_id": "snap-2", "provider": "snapcast", "name": "客厅", "available": True})
        elif name == "player_queues/all":
            result = [{"queue_id": "snap-1", "player_id": "snap-1", "state": "playing",
                       "current_item": {"name": "晴天", "uri": "qqmusic://track/one",
                                        "duration": 269,
                                        "artists": [{"name": "周杰伦"}],
                                        "album": {"name": "叶惠美"}},
                       "elapsed_time": self.queue_elapsed_time,
                       "elapsed_time_last_updated": self.queue_elapsed_updated,
                       "current_index": 1, "queue_size": 4}]
        elif name == "player_queues/get_active_queue":
            result = self.active_queue or {
                "queue_id": "snap-1", "player_id": "snap-1", "state": "playing",
                "current_item": {"name": "晴天", "uri": "qqmusic://track/one",
                                 "duration": 269,
                                 "artists": [{"name": "周杰伦"}],
                                 "album": {"name": "叶惠美"}},
                "elapsed_time": self.queue_elapsed_time,
                "elapsed_time_last_updated": self.queue_elapsed_updated,
                "current_index": 1, "queue_size": 4,
            }
        elif name == "providers":
            result = [{"instance_id": "qqmusic--account", "domain": "qqmusic", "type": "music", "available": True}]
        elif name == "music/search":
            result = {
                "artists": [], "albums": [], "genres": [],
                "tracks": [
                    {"media_type": "track", "name": "晴天", "uri": "qqmusic://track/1"},
                    {"media_type": "track", "name": "晴天 (现场版)", "uri": "qqmusic://track/2"},
                ],
                "playlists": [], "radio": [], "audiobooks": [],
                "podcasts": [], "sound_effects": [],
            }
        elif name == "music/tracks/library_items":
            result = [{"media_type": "track", "name": "随机曲目", "uri": "qqmusic://track/random"}]
        else:
            result = None
        self.responses.append(json.dumps({"message_id": command["message_id"], "result": result}))

    def recv(self, timeout=None):
        last_command = self.sent[-1]["command"] if self.sent else None
        self.recv_timeouts.append((last_command, timeout))
        if not self.responses:
            raise TimeoutError("no response")
        return self.responses.pop(0)


class MusicAssistantVoiceTests(unittest.TestCase):
    def setUp(self):
        self.conn = SimpleNamespace(config={"plugins": {"music_assistant": {
            "enabled": True, "base_url": "http://ma.local:8095", "player_name": "小瑞"}}})
        self.env = patch.dict("os.environ", {
            "XR_MA_URL": "", "XR_MA_USERNAME": "voice-user", "XR_MA_PASSWORD": "secret",
            "XR_MA_ACCESS_TOKEN": "", "XR_MA_PLAYER_ID": "", "XR_MA_PLAYER_NAME": "",
            "XR_MA_PROVIDER_DOMAIN": "",
            "XR_MA_CREDENTIALS_FILE": "",
        })
        self.env.start()
        self.addCleanup(self.env.stop)
        self.ws = FakeMAWebSocket()
        self.connect = patch("core.utils.music_assistant.websocket_connect", return_value=self.ws)
        self.connect.start()
        self.addCleanup(self.connect.stop)

    def commands(self):
        return [item["command"] for item in self.ws.sent]

    def test_ui_saved_credentials_override_stale_voice_environment(self):
        import tempfile
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "ma-credentials.json"
            path.write_text(json.dumps({
                "base_url": "http://ma-ui.local:8095",
                "access_token": "ui-managed-token",
            }), encoding="utf-8")
            path.chmod(0o600)
            with patch.dict("os.environ", {
                "XR_MA_CREDENTIALS_FILE": str(path),
                "XR_MA_URL": "http://legacy-ma.local:8095",
                "XR_MA_ACCESS_TOKEN": "stale-env-token",
            }):
                config = _get_config(self.conn)
        self.assertEqual(config["url"], "http://ma-ui.local:8095")
        self.assertEqual(config["token"], "ui-managed-token")

    def test_ui_saved_credentials_require_private_file_permissions(self):
        import tempfile
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "ma-credentials.json"
            path.write_text(json.dumps({
                "base_url": "http://ma-ui.local:8095",
                "access_token": "ui-managed-token",
            }), encoding="utf-8")
            path.chmod(0o644)
            with patch.dict("os.environ", {
                "XR_MA_CREDENTIALS_FILE": str(path),
                "XR_MA_URL": "http://legacy-ma.local:8095",
                "XR_MA_ACCESS_TOKEN": "legacy-env-token",
            }):
                config = _get_config(self.conn)
        self.assertEqual(config["url"], "http://legacy-ma.local:8095")
        self.assertEqual(config["token"], "legacy-env-token")

    def test_setup_login_creates_a_named_long_lived_token(self):
        with patch("core.utils.music_assistant.websocket_connect", return_value=self.ws) as connect:
            token = create_long_lived_token("http://ma.local:8095", "setup-user", "setup-pass")
        self.assertEqual(token, "long-lived-test-token")
        self.assertEqual(self.commands(), ["auth/login", "auth", "auth/token/create"])
        self.assertEqual(self.ws.sent[0]["args"]["username"], "setup-user")
        self.assertEqual(self.ws.sent[0]["args"]["password"], "setup-pass")
        self.assertEqual(self.ws.sent[2]["args"], {"name": "小瑞音乐", "is_long_lived": True})
        connect.assert_called_once_with("ws://ma.local:8095/ws", open_timeout=4,
                                        close_timeout=1, max_size=2 * 1024 * 1024)

    def test_named_song_searches_exact_title_and_replaces_ma_queue(self):
        result = control(self.conn, "play", query="晴天")
        self.assertEqual(result, {"ok": True, "response": "正在播放晴天"})
        search = next(c for c in self.ws.sent if c["command"] == "music/search")
        play = next(c for c in self.ws.sent if c["command"] == "player_queues/play_media")
        self.assertEqual(search["args"]["search_query"], "晴天")
        self.assertEqual(play["args"]["queue_id"], "snap-1")
        self.assertEqual(play["args"]["option"], "replace")
        media = play["args"]["media"]
        self.assertEqual(media["uri"] if isinstance(media, dict) else media, "qqmusic://track/1")

    def test_browse_returns_library_tracks_with_pagination(self):
        tracks = browse(self.conn, offset=0, limit=8)
        self.assertEqual([item["name"] for item in tracks], ["随机曲目"])
        request = next(c for c in self.ws.sent
                       if c["command"] == "music/tracks/library_items")
        self.assertEqual(request["args"], {"limit": 8, "offset": 0})

    def test_play_media_adds_exact_library_item_to_ma_queue(self):
        media = {"media_type": "track", "name": "精选歌曲",
                 "uri": "qqmusic://track/picked"}
        result = play_media(self.conn, media)
        self.assertTrue(result["ok"])
        play = next(c for c in self.ws.sent
                    if c["command"] == "player_queues/play_media")
        self.assertEqual(play["args"]["media"], media)

    def test_status_snapshot_exposes_ma_queue_timeline_and_metadata(self):
        result = status_snapshot(self.conn)
        self.assertEqual(result["state"], "playing")
        self.assertEqual(result["title"], "晴天")
        self.assertEqual(result["artist"], "周杰伦")
        self.assertEqual(result["album"], "叶惠美")
        self.assertEqual(result["uri"], "qqmusic://track/one")
        self.assertEqual(result["position_seconds"], 35)
        self.assertEqual(result["duration_seconds"], 269)

    def test_status_snapshot_unwraps_current_queue_item_and_integer_queue_size(self):
        self.ws.responses.clear()
        original_send = self.ws.send

        def send_with_ma_queue_shape(raw):
            command = json.loads(raw)
            if command["command"] in ("player_queues/all",
                                       "player_queues/get_active_queue"):
                self.ws.sent.append(command)
                self.ws.responses.append(json.dumps({
                    "message_id": command["message_id"],
                    "result": [{
                        "queue_id": "snap-1", "player_id": "snap-1",
                        "state": "playing", "elapsed_time": 42.5,
                        "elapsed_time_last_updated": 1700000000.0,
                        "current_index": 3, "items": 446,
                        "current_item": {
                            "name": "CORSAK/马吟吟 - 溯",
                            "duration": 192,
                            "media_item": {
                                "name": "溯", "uri": "qqmusic--acct://track/1",
                                "duration": 192,
                                "artists": [{"name": "CORSAK"}],
                                "album": {"name": "溯 (Reverse)"},
                            },
                        },
                    }],
                }))
                return
            original_send(raw)

        self.ws.send = send_with_ma_queue_shape
        result = status_snapshot(self.conn)
        self.assertEqual(result["title"], "溯")
        self.assertEqual(result["artist"], "CORSAK")
        self.assertEqual(result["album"], "溯 (Reverse)")
        self.assertEqual(result["uri"], "qqmusic--acct://track/1")
        self.assertEqual(result["queue_size"], 446)
        self.assertEqual(result["index"], 3)
        self.assertEqual(result["position_seconds"], 42.5)
        self.assertEqual(result["position_updated_at"], 1700000000.0)

    def test_named_song_accepts_flat_search_results_from_older_api(self):
        self.ws.responses.clear()
        original_send = self.ws.send

        def send_with_flat_search(raw):
            command = json.loads(raw)
            if command["command"] == "music/search":
                self.ws.sent.append(command)
                self.ws.responses.append(json.dumps({
                    "message_id": command["message_id"],
                    "result": [{"media_type": "track", "name": "晴天",
                                "uri": "qqmusic://track/legacy"}],
                }))
                return
            original_send(raw)

        self.ws.send = send_with_flat_search
        result = control(self.conn, "play", query="晴天")
        self.assertTrue(result["ok"])
        play = next(c for c in self.ws.sent if c["command"] == "player_queues/play_media")
        media = play["args"]["media"]
        self.assertEqual(media["uri"] if isinstance(media, dict) else media, "qqmusic://track/legacy")

    def test_explicit_qq_source_limits_search_to_qq_provider(self):
        result = control(self.conn, "play", query="QQ音乐 晴天")
        self.assertTrue(result["ok"])
        search = next(c for c in self.ws.sent if c["command"] == "music/search")
        self.assertEqual(search["args"]["search_query"], "晴天")
        self.assertEqual(search["args"]["providers"], ["qqmusic--account"])

    def test_play_without_title_uses_ma_library(self):
        result = control(self.conn, "play", query="")
        self.assertEqual(result["response"], "正在播放随机曲目")
        library = next(c for c in self.ws.sent
                       if c["command"] == "music/tracks/library_items")
        self.assertEqual(library["args"]["limit"], 100)

    def test_transport_and_volume_commands_target_the_selected_player(self):
        paused = control(self.conn, "pause")
        self.assertEqual(paused["response"], "好，暂停了")
        pause = next(c for c in self.ws.sent if c["command"] == "player_queues/pause")
        self.assertEqual(pause["args"], {"queue_id": "snap-1"})
        volume = control(self.conn, "volume_set", volume=34)
        self.assertEqual(volume["response"], "音量调到34%了")
        set_volume = next(c for c in self.ws.sent if c["command"] == "players/cmd/volume_set")
        self.assertEqual(set_volume["args"], {"player_id": "snap-1", "volume_level": 34})

    def test_previous_from_middle_of_track_skips_to_previous_track(self):
        result = control(self.conn, "previous")
        self.assertTrue(result["ok"])
        previous_commands = [c for c in self.ws.sent
                             if c["command"] == "players/cmd/previous"]
        # MA's first previous press restarts the current item after playback
        # has progressed; the second press performs the requested track skip.
        self.assertEqual(len(previous_commands), 2)
        self.assertTrue(all(c["args"] == {"player_id": "snap-1"}
                            for c in previous_commands))

    def test_previous_uses_updated_elapsed_time_at_restart_boundary(self):
        self.ws.queue_elapsed_time = 4.8
        self.ws.queue_elapsed_updated = 98.0
        with patch("core.utils.music_assistant.time.time", return_value=100.0):
            result = control(self.conn, "previous")
        self.assertTrue(result["ok"])
        previous_commands = [c for c in self.ws.sent
                             if c["command"] == "players/cmd/previous"]
        self.assertEqual(len(previous_commands), 2)

    def test_next_routes_through_player_to_the_current_active_queue(self):
        self.ws.active_queue = {
            "queue_id": "synced-room-queue", "state": "playing",
            "current_index": 1, "items": 4,
            "current_item": {"name": "正在播放的曲目"},
        }

        result = control(self.conn, "next")

        self.assertTrue(result["ok"])
        next_commands = [c for c in self.ws.sent
                         if c["command"] == "players/cmd/next"]
        self.assertEqual(len(next_commands), 1)
        self.assertEqual(next_commands[0]["args"], {"player_id": "snap-1"})
        self.assertNotIn("player_queues/next", self.commands())

    def test_transport_and_relative_volume_confirmations_are_short_and_specific(self):
        expected = {
            "resume": "好，继续播放",
            "stop": "好，音乐停了",
            "next": "好，切到下一首了",
            "previous": "好，切到上一首了",
            "volume_up": "音量调大了",
            "volume_down": "音量调小了",
        }
        for action, response in expected.items():
            with self.subTest(action=action):
                result = control(self.conn, action)
                self.assertTrue(result["ok"])
                self.assertEqual(result["response"], response)
        self.assertIn("players/cmd/next", self.commands())
        self.assertIn("players/cmd/previous", self.commands())

    def test_relative_volume_changes_by_fifteen_percentage_points(self):
        for action, expected in (("volume_up", 65), ("volume_down", 35)):
            with self.subTest(action=action):
                self.ws = FakeMAWebSocket()
                self.connect = patch("core.utils.music_assistant.websocket_connect",
                                     return_value=self.ws)
                self.connect.start()
                self.addCleanup(self.connect.stop)
                result = control(self.conn, action)

                self.assertTrue(result["ok"])
                set_volume = next(c for c in self.ws.sent
                                  if c["command"] == "players/cmd/volume_set")
                self.assertEqual(set_volume["args"], {
                    "player_id": "snap-1", "volume_level": expected})

    def test_async_control_runs_ma_request_off_the_calling_loop(self):
        result = asyncio.run(control_async(self.conn, "next"))
        self.assertEqual(result["response"], "好，切到下一首了")
        self.assertIn("players/cmd/next", self.commands())

    def test_status_marks_a_current_track_active(self):
        result = control(self.conn, "status")
        self.assertTrue(result["active"])
        self.assertEqual(result["state"], "playing")

    def test_route_prefers_ma_only_when_enabled(self):
        with patch("core.utils.music_assistant.control", return_value={"ok": True}) as ma:
            result = route_control(self.conn, "next")
        self.assertEqual(result, {"ok": True})
        ma.assert_called_once()

    def test_route_prefers_active_qplay_session_over_music_assistant(self):
        self.conn.config["plugins"]["qplay"] = {"enabled": True}
        expected = {"ok": True, "active": True, "response": "好，暂停了"}
        with patch("core.utils.qplay_control.control_if_active", return_value=expected) as qplay, \
             patch("core.utils.music_assistant.control") as ma:
            result = route_control(self.conn, "pause")
        self.assertEqual(result, expected)
        qplay.assert_called_once_with(self.conn, "pause", query=None, volume=None)
        ma.assert_not_called()

    def test_missing_credentials_fails_without_connecting(self):
        with patch.dict("os.environ", {"XR_MA_USERNAME": "", "XR_MA_PASSWORD": ""}):
            self.connect.stop()
            with patch("core.utils.music_assistant.websocket_connect") as connect:
                result = control(self.conn, "pause")
        self.assertFalse(result["ok"])
        self.assertIn("登录信息", result["error"])
        connect.assert_not_called()

    def test_invalid_url_is_rejected(self):
        self.conn.config["plugins"]["music_assistant"]["base_url"] = "http://user:pass@ma.local:8095"
        result = control(self.conn, "pause")
        self.assertFalse(result["ok"])
        self.assertIn("地址无效", result["error"])

    def test_play_media_uses_extended_timeout_for_cold_stream_startup(self):
        track = {"media_type": "track", "name": "悲鸣海", "uri": "library://track/2"}
        result = play_media(self.conn, track)
        self.assertTrue(result["ok"])
        timeouts = dict(self.ws.recv_timeouts)
        self.assertLessEqual(timeouts["players/all"], 4.0)
        self.assertGreater(timeouts["player_queues/play_media"], 8.0)

    def test_voice_play_uses_extended_timeouts_for_search_and_play_media(self):
        result = control(self.conn, "play", query="晴天")
        self.assertTrue(result["ok"])
        timeouts = dict(self.ws.recv_timeouts)
        self.assertLessEqual(timeouts["players/all"], 4.0)
        self.assertGreater(timeouts["music/search"], 6.0)
        self.assertGreater(timeouts["player_queues/play_media"], 8.0)

    def test_status_snapshot_reuses_authenticated_websocket_and_recovers_on_drop(self):
        first = status_snapshot(self.conn)
        second = status_snapshot(self.conn)
        self.assertTrue(first["ok"])
        self.assertTrue(second["ok"])
        self.assertEqual(sum(1 for c in self.ws.sent if c["command"] == "auth"), 1)

        # Simulate idle disconnect on the cached socket; next call must reconnect.
        original_send = self.ws.send
        def fail_once(raw):
            self.ws.send = original_send
            raise ConnectionResetError("peer closed idle socket")
        self.ws.send = fail_once
        third = status_snapshot(self.conn)
        self.assertTrue(third["ok"])
        self.assertEqual(sum(1 for c in self.ws.sent if c["command"] == "auth"), 2)

    def test_select_player_prefers_loopback_snapcast_when_multiple_idle_boards_connected(self):
        from core.utils.music_assistant import _select_player

        class FakeMA:
            def command(self, name, args=None):
                if name == "players/all":
                    return [
                        {"player_id": "ma_peer", "name": "rk3562-buildroot",
                         "provider": "snapcast", "available": True,
                         "device_info": {"ip_address": "192.0.2.41"}},
                        {"player_id": "ma_local", "name": "rk3562-buildroot",
                         "provider": "snapcast", "available": True,
                         "device_info": {"ip_address": "127.0.0.1"}},
                    ]
                if name == "player_queues/all":
                    return [
                        {"queue_id": "ma_peer", "player_id": "ma_peer", "state": "idle"},
                        {"queue_id": "ma_local", "player_id": "ma_local", "state": "idle"},
                    ]
                if name == "player_queues/get_active_queue":
                    return {"queue_id": args["player_id"], "state": "idle"}
                return []

        player, queue = _select_player(FakeMA(), {"player_id": "", "player_name": ""})
        self.assertEqual(player["player_id"], "ma_local")
        self.assertEqual(queue["queue_id"], "ma_local")

    def test_seek_shuffle_and_repeat_commands_route_to_ma_queue(self):
        seek_res = control(self.conn, "seek", position_seconds=42)
        self.assertTrue(seek_res["ok"])
        seek_cmd = next(c for c in self.ws.sent if c["command"] == "player_queues/seek")
        self.assertEqual(seek_cmd["args"]["position"], 42)

        shuf_res = control(self.conn, "shuffle_toggle")
        self.assertTrue(shuf_res["ok"])
        self.assertTrue(shuf_res["shuffle_enabled"])
        shuf_cmd = next(c for c in self.ws.sent if c["command"] == "player_queues/shuffle")
        self.assertTrue(shuf_cmd["args"]["shuffle_enabled"])

        rep_res = control(self.conn, "repeat_cycle")
        self.assertTrue(rep_res["ok"])
        self.assertEqual(rep_res["repeat_mode"], "all")
        rep_cmd = next(c for c in self.ws.sent if c["command"] == "player_queues/repeat")
        self.assertEqual(rep_cmd["args"]["repeat_mode"], "all")


if __name__ == "__main__":
    unittest.main()
