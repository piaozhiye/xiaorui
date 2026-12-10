"""Small Music Assistant WebSocket client for voice playback controls.

Authentication is supplied by environment variables so credentials stay out of
the shared gateway YAML.  The normal MA server WebSocket API is used; playback
continues to be rendered by the MA player (Snapcast in this installation).
"""
from __future__ import annotations

import json
import os
import random
import re
import secrets
import stat
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path
from urllib.parse import urlsplit, urlunsplit

try:
    from websockets.sync.client import connect as websocket_connect
except ImportError:  # pragma: no cover - covered by deployment preflight
    websocket_connect = None


_ACTIONS = {"play", "pause", "resume", "stop", "next", "previous",
            "volume_set", "volume_up", "volume_down", "status",
            "seek", "shuffle_toggle", "repeat_cycle"}
_SOURCE_PREFIXES = (
    ("QQ音乐的", "qqmusic"), ("QQ音乐", "qqmusic"),
    ("网易云音乐的", "netease"), ("网易云音乐", "netease"),
    ("网易云的", "netease"), ("网易云", "netease"),
)


class MusicAssistantError(RuntimeError):
    pass


def _ui_managed_config():
    """Read the private MA credentials saved by the device's music UI.

    Voice control and the library UI must use the same token. Environment
    variables remain a fallback for installations without UI-managed setup.
    """
    path = os.environ.get("XR_MA_CREDENTIALS_FILE", "").strip() or (
        "/data/xiaorui/snapcast/music-state/private/ma-credentials.json")
    flags = os.O_RDONLY | getattr(os, "O_CLOEXEC", 0) | getattr(os, "O_NOFOLLOW", 0)
    descriptor = None
    try:
        descriptor = os.open(path, flags)
        metadata = os.fstat(descriptor)
        if (not stat.S_ISREG(metadata.st_mode) or metadata.st_uid != os.geteuid()
                or stat.S_IMODE(metadata.st_mode) != 0o600):
            os.close(descriptor)
            descriptor = None
            return {}
        file = os.fdopen(descriptor, "r", encoding="utf-8")
        descriptor = None
        with file:
            data = json.load(file)
    except (OSError, ValueError, TypeError):
        return {}
    finally:
        if descriptor is not None:
            os.close(descriptor)
    if not isinstance(data, dict):
        return {}
    result = {}
    for key, maximum in (("base_url", 512), ("access_token", 4096)):
        value = data.get(key)
        if isinstance(value, str) and value.strip() and len(value) <= maximum:
            result[key] = value.strip()
    return result


def _get_config(conn):
    plugins = getattr(conn, "config", {}).get("plugins", {})
    plugin = plugins.get("music_assistant", {}) if isinstance(plugins, dict) else {}
    if not isinstance(plugin, dict):
        plugin = {}
    saved = _ui_managed_config()
    prefer_plugin = bool(plugin.get("_prefer_plugin_config"))
    def setting(env_name, plugin_name):
        configured = str(plugin.get(plugin_name, ""))
        environment = os.environ.get(env_name, "")
        if prefer_plugin:
            return configured or saved.get(plugin_name, "") or environment
        if plugin_name in saved:
            return saved[plugin_name]
        return environment or configured
    return {
        "url": setting("XR_MA_URL", "base_url").strip(),
        "username": setting("XR_MA_USERNAME", "username"),
        "password": setting("XR_MA_PASSWORD", "password"),
        "token": setting("XR_MA_ACCESS_TOKEN", "access_token"),
        "player_id": os.environ.get("XR_MA_PLAYER_ID", "").strip()
                     or str(plugin.get("player_id", "")).strip(),
        "player_name": os.environ.get("XR_MA_PLAYER_NAME", "").strip()
                       or str(plugin.get("player_name", "")).strip(),
        "provider_domain": os.environ.get("XR_MA_PROVIDER_DOMAIN", "").strip()
                           or str(plugin.get("provider_domain", "")).strip(),
    }


def _websocket_url(url):
    parsed = urlsplit(url)
    if (parsed.scheme not in ("http", "https", "ws", "wss") or not parsed.hostname
            or parsed.username or parsed.password or parsed.query or parsed.fragment):
        raise MusicAssistantError("Music Assistant 地址无效")
    scheme = {"http": "ws", "https": "wss"}.get(parsed.scheme, parsed.scheme)
    path = parsed.path.rstrip("/")
    if not path:
        path = "/ws"
    elif not path.endswith("/ws"):
        path += "/ws"
    return urlunsplit((scheme, parsed.netloc, path, "", ""))


_DEFAULT_COMMAND_TIMEOUT = 4.0
_PLAY_MEDIA_TIMEOUT = 12.0
_SEARCH_TIMEOUT = 8.0

_POOL_LOCK = threading.Lock()
_CACHED_KEY = None
_CACHED_WS = None
_CACHED_MA = None


def _close_cached_connection():
    global _CACHED_KEY, _CACHED_WS, _CACHED_MA
    ws = _CACHED_WS
    _CACHED_KEY = None
    _CACHED_WS = None
    _CACHED_MA = None
    if ws is not None:
        try:
            ws.close()
        except Exception:
            pass


