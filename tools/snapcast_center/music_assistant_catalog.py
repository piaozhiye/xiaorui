"""Narrow native-screen adapter for the board's configured Music Assistant."""
import os
import json
import shlex
import stat
import sys
import tempfile
import threading
from pathlib import Path
from types import SimpleNamespace


class MusicAssistantCatalog:
    def __init__(self, credentials_path=None):
        self._media = {}
        self._lock = threading.RLock()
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

    def library(self, query="", offset=0, limit=24):
        client, conn = self._client()
        media_items = client.browse(conn, query=query, offset=offset, limit=limit + 1)
        has_more = len(media_items) > limit
        media_items = media_items[:limit]
        tracks = []
        media_cache = {}
        for item in media_items:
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
            tracks.append({"id": uri, "title": title, "artist": artist,
                           "album": str(album or ""), "duration_seconds": duration,
                           "format": "MA 曲库", "source": self._source_label(uri),
                           "size_bytes": 0})
            media_cache[uri] = item
        # Bound the cache to the visible catalog window; requests cannot use an
        # arbitrary media URI to ask MA to fetch content.
        with self._lock:
            self._media = media_cache
        return {"tracks": tracks, "total": None if has_more else offset + len(tracks),
                "has_more": has_more}

    @staticmethod
    def _source_label(uri):
        value = uri.casefold()
        if "qqmusic" in value:
            return "QQ 音乐"
        if "netease" in value or "cloudmusic" in value:
            return "网易云音乐"
        if "filesystem" in value or "library://" in value or value.startswith("file:"):
            return "本地音乐"
        return "Music Assistant"

    def play(self, uri):
        with self._lock:
            media = self._media.get(uri)
        if media is None:
            return {"ok": False, "error": "请先刷新 MA 曲库再选择歌曲"}
        client, conn = self._client()
        return client.play_media(conn, media)

    def control(self, action, volume=None):
        client, conn = self._client()
        return client.control(conn, action, volume=volume)

    def status(self):
        client, conn = self._client()
        result = client.status_snapshot(conn)
        if not result.get("ok"):
            return result
        return {"ok": True, "queue": {
            "state": result.get("state", "idle"),
            "current_title": result.get("title", ""),
            "current_track_id": result.get("uri") or None,
            "source": self._source_label(result.get("uri") or ""),
            "current_artist": result.get("artist", ""),
            "current_album": result.get("album", ""),
            "position_seconds": result.get("position_seconds"),
            "position_updated_at": result.get("position_updated_at"),
            "duration_seconds": result.get("duration_seconds"),
            "index": result.get("index", 0),
            "queue_size": result.get("queue_size", 0),
            "error": result.get("error"),
        }}
