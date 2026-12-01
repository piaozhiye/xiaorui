"""Control the local QPlay/DLNA renderer when it owns the active audio session."""
from dataclasses import dataclass
import ipaddress
import os
import socket
import time
import urllib.error
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET


SSDP_ADDRESS = ("239.255.255.250", 1900)
AVTRANSPORT = "urn:schemas-upnp-org:service:AVTransport:1"
RENDERING_CONTROL = "urn:schemas-upnp-org:service:RenderingControl:1"
MEDIA_RENDERER = "urn:schemas-upnp-org:device:MediaRenderer:1"
_DISCOVERY_TIMEOUT = 0.45
_HTTP_TIMEOUT = 1.2


class QPlayError(RuntimeError):
    pass


@dataclass(frozen=True)
class Renderer:
    location: str
    avtransport_url: str
    rendering_url: str
    avtransport_actions: frozenset
    rendering_actions: frozenset


def _local_address():
    """Return the source address the board would use for SSDP multicast."""
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.connect(SSDP_ADDRESS)
        return sock.getsockname()[0]
    except OSError as exc:
        raise QPlayError(f"无法确定本机局域网地址：{exc}") from exc
    finally:
        sock.close()


def _ssdp_headers(payload):
    headers = {}
    for line in payload.splitlines()[1:]:
        if ":" in line:
            key, value = line.split(":", 1)
            headers[key.strip().lower()] = value.strip()
    return headers


def _tag_text(element, name):
    for child in element.iter():
        if child.tag.rsplit("}", 1)[-1] == name:
            return child.text or ""
    return ""


def _http_xml(url):
    request = urllib.request.Request(url, headers={"Accept": "text/xml"})
    try:
        with urllib.request.urlopen(request, timeout=_HTTP_TIMEOUT) as response:
            if response.status != 200:
                raise QPlayError(f"QPlay 设备返回 HTTP {response.status}")
            data = response.read(1024 * 1024 + 1)
    except (urllib.error.URLError, OSError, TimeoutError) as exc:
        raise QPlayError(f"QPlay 设备暂时不可用：{exc}") from exc
    if len(data) > 1024 * 1024:
        raise QPlayError("QPlay 设备描述超过大小限制")
    try:
        return ET.fromstring(data)
    except ET.ParseError as exc:
        raise QPlayError("QPlay 设备描述格式无效") from exc


def _local_url(base, value, local_ip):
    if not value:
        raise QPlayError("QPlay 设备描述缺少控制地址")
    try:
        url = urllib.parse.urljoin(base, value)
        parsed = urllib.parse.urlsplit(url)
        local = (parsed.hostname == local_ip and parsed.scheme == "http"
                 and parsed.username is None and parsed.password is None
                 and not parsed.fragment)
        if parsed.port is not None and not 1 <= parsed.port <= 65535:
            local = False
    except ValueError:
        local = False
    if not local or parsed.username or parsed.password:
        raise QPlayError("QPlay 描述包含非本机控制地址")
    return url


def _service_details(root, service_type, location, local_ip):
    for service in root.iter():
        if service.tag.rsplit("}", 1)[-1] != "service":
            continue
        fields = {_tag.tag.rsplit("}", 1)[-1]: (_tag.text or "")
                  for _tag in service}
        if fields.get("serviceType") != service_type:
            continue
        control = _local_url(location, fields.get("controlURL", ""), local_ip)
        scpd_url = _local_url(location, fields.get("SCPDURL", ""), local_ip)
        scpd = _http_xml(scpd_url)
        actions = frozenset(_tag_text(action, "name") for action in scpd.iter()
                            if action.tag.rsplit("}", 1)[-1] == "action")
        return control, actions
    raise QPlayError(f"QPlay 设备缺少 {service_type.rsplit(':', 2)[-2]} 服务")