def _run_with_ma(cfg, device_name, fn, *, retry_on_disconnect=True):
    """Run fn(ma) over a reusable authenticated WebSocket session.

    Reusing one connection per (endpoint, credentials, device_name) avoids
    re-authenticating every ~2 seconds during status polling and reduces
    contention on Music Assistant's event loop.
    """
    global _CACHED_KEY, _CACHED_WS, _CACHED_MA
    _validate_connection_config(cfg)
    ws_url = _websocket_url(cfg["url"])
    key = (
        id(websocket_connect), ws_url, cfg["token"],
        cfg["username"], cfg["password"], device_name,
    )
    with _POOL_LOCK:
        for attempt in range(2 if retry_on_disconnect else 1):
            reused = False
            if _CACHED_KEY == key and _CACHED_MA is not None:
                ma = _CACHED_MA
                reused = True
            else:
                _close_cached_connection()
                ws = websocket_connect(ws_url, open_timeout=4, close_timeout=1,
                                       max_size=2 * 1024 * 1024)
                ma = _MAConnection(ws)
                try:
                    _authenticate(ma, cfg, device_name=device_name)
                except Exception:
                    try:
                        ws.close()
                    except Exception:
                        pass
                    raise
                _CACHED_KEY = key
                _CACHED_WS = ws
                _CACHED_MA = ma
            try:
                return fn(ma)
            except MusicAssistantError as exc:
                if isinstance(exc.__cause__, TimeoutError):
                    _close_cached_connection()
                raise
            except Exception:
                _close_cached_connection()
                if reused and attempt == 0 and retry_on_disconnect:
                    continue
                raise


class _MAConnection:
    def __init__(self, ws, timeout=_DEFAULT_COMMAND_TIMEOUT):
        self.ws = ws
        self.timeout = timeout
        self.next_id = 1

    def command(self, name, args=None, *, timeout=None):
        message_id = str(self.next_id)
        self.next_id += 1
        message = {"message_id": message_id, "command": name}
        if args is not None:
            message["args"] = args
        self.ws.send(json.dumps(message, ensure_ascii=False))
        command_timeout = self.timeout if timeout is None else timeout
        deadline = time.monotonic() + command_timeout
        while True:
            try:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError("command deadline elapsed")
                response = json.loads(self.ws.recv(timeout=remaining))
            except TimeoutError as exc:
                raise MusicAssistantError("Music Assistant 响应超时") from exc
            except (ValueError, TypeError) as exc:
                raise MusicAssistantError("Music Assistant 返回了无效响应") from exc
            if not isinstance(response, dict) or response.get("message_id") != message_id:
                # The server sends version/event messages on the same socket.
                continue
            if "error_code" in response:
                detail = str(response.get("details") or response.get("error_code"))
                raise MusicAssistantError(f"Music Assistant: {detail[:180]}")
            return response.get("result")


def _as_items(value):
    if isinstance(value, dict):
        return list(value.values())
    return value if isinstance(value, list) else []


def _source_request(query, configured_domain):
    song = query.strip()
    domain = configured_domain
    for prefix, candidate in _SOURCE_PREFIXES:
        if song.startswith(prefix):
            song = song[len(prefix):].strip(" ：:，,、")
            domain = domain or candidate
            break
    return song, domain


def _provider_ids(ma, domain):
    if not domain:
        return None
    providers = _as_items(ma.command("providers"))
    aliases = {
        "qqmusic": ("qqmusic", "qq 音乐", "qq music"),
        "netease": ("netease", "cloud music", "网易云"),
    }.get(domain, (domain.lower(),))
    matches = [p.get("instance_id") for p in providers if isinstance(p, dict)
               and p.get("type") == "music"
               and any(alias in " ".join((str(p.get("domain", "")),
                                          str(p.get("instance_id", "")),
                                          str(p.get("name", "")))).lower()
                       for alias in aliases)
               and p.get("available", True)]
    if not matches:
        raise MusicAssistantError(f"Music Assistant 中没有可用的{domain}音乐源")
    return matches


def _is_loopback_player(player):
    info = player.get("device_info")
    if not isinstance(info, dict):
        return False
    ip = info.get("ip_address")
    if not ip and isinstance(info.get("identifiers"), dict):
        ip = info["identifiers"].get("ip_address")
    return str(ip or "").strip() in ("127.0.0.1", "::1")


_LAST_SNAPCAST_RELOAD = 0.0
_SNAPCAST_RELOAD_INTERVAL = 30.0


def _snapcast_players(ma):
    return [p for p in _as_items(ma.command("players/all")) if isinstance(p, dict)
            and p.get("available", True)
            and "snapcast" in str(p.get("provider", p.get("provider_id", ""))).lower()]


def _reload_snapcast_provider_best_effort(ma):
    """Kick MA's Snapcast provider after a Snapserver restart.

    MA retries a failed provider load with a long back-off, so a Snapserver
    restart (e.g. on Wi-Fi/IP change) can leave MA without players for minutes.
    """
    global _LAST_SNAPCAST_RELOAD
    now = time.monotonic()
    if now - _LAST_SNAPCAST_RELOAD < _SNAPCAST_RELOAD_INTERVAL:
        return []
    _LAST_SNAPCAST_RELOAD = now
    try:
        providers = ma.command("config/providers") or []
        ids = [p.get("instance_id") for p in providers
               if isinstance(p, dict) and p.get("domain") == "snapcast"
               and p.get("enabled") and p.get("instance_id")]
        if not ids:
            return []
        for instance_id in ids:
            ma.command("config/providers/reload", {"instance_id": instance_id}, timeout=10.0)
        for _ in range(6):
            time.sleep(0.5)
            players = _snapcast_players(ma)
            if players:
                return players
    except Exception:
        pass
    return []


