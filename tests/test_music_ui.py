#!/usr/bin/env python3
"""HTTP/UI smoke tests for the local Snapcast music controller."""
import json
import copy
import base64
import sys
import threading
import tempfile
import subprocess
import time
import unittest
from unittest import mock
import urllib.request
import urllib.error
from types import SimpleNamespace
from http.server import ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "snapcast_center"))

from music_session import MusicSession  # noqa: E402
from music_library import MusicLibraryError  # noqa: E402
from server import (Handler, _rotate_pairing_from_screen, _sync_pairing_display,
                    create_loopback_voice_server, is_loopback_bind,
                    normalize_host)  # noqa: E402
import server as music_server_module  # noqa: E402
from pairing_auth import PairingAuth  # noqa: E402
from music_collections import MusicCollections  # noqa: E402
from music_assistant_catalog import MusicAssistantCatalog  # noqa: E402
from snapcast_control import SnapcastClient  # noqa: E402
from test_snapcast_control import FakeTransport, STATUS  # noqa: E402


class MutableVolumeTransport(FakeTransport):
    def __init__(self):
        super().__init__()
        self.status = copy.deepcopy(STATUS)

    def __call__(self, method, params):
        self.calls.append((method, params))
        if method == "Server.GetStatus":
            return self.status
        if method == "Client.SetVolume":
            player_id = params["id"]
            for group in self.status["server"]["groups"]:
                for player in group["clients"]:
                    if player["id"] == player_id:
                        player["config"]["volume"] = params["volume"]
            return "ok"
        return "ok"


class FakeLibrary:
    def __init__(self):
        self.track = {"id": "a" * 20, "title": "sample.wav", "relative_path": "private/path.wav",
                      "size_bytes": 4096, "duration_seconds": 1.0,
                      "artist": "小瑞", "album": "测试专辑"}
        self.started = []
        self.seek_positions = []
        self.stopped = []
        self.paused = []
        self.resumed = []
        self.ended = []
        self.position_seconds = 0.55
        self.uploaded = []
        self.deleted = []

    def list_tracks(self):
        return [self.track]

    def get_track(self, track_id):
        if track_id != self.track["id"]:
            raise MusicLibraryError("unknown track")
        return self.track, Path(self.track["relative_path"])

    def start(self, track_id, position_seconds=0.0):
        if track_id != self.track["id"]:
            raise MusicLibraryError("unknown track")
        self.started.append(track_id)
        self.seek_positions.append(position_seconds)
        return self.track

    def start_radio(self, track_id, url, source=None):
        self.started.append((track_id, url))
        return source or f"pipe:///tmp/{track_id.replace(':', '-')}.pcm?name=radio-test"

    def source_uri(self, track_id):
        return f"pipe:///tmp/{track_id}.pcm?name=music-{track_id}"

    def sync_sessions(self, _sessions):
        ended, self.ended = self.ended, []
        return ended

    def stop(self, track_id):
        self.stopped.append(track_id)

    def pause(self, track_id):
        self.paused.append(track_id)

    def resume(self, track_id):
        self.resumed.append(track_id)

    def position(self, _track_id):
        return self.position_seconds

    def duration(self, track_id):
        return self.get_track(track_id)[0]["duration_seconds"]

    def import_upload(self, filename, chunks, size_bytes):
        payload = b"".join(chunks)
        self.uploaded.append((filename, payload, size_bytes))
        track = {"id": "b" * 20, "title": filename, "size_bytes": size_bytes,
                 "duration_seconds": 2.0, "relative_path": "uploads/opaque.wav"}
        self.track = track
        return track

    def upload_usage(self):
        return {"used_bytes": sum(row[2] for row in self.uploaded),
                "max_bytes": 512 * 1024 * 1024, "available_bytes": 500 * 1024 * 1024}

    def delete_upload(self, track_id):
        if track_id != self.track["id"] or not self.track["relative_path"].startswith("uploads/"):
            raise MusicLibraryError("只能删除手机上传的曲目")
        self.deleted.append(track_id)
        return self.upload_usage()


class FakeMusicAssistantCatalog:
    def __init__(self):
        self.played = []
        self.controls = []
        self.status_calls = 0
        self.active = False

    def library(self, query="", offset=0, limit=24):
        tracks = [{"id": "qqmusic://track/one", "title": "晴天",
                   "artist": "周杰伦", "album": "叶惠美", "duration": 269},
                  {"id": "netease://track/two", "title": "稻香",
                   "artist": "周杰伦", "album": "魔杰座", "duration": 223}]
        if query:
            tracks = [track for track in tracks
                      if query.casefold() in track["title"].casefold()
                      or query.casefold() in track["artist"].casefold()]
        return {"tracks": tracks[offset:offset + limit], "total": len(tracks)}

    def play(self, uri):
        self.played.append(uri)
        self.active = True
        return {"ok": True, "response": "正在播放晴天"}

    def playlists(self, offset=0, limit=24):
        items = [{"id": "library://playlist/9", "title": "我喜欢",
                  "artist": "QQ 音乐歌单", "album": "点击查看曲目",
                  "format": "playlist", "source": "QQ 音乐", "duration_seconds": 0}]
        return {"tracks": items[offset:offset + limit], "total": len(items),
                "has_more": False}

    def playlist_tracks(self, playlist_uri, page=0, limit=24):
        self.last_playlist_uri = playlist_uri
        tracks = [{"id": "qqmusic://track/one", "title": "晴天",
                   "artist": "周杰伦", "album": "叶惠美",
                   "source": "QQ 音乐", "duration_seconds": 269}]
        return {"tracks": tracks[:limit], "total": len(tracks), "has_more": False}

    def control(self, action, volume=None):
        self.controls.append((action, volume))
        if action == "stop":
            self.active = False
        return {"ok": True, "response": "暂停了"}

    def status(self):
        self.status_calls += 1
        return {"ok": True, "queue": {
            "state": "playing" if self.active else "idle",
            "current_title": "晴天" if self.active else "",
            "current_track_id": "qqmusic://track/one" if self.active else None,
            "current_artist": "周杰伦" if self.active else "",
            "current_album": "叶惠美" if self.active else "",
            "position_seconds": 35 if self.active else None,
            "duration_seconds": 269 if self.active else None,
            "index": 1 if self.active else 0,
            "queue_size": 4 if self.active else 0}}


class ExpiredTokenMusicAssistantCatalog(FakeMusicAssistantCatalog):
    def library(self, query="", offset=0, limit=24):
        raise RuntimeError("Music Assistant: The access token is invalid or has expired.")