def _discover_renderer(friendly_name="Xiaorui", timeout=_DISCOVERY_TIMEOUT):
    """Discover this board's renderer, avoiding commands to other LAN devices."""
    local_ip = _local_address()
    try:
        ipaddress.ip_address(local_ip)
    except ValueError as exc:
        raise QPlayError("本机局域网地址无效") from exc
    request = (
        "M-SEARCH * HTTP/1.1\r\n"
        "HOST: 239.255.255.250:1900\r\n"
        'MAN: "ssdp:discover"\r\n'
        "MX: 1\r\n"
        f"ST: {MEDIA_RENDERER}\r\n\r\n"
    ).encode("ascii")
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    try:
        sock.settimeout(timeout)
        sock.sendto(request, SSDP_ADDRESS)
        deadline = time.monotonic() + timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                break
            sock.settimeout(remaining)
            try:
                payload, _address = sock.recvfrom(8192)
            except socket.timeout:
                break
            headers = _ssdp_headers(payload.decode("latin1", "replace"))
            location = headers.get("location")
            if not location:
                continue
            try:
                parsed = urllib.parse.urlsplit(location)
            except ValueError:
                continue
            if (parsed.scheme != "http" or parsed.hostname != local_ip
                    or parsed.username is not None or parsed.password is not None
                    or parsed.fragment):
                continue
            try:
                root = _http_xml(location)
            except QPlayError:
                continue
            name = _tag_text(root, "friendlyName").strip()
            if name != friendly_name:
                continue
            av_url, av_actions = _service_details(
                root, AVTRANSPORT, location, local_ip)
            rc_url, rc_actions = _service_details(
                root, RENDERING_CONTROL, location, local_ip)
            return Renderer(location, av_url, rc_url, av_actions, rc_actions)
    except OSError as exc:
        raise QPlayError(f"QPlay 局域网发现失败：{exc}") from exc
    finally:
        sock.close()

    return None


def _soap_action(renderer, service, action, arguments=None):
    if service == "AVTransport":
        service_type, url = AVTRANSPORT, renderer.avtransport_url
        supported = renderer.avtransport_actions
    elif service == "RenderingControl":
        service_type, url = RENDERING_CONTROL, renderer.rendering_url
        supported = renderer.rendering_actions
    else:
        raise QPlayError("不支持的 QPlay 控制服务")
    if action not in supported:
        raise QPlayError(f"QPlay 接收器不支持 {action}")
    arguments = arguments or {}
    body_args = "".join(f"<{key}>{value}</{key}>" for key, value in arguments.items())
    envelope = (
        '<?xml version="1.0" encoding="utf-8"?>'
        '<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
        's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/">'
        f'<s:Body><u:{action} xmlns:u="{service_type}">{body_args}'
        f"</u:{action}></s:Body></s:Envelope>"
    ).encode("utf-8")
    request = urllib.request.Request(url, data=envelope, method="POST", headers={
        "Content-Type": 'text/xml; charset="utf-8"',
        "SOAPACTION": f'"{service_type}#{action}"',
    })
    try:
        with urllib.request.urlopen(request, timeout=_HTTP_TIMEOUT) as response:
            payload = response.read(1024 * 1024 + 1)
    except urllib.error.HTTPError as exc:
        payload = exc.read(65536)
        try:
            fault = ET.fromstring(payload)
            description = _tag_text(fault, "errorDescription")
        except ET.ParseError:
            description = ""
        raise QPlayError(description or f"QPlay {action} 操作失败（HTTP {exc.code}）") from exc
    except (urllib.error.URLError, OSError, TimeoutError) as exc:
        raise QPlayError(f"QPlay {action} 操作失败：{exc}") from exc
    if len(payload) > 1024 * 1024:
        raise QPlayError("QPlay 控制响应超过大小限制")
    if not payload.strip():
        return {}
    try:
        root = ET.fromstring(payload)
    except ET.ParseError as exc:
        raise QPlayError("QPlay 控制响应格式无效") from exc
    result = {}
    for node in root.iter():
        if node.tag.rsplit("}", 1)[-1] == f"{action}Response":
            result = {child.tag.rsplit("}", 1)[-1]: child.text or "" for child in node}
            break
    return result


def _track_title(metadata):
    if not metadata:
        return ""
    try:
        root = ET.fromstring(metadata)
    except ET.ParseError:
        return ""
    for node in root.iter():
        if node.tag.rsplit("}", 1)[-1] == "title" and node.text:
            return node.text.strip()
    return ""


def _qplay_config(conn):
    plugins = conn.config.get("plugins", {})
    config = plugins.get("qplay", {}) if isinstance(plugins, dict) else {}
    if not isinstance(config, dict):
        config = {}
    enabled = config.get("enabled") is True or os.environ.get(
        "XR_QPLAY_CONTROL", "").strip().lower() in {"1", "true", "yes", "on"}
    name = str(config.get("friendly_name") or os.environ.get(
        "XR_QPLAY_NAME", "Xiaorui")).strip()
    return enabled, name