def _select_player(ma, cfg):
    players = _snapcast_players(ma)
    if not players:
        players = _reload_snapcast_provider_best_effort(ma)
    if cfg["player_id"]:
        players = [p for p in players if p.get("player_id") == cfg["player_id"]]
    if cfg["player_name"]:
        players = [p for p in players if p.get("name") == cfg["player_name"]]
    if not players:
        raise MusicAssistantError("没有找到在线的 Snapcast 播放设备")
    queues = [q for q in _as_items(ma.command("player_queues/all")) if isinstance(q, dict)]
    if len(players) > 1:
        active_ids = set()
        for q in queues:
            if q.get("state") in ("playing", "paused", "paused".upper()):
                active_ids.add(q.get("player_id") or q.get("queue_id"))
        active = [p for p in players if p.get("player_id") in active_ids]
        if len(active) == 1:
            players = active
        else:
            local = [p for p in players if _is_loopback_player(p)]
            if len(local) == 1:
                players = local
            else:
                raise MusicAssistantError("找到多个 Snapcast 播放设备，请设置 XR_MA_PLAYER_NAME")
    player = players[0]
    player_id = player.get("player_id")
    # A player's active queue is not guaranteed to be its default queue. This
    # happens with synced/redirected playback sources: the player can expose a
    # different queue_id than player_id. Resolve the active queue explicitly
    # before falling back to the historical one-to-one mapping.
    queue = None
    try:
        active_queue = ma.command("player_queues/get_active_queue", {
            "player_id": player_id,
        })
        if (isinstance(active_queue, dict)
                and isinstance(active_queue.get("queue_id"), str)
                and active_queue["queue_id"].strip()):
            queue = active_queue
    except MusicAssistantError:
        # Older MA versions may not expose get_active_queue. Keep compatibility
        # with the queue_id == player_id mapping used by those versions.
        pass
    if queue is None:
        queue = next((q for q in queues if q.get("queue_id") == player_id
                      or q.get("player_id") == player_id), None)
    if queue is None:
        raise MusicAssistantError("Snapcast 播放设备没有可控制的播放队列")
    return player, queue


def _rank_tracks(results, query):
    """Return candidate tracks ordered by best title/artist match."""
    grouped_tracks = results.get("tracks") if isinstance(results, dict) else None
    candidates = _as_items(grouped_tracks) if grouped_tracks is not None else _as_items(results)
    tracks = [item for item in candidates if isinstance(item, dict)
              and item.get("media_type", item.get("type", "track")) == "track"]
    if not tracks:
        raise MusicAssistantError("没有找到这首歌")
    key = re.sub(r"[\W_]+", "", query.casefold(), flags=re.UNICODE)
    # Split "周杰伦的晴天" -> artist_part="周杰伦", title_part="晴天"
    parts = [p.strip() for p in re.split(r"[的\s]+", query.strip()) if p.strip()]
    title_hint = re.sub(r"[\W_]+", "", parts[-1].casefold(), flags=re.UNICODE) if len(parts) >= 2 else ""
    artist_hint = re.sub(r"[\W_]+", "", parts[0].casefold(), flags=re.UNICODE) if len(parts) >= 2 else ""

    def score(item):
        title = str(item.get("name", item.get("title", "")))
        tkey = re.sub(r"[\W_]+", "", title.casefold(), flags=re.UNICODE)
        artists = item.get("artists") or []
        anames = " ".join(
            str(a.get("name", "")) for a in artists if isinstance(a, dict)
        ).casefold()
        s = 0
        if tkey == key:
            s += 100
        elif title_hint and tkey == title_hint:
            s += 90
        elif title_hint and title_hint in tkey:
            s += 50
        if artist_hint and artist_hint in re.sub(r"[\W_]+", "", anames, flags=re.UNICODE):
            s += 40
        if any(w in title for w in ("原唱", "翻唱", "女声版", "伴奏", "DJ", "Dj")):
            s -= 20
        return s

    return sorted(tracks, key=score, reverse=True)


def _choose_track(results, query):
    return _rank_tracks(results, query)[0]


def _authenticate(ma, cfg, *, device_name="小瑞音乐"):
    if cfg["token"]:
        ma.command("auth", {"token": cfg["token"], "device_name": device_name})
        return
    login = ma.command("auth/login", {
        "username": cfg["username"], "password": cfg["password"],
        "device_name": device_name,
    })
    token = login.get("access_token", login.get("token")) if isinstance(login, dict) else None
    if not token:
        raise MusicAssistantError("Music Assistant 登录失败")
    ma.command("auth", {"token": token, "device_name": device_name})


def _try_first_time_setup(base_url, username, password):
    """Auto-create the initial MA admin user when onboarding has not run yet."""
    setup_url = base_url.rstrip("/") + "/setup"
    payload = json.dumps({
        "username": username.strip(),
        "password": password,
    }, ensure_ascii=False).encode("utf-8")
    req = urllib.request.Request(
        setup_url, data=payload,
        headers={"Content-Type": "application/json"}, method="POST",
    )
    try:
        with urllib.request.urlopen(req, timeout=6) as resp:
            return 200 <= resp.status < 300
    except urllib.error.HTTPError as exc:
        try:
            body = json.loads(exc.read().decode("utf-8", errors="replace"))
            err = str(body.get("error") or "")
        except Exception:
            err = ""
        if "at least 8 characters" in err.lower():
            raise MusicAssistantError("首次创建 MA 账户密码至少需要 8 位") from exc
        if "at least 2 characters" in err.lower():
            raise MusicAssistantError("首次创建 MA 账户用户名至少需要 2 位") from exc
        return False
    except Exception:
        return False