class MusicUiHttpTests(unittest.TestCase):
    def setUp(self):
        self.tempdir = tempfile.TemporaryDirectory()
        self.addCleanup(self.tempdir.cleanup)
        self.httpd = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.session_state_file = Path(self.tempdir.name) / "sessions.json"
        self.transport = MutableVolumeTransport()
        self.httpd.session = MusicSession(SnapcastClient(transport=self.transport),
                                         state_file=self.session_state_file)
        self.httpd.library = FakeLibrary()
        self.httpd.ma_catalog = FakeMusicAssistantCatalog()
        self.httpd.voice_ui_socket = "/tmp/fake-voice.sock"
        self.httpd.music_queue = Handler._empty_queue()
        self.httpd.music_queue_lock = threading.RLock()
        self.httpd.queue_state_file = Path(self.tempdir.name) / "queue.json"
        self.httpd.collections = MusicCollections(Path(self.tempdir.name) / "collections.json")
        self.httpd.music_active_file = Path(self.tempdir.name) / "music.active"
        self.httpd.pairing_auth = None
        self.thread = threading.Thread(target=self.httpd.serve_forever, daemon=True)
        self.thread.start()
        self.base = f"http://127.0.0.1:{self.httpd.server_address[1]}"

    def tearDown(self):
        self.httpd.shutdown()
        self.httpd.server_close()
        self.thread.join(timeout=2)

    def test_paired_browser_ma_controls_are_served_by_main_music_ui(self):
        pairing = PairingAuth(Path(self.tempdir.name) / "browser-pair-state.json",
                              Path(self.tempdir.name) / "browser-pair-code.json")
        paired = pairing.pair(pairing.code, "test browser", "127.0.0.1")
        self.httpd.pairing_auth = pairing
        unpaired_request = urllib.request.Request(
            self.base + "/api/ma/control",
            data=json.dumps({"action": "next"}).encode(),
            headers={"Content-Type": "application/json"}, method="POST")
        with self.assertRaises(urllib.error.HTTPError) as raised:
            urllib.request.urlopen(unpaired_request, timeout=2)
        self.assertEqual(raised.exception.code, 401)
        self.assertEqual(self.httpd.ma_catalog.controls, [])

        request = urllib.request.Request(
            self.base + "/api/ma/control",
            data=json.dumps({"action": "next"}).encode(),
            headers={"Content-Type": "application/json",
                     "Cookie": f"XiaoruiSession={paired['token']}"}, method="POST")
        with urllib.request.urlopen(request, timeout=2) as response:
            payload = json.loads(response.read())
        self.assertTrue(payload["ok"])
        self.assertEqual(self.httpd.ma_catalog.controls, [("next", None)])

        play_request = urllib.request.Request(
            self.base + "/api/ma/play",
            data=json.dumps({"uri": "qqmusic://track/one"}).encode(),
            headers={"Content-Type": "application/json",
                     "Cookie": f"XiaoruiSession={paired['token']}"}, method="POST")
        with urllib.request.urlopen(play_request, timeout=2) as response:
            play_payload = json.loads(response.read())
        self.assertTrue(play_payload["ok"])
        self.assertEqual(self.httpd.ma_catalog.played, ["qqmusic://track/one"])

        invalid_request = urllib.request.Request(
            self.base + "/api/ma/control", data=b"[]",
            headers={"Content-Type": "application/json",
                     "Cookie": f"XiaoruiSession={paired['token']}"}, method="POST")
        with self.assertRaises(urllib.error.HTTPError) as raised:
            urllib.request.urlopen(invalid_request, timeout=2)
        self.assertEqual(raised.exception.code, 400)
        self.assertEqual(self.httpd.ma_catalog.controls, [("next", None)])

    def test_serves_player_ui(self):
        with urllib.request.urlopen(self.base + "/", timeout=2) as response:
            page = response.read().decode("utf-8")
        self.assertIn("小瑞音乐", page)
        self.assertIn('rel="manifest" href="/manifest.webmanifest"', page)
        self.assertIn('id="install-panel"', page)
        self.assertIn('role="tablist" aria-label="主导航"', page)
        for page_id in ("play", "library", "devices", "radio", "settings"):
            self.assertIn(f'id="tab-{page_id}"', page)
            self.assertIn(f'id="page-{page_id}"', page)
        self.assertIn("localStorage.setItem('xiaorui-music-page',page)", page)
        self.assertIn("switchPage('play')", page)
        self.assertIn('id="install-app" class="primary">添加到手机主屏幕', page)
        self.assertIn("Safari：点底部", page)
        self.assertIn('id="pairing-qr"', page)
        self.assertIn('id="ma-connection-panel"', page)
        self.assertIn('id="ma-username" type="text"', page)
        self.assertIn('id="ma-password" type="password"', page)
        self.assertNotIn('id="ma-access-token"', page)
        self.assertIn("密码只用于本次连接", page)
        self.assertIn("立即播放", page)
        self.assertIn("session.pause", page)
        self.assertIn("toggleOp=s.state", page)
        self.assertNotIn('id="queue-pause"', page)
        self.assertNotIn('id="queue-resume"', page)
        self.assertIn('id="select-all-tracks"', page)
        self.assertIn('id="library-pagination"', page)
        self.assertIn('id="library-prev"', page)
        self.assertIn('id="library-next"', page)
        self.assertIn("const LIBRARY_PAGE_SIZE=20,MAX_QUEUE_TRACKS=20", page)
        self.assertIn("function renderLibraryPage()", page)
        self.assertIn('id="library-source-local"', page)
        self.assertIn('id="library-source-ma"', page)
        self.assertIn('id="ma-playback-card"', page)
        self.assertIn("async function loadMaLibrary()", page)
        self.assertIn("async function loadMaStatus(force=false)", page)
        self.assertIn("maControlError=''", page)
        self.assertIn("控制失败：${e.message}", page)
        self.assertNotIn("maPlayback.error=e.message", page)
        self.assertIn("maStatusRefreshQueued=true", page)
        self.assertIn("loadMaStatus(true);", page)
        self.assertIn("function maStatusNeedsRetry()", page)
        self.assertIn("function maOwnsQueue()", page)
        self.assertIn("return !localActive&&maIsActive()", page)
        self.assertIn("maStatusInFlight||!!maPlayback.error||!maPlayback.queue", page)
        self.assertIn("if(maOwnsQueue())return maControl('next')", page)
        self.assertIn("if(maOwnsQueue())return maControl('previous')", page)
        self.assertIn("无法确认当前播放来源", page)
        self.assertIn("function renderMaPlayback()", page)
        self.assertIn("/api/ma/library?", page)
        self.assertIn("/api/ma/status", page)
        self.assertIn("queue.current_track_id", page)
        self.assertIn("队列最多选择 ${MAX_QUEUE_TRACKS} 首", page)
        self.assertIn("全选本页", page)
        self.assertIn("播放勾选队列", page)
        self.assertIn('id="select-all-players"', page)
        self.assertIn('id="clear-player-selection"', page)
        self.assertIn('id="player-selection-status"', page)
        self.assertIn("已选 ${selected}/${online.length} 台在线设备", page)
        self.assertIn("button:focus-visible", page)
        self.assertIn("下一首", page)
        self.assertIn('id="queue-retry"', page)
        self.assertIn("queue.retry", page)
        self.assertIn('id="queue-previous"', page)
        self.assertIn("queue.jump", page)
        self.assertIn("queue.remove", page)
        self.assertIn('id="connection-banner"', page)
        self.assertIn("const CONTROLLER_FAILURE_THRESHOLD=3", page)
        self.assertIn("页面保留最近状态并自动重试", page)
        self.assertIn("Music Assistant 状态暂不可用，无法确认当前是否在播放", page)
        self.assertIn("以下为最近一次读取结果，正在重试", page)
        self.assertIn("navigator.mediaSession", page)
        self.assertIn("正在播放", page)
        self.assertIn("const visible=sessions.filter(s=>['playing','paused','starting','unknown'].includes(s.state)", page)
        self.assertIn("async function cleanupOrphanSessions(sessions,queue)", page)
        self.assertIn("session.state!=='unknown'||(session.players||[]).length", page)
        self.assertNotIn("清理旧会话", page)
        self.assertIn("启播时不会自动限幅或修改音量", page)
        self.assertNotIn("安全音量上限", page)
        self.assertNotIn("volume-dialog", page)
        self.assertIn('id="upload-audio"', page)
        self.assertIn("/api/upload?filename=", page)
        self.assertIn("上传并播放", page)
        self.assertIn("删除上传", page)
        self.assertIn("512 MB", page)
        self.assertIn("library.delete_upload", page)
        self.assertIn('id="voice-volume"', page)
        self.assertIn("本机“我在”、回答和提示音", page)
        self.assertIn("统一音乐音量", page)
        self.assertEqual(page.count('class="volume-control"'), 2)
        self.assertIn("grid-template-columns:7em minmax(0,1fr) 3.5em", page)
        self.assertIn('for="bulk-volume"', page)
        self.assertIn('for="voice-volume"', page)
        self.assertIn('id="radio-presets"', page)
        self.assertIn("const CNR_PRESETS=", page)
        self.assertIn('id="radio-search"', page)
        self.assertIn('id="radio-now"', page)
        self.assertIn('id="radio-select-players"', page)
        self.assertIn("async function playRadioStation(station)", page)
        self.assertIn("添加并播放", page)
        self.assertIn("已收藏", page)
        self.assertIn("播放控制和音量在“播放”和“设备”页面统一管理", page)
        for station in ("中国之声", "经济之声", "音乐之声", "经典音乐广播", "文艺之声"):
            self.assertIn(station, page)
        self.assertIn("添加自定义电台", page)
        self.assertIn("text.textContent='音乐音量'", page)

    def test_voice_gain_endpoint_is_separate_and_validated(self):
        original_get, original_set = music_server_module.get_voice_gain, music_server_module.set_voice_gain
        self.addCleanup(setattr, music_server_module, "get_voice_gain", original_get)
        self.addCleanup(setattr, music_server_module, "set_voice_gain", original_set)
        saved = {"gain": 40}
        music_server_module.get_voice_gain = lambda path: saved["gain"]

        def set_gain(path, gain):
            if isinstance(gain, bool) or not isinstance(gain, int) or not 10 <= gain <= 100:
                raise music_server_module.VoiceVolumeError("语音音量必须是 10 到 100 的整数")
            saved["gain"] = gain
            return gain

        music_server_module.set_voice_gain = set_gain
        with urllib.request.urlopen(self.base + "/api/voice-volume", timeout=2) as response:
            self.assertEqual(json.loads(response.read())["gain"], 40)
        request = urllib.request.Request(self.base + "/api/voice-volume", data=b'{"gain":32}',
                                         method="POST", headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=2) as response:
            self.assertEqual(json.loads(response.read())["gain"], 32)
        request = urllib.request.Request(self.base + "/api/voice-volume", data=b'{"gain":101}',
                                         method="POST", headers={"Content-Type": "application/json"})
        with self.assertRaises(urllib.error.HTTPError) as raised:
            urllib.request.urlopen(request, timeout=2)
        self.assertEqual(raised.exception.code, 400)
        self.assertEqual(saved["gain"], 32)

    def test_upload_endpoint_streams_file_and_returns_library_track(self):
        payload = b"fake audio body"
        request = urllib.request.Request(
            self.base + "/api/upload?filename=%E6%B5%8B%E8%AF%95.wav", data=payload,
            method="POST", headers={"Content-Type": "application/octet-stream"})
        with urllib.request.urlopen(request, timeout=2) as response:
            result = json.loads(response.read())
            self.assertEqual(response.status, 201)
        self.assertTrue(result["ok"])
        self.assertEqual(result["track"]["id"], "b" * 20)
        self.assertEqual(self.httpd.library.uploaded, [("测试.wav", payload, len(payload))])

    def test_upload_endpoint_rejects_non_audio_content_type(self):
        request = urllib.request.Request(self.base + "/api/upload?filename=x.wav", data=b"body",
                                         method="POST", headers={"Content-Type": "text/plain"})
        with self.assertRaises(Exception) as raised:
            urllib.request.urlopen(request, timeout=2)
        self.assertEqual(getattr(raised.exception, "code", None), 415)

    def test_upload_endpoint_enforces_size_limit_before_reading_body(self):
        from music_library import MAX_UPLOAD_BYTES
        request = urllib.request.Request(self.base + "/api/upload?filename=x.wav", data=b"x",
                                         method="POST", headers={"Content-Type": "application/octet-stream"})
        request.add_header("Content-Length", str(MAX_UPLOAD_BYTES + 1))
        with self.assertRaises(Exception) as raised:
            urllib.request.urlopen(request, timeout=2)
        self.assertEqual(getattr(raised.exception, "code", None), 413)
        self.assertEqual(self.httpd.library.uploaded, [])

    def test_serves_installable_mobile_app_assets(self):
        cases = {
            "/manifest.webmanifest": ("application/manifest+json", '"display": "standalone"'),
            "/service-worker.js": ("text/javascript", 'xiaorui-music-shell-v15'),
            "/icon.svg": ("image/svg+xml", "<svg"),
            "/icon-192.png": ("image/png", ""),
            "/icon-512.png": ("image/png", ""),
        }
        for path, (content_type, expected) in cases.items():
            with self.subTest(path=path):
                with urllib.request.urlopen(self.base + path, timeout=2) as response:
                    raw = response.read()
                    body = raw.decode("utf-8") if not path.endswith(".png") else ""
                    self.assertIn(content_type, response.headers.get("Content-Type", ""))
                    if expected:
                        self.assertIn(expected, body)
                    if path.startswith("/icon-"):
                        self.assertTrue(raw.startswith(b"\x89PNG\r\n\x1a\n"))
                    if path == "/service-worker.js":
                        self.assertEqual(response.headers.get("Service-Worker-Allowed"), "/")

    def test_protects_music_ui_with_http_basic_auth_when_enabled(self):
        self.httpd.music_access_password = b"0123456789abcdef01234567"
        with self.assertRaises(Exception) as raised:
            urllib.request.urlopen(self.base + "/", timeout=2)
        self.assertEqual(getattr(raised.exception, "code", None), 401)
        self.assertIn("WWW-Authenticate", raised.exception.headers)

        token = base64.b64encode(b"xiaorui:0123456789abcdef01234567").decode("ascii")
        req = urllib.request.Request(self.base + "/",
                                     headers={"Authorization": "Basic " + token})
        with urllib.request.urlopen(req, timeout=2) as response:
            self.assertIn("小瑞音乐", response.read().decode("utf-8"))

    def test_auth_rejects_wrong_password(self):
        self.httpd.music_access_password = b"0123456789abcdef01234567"
        token = base64.b64encode(b"xiaorui:wrong-password").decode("ascii")
        req = urllib.request.Request(self.base + "/api/state",
                                     headers={"Authorization": "Basic " + token})
        with self.assertRaises(Exception) as raised:
            urllib.request.urlopen(req, timeout=2)
        self.assertEqual(getattr(raised.exception, "code", None), 401)

    def test_pairing_issues_cookie_and_paired_browser_can_revoke(self):
        self.httpd.pairing_auth = PairingAuth(Path(self.tempdir.name) / "pair-state.json",
                                              Path(self.tempdir.name) / "pair-code.json")
        self.httpd.music_public_url = "https://xiaorui-music.local:8765"
        with urllib.request.urlopen(self.base + "/api/pairing/status", timeout=2) as response:
            status = json.loads(response.read())
        self.assertTrue(status["enabled"])
        self.assertTrue(status["local"])
        self.assertEqual(len(status["code"]), 8)
        self.assertEqual(status["public_url"], self.httpd.music_public_url)
        code = status["code"]

        request = urllib.request.Request(self.base + "/api/pair", data=json.dumps({
            "code": code, "name": "Test phone"}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=2) as response:
            paired = json.loads(response.read())
            cookie = response.headers.get("Set-Cookie")
        cookie_header = cookie.split(";", 1)[0]
        self.assertTrue(paired["ok"])
        self.assertIn("HttpOnly", cookie)
        self.assertIn("SameSite=Strict", cookie)
        self.assertNotIn("token", json.dumps(paired))

        devices_request = urllib.request.Request(self.base + "/api/pairing/devices",
                                                 headers={"Cookie": cookie_header})
        with urllib.request.urlopen(devices_request, timeout=2) as response:
            devices = json.loads(response.read())
        self.assertEqual(devices["devices"][0]["name"], "Test phone")
        request = urllib.request.Request(self.base + "/api/pairing/revoke", data=json.dumps({
            "device_id": paired["device_id"]}).encode(), method="POST",
            headers={"Content-Type": "application/json", "Cookie": cookie_header})
        with urllib.request.urlopen(request, timeout=2) as response:
            self.assertTrue(json.loads(response.read())["ok"])
        state_request = urllib.request.Request(self.base + "/api/state",
                                               headers={"Cookie": cookie_header})
        with self.assertRaises(Exception) as raised:
            urllib.request.urlopen(state_request, timeout=2)
        self.assertEqual(getattr(raised.exception, "code", None), 401)

    def test_unpaired_browser_can_load_pairing_shell_but_not_music_api(self):
        self.httpd.pairing_auth = PairingAuth(Path(self.tempdir.name) / "pair-state.json",
                                              Path(self.tempdir.name) / "pair-code.json")
        with urllib.request.urlopen(self.base + "/?pair=12345678", timeout=2) as response:
            page = response.read().decode("utf-8")
        self.assertIn('id="pair-dialog"', page)
        self.assertIn('id="pair-code-input"', page)
        self.assertIn("new URLSearchParams(location.search).get('pair')", page)
        self.assertIn("已从二维码读取一次性配对码", page)

        request = urllib.request.Request(self.base + "/api/state")
        with self.assertRaises(Exception) as raised:
            urllib.request.urlopen(request, timeout=2)
        self.assertEqual(getattr(raised.exception, "code", None), 401)

    def test_loopback_can_generate_pair_code_before_pairing(self):
        self.httpd.pairing_auth = PairingAuth(Path(self.tempdir.name) / "pair-state.json",
                                              Path(self.tempdir.name) / "pair-code.json")
        request = urllib.request.Request(self.base + "/api/pairing/rotate", data=b"{}",
                                         method="POST", headers={
                                             "Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=2) as response:
            rotated = json.loads(response.read())
        self.assertTrue(rotated["ok"])
        self.assertEqual(len(rotated["code"]), 8)

    def test_board_screen_pairing_info_and_rotation_request(self):
        state = Path(self.tempdir.name) / "pair-state.json"
        code_file = Path(self.tempdir.name) / "pair-code.json"
        info_file = Path(self.tempdir.name) / "pairing-display.txt"
        request_file = Path(self.tempdir.name) / "pairing-rotate.request"
        pairing = PairingAuth(state, code_file)
        server = SimpleNamespace(pairing_auth=pairing,
                                 pairing_display_file=info_file,
                                 pairing_rotate_request_file=request_file,
                                 music_public_url="https://speaker.local:8765",
                                 pairing_display_value=None)
        _sync_pairing_display(server)
        lines = info_file.read_text(encoding="utf-8").splitlines()
        self.assertEqual(lines[0], "https://speaker.local:8765")
        self.assertEqual(lines[1], pairing.code)
        self.assertGreater(float(lines[2]), 0)
        self.assertEqual(info_file.stat().st_mode & 0o777, 0o600)

        request_file.write_text("rotate\n", encoding="ascii")
        _rotate_pairing_from_screen(server)
        self.assertFalse(request_file.exists())
        rotated = info_file.read_text(encoding="utf-8").splitlines()
        self.assertNotEqual(rotated[1], lines[1])

    def test_pairing_qr_contains_public_url_and_one_time_code(self):
        self.httpd.pairing_auth = PairingAuth(Path(self.tempdir.name) / "pair-state.json",
                                              Path(self.tempdir.name) / "pair-code.json")
        self.httpd.music_public_url = "https://speaker.local:8765"
        code = self.httpd.pairing_auth.code
        with urllib.request.urlopen(self.base + "/api/pairing/qr?v=1", timeout=2) as response:
            svg = response.read().decode("utf-8")
        self.assertIn("image/svg+xml", response.headers.get("Content-Type", ""))
        self.assertIn("<svg", svg)
        self.assertIn(f"https://speaker.local:8765/?pair={code}", svg)

    def test_pairing_code_is_single_use_and_rotate_replaces_it(self):
        self.httpd.pairing_auth = PairingAuth(Path(self.tempdir.name) / "pair-state.json",
                                              Path(self.tempdir.name) / "pair-code.json")
        code = self.httpd.pairing_auth.code

        def post(path, body):
            request = urllib.request.Request(self.base + path, data=json.dumps(body).encode(),
                                             headers={"Content-Type": "application/json"})
            try:
                return urllib.request.urlopen(request, timeout=2)
            except Exception as exc:
                return exc

        first = post("/api/pair", {"code": code, "name": "phone"})
        self.assertEqual(first.code, 200)
        cookie_header = first.headers["Set-Cookie"].split(";", 1)[0]
        first.close()
        second = post("/api/pair", {"code": code, "name": "other"})
        self.assertEqual(second.code, 401)
        second.close()
        rotate_request = urllib.request.Request(self.base + "/api/pairing/rotate", data=b"{}",
                                               method="POST", headers={
                                                   "Content-Type": "application/json",
                                                   "Cookie": cookie_header})
        rotated = urllib.request.urlopen(rotate_request, timeout=2)
        self.assertEqual(rotated.code, 200)
        new_code = json.loads(rotated.read())["code"]
        self.assertNotEqual(code, new_code)
        rotated.close()
        second_device = post("/api/pair", {"code": new_code, "name": "other"})
        self.assertEqual(second_device.code, 200)
        second_device.close()
        self.assertEqual(len(self.httpd.pairing_auth.devices()), 2)

    def test_allows_only_explicit_hosts_when_not_loopback_host(self):
        self.httpd.music_allowed_hosts = {"speaker.example"}
        req = urllib.request.Request(self.base + "/health",
                                     headers={"Host": "speaker.example:8765"})
        with urllib.request.urlopen(req, timeout=2) as response:
            self.assertEqual(json.loads(response.read()), {"ok": True})

        req = urllib.request.Request(self.base + "/health",
                                     headers={"Host": "other.example:8765"})
        with self.assertRaises(Exception) as raised:
            urllib.request.urlopen(req, timeout=2)
        self.assertEqual(getattr(raised.exception, "code", None), 403)

    def test_state_endpoint_lists_devices_and_reconciles(self):
        with urllib.request.urlopen(self.base + "/api/state", timeout=2) as response:
            state = json.loads(response.read())
        self.assertTrue(state["ok"])
        self.assertEqual(len(state["players"]), 2)
        self.assertIn("reconcile", state)

    def test_public_music_ui_can_read_ma_library_and_active_playback(self):
        self.httpd.ma_catalog.active = True

        with urllib.request.urlopen(self.base + "/api/ma/status", timeout=2) as response:
            status = json.loads(response.read())
        self.assertTrue(status["ok"])
        self.assertEqual(status["queue"]["state"], "playing")
        self.assertEqual(status["queue"]["current_title"], "晴天")

        with urllib.request.urlopen(self.base + "/api/ma/library?q=%E6%99%B4%E5%A4%A9&page=0&page_size=8",
                                   timeout=2) as response:
            library = json.loads(response.read())
        self.assertTrue(library["ok"])
        self.assertEqual(library["source"], "music_assistant")
        self.assertEqual(library["tracks"][0]["title"], "晴天")

    def test_public_ma_status_hides_upstream_authentication_details(self):
        self.httpd.ma_catalog.status = mock.Mock(
            side_effect=RuntimeError(
                "The access token secret is invalid or has expired."))

        with self.assertRaises(urllib.error.HTTPError) as raised:
            urllib.request.urlopen(self.base + "/api/ma/status", timeout=2)
        self.assertEqual(raised.exception.code, 503)
        payload = json.loads(raised.exception.read())
        self.assertIn("访问令牌无效或已过期", payload["error"])
        self.assertNotIn("secret", payload["error"])

    def test_loopback_voice_endpoint_stays_separate_from_paired_browser_api(self):
        self.httpd.pairing_auth = PairingAuth(Path(self.tempdir.name) / "voice-pair-state.json",
                                              Path(self.tempdir.name) / "voice-pair-code.json")
        with self.assertRaises(urllib.error.HTTPError) as raised:
            urllib.request.urlopen(self.base + "/api/state", timeout=2)
        self.assertEqual(raised.exception.code, 401)

        request = urllib.request.Request(self.base + "/api/voice",
            data=json.dumps({"action": "status"}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=2) as response:
            result = json.loads(response.read())
        self.assertEqual(result, {"ok": True, "response": "当前没有正在播放的音乐"})

        request = urllib.request.Request(self.base + "/api/voice",
            data=json.dumps({"action": "arbitrary.snapcast.op"}).encode(),
            headers={"Content-Type": "application/json"})
        with self.assertRaises(urllib.error.HTTPError) as raised:
            urllib.request.urlopen(request, timeout=2)
        self.assertEqual(raised.exception.code, 400)
        self.assertIn("不支持", json.loads(raised.exception.read())["error"])

    def test_dedicated_voice_listener_is_loopback_only_and_shares_music_state(self):
        self.httpd.pairing_auth = PairingAuth(Path(self.tempdir.name) / "voice-pair-state.json",
                                              Path(self.tempdir.name) / "voice-pair-code.json")
        voice_server = create_loopback_voice_server(self.httpd, 0)
        voice_thread = threading.Thread(target=voice_server.serve_forever, daemon=True)
        voice_thread.start()
        self.addCleanup(voice_server.server_close)
        self.addCleanup(voice_server.shutdown)
        self.assertEqual(voice_server.server_address[0], "127.0.0.1")
        base = f"http://127.0.0.1:{voice_server.server_address[1]}"

        request = urllib.request.Request(base + "/api/voice",
            data=json.dumps({"action": "status"}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=2) as response:
            self.assertEqual(json.loads(response.read()),
                             {"ok": True, "response": "当前没有正在播放的音乐"})

        with urllib.request.urlopen(base + "/api/library", timeout=2) as response:
            library = json.loads(response.read())
        self.assertEqual(library["tracks"][0]["title"], "sample.wav")
        self.assertEqual(library["tracks"][0]["artist"], "小瑞")
        self.assertEqual(library["tracks"][0]["album"], "测试专辑")
        self.assertEqual(library["tracks"][0]["folder"], "")
        self.assertEqual(library["tracks"][0]["size_bytes"], 4096)
        self.assertEqual(library["tracks"][0]["format"], "WAV")
        self.assertNotIn("relative_path", library["tracks"][0])
        self.assertNotIn("private/path", json.dumps(library))
        with urllib.request.urlopen(base + "/api/music/status", timeout=2) as response:
            music_status = json.loads(response.read())
        self.assertTrue(music_status["ok"])
        self.assertEqual(music_status["queue"]["state"], "stopped")
        self.assertIsNone(music_status["queue"]["position_seconds"])

        with urllib.request.urlopen(base + "/api/ma/library?q=%E6%99%B4%E5%A4%A9&page=0&page_size=8",
                                   timeout=2) as response:
            ma_library = json.loads(response.read())
        self.assertTrue(ma_library["ok"])
        self.assertEqual(ma_library["source"], "music_assistant")
        self.assertEqual(ma_library["total"], 1)
        self.assertEqual(ma_library["tracks"][0]["title"], "晴天")
        self.assertEqual(ma_library["tracks"][0]["artist"], "周杰伦")
        self.assertEqual(ma_library["tracks"][0]["duration"], 269)

        self.httpd.music_queue = {"track_ids": ["a" * 20], "players": [],
                                  "index": 0, "session_id": None,
                                  "state": "playing", "error": None,
                                  "source_kind": "tracks", "current_title": "sample.wav"}
        request = urllib.request.Request(base + "/api/ma/play",
            data=json.dumps({"uri": "qqmusic://track/one"}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=2) as response:
            ma_play = json.loads(response.read())
        self.assertTrue(ma_play["ok"])
        self.assertEqual(self.httpd.ma_catalog.played, ["qqmusic://track/one"])
        self.assertEqual(self.httpd.music_queue["state"], "stopped")
        self.assertEqual(self.httpd.music_queue["track_ids"], [])
        local_queue_after_handoff = dict(self.httpd.music_queue)
        with urllib.request.urlopen(base + "/api/ma/status", timeout=2) as response:
            ma_status = json.loads(response.read())
        self.assertEqual(ma_status["queue"]["current_title"], "晴天")
        self.assertEqual(ma_status["queue"]["current_track_id"], "qqmusic://track/one")
        self.assertEqual(ma_status["queue"]["current_artist"], "周杰伦")
        self.assertEqual(ma_status["queue"]["position_seconds"], 35)
        request = urllib.request.Request(base + "/api/ma/control",
            data=json.dumps({"action": "pause"}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=2) as response:
            self.assertTrue(json.loads(response.read())["ok"])
        self.assertEqual(self.httpd.ma_catalog.controls, [("pause", None)])
        self.assertEqual(self.httpd.music_queue, local_queue_after_handoff)

        self.httpd.music_queue = {"track_ids": ["a" * 20], "players": [], "index": 0,
                                  "session_id": None, "state": "playing", "error": None}
        with urllib.request.urlopen(base + "/api/music/status", timeout=2) as response:
            queue_status = json.loads(response.read())["queue"]
        self.assertEqual(queue_status["current_title"], "sample.wav")
        self.assertEqual(queue_status["current_artist"], "小瑞")
        self.assertEqual(queue_status["current_album"], "测试专辑")
        self.assertEqual(queue_status["duration_seconds"], 1.0)
        self.assertEqual(queue_status["position_seconds"], 0.55)
        self.httpd.music_queue["state"] = "completed"
        with urllib.request.urlopen(base + "/api/music/status", timeout=2) as response:
            completed = json.loads(response.read())["queue"]
        self.assertEqual(completed["position_seconds"], completed["duration_seconds"])

        with self.assertRaises(urllib.error.HTTPError) as raised:
            urllib.request.urlopen(base + "/api/state", timeout=2)
        self.assertEqual(raised.exception.code, 404)

    def test_ma_library_reports_expired_access_token_as_actionable_safe_error(self):
        self.httpd.ma_catalog = ExpiredTokenMusicAssistantCatalog()
        voice_server = create_loopback_voice_server(self.httpd, 0)
        voice_thread = threading.Thread(target=voice_server.serve_forever, daemon=True)
        voice_thread.start()
        self.addCleanup(voice_server.server_close)
        self.addCleanup(voice_server.shutdown)
        with self.assertRaises(urllib.error.HTTPError) as raised:
            urllib.request.urlopen(
                f"http://127.0.0.1:{voice_server.server_address[1]}/api/ma/library",
                timeout=2)
        self.assertEqual(raised.exception.code, 503)
        payload = json.loads(raised.exception.read())
        self.assertIn("访问令牌无效或已过期", payload["error"])
        self.assertNotIn("The access token", payload["error"])

    def test_admin_can_save_ma_connection_without_exposing_saved_token(self):
        credentials_file = Path(self.tempdir.name) / "private" / "ma-credentials.json"
        self.httpd.ma_catalog = MusicAssistantCatalog(credentials_file)
        token = "admin-generated-secret-token"
        with mock.patch.object(MusicAssistantCatalog, "_verify_connection",
                               return_value=True):
            request = urllib.request.Request(
                self.base + "/api/ma/config",
                data=json.dumps({"base_url": "http://127.0.0.1:8095",
                                 "access_token": token}).encode(),
                headers={"Content-Type": "application/json"}, method="POST")
            with urllib.request.urlopen(request, timeout=2) as response:
                payload = json.loads(response.read())
        self.assertTrue(payload["ok"])
        self.assertNotIn(token, json.dumps(payload))
        self.assertEqual(credentials_file.stat().st_mode & 0o777, 0o600)
        self.assertEqual(json.loads(credentials_file.read_text())["access_token"], token)

        with mock.patch.object(MusicAssistantCatalog, "_test_active_connection"):
            with urllib.request.urlopen(self.base + "/api/ma/config", timeout=2) as response:
                current = json.loads(response.read())
        self.assertTrue(current["configured"])
        self.assertTrue(current["connected"])
        self.assertEqual(current["base_url"], "http://127.0.0.1:8095")
        self.assertNotIn("access_token", current)

    def test_ma_setup_accepts_account_credentials_and_keeps_password_out_of_response(self):
        class LoginCatalog(MusicAssistantCatalog):
            def configure_with_login(self, base_url, username, password):
                self.login_args = (base_url, username, password)
                return {"ok": True, "configured": True, "base_url": base_url}

        catalog = LoginCatalog(Path(self.tempdir.name) / "private" / "ma-credentials.json")
        self.httpd.ma_catalog = catalog
        password = "temporary-ma-password"
        request = urllib.request.Request(
            self.base + "/api/ma/config",
            data=json.dumps({"base_url": "http://127.0.0.1:8095",
                             "username": "xiaorui", "password": password}).encode(),
            headers={"Content-Type": "application/json"}, method="POST")
        with urllib.request.urlopen(request, timeout=2) as response:
            payload = json.loads(response.read())
        self.assertTrue(payload["ok"])
        self.assertEqual(catalog.login_args,
                         ("http://127.0.0.1:8095", "xiaorui", password))
        self.assertNotIn(password, json.dumps(payload))

    def test_ma_login_saves_only_the_minted_token(self):
        credentials_file = Path(self.tempdir.name) / "private" / "ma-credentials.json"
        catalog = MusicAssistantCatalog(credentials_file)
        client = mock.Mock()
        client.create_long_lived_token.return_value = "minted-device-token"
        with mock.patch.object(catalog, "_client", return_value=(client, None)), \
                mock.patch.object(catalog, "_verify_connection") as verify:
            result = catalog.configure_with_login(
                "http://127.0.0.1:8095", "xiaorui", "one-time-password")
        self.assertTrue(result["ok"])
        client.create_long_lived_token.assert_called_once_with(
            "http://127.0.0.1:8095", "xiaorui", "one-time-password")
        verify.assert_called_once_with("http://127.0.0.1:8095", "minted-device-token")
        saved = json.loads(credentials_file.read_text())
        self.assertEqual(saved, {"base_url": "http://127.0.0.1:8095",
                                 "access_token": "minted-device-token"})
        self.assertEqual(credentials_file.stat().st_mode & 0o777, 0o600)
        self.assertEqual(credentials_file.parent.stat().st_mode & 0o777, 0o700)

    def test_ma_library_preserves_provider_metadata_and_has_more_pagination(self):
        catalog = MusicAssistantCatalog(Path(self.tempdir.name) / "private" / "ma.json")
        client = mock.Mock()
        client.browse.return_value = [
            {"media_type": "track", "uri": "qqmusic://track/1", "name": "晴天",
             "duration": 269, "artists": [{"name": "周杰伦"}],
             "album": {"name": "叶惠美"}},
            {"media_type": "track", "uri": "netease://track/2", "name": "稻香",
             "duration": 223, "artists": [{"name": "周杰伦"}],
             "album": {"name": "魔杰座"}},
            {"media_type": "track", "uri": "qqmusic://track/3", "name": "晴天现场",
             "duration": 280},
        ]
        with mock.patch.object(catalog, "_client", return_value=(client, None)):
            page = catalog.library(offset=0, limit=2)
        self.assertEqual([item["source"] for item in page["tracks"]],
                         ["QQ 音乐", "网易云音乐"])
        self.assertEqual(page["tracks"][0]["duration_seconds"], 269)
        self.assertTrue(page["has_more"])
        self.assertIsNone(page["total"])
        client.browse.assert_called_once_with(None, query="", offset=0, limit=3)

    def test_invalid_ma_token_does_not_replace_existing_connection(self):
        credentials_file = Path(self.tempdir.name) / "private" / "ma-credentials.json"
        self.httpd.ma_catalog = MusicAssistantCatalog(credentials_file)
        self.httpd.ma_catalog.credentials_path.parent.mkdir(mode=0o700, parents=True)
        credentials_file.write_text(json.dumps({"base_url": "http://old:8095",
                                                "access_token": "working-token"}))
        credentials_file.chmod(0o600)
        with mock.patch.object(MusicAssistantCatalog, "_verify_connection",
                               side_effect=RuntimeError(
                                   "Music Assistant: The access token is invalid or has expired.")):
            request = urllib.request.Request(
                self.base + "/api/ma/config",
                data=json.dumps({"base_url": "http://127.0.0.1:8095",
                                 "access_token": "invalid-token"}).encode(),
                headers={"Content-Type": "application/json"}, method="POST")
            with self.assertRaises(urllib.error.HTTPError) as raised:
                urllib.request.urlopen(request, timeout=2)
        self.assertEqual(raised.exception.code, 400)
        payload = json.loads(raised.exception.read())
        self.assertIn("访问令牌无效或已过期", payload["error"])
        saved = json.loads(credentials_file.read_text())
        self.assertEqual(saved["access_token"], "working-token")
        self.assertEqual(saved["base_url"], "http://old:8095")

    def test_ma_client_prefers_ui_saved_credentials_over_legacy_environment(self):
        credentials_file = Path(self.tempdir.name) / "private" / "ma-credentials.json"
        credentials_file.parent.mkdir(mode=0o700, parents=True)
        credentials_file.write_text(json.dumps({"base_url": "http://ma-board:8095",
                                                "access_token": "ui-saved-token"}))
        credentials_file.chmod(0o600)
        with mock.patch.dict("os.environ", {
                "XR_MA_CREDENTIALS_FILE": str(credentials_file),
                "XR_MA_GATEWAY_SERVER": str(ROOT / "board-server" / "pkg"),
                "XR_MA_URL": "http://old-host:8095",
                "XR_MA_ACCESS_TOKEN": "stale-environment-token"}):
            catalog = MusicAssistantCatalog(credentials_file)
            _client, conn = catalog._client()
            from core.utils import music_assistant
            effective = music_assistant._get_config(conn)
        plugin = conn.config["plugins"]["music_assistant"]
        self.assertEqual(plugin["base_url"], "http://ma-board:8095")
        self.assertEqual(plugin["access_token"], "ui-saved-token")
        self.assertEqual(effective["url"], "http://ma-board:8095")
        self.assertEqual(effective["token"], "ui-saved-token")

    def test_ma_playlists_and_playlist_tracks_endpoints(self):
        with urllib.request.urlopen(self.base + "/api/ma/playlists?page=0&page_size=24",
                                    timeout=2) as response:
            pl_payload = json.loads(response.read())
        self.assertTrue(pl_payload["ok"])
        self.assertEqual(pl_payload["tracks"][0]["id"], "library://playlist/9")
        self.assertEqual(pl_payload["tracks"][0]["title"], "我喜欢")
        uri = urllib.parse.quote("library://playlist/9", safe="")
        with urllib.request.urlopen(
                f"{self.base}/api/ma/playlist/tracks?uri={uri}&page=0&page_size=24",
                timeout=2) as response:
            tr_payload = json.loads(response.read())
        self.assertTrue(tr_payload["ok"])
        self.assertEqual(self.httpd.ma_catalog.last_playlist_uri, "library://playlist/9")
        self.assertEqual(tr_payload["tracks"][0]["title"], "晴天")

    def test_ma_catalog_playlists_sorting_and_continuous_queue_play(self):
        catalog = MusicAssistantCatalog(Path(self.tempdir.name) / "private" / "ma.json")
        commands = []

        class FakeMA:
            def command(self, name, payload=None, timeout=None):
                commands.append((name, payload))
                if name == "music/playlists/library_items":
                    return [
                        {"uri": "library://playlist/5", "item_id": "5", "provider": "library",
                         "name": "Recently played tracks",
                         "provider_mappings": [{"provider_domain": "builtin"}]},
                        {"uri": "library://playlist/9", "item_id": "9", "provider": "library",
                         "name": "我喜欢",
                         "provider_mappings": [{"provider_domain": "qqmusic"}]},
                    ]
                if name == "music/playlists/playlist_tracks":
                    return [
                        {"uri": "qqmusic://track/1", "media_type": "track", "name": "第一首",
                         "provider_mappings": [{"provider_domain": "qqmusic"}]},
                        {"uri": "qqmusic://track/2", "media_type": "track", "name": "第二首",
                         "provider_mappings": [{"provider_domain": "qqmusic"}]},
                        {"uri": "qqmusic://track/3", "media_type": "track", "name": "第三首",
                         "provider_mappings": [{"provider_domain": "qqmusic"}]},
                    ]
                return {}

        class FakeClient:
            _PLAY_MEDIA_TIMEOUT = 12.0

            @staticmethod
            def _get_config(_conn):
                return {}

            @staticmethod
            def _select_player(_ma, _cfg):
                return {}, {"queue_id": "q1"}

            @staticmethod
            def _run_with_ma(_cfg, _label, fn, retry_on_disconnect=True):
                return fn(FakeMA())

        with mock.patch.object(catalog, "_client", return_value=(FakeClient, object())):
            pls = catalog.playlists()
            self.assertEqual([p["title"] for p in pls["tracks"]], ["我喜欢", "最近播放"])
            self.assertEqual([p["source"] for p in pls["tracks"]], ["QQ 音乐", "MA 智能"])

            pl_res = catalog.play("library://playlist/9")
            self.assertTrue(pl_res["ok"])
            self.assertEqual(commands[-1][0], "player_queues/play_media")
            self.assertEqual(commands[-1][1]["media"]["uri"], "library://playlist/9")

            tr = catalog.playlist_tracks("library://playlist/9")
            self.assertEqual(len(tr["tracks"]), 3)
            q_res = catalog.play("qqmusic://track/2")
            self.assertTrue(q_res["ok"])
            queued_media = commands[-1][1]["media"]
            self.assertIsInstance(queued_media, list)
            self.assertEqual([m["uri"] for m in queued_media],
                             ["qqmusic://track/2", "qqmusic://track/3", "qqmusic://track/1"])

    def test_invalid_local_voice_song_does_not_interrupt_ma_playback(self):
        self.httpd.ma_catalog.active = True
        request = urllib.request.Request(self.base + "/api/voice",
            data=json.dumps({"action": "play", "query": "这首不存在"}).encode(),
            headers={"Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(request, timeout=2) as response:
                result = json.loads(response.read())
        except urllib.error.HTTPError as response:
            result = json.loads(response.read())
        self.assertFalse(result["ok"])
        self.assertTrue(self.httpd.ma_catalog.active)
        self.assertEqual(self.httpd.ma_catalog.controls, [])
        self.assertEqual(self.httpd.ma_catalog.status_calls, 0)

    def test_local_voice_queue_hands_off_from_ma_only_once(self):
        self.httpd.ma_catalog.active = True
        request = urllib.request.Request(self.base + "/api/voice",
            data=json.dumps({"action": "play_queue",
                             "track_ids": [self.httpd.library.track["id"]],
                             "index": 0}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"], result)
        self.assertEqual(self.httpd.ma_catalog.status_calls, 1)
        self.assertEqual(self.httpd.ma_catalog.controls, [("stop", None)])

    def test_ma_configuration_rejects_unpaired_browser(self):
        self.httpd.pairing_auth = PairingAuth(Path(self.tempdir.name) / "pair-state.json",
                                              Path(self.tempdir.name) / "pair-code.json")
        request = urllib.request.Request(
            self.base + "/api/ma/config",
            data=json.dumps({"base_url": "http://127.0.0.1:8095",
                             "access_token": "secret"}).encode(),
            headers={"Content-Type": "application/json"}, method="POST")
        with self.assertRaises(urllib.error.HTTPError) as raised:
            urllib.request.urlopen(request, timeout=2)
        self.assertEqual(raised.exception.code, 401)

    def test_voice_play_uses_shared_queue_and_only_online_players(self):
        self.transport.status["server"]["groups"][0]["clients"][0]["config"]["volume"]["percent"] = 20
        self.httpd.ma_catalog.active = True
        request = urllib.request.Request(self.base + "/api/voice",
            data=json.dumps({"action": "play", "query": "sample"}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"], result)
        self.assertIn("同步播放", result["response"])
        self.assertIn(("stop", None), self.httpd.ma_catalog.controls)
        self.assertFalse(self.httpd.ma_catalog.active)
        self.assertEqual(self.httpd.music_queue["state"], "playing")
        self.assertEqual(self.httpd.music_queue["track_ids"], [self.httpd.library.track["id"]])
        self.assertEqual(self.httpd.music_queue["players"], ["aa:bb:cc:dd:ee:01"])
        self.assertEqual(self.httpd.library.started, [self.httpd.library.track["id"]])

        def post(action):
            body = json.dumps({"action": action}).encode()
            req = urllib.request.Request(self.base + "/api/voice", data=body,
                                         headers={"Content-Type": "application/json"})
            with urllib.request.urlopen(req, timeout=2) as response:
                return json.loads(response.read())

        self.assertTrue(post("pause")["ok"])
        self.assertEqual(self.httpd.music_queue["state"], "paused")
        self.assertTrue(post("resume")["ok"])
        self.assertEqual(self.httpd.music_queue["state"], "playing")
        self.assertEqual(self.httpd.library.paused, [self.httpd.library.track["id"]])
        self.assertEqual(self.httpd.library.resumed, [self.httpd.library.track["id"]])

    def test_voice_play_does_not_ignore_expired_ma_token_during_handoff(self):
        def expired_status():
            raise RuntimeError("Music Assistant: The access token is invalid or has expired.")
        self.httpd.ma_catalog.status = expired_status
        request = urllib.request.Request(self.base + "/api/voice",
            data=json.dumps({"action": "play", "query": "sample"}).encode(),
            headers={"Content-Type": "application/json"})
        with self.assertRaises(urllib.error.HTTPError) as raised:
            urllib.request.urlopen(request, timeout=2)
        self.assertEqual(raised.exception.code, 400)
        result = json.loads(raised.exception.read())
        self.assertFalse(result["ok"])
        self.assertIn("更新设备连接配置", result["error"])
        self.assertEqual(self.httpd.library.started, [])

    def test_voice_play_partial_genre_asr_falls_back_to_random_track(self):
        self.transport.status["server"]["groups"][0]["clients"][0]["config"]["volume"]["percent"] = 20
        request = urllib.request.Request(self.base + "/api/voice",
            data=json.dumps({"action": "play", "query": "轻音"}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"], result)
        self.assertIn("先随机播放：sample.wav", result["response"])
        self.assertEqual(self.httpd.music_queue["state"], "playing")
        self.assertEqual(self.httpd.library.started, [self.httpd.library.track["id"]])

    def test_voice_radio_uses_pcm_fifo_and_can_pause_resume(self):
        self.transport.status["server"]["groups"][0]["clients"][0]["config"]["volume"]["percent"] = 20
        station = self.httpd.collections.station_create("测试电台", "https://radio.example/live.m3u8")

        def post(action, query=None):
            body = json.dumps({"action": action, "query": query}).encode()
            request = urllib.request.Request(self.base + "/api/voice", data=body,
                headers={"Content-Type": "application/json"})
            with urllib.request.urlopen(request, timeout=2) as response:
                return json.loads(response.read())

        result = post("play", "测试电台")
        self.assertTrue(result["ok"], result)
        marker = "radio:" + station["id"]
        self.assertIn((marker, station["url"]), self.httpd.library.started)
        session = self.httpd.session.handle({"op": "sessions.list"})["sessions"][0]
        self.assertTrue(session["source"].startswith("pipe:///"))
        self.assertEqual(session["source_url"], station["url"])
        self.assertTrue(post("pause")["ok"])
        self.assertTrue(post("resume")["ok"])
        self.assertEqual(self.httpd.library.paused, [marker])
        self.assertEqual(self.httpd.library.resumed, [marker])

    def test_voice_start_preserves_current_device_volume(self):
        request = urllib.request.Request(self.base + "/api/voice",
            data=json.dumps({"action": "play", "query": "sample"}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"], result)
        self.assertEqual(self.httpd.library.started, ["a" * 20])
        self.assertFalse(any(method == "Client.SetVolume" for method, _ in self.transport.calls))

    def test_voice_set_music_volume_uses_supported_per_player_operation(self):
        player = self.transport.status["server"]["groups"][0]["clients"][0]
        player["config"]["volume"] = {"muted": True, "percent": 66}
        request = urllib.request.Request(self.base + "/api/voice",
            data=json.dumps({"action": "volume_set", "volume": 60}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"], result)
        self.assertEqual(result["volume"], 60)
        self.assertEqual(player["config"]["volume"], {"muted": True, "percent": 60})

    def test_voice_relative_volume_changes_by_fifteen_percentage_points(self):
        player = self.transport.status["server"]["groups"][0]["clients"][0]

        def post(action):
            request = urllib.request.Request(self.base + "/api/voice",
                data=json.dumps({"action": action}).encode(),
                headers={"Content-Type": "application/json"})
            with urllib.request.urlopen(request, timeout=2) as response:
                return json.loads(response.read())

        player["config"]["volume"]["percent"] = 50
        self.assertTrue(post("volume_up")["ok"])
        self.assertEqual(player["config"]["volume"]["percent"], 65)
        player["config"]["volume"]["percent"] = 80
        self.assertTrue(post("volume_down")["ok"])
        self.assertEqual(player["config"]["volume"]["percent"], 65)

    def test_voice_transport_controls_pause_resume_next_previous_stop(self):
        player_id = "aa:bb:cc:dd:ee:01"

        def post(path, payload):
            request = urllib.request.Request(self.base + path,
                data=json.dumps(payload).encode(),
                headers={"Content-Type": "application/json"})
            with urllib.request.urlopen(request, timeout=2) as response:
                return json.loads(response.read())

        started = post("/api", {"op": "queue.play", "track_ids": ["a" * 20, "a" * 20],
                                 "players": [player_id]})
        self.assertTrue(started["ok"], started)
        paused = post("/api/voice", {"action": "pause"})
        self.assertTrue(paused["ok"], paused)
        self.assertEqual(self.httpd.music_queue["state"], "paused")
        resumed = post("/api/voice", {"action": "resume"})
        self.assertTrue(resumed["ok"], resumed)
        self.assertEqual(self.httpd.music_queue["state"], "playing")
        next_track = post("/api/voice", {"action": "next"})
        self.assertTrue(next_track["ok"], next_track)
        self.assertEqual(self.httpd.music_queue["index"], 1)
        previous_track = post("/api/voice", {"action": "previous"})
        self.assertTrue(previous_track["ok"], previous_track)
        self.assertEqual(self.httpd.music_queue["index"], 0)
        stopped = post("/api/voice", {"action": "stop"})
        self.assertTrue(stopped["ok"], stopped)
        self.assertEqual(self.httpd.music_queue["state"], "stopped")

    def test_voice_seek_restarts_current_track_at_requested_position(self):
        player_id = "aa:bb:cc:dd:ee:01"

        def post(path, payload):
            request = urllib.request.Request(self.base + path,
                data=json.dumps(payload).encode(),
                headers={"Content-Type": "application/json"})
            with urllib.request.urlopen(request, timeout=2) as response:
                return json.loads(response.read())

        started = post("/api", {"op": "queue.play", "track_ids": ["a" * 20],
                                 "players": [player_id]})
        self.assertTrue(started["ok"], started)
        before_session = self.httpd.music_queue["session_id"]
        result = post("/api/voice", {"action": "seek", "position_seconds": 0.72})
        self.assertTrue(result["ok"], result)
        self.assertEqual(self.httpd.library.seek_positions[-1], 0.72)
        self.assertEqual(self.httpd.music_queue["state"], "playing")
        self.assertNotEqual(self.httpd.music_queue["session_id"], before_session)
        self.assertEqual(self.httpd.music_queue["players"], [player_id])

    def test_voice_seek_preserves_paused_state_and_rejects_invalid_positions(self):
        def post(path, payload):
            request = urllib.request.Request(self.base + path,
                data=json.dumps(payload).encode(),
                headers={"Content-Type": "application/json"})
            with urllib.request.urlopen(request, timeout=2) as response:
                return json.loads(response.read())

        started = post("/api", {"op": "queue.play", "track_ids": ["a" * 20],
                                 "players": ["aa:bb:cc:dd:ee:01"]})
        self.assertTrue(started["ok"], started)
        paused = post("/api/voice", {"action": "pause"})
        self.assertTrue(paused["ok"], paused)
        result = post("/api/voice", {"action": "seek", "position_seconds": 0.8})
        self.assertTrue(result["ok"], result)
        self.assertEqual(self.httpd.music_queue["state"], "paused")
        self.assertEqual(self.httpd.library.seek_positions[-1], 0.8)
        with self.assertRaises(urllib.error.HTTPError) as invalid:
            post("/api/voice", {"action": "seek", "position_seconds": 2.0})
        self.assertEqual(invalid.exception.code, 400)
        with self.assertRaises(urllib.error.HTTPError) as at_end:
            post("/api/voice", {"action": "seek", "position_seconds": 1.0})
        self.assertEqual(at_end.exception.code, 400)

    def test_voice_panel_can_start_indexed_queue_for_previous_and_next(self):
        def post(action, **extra):
            request = urllib.request.Request(self.base + "/api/voice",
                data=json.dumps({"action": action, **extra}).encode(),
                headers={"Content-Type": "application/json"})
            with urllib.request.urlopen(request, timeout=2) as response:
                return json.loads(response.read())

        started = post("play_queue", track_ids=["a" * 20] * 3, index=1)
        self.assertTrue(started["ok"], started)
        self.assertEqual(self.httpd.music_queue["track_ids"], ["a" * 20] * 3)
        self.assertEqual(self.httpd.music_queue["index"], 1)
        self.assertEqual(started["response"], "sample.wav，正在播放（队列 3 首）")
        self.assertEqual(post("next")["response"], "已切到下一首")
        self.assertEqual(self.httpd.music_queue["index"], 2)
        self.assertEqual(post("previous")["response"], "已切到上一首")
        self.assertEqual(self.httpd.music_queue["index"], 1)
        self.assertEqual(post("status")["response"], "sample.wav，正在播放（队列 3 首）")

    def test_previous_at_queue_start_restarts_current_track(self):
        def post(action, **extra):
            request = urllib.request.Request(self.base + "/api/voice",
                data=json.dumps({"action": action, **extra}).encode(),
                headers={"Content-Type": "application/json"})
            with urllib.request.urlopen(request, timeout=2) as response:
                return json.loads(response.read())

        self.assertTrue(post("play_queue", track_ids=["a" * 20], index=0)["ok"])
        previous = post("previous")
        self.assertTrue(previous["ok"], previous)
        self.assertEqual(previous["response"], "已从头播放当前歌曲")
        self.assertEqual(self.httpd.music_queue["index"], 0)
    def test_library_endpoint_hides_absolute_and_relative_file_paths(self):
        with urllib.request.urlopen(self.base + "/api/library", timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"])
        self.assertEqual(result["tracks"][0]["title"], "sample.wav")
        self.assertNotIn("relative_path", result["tracks"][0])
        self.assertFalse(result["tracks"][0]["uploaded"])
        self.assertIn("upload_usage", result)

    def test_library_query_uses_server_side_search_and_pagination(self):
        with urllib.request.urlopen(self.base + "/api/library?q=sample&page=0&page_size=1&sort=artist", timeout=2) as response:
            result = json.loads(response.read())
        self.assertEqual(result["total"], 1)
        self.assertEqual(result["page_size"], 1)
        self.assertEqual(len(result["tracks"]), 1)
        with urllib.request.urlopen(self.base + "/api/library?q=does-not-exist", timeout=2) as response:
            empty = json.loads(response.read())
        self.assertEqual(empty["total"], 0)
        with urllib.request.urlopen(self.base + "/api/library?folder=__root__", timeout=2) as response:
            root_folder = json.loads(response.read())
        self.assertEqual(root_folder["total"], 1)

    def test_collections_endpoint_and_favorite_toggle(self):
        track_id = "a" * 20
        body = json.dumps({"op": "favorite.toggle", "track_id": track_id}).encode()
        request = urllib.request.Request(self.base + "/api", data=body,
                                         headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=2) as response:
            self.assertTrue(json.loads(response.read())["favorite"])
        with urllib.request.urlopen(self.base + "/api/collections", timeout=2) as response:
            self.assertIn(track_id, json.loads(response.read())["favorites"])

    def test_playlist_create_rejects_malformed_track_list_without_server_error(self):
        request = urllib.request.Request(
            self.base + "/api", data=json.dumps({"op": "playlist.create", "name": "bad",
                                                  "track_ids": None}).encode(),
            headers={"Content-Type": "application/json"})
        with self.assertRaises(urllib.error.HTTPError) as raised:
            urllib.request.urlopen(request, timeout=2)
        self.assertEqual(raised.exception.code, 400)
        result = json.loads(raised.exception.read())
        self.assertFalse(result["ok"])
        self.assertIn("曲目", result["error"])

    def test_radio_source_validation_and_collection_persistence(self):
        body = json.dumps({"op": "radio.add", "name": "测试电台",
                           "url": "file:///etc/passwd"}).encode()
        request = urllib.request.Request(self.base + "/api", data=body,
                                         headers={"Content-Type": "application/json"})
        with self.assertRaises(Exception) as raised:
            urllib.request.urlopen(request, timeout=2)
        self.assertEqual(getattr(raised.exception, "code", None), 400)
        body = json.dumps({"op": "radio.add", "name": "局域网电台",
                           "url": "http://192.0.2.1:8000/stream"}).encode()
        request = urllib.request.Request(self.base + "/api", data=body,
                                         headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"])
        self.assertEqual(self.httpd.collections.list()["stations"][0]["url"],
                         "http://192.0.2.1:8000/stream")

    def test_radio_playback_is_separate_from_file_queue_and_pause_resume_works(self):
        player_id = STATUS["server"]["groups"][0]["clients"][0]["id"]
        self.transport.status["server"]["groups"][0]["clients"][0]["config"]["volume"]["percent"] = 20

        def post(payload):
            req = urllib.request.Request(self.base + "/api", data=json.dumps(payload).encode(),
                                          headers={"Content-Type": "application/json"})
            with urllib.request.urlopen(req, timeout=2) as response:
                return json.loads(response.read())

        station = post({"op": "radio.add", "name": "测试电台", "url": "http://192.0.2.1:8000/stream"})["station"]
        started = post({"op": "radio.play", "id": station["id"], "players": [player_id]})
        self.assertTrue(started["ok"], started)
        self.assertEqual(started["queue"]["source_kind"], "radio")
        self.assertEqual(started["queue"]["tracks"], [])
        marker = "radio:" + station["id"]
        self.assertIn((marker, "http://192.0.2.1:8000/stream"), self.httpd.library.started)
        session_id = started["session_id"]
        session_row = next(row for row in post({"op": "sessions.list"})["sessions"]
                           if row["session_id"] == session_id)
        self.assertTrue(session_row["source"].startswith("pipe:///"))
        self.assertEqual(session_row["source_url"], station["url"])
        self.assertTrue(post({"op": "session.pause", "session_id": session_id})["ok"])
        self.assertTrue(post({"op": "session.resume", "session_id": session_id})["ok"])
        self.assertEqual(self.httpd.library.paused, [marker])
        self.assertEqual(self.httpd.library.resumed, [marker])

    def test_radio_queue_is_restored_only_for_matching_session(self):
        station_id = "c" * 32
        session_row = {"session_id": "radio-session", "state": "playing",
                       "track_id": "radio:" + station_id}
        fake_session = SimpleNamespace(handle=lambda request: {"sessions": [session_row]})
        payload = {"source_kind": "radio", "station_id": station_id,
                   "session_id": "radio-session", "players": ["player"],
                   "state": "playing", "current_title": "电台"}
        path = Path(self.tempdir.name) / "queue.json"
        path.write_text(json.dumps(payload), encoding="utf-8")
        restored = Handler._load_queue(path, self.httpd.library, fake_session)
        self.assertEqual(restored["state"], "playing")
        self.assertEqual(restored["source_kind"], "radio")
        payload["session_id"] = "stale-session"
        path.write_text(json.dumps(payload), encoding="utf-8")
        self.assertEqual(Handler._load_queue(path, self.httpd.library, fake_session)["state"], "stopped")

    def test_library_delete_upload_refuses_tracks_still_queued(self):
        self.httpd.library.track = {"id": "b" * 20, "title": "phone.wav",
                                    "relative_path": "uploads/phone.wav", "size_bytes": 32,
                                    "duration_seconds": 1.0}
        self.httpd.music_queue = {"track_ids": ["b" * 20], "players": [], "index": 0,
                                  "session_id": None, "state": "playing", "error": None}
        request = urllib.request.Request(self.base + "/api", data=json.dumps({
            "op": "library.delete_upload", "track_id": "b" * 20}).encode(),
            headers={"Content-Type": "application/json"})
        with self.assertRaises(Exception) as raised:
            urllib.request.urlopen(request, timeout=2)
        self.assertEqual(getattr(raised.exception, "code", None), 400)
        self.assertEqual(self.httpd.library.deleted, [])

    def test_library_delete_upload_removes_unqueued_uploaded_track(self):
        self.httpd.library.track = {"id": "b" * 20, "title": "phone.wav",
                                    "relative_path": "uploads/phone.wav", "size_bytes": 32,
                                    "duration_seconds": 1.0}
        request = urllib.request.Request(self.base + "/api", data=json.dumps({
            "op": "library.delete_upload", "track_id": "b" * 20}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=2) as response:
            self.assertTrue(json.loads(response.read())["ok"])
        self.assertEqual(self.httpd.library.deleted, ["b" * 20])

    def test_library_play_uses_opaque_track_id(self):
        body = json.dumps({"op": "library.play", "track_id": "a" * 20,
                           "players": ["aa:bb:cc:dd:ee:01"]}).encode()
        req = urllib.request.Request(self.base + "/api", data=body,
                                     headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"], result)
        self.assertEqual(self.httpd.library.started, ["a" * 20])
        self.assertTrue(self.httpd.music_active_file.exists())
        sessions = self.httpd.session.handle({"op": "sessions.list"})["sessions"]
        self.assertEqual(sessions[0]["track_title"], "sample.wav")

    def test_local_play_stops_active_ma_before_starting_snapcast_stream(self):
        self.httpd.ma_catalog.active = True
        body = json.dumps({"op": "library.play", "track_id": "a" * 20,
                           "players": ["aa:bb:cc:dd:ee:01"]}).encode()
        req = urllib.request.Request(self.base + "/api", data=body,
                                     headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"], result)
        self.assertIn(("stop", None), self.httpd.ma_catalog.controls)
        self.assertFalse(self.httpd.ma_catalog.active)
        self.assertEqual(self.httpd.library.started, ["a" * 20])

    def test_local_play_does_not_start_when_ma_status_cannot_be_authenticated(self):
        def expired_status():
            raise RuntimeError("Music Assistant: The access token is invalid or has expired.")
        self.httpd.ma_catalog.status = expired_status
        body = json.dumps({"op": "library.play", "track_id": "a" * 20,
                           "players": ["aa:bb:cc:dd:ee:01"]}).encode()
        req = urllib.request.Request(self.base + "/api", data=body,
                                     headers={"Content-Type": "application/json"})
        with self.assertRaises(urllib.error.HTTPError) as raised:
            urllib.request.urlopen(req, timeout=2)
        self.assertEqual(raised.exception.code, 400)
        self.assertIn("Music Assistant", raised.exception.read().decode())
        self.assertEqual(self.httpd.library.started, [])

    def test_music_play_uses_existing_volume_without_startup_cap(self):
        player = self.transport.status["server"]["groups"][0]["clients"][0]
        player["config"]["volume"]["percent"] = 100
        body = json.dumps({"op": "library.play", "track_id": "a" * 20,
                           "players": ["aa:bb:cc:dd:ee:01"]}).encode()
        req = urllib.request.Request(self.base + "/api", data=body,
                                     headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"], result)
        self.assertEqual(self.httpd.library.started, ["a" * 20])
        self.assertEqual(player["config"]["volume"]["percent"], 100)
        self.assertFalse(any(method == "Client.SetVolume" for method, _ in self.transport.calls))
    def test_legacy_startup_volume_is_ignored_and_never_changes_device_volume(self):
        player = self.transport.status["server"]["groups"][0]["clients"][0]
        player["config"]["volume"] = {"muted": True, "percent": 100}
        body = json.dumps({"op": "library.play", "track_id": "a" * 20,
                           "players": ["aa:bb:cc:dd:ee:01"], "startup_volume": 24}).encode()
        req = urllib.request.Request(self.base + "/api", data=body,
                                     headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"], result)
        self.assertEqual(player["config"]["volume"], {"muted": True, "percent": 100})
        self.assertFalse(any(method == "Client.SetVolume" for method, _ in self.transport.calls))
    def test_legacy_startup_volume_above_old_cap_is_ignored(self):
        body = json.dumps({"op": "library.play", "track_id": "a" * 20,
                           "players": ["aa:bb:cc:dd:ee:01"], "startup_volume": 100}).encode()
        req = urllib.request.Request(self.base + "/api", data=body,
                                     headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"], result)
        self.assertEqual(self.httpd.library.started, ["a" * 20])
        self.assertFalse(any(method == "Client.SetVolume" for method, _ in self.transport.calls))
    def test_queue_play_does_not_apply_legacy_startup_volume(self):
        track_id = "a" * 20
        body = json.dumps({"op": "queue.play", "track_ids": [track_id],
                           "players": ["aa:bb:cc:dd:ee:01"],
                           "startup_volume": 20}).encode()
        req = urllib.request.Request(self.base + "/api", data=body,
                                     headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"], result)
        self.assertEqual(self.httpd.music_queue["state"], "playing")
        self.assertFalse(any(method == "Client.SetVolume" for method, _ in self.transport.calls))
    def test_music_play_rejects_offline_device_before_starting_writer(self):
        body = json.dumps({"op": "library.play", "track_id": "a" * 20,
                           "players": ["aa:bb:cc:dd:ee:ff"]}).encode()
        req = urllib.request.Request(self.base + "/api", data=body,
                                     headers={"Content-Type": "application/json"})
        with self.assertRaises(Exception) as raised:
            urllib.request.urlopen(req, timeout=2)
        self.assertEqual(getattr(raised.exception, "code", None), 400)
        self.assertIn("离线", raised.exception.read().decode())
        self.assertEqual(self.httpd.library.started, [])

    def test_queue_play_next_and_clear(self):
        players = ["aa:bb:cc:dd:ee:01"]
        track_id = "a" * 20
        client = self.transport.status["server"]["groups"][0]["clients"][0]
        client["config"]["volume"]["percent"] = 20

        def post(payload):
            req = urllib.request.Request(self.base + "/api", data=json.dumps(payload).encode(),
                                         headers={"Content-Type": "application/json"})
            with urllib.request.urlopen(req, timeout=2) as response:
                return json.loads(response.read())

        started = post({"op": "queue.play", "track_ids": [track_id, track_id],
                        "players": players})
        self.assertTrue(started["ok"], started)
        self.assertTrue(self.httpd.music_active_file.exists())
        self.assertEqual(started["queue"]["index"], 0)
        self.assertEqual(len(self.httpd.library.started), 1)
        # A user may raise volume after safely starting the queue. Advancing
        # that already-authorized queue must not re-apply the new-start limit.
        client["config"]["volume"]["percent"] = 43
        post({"op": "session.pause", "session_id": started["queue"]["session_id"]})
        self.assertEqual(self.httpd.library.paused, [track_id])
        self.assertFalse(self.httpd.music_active_file.exists())
        with urllib.request.urlopen(self.base + "/api/state", timeout=2) as response:
            self.assertEqual(json.loads(response.read())["queue"]["state"], "paused")
        post({"op": "session.resume", "session_id": started["queue"]["session_id"]})
        self.assertEqual(self.httpd.library.resumed, [track_id])
        self.assertTrue(self.httpd.music_active_file.exists())

        advanced = post({"op": "queue.next"})
        self.assertTrue(advanced["ok"], advanced)
        self.assertEqual(advanced["queue"]["index"], 1)
        self.assertEqual(len(self.httpd.library.started), 2)
        self.assertEqual(self.httpd.library.stopped, [track_id])

        cleared = post({"op": "queue.clear"})
        self.assertTrue(cleared["ok"], cleared)
        self.assertEqual(cleared["queue"]["track_ids"], [])
        self.assertEqual(self.httpd.session.handle({"op": "sessions.list"})["sessions"], [])
        self.assertFalse(self.httpd.music_active_file.exists())

    def test_queue_previous_jump_and_remove_are_index_based(self):
        player = "aa:bb:cc:dd:ee:01"
        self.transport.status["server"]["groups"][0]["clients"][0]["config"]["volume"]["percent"] = 20

        def post(payload):
            req = urllib.request.Request(self.base + "/api", data=json.dumps(payload).encode(),
                                         headers={"Content-Type": "application/json"})
            with urllib.request.urlopen(req, timeout=2) as response:
                return json.loads(response.read())

        started = post({"op": "queue.play", "track_ids": ["a" * 20] * 3,
                        "players": [player]})
        at_two = post({"op": "queue.jump", "index": 2})
        self.assertEqual(at_two["queue"]["index"], 2)
        previous = post({"op": "queue.previous"})
        self.assertEqual(previous["queue"]["index"], 1)
        removed_before = post({"op": "queue.remove", "index": 0})
        self.assertEqual(removed_before["queue"]["track_ids"], ["a" * 20] * 2)
        self.assertEqual(removed_before["queue"]["index"], 0)
        removed_current = post({"op": "queue.remove", "index": 0})
        self.assertEqual(removed_current["queue"]["track_ids"], ["a" * 20])
        self.assertEqual(removed_current["queue"]["index"], 0)
        self.assertEqual(removed_current["queue"]["state"], "playing")
        self.assertNotEqual(started["queue"]["session_id"], removed_current["queue"]["session_id"])

    def test_queue_snapshot_reports_estimated_progress_and_duration(self):
        self.transport.status["server"]["groups"][0]["clients"][0]["config"]["volume"]["percent"] = 20
        req = urllib.request.Request(self.base + "/api", data=json.dumps({
            "op": "queue.play", "track_ids": ["a" * 20],
            "players": ["aa:bb:cc:dd:ee:01"]}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2):
            pass
        with urllib.request.urlopen(self.base + "/api/state", timeout=2) as response:
            state = json.loads(response.read())
        queue = state["queue"]
        self.assertEqual(queue["position_seconds"], 0.55)
        self.assertEqual(queue["duration_seconds"], 1.0)
        self.assertEqual(queue["current_track_id"], "a" * 20)

    def test_queue_completion_is_kept_for_ui_and_can_be_replayed(self):
        self.transport.status["server"]["groups"][0]["clients"][0]["config"]["volume"]["percent"] = 20
        track_id = "a" * 20
        req = urllib.request.Request(self.base + "/api", data=json.dumps({
            "op": "queue.play", "track_ids": [track_id],
            "players": ["aa:bb:cc:dd:ee:01"]}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2):
            pass
        self.httpd.library.ended = [self.httpd.music_queue["session_id"]]
        helper = Handler.__new__(Handler)
        helper.server = self.httpd
        helper._sync_library_sessions()
        self.assertEqual(self.httpd.music_queue["state"], "completed")
        self.assertEqual(self.httpd.music_queue["track_ids"], [track_id])

    def test_batch_volume_and_group_mute_operations(self):
        first, second = [p["id"] for p in STATUS["server"]["groups"][0]["clients"]]
        self.transport.status["server"]["groups"][0]["clients"][1]["connected"] = True
        group_id = STATUS["server"]["groups"][0]["id"]
        body = json.dumps({"op": "players.volume", "player_ids": [first, second],
                           "volume": 27}).encode()
        req = urllib.request.Request(self.base + "/api", data=body,
                                     headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"], result)
        calls = [params for method, params in self.transport.calls if method == "Client.SetVolume"]
        self.assertEqual(len(calls), 2)
        self.assertTrue(all(row["volume"]["percent"] == 27 for row in calls))

        body = json.dumps({"op": "group.mute", "group_id": group_id, "muted": False}).encode()
        req = urllib.request.Request(self.base + "/api", data=body,
                                     headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"], result)
        self.assertIn(("Group.SetMute", {"id": group_id, "mute": False}), self.transport.calls)

    def test_queue_automatically_advances_when_track_ends(self):
        track_id = "a" * 20
        client = self.transport.status["server"]["groups"][0]["clients"][0]
        client["config"]["volume"]["percent"] = 20
        req = urllib.request.Request(self.base + "/api", data=json.dumps({
            "op": "queue.play", "track_ids": [track_id, track_id],
            "players": ["aa:bb:cc:dd:ee:01"]}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2) as response:
            started = json.loads(response.read())
        old_session = started["queue"]["session_id"]
        client["config"]["volume"]["percent"] = 43
        self.httpd.library.ended = [old_session]
        # Invoke the same maintenance entry point used by the background worker;
        # no HTTP/UI poll is involved in advancing the queue.
        helper = object.__new__(Handler)
        helper.server = self.httpd
        helper._sync_library_sessions()
        self.assertEqual(self.httpd.music_queue["index"], 1)
        self.assertNotEqual(self.httpd.music_queue["session_id"], old_session)
        self.assertEqual(len(self.httpd.library.started), 2)

    def test_failed_queue_is_restored_and_can_be_retried_explicitly(self):
        self.transport.status["server"]["groups"][0]["clients"][0]["config"]["volume"]["percent"] = 20
        track_id = "a" * 20
        payload = {"track_ids": [track_id, track_id],
                   "players": ["aa:bb:cc:dd:ee:01"], "index": 1,
                   "session_id": None, "state": "error",
                   "error": "模拟切歌失败"}
        self.httpd.queue_state_file.write_text(json.dumps(payload), encoding="utf-8")
        self.httpd.music_queue = Handler._load_queue(
            self.httpd.queue_state_file, self.httpd.library, self.httpd.session)
        self.assertEqual(self.httpd.music_queue["state"], "error")
        self.assertEqual(self.httpd.music_queue["index"], 1)
        self.assertEqual(self.httpd.library.started, [])

        req = urllib.request.Request(self.base + "/api", data=json.dumps(
            {"op": "queue.retry", "startup_volume": 24}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"], result)
        self.assertEqual(result["queue"]["state"], "playing")
        self.assertEqual(result["queue"]["index"], 1)
        self.assertEqual(self.httpd.library.started, [track_id])

    def test_queue_retry_preserves_current_volume_above_old_cap(self):
        track_id = "a" * 20
        self.httpd.music_queue = {
            "track_ids": [track_id], "players": ["aa:bb:cc:dd:ee:01"],
            "index": 0, "session_id": None, "state": "error",
            "error": "之前启动失败",
        }
        client = self.transport.status["server"]["groups"][0]["clients"][0]
        client["config"]["volume"]["percent"] = 100
        req = urllib.request.Request(self.base + "/api", data=json.dumps(
            {"op": "queue.retry"}).encode(),
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"], result)
        self.assertEqual(self.httpd.library.started, [track_id])
        self.assertEqual(client["config"]["volume"]["percent"], 100)
        self.assertFalse(any(method == "Client.SetVolume" for method, _ in self.transport.calls))
    def test_queue_state_restores_only_when_matching_session_is_active(self):
        track_id = "a" * 20
        payload = {"op": "queue.play", "track_ids": [track_id, track_id],
                   "players": ["aa:bb:cc:dd:ee:01"]}
        req = urllib.request.Request(self.base + "/api", data=json.dumps(payload).encode(),
                                     headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2) as response:
            result = json.loads(response.read())
        restarted_session = MusicSession(SnapcastClient(transport=FakeTransport()),
                                         state_file=self.session_state_file)
        restored = Handler._load_queue(self.httpd.queue_state_file, self.httpd.library,
                                       restarted_session)
        self.assertEqual(restored["session_id"], result["queue"]["session_id"])
        self.assertEqual(restored["track_ids"], [track_id, track_id])
        restarted_session.handle({"op": "session.stop", "session_id": restored["session_id"]})
        stale = Handler._load_queue(self.httpd.queue_state_file, self.httpd.library,
                                    restarted_session)
        self.assertEqual(stale["state"], "stopped")

    def test_api_endpoint_applies_player_volume(self):
        body = json.dumps({"op": "player.volume", "player_id": "aa:bb:cc:dd:ee:01",
                           "volume": 12}).encode()
        req = urllib.request.Request(self.base + "/api", data=body,
                                     headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"])
        self.assertEqual(result["volume"], 12)

    def test_api_endpoint_renames_known_player(self):
        body = json.dumps({"op": "player.name", "player_id": "aa:bb:cc:dd:ee:01",
                           "name": "客厅音箱"}).encode()
        req = urllib.request.Request(self.base + "/api", data=body,
                                     headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=2) as response:
            result = json.loads(response.read())
        self.assertTrue(result["ok"])
        self.assertEqual(result["name"], "客厅音箱")
        self.assertIn(("Client.SetName", {"id": "aa:bb:cc:dd:ee:01", "name": "客厅音箱"}),
                      self.transport.calls)

    def test_player_name_rejects_empty_or_overlong_name(self):
        for name in ("  ", "音箱" * 17):
            body = json.dumps({"op": "player.name", "player_id": "aa:bb:cc:dd:ee:01",
                               "name": name}).encode()
            req = urllib.request.Request(self.base + "/api", data=body,
                                         headers={"Content-Type": "application/json"})
            with self.assertRaises(Exception) as raised:
                urllib.request.urlopen(req, timeout=2)
            self.assertEqual(getattr(raised.exception, "code", None), 400)

    def test_rejects_oversized_or_invalid_json(self):
        req = urllib.request.Request(self.base + "/api", data=b"{bad",
                                     headers={"Content-Type": "application/json"})
        with self.assertRaises(Exception) as raised:
            urllib.request.urlopen(req, timeout=2)
        self.assertEqual(getattr(raised.exception, "code", None), 400)

    def test_rejects_dns_rebinding_host_header(self):
        req = urllib.request.Request(self.base + "/api/library",
                                     headers={"Host": "attacker.example"})
        with self.assertRaises(Exception) as raised:
            urllib.request.urlopen(req, timeout=2)
        self.assertEqual(getattr(raised.exception, "code", None), 403)

    def test_rejects_cross_site_browser_write(self):
        body = json.dumps({"op": "player.volume", "player_id": "aa:bb:cc:dd:ee:01",
                           "volume": 0}).encode()
        req = urllib.request.Request(self.base + "/api", data=body,
                                     headers={"Content-Type": "application/json",
                                              "Origin": "http://attacker.example"})
        with self.assertRaises(Exception) as raised:
            urllib.request.urlopen(req, timeout=2)
        self.assertEqual(getattr(raised.exception, "code", None), 403)

    def test_rejects_non_loopback_bind_address(self):
        self.assertTrue(is_loopback_bind("127.0.0.1"))
        self.assertTrue(is_loopback_bind("::1"))
        self.assertTrue(is_loopback_bind("localhost"))
        self.assertFalse(is_loopback_bind("0.0.0.0"))
        self.assertFalse(is_loopback_bind("192.0.2.10"))
        self.assertFalse(Handler._local_hostname("0.0.0.0"))
        self.assertFalse(Handler._local_hostname("music-room.example"))
        self.assertTrue(Handler._local_hostname("localhost:8765"))
        self.assertTrue(Handler._local_hostname("[::1]:8765"))
        self.assertEqual(normalize_host("Speaker.Example."), "speaker.example")
        self.assertEqual(normalize_host("[2001:db8::1]"), "2001:db8::1")
        with self.assertRaises(ValueError):
            normalize_host("speaker.example:8765")

    def test_server_refuses_lan_bind_without_authentication(self):
        script = ROOT / "tools" / "snapcast_center" / "server.py"
        result = subprocess.run([sys.executable, str(script), "--bind", "0.0.0.0",
                                 "--port", "0"], capture_output=True, text=True, timeout=3)
        self.assertEqual(result.returncode, 2)
        self.assertIn("口令文件或配对认证", result.stderr)

    def test_server_allows_http_lan_bind_with_pairing_and_host_allowlist(self):
        script = ROOT / "tools" / "snapcast_center" / "server.py"
        with tempfile.TemporaryDirectory() as temp:
            state_path = Path(temp) / "pairing.json"
            music_root = Path(temp) / "music"
            music_root.mkdir()
            process = subprocess.Popen(
                [sys.executable, str(script), "--bind", "0.0.0.0", "--port", "0",
                 "--pairing-state-file", str(state_path), "--allowed-hosts",
                 "speaker.local", "--public-url", "http://speaker.local:8765",
                 "--music-root", str(music_root)],
                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            try:
                time.sleep(0.3)
                self.assertIsNone(process.poll(), "HTTP pairing server exited during startup")
            finally:
                process.terminate()
                process.communicate(timeout=3)

    def test_server_rejects_public_url_with_non_root_path(self):
        script = ROOT / "tools" / "snapcast_center" / "server.py"
        result = subprocess.run([sys.executable, str(script), "--public-url",
                                 "https://music.example.local/controller"],
                               capture_output=True, text=True, timeout=3)
        self.assertEqual(result.returncode, 2)
        self.assertIn("根路径", result.stderr)

    def test_server_requires_explicit_allowed_host_for_lan_bind(self):
        script = ROOT / "tools" / "snapcast_center" / "server.py"
        with tempfile.TemporaryDirectory() as temp:
            password_path = Path(temp) / "password"
            password_path.write_text("0123456789abcdef01234567", encoding="ascii")
            password_path.chmod(0o600)
            cert_path = Path(temp) / "cert.pem"
            key_path = Path(temp) / "key.pem"
            cert_path.write_text("placeholder", encoding="ascii")
            key_path.write_text("placeholder", encoding="ascii")
            key_path.chmod(0o600)
            result = subprocess.run([sys.executable, str(script), "--bind", "0.0.0.0",
                                     "--port", "0", "--tls-cert", str(cert_path),
                                     "--tls-key", str(key_path), "--access-password-file",
                                     str(password_path)], capture_output=True, text=True, timeout=3)
        self.assertEqual(result.returncode, 2)
        self.assertIn("--allowed-hosts", result.stderr)

    def test_server_rejects_world_readable_password_file(self):
        script = ROOT / "tools" / "snapcast_center" / "server.py"
        with tempfile.TemporaryDirectory() as temp:
            password_path = Path(temp) / "password"
            password_path.write_text("0123456789abcdef01234567", encoding="ascii")
            password_path.chmod(0o644)
            cert_path = Path(temp) / "cert.pem"
            key_path = Path(temp) / "key.pem"
            cert_path.write_text("placeholder", encoding="ascii")
            key_path.write_text("placeholder", encoding="ascii")
            key_path.chmod(0o600)
            result = subprocess.run([sys.executable, str(script), "--bind", "0.0.0.0",
                                     "--port", "0", "--tls-cert", str(cert_path),
                                     "--tls-key", str(key_path), "--access-password-file",
                                     str(password_path), "--allowed-hosts", "speaker.local"],
                                    capture_output=True, text=True, timeout=3)
        self.assertEqual(result.returncode, 2)
        self.assertIn("口令文件权限过宽", result.stderr)


if __name__ == "__main__":
    unittest.main()