def _friendly_error(exc):
    """Keep device-side protocol errors understandable and TTS-safe."""
    message = str(exc).strip()
    lowered = message.casefold()
    if "no next track is queued" in lowered:
        return "当前接收器没有收到 QQ 播放列表，只收到正在播放的曲目；请在手机 QQ 音乐切歌"
    if "no previous track is available" in lowered:
        return "接收器没有上一首记录；请在手机 QQ 音乐切歌"
    return message or "QPlay 操作失败，请检查手机投放状态"


def enabled(conn):
    """Whether voice routing should probe the local QPlay renderer."""
    return _qplay_config(conn)[0]


def control_if_active(conn, action, *, query=None, volume=None):
    """Return a result for active QPlay, otherwise None for the current backend."""
    enabled, friendly_name = _qplay_config(conn)
    if not enabled:
        return None
    try:
        renderer = _discover_renderer(friendly_name=friendly_name)
        if renderer is None:
            return None
        info = {"InstanceID": "0"}
        transport = _soap_action(renderer, "AVTransport", "GetTransportInfo", info)
        state = transport.get("CurrentTransportState", "UNKNOWN").upper()
        if state not in {"PLAYING", "PAUSED_PLAYBACK", "TRANSITIONING"}:
            return None
        media = _soap_action(renderer, "AVTransport", "GetMediaInfo", info)
        title = _track_title(media.get("CurrentURIMetaData", ""))
        state_name = {"PLAYING": "playing", "PAUSED_PLAYBACK": "paused",
                      "TRANSITIONING": "transitioning"}[state]
        base = {"active": True, "state": state_name, "track": title}
        if action == "status":
            if title:
                suffix = {"PLAYING": "，播放中", "PAUSED_PLAYBACK": "，已暂停",
                          "TRANSITIONING": "，正在切换"}[state]
                response = title + suffix
            else:
                response = {"PLAYING": "QPlay 音乐正在播放",
                            "PAUSED_PLAYBACK": "QPlay 音乐已暂停",
                            "TRANSITIONING": "QPlay 音乐正在切换"}[state]
            return {"ok": True, **base, "response": response}
        if action in {"next", "previous"}:
            label = "下一首" if action == "next" else "上一首"
            soap_name = "Next" if action == "next" else "Previous"
            if soap_name not in renderer.avtransport_actions:
                return {"ok": False, **base,
                        "error": f"当前 QPlay 接收器不能远程切换{label}，请在手机 QQ 音乐操作"}
            _soap_action(renderer, "AVTransport", soap_name, info)
            return {"ok": True, **base, "response": f"好，切到{label}了"}
        if action == "play" and query:
            return {"ok": False, **base,
                    "error": "QPlay 播放指定歌曲请在手机 QQ 音乐点播；小瑞可以控制当前投放"}
        if action in {"play", "resume"}:
            _soap_action(renderer, "AVTransport", "Play", {**info, "Speed": "1"})
            return {"ok": True, **base, "response": "好，继续播放"}
        if action == "pause":
            _soap_action(renderer, "AVTransport", "Pause", info)
            return {"ok": True, **base, "response": "好，暂停了"}
        if action == "stop":
            _soap_action(renderer, "AVTransport", "Stop", info)
            return {"ok": True, **base, "response": "好，音乐停了"}
        if action in {"volume_set", "volume_up", "volume_down"}:
            if action == "volume_set":
                if not isinstance(volume, int) or isinstance(volume, bool) or not 0 <= volume <= 100:
                    return {"ok": False, **base, "error": "音量需要是 0 到 100 的整数"}
                target = volume
            else:
                current = _soap_action(renderer, "RenderingControl", "GetVolume",
                                       {**info, "Channel": "Master"})
                try:
                    current_volume = int(current["CurrentVolume"])
                except (KeyError, ValueError) as exc:
                    raise QPlayError("读取 QPlay 音量失败") from exc
                delta = 15 if action == "volume_up" else -15
                target = max(0, min(100, current_volume + delta))
            _soap_action(renderer, "RenderingControl", "SetVolume", {
                **info, "Channel": "Master", "DesiredVolume": str(target)})
            return {"ok": True, **base, "volume": target,
                    "response": f"音量调到{target}%了" if action == "volume_set"
                    else ("音量调大了" if action == "volume_up" else "音量调小了")}
        return {"ok": False, **base, "error": "QPlay 不支持此音乐操作"}
    except QPlayError as exc:
        return {"ok": False, "active": True, "error": _friendly_error(exc)}