def _ensure_external_snapcast_best_effort(ma):
    """Ensure local external Snapcast (127.0.0.1) is configured on fresh MA."""
    try:
        providers = ma.command("config/providers") or []
        snapcast_cfg = next(
            (p for p in providers if isinstance(p, dict) and p.get("domain") == "snapcast"),
            None,
        )
        if isinstance(snapcast_cfg, dict) and snapcast_cfg.get("enabled"):
            return
        instance_id = snapcast_cfg.get("instance_id") if isinstance(snapcast_cfg, dict) else None
        if not instance_id:
            step = ma.command("config/providers/setup", {
                "provider_domain": "snapcast",
            }, timeout=12.0)
            result = step.get("result") if isinstance(step, dict) else None
            if isinstance(result, dict):
                instance_id = result.get("instance_id")
            # Let MA finish persisting the initial provider record before save.
            time.sleep(1.5)
            if not instance_id:
                providers = ma.command("config/providers") or []
                snapcast_cfg = next(
                    (p for p in providers if isinstance(p, dict) and p.get("domain") == "snapcast"),
                    None,
                )
                instance_id = (
                    snapcast_cfg.get("instance_id")
                    if isinstance(snapcast_cfg, dict) and snapcast_cfg.get("instance_id")
                    else "snapcast"
                )
        ma.command("config/providers/save", {
            "provider_domain": "snapcast",
            "instance_id": instance_id,
            "values": {
                "snapcast_use_external_server": True,
                "snapcast_server_host": "127.0.0.1",
            },
        }, timeout=12.0)
    except Exception:
        pass


def create_long_lived_token(base_url, username, password, token_name="小瑞音乐"):
    """Authenticate once and create a token for the board's local integration."""
    if not isinstance(username, str) or not username.strip() or len(username) > 256:
        raise MusicAssistantError("Music Assistant 用户名无效")
    if not isinstance(password, str) or not password or len(password) > 4096:
        raise MusicAssistantError("Music Assistant 密码无效")
    if not isinstance(token_name, str) or not token_name.strip() or len(token_name) > 128:
        raise MusicAssistantError("设备名称无效")
    if websocket_connect is None:
        raise MusicAssistantError("网关缺少 websockets 同步客户端")
    ws_url = _websocket_url(base_url)
    for attempt in range(2):
        try:
            with websocket_connect(ws_url, open_timeout=4, close_timeout=1,
                                   max_size=2 * 1024 * 1024) as ws:
                ma = _MAConnection(ws)
                login = ma.command("auth/login", {
                    "username": username.strip(), "password": password,
                    "device_name": token_name,
                })
                session_token = (login.get("access_token", login.get("token"))
                                 if isinstance(login, dict) else None)
                if not isinstance(session_token, str) or not session_token:
                    raise MusicAssistantError("Music Assistant 登录失败")
                ma.command("auth", {"token": session_token, "device_name": token_name})
                result = ma.command("auth/token/create", {
                    "name": token_name, "is_long_lived": True,
                })
                token = (result.get("token", result.get("access_token"))
                         if isinstance(result, dict) else result)
                if not isinstance(token, str) or not token:
                    raise MusicAssistantError("Music Assistant 未返回设备访问凭据")
                if attempt > 0:
                    _ensure_external_snapcast_best_effort(ma)
                return token
        except MusicAssistantError:
            raise
        except Exception:
            if attempt == 0 and _try_first_time_setup(base_url, username, password):
                continue
            raise
    raise MusicAssistantError("Music Assistant 登录失败")


def _save_ui_managed_config(base_url, access_token, credentials_path=None):
    """Atomically write private MA credentials (0600) shared by UI and voice."""
    path = Path(
        credentials_path
        or os.environ.get("XR_MA_CREDENTIALS_FILE", "").strip()
        or "/data/xiaorui/snapcast/music-state/private/ma-credentials.json"
    )
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    os.chmod(path.parent, 0o700)
    fd, temporary = tempfile.mkstemp(prefix=".ma-credentials.", dir=path.parent)
    try:
        os.fchmod(fd, 0o600)
        with os.fdopen(fd, "w", encoding="utf-8") as stream:
            json.dump({"base_url": base_url, "access_token": access_token}, stream)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, path)
    finally:
        try:
            os.unlink(temporary)
        except FileNotFoundError:
            pass


def _write_private_text(path, text, mode):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, temporary = tempfile.mkstemp(prefix=".tmp.", dir=path.parent)
    try:
        os.fchmod(fd, mode)
        with os.fdopen(fd, "w", encoding="utf-8") as stream:
            stream.write(text)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, path)
    finally:
        try:
            os.unlink(temporary)
        except FileNotFoundError:
            pass


def _wait_for_ma_http(base_url, wait_seconds=120):
    """Wait until local MA HTTP server responds (even with 401/404)."""
    probe_url = base_url.rstrip("/") + "/info"
    deadline = time.monotonic() + max(0, float(wait_seconds))
    while True:
        try:
            with urllib.request.urlopen(probe_url, timeout=3):
                return True
        except urllib.error.HTTPError:
            return True
        except Exception:
            if time.monotonic() >= deadline:
                return False
            time.sleep(2.0)


