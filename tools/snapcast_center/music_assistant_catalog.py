"""Narrow native-screen adapter for the board's configured Music Assistant."""
import ctypes
import hashlib
import os
import json
import shlex
import stat
import struct
import sys
import tempfile
import threading
import urllib.request
from pathlib import Path
from types import SimpleNamespace


class MusicAssistantCatalog:
    def __init__(self, credentials_path=None):
        self._media = {}
        self._playlists = {}
        self._lock = threading.RLock()
        self._cover_url = ""
        self._cover_inflight = False
        self._thumbs_inflight = False
        self.cover_output_path = Path(os.environ.get(
            "XR_UI_DYNAMIC_COVER_FILE", "/tmp/xiaorui-ma-cover.bmp"))
        self.thumbs_dir = Path(os.environ.get(
            "XR_UI_DYNAMIC_THUMBS_DIR", "/tmp/xiaorui-ma-thumbs"))
        self.credentials_path = Path(credentials_path or os.environ.get(
            "XR_MA_CREDENTIALS_FILE",
            "/data/xiaorui/snapcast/music-state/private/ma-credentials.json"))

    @staticmethod
    def _private_settings(credentials_path=None):
        allowed = {
            "XR_MA_URL": "base_url", "XR_MA_USERNAME": "username",
            "XR_MA_PASSWORD": "password", "XR_MA_ACCESS_TOKEN": "access_token",
            "XR_MA_PLAYER_NAME": "player_name",
            "XR_MA_PLAYER_ID": "player_id",
            "XR_MA_PROVIDER_DOMAIN": "provider_domain",
        }
        candidates = [os.environ.get("XR_MA_ENV_FILE", ""),
                     "/data/xiaorui-ui/ma-kiosk.env",
                     "/data/xiaorui-gateway/data/ma-voice.env"]
        values = {}
        for candidate in candidates:
            if not candidate:
                continue
            try:
                path = Path(candidate)
                metadata = path.stat()
                if metadata.st_uid != 0 or stat.S_IMODE(metadata.st_mode) not in (0o400, 0o600):
                    continue
                for raw_line in path.read_text(encoding="utf-8").splitlines():
                    line = raw_line.strip()
                    if not line or line.startswith("#") or "=" not in line:
                        continue
                    key, raw_value = line.split("=", 1)
                    key = key.strip()
                    if key not in allowed:
                        continue
                    try:
                        parts = shlex.split(raw_value, comments=True, posix=True)
                    except ValueError:
                        continue
                    values[allowed[key]] = parts[0] if parts else ""
            except OSError:
                continue
        # The UI-managed configuration is authoritative over legacy env files.
        # It is written atomically with mode 0600 and is never returned to clients.
        path = Path(credentials_path or os.environ.get(
            "XR_MA_CREDENTIALS_FILE",
            "/data/xiaorui/snapcast/music-state/private/ma-credentials.json"))
        try:
            metadata = path.stat()
            if (metadata.st_uid == os.geteuid()
                    and stat.S_IMODE(metadata.st_mode) == 0o600):
                data = json.loads(path.read_text(encoding="utf-8"))
                if isinstance(data, dict):
                    if isinstance(data.get("base_url"), str):
                        values["base_url"] = data["base_url"]
                    if isinstance(data.get("access_token"), str):
                        values["access_token"] = data["access_token"]
        except (OSError, ValueError, TypeError):
            pass
        return values

    def _client(self, override=None):
        # The board gateway ships this client and the websockets dependency.
        # Keeping the adapter here lets the local music controller reuse its
        # established authentication/player selection instead of duplicating it.
        gateway_server = os.environ.get(
            "XR_MA_GATEWAY_SERVER", "/data/xiaorui-gateway/server")
        if gateway_server not in sys.path:
            sys.path.insert(0, gateway_server)
        from core.utils import music_assistant

        private = self._private_settings(self.credentials_path)
        override = override or {}
        plugin = {
            "enabled": True,
            # The UI-managed token and URL must override legacy process env.
            "_prefer_plugin_config": True,
            "base_url": override.get("base_url") or private.get("base_url", "")
                        or os.environ.get("XR_MA_URL", ""),
            "username": os.environ.get("XR_MA_USERNAME", "") or private.get("username", ""),
            "password": os.environ.get("XR_MA_PASSWORD", "") or private.get("password", ""),
            "access_token": override.get("access_token") or private.get("access_token", "")
                            or os.environ.get("XR_MA_ACCESS_TOKEN", ""),
            "player_name": os.environ.get("XR_MA_PLAYER_NAME", "")
                           or private.get("player_name", ""),
            "player_id": os.environ.get("XR_MA_PLAYER_ID", "")
                         or private.get("player_id", ""),
            "provider_domain": os.environ.get("XR_MA_PROVIDER_DOMAIN", "")
                               or private.get("provider_domain", ""),
        }
        conn = SimpleNamespace(config={"plugins": {"music_assistant": plugin}})
        return music_assistant, conn

    def connection_settings(self):
        settings = self._private_settings(self.credentials_path)
        configured = bool(settings.get("access_token") or
                          (settings.get("username") and settings.get("password")))
        result = {"configured": configured, "base_url": settings.get("base_url", ""),
                  "connected": False}
        if not configured:
            return result
        try:
            self._test_active_connection()
            result["connected"] = True
        except Exception as exc:
            message = str(exc).casefold()
            if "access token" in message and ("invalid" in message or "expired" in message):
                result["error"] = "访问令牌无效或已过期，请更新设备连接配置。"
            elif "authentication" in message or "登录失败" in message:
                result["error"] = "Music Assistant 登录失败，请检查连接配置。"
            else:
                result["error"] = "Music Assistant 暂时不可用，请检查服务与网络连接。"
        return result

    def _test_active_connection(self):
        client, conn = self._client()
        client.browse(conn, limit=1)

    @staticmethod
    def _validate_base_url(base_url):
        from urllib.parse import urlsplit

        if not isinstance(base_url, str) or len(base_url) > 512:
            raise ValueError("Music Assistant 地址无效")
        parsed = urlsplit(base_url.strip())
        if (parsed.scheme not in ("http", "https") or not parsed.hostname
                or parsed.username or parsed.password or parsed.query or parsed.fragment):
            raise ValueError("请填写有效的 Music Assistant 地址")
        return base_url.strip()

    @classmethod
    def _validate_connection_input(cls, base_url, access_token):
        base_url = cls._validate_base_url(base_url)
        if not isinstance(access_token, str) or not access_token.strip() or len(access_token) > 4096:
            raise ValueError("请填写管理员生成的访问令牌")
        if any(ord(char) < 0x21 for char in access_token):
            raise ValueError("访问令牌格式无效")
        return base_url, access_token.strip()

    def _verify_connection(self, base_url, access_token):
        client, conn = self._client({"base_url": base_url, "access_token": access_token})
        client.browse(conn, limit=1)

    def configure(self, base_url, access_token):
        base_url, access_token = self._validate_connection_input(base_url, access_token)
        # Verify before replacing the current working credentials.
        self._verify_connection(base_url, access_token)
        self._save_credentials(base_url, access_token)
        return {"ok": True, "configured": True, "base_url": base_url}

    def _save_credentials(self, base_url, access_token):
        self.credentials_path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        os.chmod(self.credentials_path.parent, 0o700)
        fd, temporary = tempfile.mkstemp(prefix=".ma-credentials.", dir=self.credentials_path.parent)
        try:
            os.fchmod(fd, 0o600)
            with os.fdopen(fd, "w", encoding="utf-8") as stream:
                json.dump({"base_url": base_url, "access_token": access_token}, stream)
                stream.flush()
                os.fsync(stream.fileno())
            os.replace(temporary, self.credentials_path)
        finally:
            try:
                os.unlink(temporary)
            except FileNotFoundError:
                pass

    def configure_with_login(self, base_url, username, password):
        base_url = self._validate_base_url(base_url)
        if not isinstance(username, str) or not username.strip() or len(username) > 256:
            raise ValueError("请填写 Music Assistant 用户名")
        if (not isinstance(password, str) or not password or len(password) > 4096
                or "\x00" in password):
            raise ValueError("请填写有效的 Music Assistant 密码")
        client, _conn = self._client()
        token = client.create_long_lived_token(base_url, username.strip(), password)
        if not isinstance(token, str) or not token.strip() or len(token) > 4096:
            raise RuntimeError("Music Assistant 未返回设备访问凭据")
        token = token.strip()
        self._verify_connection(base_url, token)
        self._save_credentials(base_url, token)
        return {"ok": True, "configured": True, "base_url": base_url}

    _BUILTIN_PLAYLIST_NAMES = {
        "500 random tracks (from library)": "随机 500 首",
        "all favorited tracks": "全部收藏",
        "infinite mix (favorites)": "无限混音（收藏）",
        "infinite mix (library)": "无限混音（曲库）",
        "random album (from library)": "随机专辑",
        "random artist (from library)": "随机歌手",
        "recently added tracks": "最近添加",
        "recently played tracks": "最近播放",
    }

    def _format_track_items(self, media_items):
        tracks = []
        media_cache = {}
        thumb_jobs = []
        for item in media_items:
            if not isinstance(item, dict):
                continue
            uri = item.get("uri")
            if not isinstance(uri, str) or not uri:
                continue
            title = str(item.get("name") or item.get("title") or "未命名歌曲")
            artists = item.get("artists") or []
            artist = (artists[0].get("name", "") if artists and isinstance(artists[0], dict)
                      else str(item.get("artist", "")))
            album = item.get("album") or {}
            if isinstance(album, dict):
                album = album.get("name", "")
            try:
                duration = int(float(item.get("duration") or 0))
            except (TypeError, ValueError, OverflowError):
                duration = 0
            thumb_url = self._first_image_url(item)
            thumb_path = ""
            if thumb_url:
                digest = hashlib.md5(thumb_url.encode("utf-8")).hexdigest()[:12]
                target = self.thumbs_dir / f"{digest}.bmp"
                thumb_path = str(target)
                if not target.is_file():
                    thumb_jobs.append((thumb_url, target))
            tracks.append({"id": uri, "title": title, "artist": artist,
                           "album": str(album or ""), "duration_seconds": duration,
                           "format": "MA 曲库", "source": self._source_label(uri, item),
                           "thumb_path": thumb_path,
                           "size_bytes": 0})
            media_cache[uri] = item
        if thumb_jobs:
            self._schedule_thumbs_update(thumb_jobs)
        return tracks, media_cache

    def library(self, query="", offset=0, limit=24):
        client, conn = self._client()
        media_items = client.browse(conn, query=query, offset=offset, limit=limit + 1)
        has_more = len(media_items) > limit
        media_items = media_items[:limit]
        tracks, media_cache = self._format_track_items(media_items)
        # Bound the cache to the visible catalog window; requests cannot use an
        # arbitrary media URI to ask MA to fetch content.
        with self._lock:
            self._media = media_cache
        return {"tracks": tracks, "total": None if has_more else offset + len(tracks),
                "has_more": has_more}

    @classmethod
    def _is_builtin_playlist(cls, item):
        if not isinstance(item, dict):
            return False
        domains = [str(pm.get("provider_domain") or "").casefold()
                   for pm in (item.get("provider_mappings") or ()) if isinstance(pm, dict)]
        return bool(domains) and all(d == "builtin" for d in domains)

    def playlists(self, offset=0, limit=24):
        client, conn = self._client()
        cfg = client._get_config(conn)
        raw_items = client._run_with_ma(
            cfg, "歌单列表",
            lambda ma: ma.command("music/playlists/library_items",
                                  {"limit": limit + 1, "offset": offset}),
            retry_on_disconnect=True,
        )
        if not isinstance(raw_items, list):
            raw_items = []
        has_more = len(raw_items) > limit
        raw_items = raw_items[:limit]
        # Put user playlists (QQ Music / NetEase / local) before MA builtin mixes.
        raw_items.sort(key=lambda it: (1 if self._is_builtin_playlist(it) else 0,
                                       str(it.get("name") or "").casefold()))
        tracks = []
        playlist_cache = {}
        thumb_jobs = []
        for item in raw_items:
            if not isinstance(item, dict):
                continue
            uri = item.get("uri")
            if not isinstance(uri, str) or not uri:
                continue
            raw_name = str(item.get("name") or "未命名歌单")
            builtin = self._is_builtin_playlist(item)
            title = self._BUILTIN_PLAYLIST_NAMES.get(raw_name.casefold(), raw_name)
            source = "MA 智能" if builtin else self._source_label(uri, item)
            subtitle = "MA 智能歌单" if builtin else f"{source}歌单"
            thumb_url = self._first_image_url(item)
            thumb_path = ""
            if thumb_url:
                digest = hashlib.md5(thumb_url.encode("utf-8")).hexdigest()[:12]
                target = self.thumbs_dir / f"{digest}.bmp"
                thumb_path = str(target)
                if not target.is_file():
                    thumb_jobs.append((thumb_url, target))
            tracks.append({"id": uri, "title": title, "artist": subtitle,
                           "album": "点击查看曲目", "duration_seconds": 0,
                           "format": "playlist", "source": source,
                           "thumb_path": thumb_path, "size_bytes": 0})
            playlist_cache[uri] = item
        if thumb_jobs:
            self._schedule_thumbs_update(thumb_jobs)
        with self._lock:
            self._playlists = playlist_cache
        return {"tracks": tracks, "total": None if has_more else offset + len(tracks),
                "has_more": has_more}

    def playlist_tracks(self, playlist_uri, page=0, limit=24):
        if not isinstance(playlist_uri, str) or not playlist_uri.strip():
            raise ValueError("歌单标识无效")
        with self._lock:
            cached = self._playlists.get(playlist_uri)
        if isinstance(cached, dict) and cached.get("item_id"):
            item_id = str(cached["item_id"])
            provider = str(cached.get("provider") or "library")
        elif "://playlist/" in playlist_uri:
            provider, item_id = playlist_uri.split("://playlist/", 1)
        else:
            raise ValueError("请先刷新歌单列表")
        client, conn = self._client()
        cfg = client._get_config(conn)
        raw_items = client._run_with_ma(
            cfg, "歌单曲目",
            lambda ma: ma.command("music/playlists/playlist_tracks", {
                "item_id": item_id,
                "provider_instance_id_or_domain": provider,
                "page": page,
            }),
            retry_on_disconnect=True,
        )
        if not isinstance(raw_items, list):
            raw_items = []
        has_more = len(raw_items) > limit
        raw_items = raw_items[:limit]
        tracks, media_cache = self._format_track_items(raw_items)
        with self._lock:
            self._media = media_cache
        return {"tracks": tracks, "total": None if has_more else len(tracks),
                "has_more": has_more}

    @staticmethod
    def _source_label(uri, item=None):
        candidates = []
        if isinstance(item, dict):
            for pm in item.get("provider_mappings") or ():
                if isinstance(pm, dict):
                    candidates.append(str(pm.get("provider_domain") or ""))
                    candidates.append(str(pm.get("provider_instance") or ""))
            for img in (item.get("metadata") or {}).get("images") or ():
                if isinstance(img, dict):
                    candidates.append(str(img.get("provider") or ""))
        candidates.append(str(uri or ""))
        joined = " ".join(candidates).casefold()
        if "qqmusic" in joined:
            return "QQ 音乐"
        if "netease" in joined or "cloudmusic" in joined:
            return "网易云音乐"
        if "filesystem" in joined or str(uri or "").casefold().startswith("file:"):
            return "本地音乐"
        return "Music Assistant"

    def play(self, uri):
        with self._lock:
            playlist = self._playlists.get(uri)
            media = self._media.get(uri)
            ordered_items = []
            if media is not None:
                keys = list(self._media.keys())
                idx = keys.index(uri)
                ordered_keys = keys[idx:] + keys[:idx]
                ordered_items = [self._media[k] for k in ordered_keys[:50]]
        if playlist is not None:
            client, conn = self._client()
            if hasattr(client, "_run_with_ma") and hasattr(client, "_get_config"):
                cfg = client._get_config(conn)
                timeout = getattr(client, "_PLAY_MEDIA_TIMEOUT", 12.0)
                try:
                    def _play_playlist(ma):
                        _player, queue = client._select_player(ma, cfg)
                        ma.command("player_queues/play_media", {
                            "queue_id": queue["queue_id"],
                            "media": playlist,
                            "option": "replace",
                            "start_from_beginning": True,
                        }, timeout=timeout)
                    client._run_with_ma(cfg, "小瑞音乐", _play_playlist,
                                        retry_on_disconnect=True)
                    raw_name = str(playlist.get("name") or "所选歌单")
                    title = self._BUILTIN_PLAYLIST_NAMES.get(raw_name.casefold(), raw_name)
                    return {"ok": True, "response": f"正在播放歌单：{title}"}
                except Exception as exc:
                    return {"ok": False, "error": str(exc)}
            return client.play_media(conn, playlist)
        if media is None:
            return {"ok": False, "error": "请先刷新 MA 曲库再选择歌曲"}
        client, conn = self._client()
        if (len(ordered_items) > 1
                and hasattr(client, "_run_with_ma")
                and hasattr(client, "_get_config")):
            cfg = client._get_config(conn)
            timeout = getattr(client, "_PLAY_MEDIA_TIMEOUT", 12.0)
            try:
                def _play_queue(ma):
                    _player, queue = client._select_player(ma, cfg)
                    ma.command("player_queues/play_media", {
                        "queue_id": queue["queue_id"],
                        "media": ordered_items,
                        "option": "replace",
                        "start_from_beginning": True,
                    }, timeout=timeout)
                client._run_with_ma(cfg, "小瑞音乐", _play_queue,
                                    retry_on_disconnect=True)
                title = str(media.get("name") or media.get("title") or "所选歌曲")
                return {"ok": True, "response": f"正在播放{title}"}
            except Exception as exc:
                return {"ok": False, "error": str(exc)}
        return client.play_media(conn, media)

    def control(self, action, volume=None, position_seconds=None):
        client, conn = self._client()
        if position_seconds is not None:
            return client.control(conn, action, volume=volume,
                                  position_seconds=position_seconds)
        return client.control(conn, action, volume=volume)

    @staticmethod
    def _first_image_url(item):
        if not isinstance(item, dict):
            return ""
        imgs = (item.get("metadata") or {}).get("images") or ()
        for img in imgs:
            if isinstance(img, dict):
                path = img.get("path")
                if isinstance(path, str) and len(path) <= 1024 and path.startswith(("http://", "https://")):
                    return path
        return ""

    @staticmethod
    def _render_square_bmp_bytes(bgr, size=72):
        import numpy as np
        ys = np.linspace(0, bgr.shape[0] - 1, size).astype(np.int32)
        xs = np.linspace(0, bgr.shape[1] - 1, size).astype(np.int32)
        sq = bgr[ys][:, xs]
        pixels = np.ascontiguousarray(sq[::-1]).tobytes()
        file_size = 54 + len(pixels)
        header = struct.pack(
            "<2sIHHI", b"BM", file_size, 0, 0, 54
        ) + struct.pack(
            "<IiiHHIIiiII", 40, size, size, 1, 24, 0, len(pixels),
            2835, 2835, 0, 0,
        )
        return header + pixels

    def _schedule_thumbs_update(self, jobs):
        with self._lock:
            if self._thumbs_inflight:
                return
            self._thumbs_inflight = True
        worker = threading.Thread(
            target=self._fetch_and_render_thumbs, args=(list(jobs),), daemon=True)
        worker.start()

    def _fetch_and_render_thumbs(self, jobs):
        try:
            self.thumbs_dir.mkdir(parents=True, exist_ok=True)
            for image_url, target in jobs:
                if target.is_file():
                    continue
                bmp_tmp = None
                try:
                    req = urllib.request.Request(
                        image_url, headers={"User-Agent": "XiaoruiMusic/1.0"})
                    with urllib.request.urlopen(req, timeout=5) as resp:
                        data = resp.read(4 * 1024 * 1024 + 1)
                    if not data or len(data) > 4 * 1024 * 1024:
                        continue
                    bgr = self._decode_jpeg_bgr(data)
                    if bgr is None:
                        continue
                    bmp_bytes = self._render_square_bmp_bytes(bgr, 72)
                    fd_bmp, bmp_tmp = tempfile.mkstemp(
                        prefix=".thumb.", suffix=".bmp", dir=self.thumbs_dir)
                    with os.fdopen(fd_bmp, "wb") as stream:
                        stream.write(bmp_bytes)
                        stream.flush()
                    os.chmod(bmp_tmp, 0o644)
                    os.replace(bmp_tmp, target)
                    bmp_tmp = None
                except Exception:
                    pass
                finally:
                    if bmp_tmp:
                        try:
                            os.unlink(bmp_tmp)
                        except OSError:
                            pass
        finally:
            with self._lock:
                self._thumbs_inflight = False

    def _schedule_cover_update(self, image_url):
        if not isinstance(image_url, str) or not image_url.startswith(("http://", "https://")):
            return
        with self._lock:
            if image_url == self._cover_url or self._cover_inflight:
                return
            self._cover_inflight = True
        worker = threading.Thread(
            target=self._fetch_and_render_cover, args=(image_url,), daemon=True)
        worker.start()

    @staticmethod
    def _decode_jpeg_bgr(data):
        import numpy as np
        lib = None
        for name in ("libturbojpeg.so.0", "libturbojpeg.so"):
            try:
                lib = ctypes.CDLL(name)
                break
            except OSError:
                continue
        if lib is None:
            return None
        lib.tjInitDecompress.restype = ctypes.c_void_p
        lib.tjDestroy.argtypes = [ctypes.c_void_p]
        lib.tjDecompressHeader3.argtypes = [
            ctypes.c_void_p, ctypes.c_char_p, ctypes.c_ulong,
            ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_int),
        ]
        lib.tjDecompress2.argtypes = [
            ctypes.c_void_p, ctypes.c_char_p, ctypes.c_ulong,
            ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int,
            ctypes.c_int, ctypes.c_int,
        ]
        handle = lib.tjInitDecompress()
        if not handle:
            return None
        try:
            w = ctypes.c_int()
            h = ctypes.c_int()
            subsamp = ctypes.c_int()
            colorspace = ctypes.c_int()
            if lib.tjDecompressHeader3(
                handle, data, len(data), ctypes.byref(w), ctypes.byref(h),
                ctypes.byref(subsamp), ctypes.byref(colorspace),
            ) != 0:
                return None
            width, height = w.value, h.value
            if width <= 0 or height <= 0 or width > 4096 or height > 4096:
                return None
            buf = np.empty((height, width, 3), dtype=np.uint8)
            # TJPF_BGR = 1
            if lib.tjDecompress2(
                handle, data, len(data), buf.ctypes.data,
                width, 0, height, 1, 0,
            ) != 0:
                return None
            return buf
        finally:
            lib.tjDestroy(handle)

    @staticmethod
    def _render_cover_bmp_bytes(bgr):
        import numpy as np
        h, w, _ = bgr.shape
        out_w, out_h = 956, 620

        def resize_nn(img, th, tw):
            ys = np.linspace(0, img.shape[0] - 1, th).astype(np.int32)
            xs = np.linspace(0, img.shape[1] - 1, tw).astype(np.int32)
            return img[ys][:, xs]

        # Frosted darkened background from downsampled cover
        tiny = resize_nn(bgr, 24, 36).astype(np.float32) * 0.42
        bg = resize_nn(tiny.astype(np.uint8), out_h, out_w)

        # Sharp centered cover preserving aspect ratio inside 620x620
        scale = min(620.0 / w, 620.0 / h)
        fg_w = max(1, min(620, int(round(w * scale))))
        fg_h = max(1, min(620, int(round(h * scale))))
        fg = resize_nn(bgr, fg_h, fg_w)
        ox = (out_w - fg_w) // 2
        oy = (out_h - fg_h) // 2
        bg[oy:oy + fg_h, ox:ox + fg_w] = fg

        # 24-bit uncompressed bottom-up BMP (956*3 = 2868, already 4-byte aligned)
        pixels = np.ascontiguousarray(bg[::-1]).tobytes()
        file_size = 54 + len(pixels)
        header = struct.pack(
            "<2sIHHI", b"BM", file_size, 0, 0, 54
        ) + struct.pack(
            "<IiiHHIIiiII", 40, out_w, out_h, 1, 24, 0, len(pixels),
            2835, 2835, 0, 0,
        )
        return header + pixels

    def _fetch_and_render_cover(self, image_url):
        bmp_tmp = None
        success = False
        try:
            req = urllib.request.Request(
                image_url, headers={"User-Agent": "XiaoruiMusic/1.0"})
            with urllib.request.urlopen(req, timeout=6) as resp:
                data = resp.read(4 * 1024 * 1024 + 1)
            if not data or len(data) > 4 * 1024 * 1024:
                return
            bgr = self._decode_jpeg_bgr(data)
            if bgr is None:
                return
            bmp_bytes = self._render_cover_bmp_bytes(bgr)
            self.cover_output_path.parent.mkdir(parents=True, exist_ok=True)
            fd_bmp, bmp_tmp = tempfile.mkstemp(
                prefix=".ma-cover-bmp.", suffix=".bmp", dir=self.cover_output_path.parent)
            with os.fdopen(fd_bmp, "wb") as stream:
                stream.write(bmp_bytes)
                stream.flush()
            os.chmod(bmp_tmp, 0o644)
            os.replace(bmp_tmp, self.cover_output_path)
            bmp_tmp = None
            success = True
        except Exception:
            pass
        finally:
            if bmp_tmp:
                try:
                    os.unlink(bmp_tmp)
                except OSError:
                    pass
            with self._lock:
                if success:
                    self._cover_url = image_url
                self._cover_inflight = False

    def status(self):
        client, conn = self._client()
        result = client.status_snapshot(conn)
        if not result.get("ok"):
            return result
        self._schedule_cover_update(result.get("image_url", ""))
        return {"ok": True, "queue": {
            "state": result.get("state", "idle"),
            "current_title": result.get("title", ""),
            "current_track_id": result.get("uri") or None,
            "source": self._source_label(result.get("uri") or ""),
            "current_artist": result.get("artist", ""),
            "current_album": result.get("album", ""),
            "image_url": result.get("image_url", ""),
            "position_seconds": result.get("position_seconds"),
            "position_updated_at": result.get("position_updated_at"),
            "duration_seconds": result.get("duration_seconds"),
            "index": result.get("index", 0),
            "queue_size": result.get("queue_size", 0),
            "shuffle_enabled": bool(result.get("shuffle_enabled", False)),
            "repeat_mode": str(result.get("repeat_mode") or "off").lower(),
            "volume": result.get("volume"),
            "error": result.get("error"),
        }}