def auto_provision_local(
    *,
    base_url=None,
    username=None,
    password=None,
    credentials_path=None,
    wait_seconds=120,
    token_name="小瑞音乐",
):
    """Zero-touch first-boot MA onboarding + token binding + local Snapcast setup.

    Never overwrites existing credentials or custom user accounts.
    """
    creds_file = (
        credentials_path
        or os.environ.get("XR_MA_CREDENTIALS_FILE", "").strip()
        or "/data/xiaorui/snapcast/music-state/private/ma-credentials.json"
    )
    try:
        p = Path(creds_file)
        if p.is_file() and p.stat().st_size > 0:
            data = json.loads(p.read_text(encoding="utf-8"))
            if isinstance(data, dict) and isinstance(data.get("access_token"), str) and data["access_token"].strip():
                return {"ok": True, "action": "already_configured"}
    except (OSError, ValueError, TypeError):
        pass

    target_url = (base_url or os.environ.get("XR_MA_AUTO_URL", "") or "http://127.0.0.1:8095").strip()
    target_user = (username or os.environ.get("XR_MA_AUTO_USERNAME", "") or "xiaorui").strip()
    admin_dir = Path(creds_file).parent
    admin_file = admin_dir / "ma-admin.json"
    display_file = admin_dir.parent / "ma-admin-display.txt"
    target_pass = password or os.environ.get("XR_MA_AUTO_PASSWORD", "")
    if not target_pass:
        # Per-device random admin password; persisted before MA setup so a
        # crash between setup and token creation cannot lose it.
        try:
            saved = json.loads(admin_file.read_text(encoding="utf-8"))
            if (isinstance(saved, dict) and saved.get("username") == target_user
                    and isinstance(saved.get("password"), str) and len(saved["password"]) >= 8):
                target_pass = saved["password"]
        except (OSError, ValueError, TypeError):
            pass
    if not target_pass:
        alphabet = "abcdefghjkmnpqrstuvwxyzABCDEFGHJKMNPQRSTUVWXYZ23456789"
        target_pass = "".join(secrets.choice(alphabet) for _ in range(12))
        _write_private_text(admin_file, json.dumps(
            {"username": target_user, "password": target_pass}), 0o600)

    if not _wait_for_ma_http(target_url, wait_seconds=wait_seconds):
        return {"ok": False, "action": "ma_unreachable"}

    _try_first_time_setup(target_url, target_user, target_pass)

    try:
        token = create_long_lived_token(target_url, target_user, target_pass, token_name=token_name)
    except Exception as exc:
        return {"ok": False, "action": "login_failed", "error": type(exc).__name__}

    # Always ensure local external Snapcast (127.0.0.1) is enabled, and disable
    # smart_fades (its PyTorch model download is slow/unreliable and heavy on ARM).
    try:
        ws_url = _websocket_url(target_url)
        with websocket_connect(ws_url, open_timeout=4, close_timeout=1,
                               max_size=2 * 1024 * 1024) as ws:
            ma = _MAConnection(ws)
            ma.command("auth", {"token": token, "device_name": token_name})
            _ensure_external_snapcast_best_effort(ma)
            try:
                ma.command("config/providers/remove", {"instance_id": "smart_fades"}, timeout=8.0)
            except Exception:
                pass
    except Exception:
        pass

    _save_ui_managed_config(target_url, token, credentials_path=creds_file)
    # The device screen shows these so the owner can sign in to MA's :8095 page.
    try:
        _write_private_text(display_file, f"{target_user}\n{target_pass}\n", 0o600)
    except OSError:
        pass
    return {"ok": True, "action": "provisioned", "base_url": target_url, "username": target_user}


_SUPPORTED_MUSIC_SOURCES = (
    ("qqmusic", "QQ 音乐"),
    ("neteasecloudmusic", "网易云音乐"),
)
_ACTIVE_FLOW_META = {}


def _provider_ids_by_domain(ma, domain):
    return [
        str(p.get("instance_id") or "")
        for p in _as_items(ma.command("providers"))
        if isinstance(p, dict) and p.get("domain") == domain and p.get("instance_id")
    ]


def _cleanup_old_instances(ma, old_ids):
    for old_id in old_ids:
        try:
            ma.command("config/providers/remove", {"instance_id": old_id}, timeout=8.0)
        except Exception:
            pass


def list_music_sources(conn):
    """Return binding status for supported consumer music providers."""
    cfg = _get_config(conn)
    def _list(ma):
        providers = _as_items(ma.command("providers"))
        by_domain = {}
        for p in providers:
            if isinstance(p, dict) and p.get("type") == "music":
                by_domain.setdefault(str(p.get("domain") or ""), []).append(p)
        sources = []
        for domain, label in _SUPPORTED_MUSIC_SOURCES:
            matches = by_domain.get(domain, [])
            active = matches[0] if matches else None
            sources.append({
                "domain": domain,
                "label": label,
                "bound": active is not None,
                "available": bool(active and active.get("available", True)),
                "instance_id": str(active.get("instance_id") or "") if active else "",
            })
        return sources
    return _run_with_ma(cfg, "小瑞音乐", _list, retry_on_disconnect=True)


def start_music_source_login(conn, domain, method="qq"):
    """Start MA's QR login setup flow for qqmusic or neteasecloudmusic."""
    allowed = {d for d, _ in _SUPPORTED_MUSIC_SOURCES}
    if domain not in allowed:
        raise MusicAssistantError("不支持的音乐平台")
    cfg = _get_config(conn)
    def _start(ma):
        before_ids = _provider_ids_by_domain(ma, domain)
        step = ma.command("config/providers/setup", {
            "provider_domain": domain,
        }, timeout=15.0)
        if not isinstance(step, dict):
            raise MusicAssistantError("音乐平台登录流程初始化失败")
        flow_id = step.get("flow_id")
        if step.get("type") == "form" and flow_id:
            values = {}
            entries = step.get("entries") or []
            if domain == "qqmusic":
                values["method"] = "wx" if method == "wx" else "qq"
            else:
                for entry in entries:
                    if isinstance(entry, dict) and entry.get("key"):
                        val = entry.get("value")
                        if val is None:
                            val = entry.get("default_value")
                        if val is not None:
                            values[entry["key"]] = val
            step = ma.command("config/flows/submit", {
                "flow_id": flow_id,
                "values": values,
            }, timeout=20.0)
        if not isinstance(step, dict):
            raise MusicAssistantError("获取登录二维码失败")
        fid = step.get("flow_id") or flow_id or ""
        if fid:
            _ACTIVE_FLOW_META[fid] = (domain, before_ids)
        return {
            "flow_id": fid,
            "type": step.get("type") or "",
            "step_id": step.get("step_id") or "",
            "image": step.get("image") or "",
            "url": step.get("url") or "",
            "reason": step.get("reason") or "",
            "errors": step.get("errors") or {},
        }
    return _run_with_ma(cfg, "小瑞音乐", _start, retry_on_disconnect=True)


def poll_music_source_login(conn, flow_id):
    """Poll an in-progress MA QR login flow."""
    if not isinstance(flow_id, str) or not flow_id.strip():
        raise MusicAssistantError("登录会话无效")
    fid = flow_id.strip()
    cfg = _get_config(conn)
    def _poll(ma):
        try:
            step = ma.command("config/flows/get", {"flow_id": fid}, timeout=10.0)
        except MusicAssistantError as exc:
            msg = str(exc).lower()
            if "unknown" in msg or "finished" in msg:
                meta = _ACTIVE_FLOW_META.pop(fid, None)
                if meta:
                    domain, before_ids = meta
                    after_ids = _provider_ids_by_domain(ma, domain)
                    if len(after_ids) > len(before_ids) or set(after_ids) - set(before_ids):
                        _cleanup_old_instances(ma, before_ids)
                        return {
                            "flow_id": fid, "type": "finish", "step_id": "finish",
                            "image": "", "reason": "", "errors": {},
                        }
                return {
                    "flow_id": fid, "type": "abort", "step_id": "abort",
                    "image": "",
                    "reason": "登录失败：可能设备数超限或已取消\n请到 QQ 音乐 App 清理旧设备后重试",
                    "errors": {},
                }
            raise
        if not isinstance(step, dict):
            raise MusicAssistantError("查询登录状态失败")
        stype = step.get("type") or ""
        if stype == "finish":
            meta = _ACTIVE_FLOW_META.pop(fid, None)
            if meta:
                _cleanup_old_instances(ma, meta[1])
        elif stype in ("abort", "error"):
            _ACTIVE_FLOW_META.pop(fid, None)
        return {
            "flow_id": step.get("flow_id") or fid,
            "type": stype,
            "step_id": step.get("step_id") or "",
            "image": step.get("image") or "",
            "reason": step.get("reason") or "",
            "errors": step.get("errors") or {},
        }
    return _run_with_ma(cfg, "小瑞音乐", _poll, retry_on_disconnect=True)


def remove_music_source(conn, instance_id):
    """Remove a bound music provider instance from MA."""
    if not isinstance(instance_id, str) or not instance_id.strip():
        raise MusicAssistantError("音乐源标识无效")
    cfg = _get_config(conn)
    def _remove(ma):
        ma.command("config/providers/remove", {"instance_id": instance_id.strip()}, timeout=12.0)
        return True
    return _run_with_ma(cfg, "小瑞音乐", _remove, retry_on_disconnect=True)


def _validate_connection_config(cfg):
    if not cfg["url"]:
        raise MusicAssistantError("未配置 Music Assistant 地址")
    if not cfg["token"] and not (cfg["username"] and cfg["password"]):
        raise MusicAssistantError("未配置 Music Assistant 登录信息")
    if websocket_connect is None:
        raise MusicAssistantError("网关缺少 websockets 同步客户端")


def browse(conn, *, query="", offset=0, limit=24):
    """Return Music Assistant library tracks for the native music browser."""
    if not isinstance(query, str) or len(query) > 120:
        raise MusicAssistantError("搜索内容无效")
    if (not isinstance(offset, int) or isinstance(offset, bool) or offset < 0
            or not isinstance(limit, int) or isinstance(limit, bool)
            or not 1 <= limit <= 100):
        raise MusicAssistantError("曲库分页参数无效")
    cfg = _get_config(conn)
    def _browse(ma):
        provider_ids = _provider_ids(ma, cfg["provider_domain"])
        if query.strip():
            args = {"search_query": query.strip(), "media_types": ["track"],
                    "limit": min(100, offset + limit)}
            if provider_ids:
                args["providers"] = provider_ids
            result = ma.command("music/search", args, timeout=_SEARCH_TIMEOUT)
            items = _as_items(result.get("tracks") if isinstance(result, dict)
                              else result)
            tracks = [item for item in items if isinstance(item, dict)
                      and item.get("media_type", item.get("type", "track")) == "track"]
            return tracks[offset:offset + limit]
        args = {"limit": limit, "offset": offset}
        if provider_ids and len(provider_ids) == 1:
            args["provider"] = provider_ids[0]
        result = ma.command("music/tracks/library_items", args)
        return [item for item in _as_items(result) if isinstance(item, dict)]

    return _run_with_ma(cfg, "小瑞音乐", _browse, retry_on_disconnect=True)


def play_media(conn, media):
    """Queue one exact MA catalog item, keeping its provider identity intact."""
    if (not isinstance(media, dict) or media.get("media_type") != "track"
            or not isinstance(media.get("uri"), str) or not media["uri"].strip()):
        return {"ok": False, "error": "Music Assistant 曲目无效"}
    cfg = _get_config(conn)
    try:
        def _play(ma):
            _player, queue = _select_player(ma, cfg)
            ma.command("player_queues/play_media", {
                "queue_id": queue["queue_id"], "media": media,
                "option": "replace", "start_from_beginning": True,
            }, timeout=_PLAY_MEDIA_TIMEOUT)

        _run_with_ma(cfg, "小瑞音乐", _play, retry_on_disconnect=True)
        title = str(media.get("name") or media.get("title") or "所选歌曲")
        return {"ok": True, "response": f"正在播放{title}"}
    except MusicAssistantError as exc:
        return {"ok": False, "error": str(exc)}
    except Exception as exc:
        return {"ok": False, "error": f"Music Assistant 暂时不可用：{type(exc).__name__}"}


def status_snapshot(conn):
    """Return the MA queue's currently playing item for the native player UI."""
    cfg = _get_config(conn)
    _player, queue = _run_with_ma(
        cfg, "小瑞音乐", lambda ma: _select_player(ma, cfg),
        retry_on_disconnect=True,
    )
    queue_item = queue.get("current_item") or {}
    if not isinstance(queue_item, dict):
        queue_item = {}
    # MA serializes QueueItem separately from its underlying MediaItem. The
    # wrapper has the display name/duration, while artist, album and URI live
    # under media_item (notably for QQ Music and other provider-backed tracks).
    media_item = queue_item.get("media_item") or {}
    if not isinstance(media_item, dict):
        media_item = {}
    item = {**queue_item, **media_item}
    artists = item.get("artists") or queue_item.get("artists") or []
    artist = (artists[0].get("name", "") if artists and isinstance(artists[0], dict)
              else str(item.get("artist", "")))
    title = str(media_item.get("name") or media_item.get("title") or "")
    # Some provider queue items omit the artists array but retain "Artist -
    # Title" in the queue display name. Recover that label only when the
    # suffix exactly matches the actual media title.
    display_name = str(queue_item.get("name") or queue_item.get("title") or "")
    if not artist and title and display_name.endswith(title):
        prefix = display_name[:-len(title)].rstrip(" -–—:：")
        if prefix:
            artist = prefix
    album = item.get("album") or queue_item.get("album") or {}
    if isinstance(album, dict):
        album = album.get("name", "")
    state = str(queue.get("state", "idle")).lower()
    if state not in {"playing", "paused", "idle", "stopped"}:
        state = "playing" if queue.get("playing") else "idle"
    def nonnegative_number(value):
        try:
            number = float(value)
        except (TypeError, ValueError, OverflowError):
            return None
        return number if number >= 0 else None
    raw_items = queue.get("items")
    if isinstance(raw_items, int) and not isinstance(raw_items, bool):
        queue_size = max(0, raw_items)
    elif isinstance(raw_items, (list, tuple)):
        queue_size = len(raw_items)
    else:
        try:
            queue_size = max(0, int(queue.get("queue_size", 0) or 0))
        except (TypeError, ValueError, OverflowError):
            queue_size = 0
    image_url = ""
    image_candidates = []
    if isinstance(queue_item.get("image"), dict):
        image_candidates.append(queue_item["image"])
    meta_images = (media_item.get("metadata") or {}).get("images")
    if isinstance(meta_images, list):
        image_candidates.extend(img for img in meta_images if isinstance(img, dict))
    for img in image_candidates:
        path = img.get("path")
        if isinstance(path, str) and len(path) <= 1024 and path.startswith(("http://", "https://")):
            image_url = path
            break
    raw_vol = _player.get("volume_level") if isinstance(_player, dict) else None
    volume = (max(0, min(100, int(round(raw_vol))))
              if isinstance(raw_vol, (int, float)) and not isinstance(raw_vol, bool) else None)
    return {
        "ok": True, "state": state,
        "title": title or display_name,
        "uri": str(item.get("uri") or ""),
        "artist": artist, "album": str(album or ""),
        "image_url": image_url,
        "position_seconds": nonnegative_number(queue.get("elapsed_time")),
        "duration_seconds": nonnegative_number(item.get("duration")),
        "index": int(queue.get("current_index", queue.get("index", 0)) or 0),
        "position_updated_at": nonnegative_number(queue.get("elapsed_time_last_updated")),
        "queue_size": queue_size,
        "shuffle_enabled": bool(queue.get("shuffle_enabled", False)),
        "repeat_mode": str(queue.get("repeat_mode") or "off").lower(),
        "volume": volume,
        "error": "",
    }


def control(conn, action, *, query=None, volume=None, position_seconds=None):
    """Execute one voice command against the configured MA Snapcast player."""
    if action not in _ACTIONS:
        return {"ok": False, "error": "不支持的音乐操作"}
    cfg = _get_config(conn)
    if not cfg["url"]:
        return {"ok": False, "error": "未配置 Music Assistant 地址"}
    if not cfg["token"] and not (cfg["username"] and cfg["password"]):
        return {"ok": False, "error": "未配置 Music Assistant 登录信息"}
    if action == "play" and query is not None and not isinstance(query, str):
        return {"ok": False, "error": "歌曲名称无效"}
    if action == "volume_set" and (not isinstance(volume, int) or isinstance(volume, bool)
                                    or not 0 <= volume <= 100):
        return {"ok": False, "error": "音量需要是 0 到 100 的整数"}
    if action == "seek":
        if (isinstance(position_seconds, bool)
                or not isinstance(position_seconds, (int, float))
                or position_seconds < 0):
            return {"ok": False, "error": "跳转位置无效"}
    if websocket_connect is None:
        return {"ok": False, "error": "网关缺少 websockets 同步客户端"}
    try:
        ws_url = _websocket_url(cfg["url"])
        with websocket_connect(ws_url, open_timeout=4, close_timeout=1,
                               max_size=2 * 1024 * 1024) as ws:
            ma = _MAConnection(ws)
            if cfg["token"]:
                ma.command("auth", {"token": cfg["token"], "device_name": "小瑞语音"})
            else:
                login = ma.command("auth/login", {
                    "username": cfg["username"], "password": cfg["password"],
                    "device_name": "小瑞语音",
                })
                token = login.get("access_token", login.get("token")) if isinstance(login, dict) else None
                if not token:
                    raise MusicAssistantError("Music Assistant 登录失败")
                ma.command("auth", {"token": token, "device_name": "小瑞语音"})
            player, queue = _select_player(ma, cfg)
            player_id = player["player_id"]
            queue_id = queue["queue_id"]
            if action == "play":
                song, domain = _source_request(query or "", cfg["provider_domain"])
                provider_ids = _provider_ids(ma, domain)
                if not song or song.casefold() == "random":
                    library_args = {"limit": 100, "offset": 0}
                    if provider_ids and len(provider_ids) == 1:
                        library_args["provider"] = provider_ids[0]
                    tracks = [item for item in _as_items(
                        ma.command("music/tracks/library_items", library_args))
                        if isinstance(item, dict)]
                    if not tracks:
                        raise MusicAssistantError("Music Assistant 曲库中没有可随机播放的歌曲")
                    candidates = [random.choice(tracks)]
                else:
                    search_args = {
                        "search_query": song, "media_types": ["track"], "limit": 10,
                    }
                    if provider_ids:
                        search_args["providers"] = provider_ids
                    results = ma.command("music/search", search_args, timeout=_SEARCH_TIMEOUT)
                    candidates = _rank_tracks(results, song)[:4]
                last_err = None
                track = candidates[0]
                for cand in candidates:
                    media_target = (cand.get("uri")
                                    if isinstance(cand.get("uri"), str) and cand["uri"].strip()
                                    else cand)
                    try:
                        ma.command("player_queues/play_media", {
                            "queue_id": queue_id, "media": media_target, "option": "replace",
                            "start_from_beginning": True,
                        }, timeout=_PLAY_MEDIA_TIMEOUT)
                        track = cand
                        last_err = None
                        break
                    except MusicAssistantError as exc:
                        last_err = exc
                if last_err is not None:
                    raise last_err
                title = str(track.get("name", track.get("title", song)))
                return {"ok": True, "response": f"正在播放{title}"}
            if action == "status":
                item = queue.get("current_item") or {}
                title = item.get("name", "") if isinstance(item, dict) else ""
                state = str(queue.get("state", "idle")).lower()
                if not title:
                    return {"ok": True, "response": "当前没有正在播放的音乐", "active": False}
                paused = state in ("paused", "idle") or not queue.get("playing", state == "playing")
                response = f"{title}，已暂停" if paused else f"正在播放{title}"
                return {"ok": True, "response": response, "active": True, "state": state}
            if action in ("volume_set", "volume_up", "volume_down"):
                if action == "volume_set":
                    ma.command("players/cmd/volume_set", {
                        "player_id": player_id, "volume_level": volume,
                    })
                    return {"ok": True, "response": f"音量调到{volume}%了"}
                current_volume = player.get("volume_level")
                if not isinstance(current_volume, int) or isinstance(current_volume, bool):
                    raise MusicAssistantError("读取 Music Assistant 音量失败")
                delta = 15 if action == "volume_up" else -15
                target_volume = max(0, min(100, current_volume + delta))
                ma.command("players/cmd/volume_set", {
                    "player_id": player_id, "volume_level": target_volume,
                })
                response = "音量调大了" if action == "volume_up" else "音量调小了"
                return {"ok": True, "response": response}
            if action == "previous":
                # Music Assistant interprets PREVIOUS as “restart this track”
                # once playback has progressed past its restart threshold. A
                # spoken “上一首” should skip the current item, so follow that
                # restart with one more previous command in this case. Route
                # through the player command so MA resolves its current active
                # or synced queue instead of trusting a possibly stale queue_id.
                try:
                    elapsed = float(queue.get("elapsed_time", 0) or 0)
                except (TypeError, ValueError, OverflowError):
                    elapsed = 0
                if str(queue.get("state", "")).lower() == "playing":
                    try:
                        updated_at = float(queue.get("elapsed_time_last_updated"))
                    except (TypeError, ValueError, OverflowError):
                        updated_at = 0
                    now = time.time()
                    if updated_at > 0 and updated_at <= now:
                        elapsed += now - updated_at
                repeat = 2 if elapsed > 5 else 1
                for _ in range(repeat):
                    ma.command("players/cmd/previous", {"player_id": player_id})
            elif action == "next":
                # Let MA resolve the queue currently attached to this player.
                # A player can switch to a synced queue whose queue_id differs
                # from its default queue_id, making player_queues/next fail.
                ma.command("players/cmd/next", {"player_id": player_id})
            elif action == "seek":
                ma.command("player_queues/seek", {
                    "queue_id": queue_id, "position": int(position_seconds),
                })
                return {"ok": True, "response": "已定位到曲目位置"}
            elif action == "shuffle_toggle":
                new_shuffle = not bool(queue.get("shuffle_enabled", False))
                ma.command("player_queues/shuffle", {
                    "queue_id": queue_id, "shuffle_enabled": new_shuffle,
                })
                return {"ok": True,
                        "response": "已开启随机播放" if new_shuffle else "已关闭随机播放",
                        "shuffle_enabled": new_shuffle}
            elif action == "repeat_cycle":
                cur_repeat = str(queue.get("repeat_mode") or "off").lower()
                next_repeat = {"off": "all", "all": "one", "one": "off"}.get(cur_repeat, "all")
                ma.command("player_queues/repeat", {
                    "queue_id": queue_id, "repeat_mode": next_repeat,
                })
                repeat_reply = {"all": "已切到列表循环", "one": "已切到单曲循环",
                                "off": "已关闭循环"}[next_repeat]
                return {"ok": True, "response": repeat_reply, "repeat_mode": next_repeat}
            else:
                ma.command(f"player_queues/{action}", {"queue_id": queue_id})
            responses = {"pause": "好，暂停了", "resume": "好，继续播放",
                         "stop": "好，音乐停了", "next": "好，切到下一首了",
                         "previous": "好，切到上一首了"}
            return {"ok": True, "response": responses[action]}
    except MusicAssistantError as exc:
        return {"ok": False, "error": str(exc)}
    except Exception as exc:
        # Do not include environment credentials or request payloads in errors.
        return {"ok": False, "error": f"Music Assistant 暂时不可用：{type(exc).__name__}"}
