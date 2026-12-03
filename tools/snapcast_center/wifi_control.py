"""Loopback-only Wi-Fi control helper backed by wpa_cli and dhcpcd."""
from __future__ import annotations

import os
import re
import subprocess
import tempfile
import time
from pathlib import Path


_HEX_ESCAPE_RE = re.compile(r"\\x([0-9a-fA-F]{2})")
_IPV4_RE = re.compile(r"\binet\s+(\d+\.\d+\.\d+\.\d+)/")


def _run_cmd(args, timeout=5.0):
    try:
        proc = subprocess.run(
            args, capture_output=True, text=True, timeout=timeout, check=False,
        )
        return proc.returncode, proc.stdout or "", proc.stderr or ""
    except (OSError, subprocess.TimeoutExpired):
        return -1, "", ""


def _decode_wpa_ssid(raw: str) -> str:
    if "\\x" not in raw:
        return raw.strip()
    out = bytearray()
    i = 0
    while i < len(raw):
        if raw[i] == "\\" and i + 3 < len(raw) and raw[i + 1] == "x":
            try:
                out.append(int(raw[i + 2:i + 4], 16))
                i += 4
                continue
            except ValueError:
                pass
        out.extend(raw[i].encode("utf-8", errors="ignore"))
        i += 1
    return out.decode("utf-8", errors="replace").strip()


def _ipv4_for_iface(iface: str) -> str:
    rc, out, _ = _run_cmd(["ip", "-4", "-o", "addr", "show", iface], timeout=2.0)
    if rc != 0:
        return ""
    match = _IPV4_RE.search(out)
    return match.group(1) if match else ""


def wifi_status(iface: str = "wlan0") -> dict:
    if not Path(f"/sys/class/net/{iface}").exists():
        return {"ok": True, "available": False, "connected": False,
                "state": "UNAVAILABLE", "ssid": "", "ip": "", "rssi": -100}
    rc, out, _ = _run_cmd(["wpa_cli", "-i", iface, "status"], timeout=3.0)
    kv = {}
    if rc == 0:
        for line in out.splitlines():
            if "=" in line:
                k, v = line.split("=", 1)
                kv[k.strip()] = v.strip()
    state = kv.get("wpa_state", "DISCONNECTED")
    ssid = _decode_wpa_ssid(kv.get("ssid", ""))
    ip = kv.get("ip_address", "") or _ipv4_for_iface(iface)
    rssi = -100
    rc_sig, sig_out, _ = _run_cmd(["wpa_cli", "-i", iface, "signal_poll"], timeout=2.0)
    if rc_sig == 0:
        for line in sig_out.splitlines():
            if line.startswith("RSSI="):
                try:
                    rssi = int(line.split("=", 1)[1].strip())
                except ValueError:
                    pass
    connected = (state == "COMPLETED" and bool(ip))
    return {
        "ok": True,
        "available": True,
        "connected": connected,
        "state": state,
        "ssid": ssid,
        "ip": ip,
        "rssi": rssi,
    }


def wifi_scan(iface: str = "wlan0", limit: int = 16) -> dict:
    status = wifi_status(iface)
    if not status.get("available"):
        return {"ok": False, "error": "未检测到 Wi-Fi 网卡"}
    _run_cmd(["wpa_cli", "-i", iface, "scan"], timeout=3.0)
    time.sleep(2.5)
    rc, out, _ = _run_cmd(["wpa_cli", "-i", iface, "scan_results"], timeout=3.0)
    if rc != 0:
        return {"ok": False, "error": "扫描 Wi-Fi 列表失败"}
    best: dict[str, dict] = {}
    current_ssid = status.get("ssid", "") if status.get("connected") else ""
    for line in out.splitlines()[1:]:
        parts = line.split("\t")
        if len(parts) < 5:
            continue
        raw_ssid = parts[4].strip()
        if not raw_ssid:
            continue
        ssid = _decode_wpa_ssid(raw_ssid)
        if not ssid or "\x00" in ssid:
            continue
        try:
            rssi = int(parts[2].strip())
        except ValueError:
            rssi = -99
        flags = parts[3].upper()
        secured = ("WPA" in flags) or ("WEP" in flags)
        prev = best.get(ssid)
        if prev is None or rssi > prev["rssi"]:
            best[ssid] = {
                "ssid": ssid,
                "rssi": rssi,
                "secured": secured,
                "connected": bool(current_ssid and ssid == current_ssid),
            }
    networks = sorted(
        best.values(),
        key=lambda n: (0 if n["connected"] else 1, -n["rssi"], n["ssid"].casefold()),
    )[:max(1, min(32, limit))]
    return {
        "ok": True,
        "current_ssid": current_ssid,
        "ip": status.get("ip", ""),
        "networks": networks,
    }


def _validate_wifi_credentials(ssid: str, password: str) -> tuple[str, str]:
    if not isinstance(ssid, str) or not ssid.strip() or len(ssid.encode("utf-8")) > 64:
        raise ValueError("Wi-Fi 名称无效")
    ssid = ssid.strip()
    if any(ch in ssid for ch in ('"', "\\", "\r", "\n")) or any(ord(ch) < 0x20 for ch in ssid):
        raise ValueError("Wi-Fi 名称包含不支持的字符")
    if password is None:
        password = ""
    if not isinstance(password, str):
        raise ValueError("Wi-Fi 密码无效")
    if password:
        if len(password) < 8 or len(password) > 63:
            raise ValueError("Wi-Fi 密码长度需为 8 到 63 位")
        if any(ch in password for ch in ('"', "\\", "\r", "\n")) or any(ord(ch) < 0x20 for ch in password):
            raise ValueError("Wi-Fi 密码包含不支持的字符")
    return ssid, password


def _write_wpa_conf(conf_path: Path, ssid: str, password: str) -> None:
    if password:
        net_block = (
            f'network={{\n'
            f'\tssid="{ssid}"\n'
            f'\tpsk="{password}"\n'
            f'\tkey_mgmt=WPA-PSK\n'
            f'}}\n'
        )
    else:
        net_block = (
            f'network={{\n'
            f'\tssid="{ssid}"\n'
            f'\tkey_mgmt=NONE\n'
            f'}}\n'
        )
    content = (
        "ctrl_interface=/var/run/wpa_supplicant\n"
        "ap_scan=1\n"
        "update_config=1\n\n"
        + net_block
    )
    conf_path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix=".wpa_supplicant.", dir=conf_path.parent)
    try:
        os.fchmod(fd, 0o600)
        with os.fdopen(fd, "w", encoding="utf-8") as stream:
            stream.write(content)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(tmp, conf_path)
    finally:
        try:
            os.unlink(tmp)
        except FileNotFoundError:
            pass


def wifi_connect(ssid: str, password: str = "", iface: str = "wlan0",
                 conf_path: str | Path = "/etc/wpa_supplicant.conf",
                 timeout_seconds: float = 16.0) -> dict:
    try:
        ssid, password = _validate_wifi_credentials(ssid, password)
    except ValueError as exc:
        return {"ok": False, "error": str(exc)}
    if not Path(f"/sys/class/net/{iface}").exists():
        return {"ok": False, "error": "未检测到 Wi-Fi 网卡"}
    try:
        _write_wpa_conf(Path(conf_path), ssid, password)
    except OSError as exc:
        return {"ok": False, "error": f"保存 Wi-Fi 配置失败：{exc.strerror or type(exc).__name__}"}
    _run_cmd(["wpa_cli", "-i", iface, "reconfigure"], timeout=4.0)
    _run_cmd(["dhcpcd", "-n", iface], timeout=3.0)
    deadline = time.monotonic() + max(3.0, timeout_seconds)
    last_state = ""
    while time.monotonic() < deadline:
        st = wifi_status(iface)
        last_state = st.get("state", "")
        if st.get("connected") and st.get("ssid") == ssid:
            ip = st.get("ip", "")
            return {
                "ok": True,
                "ssid": ssid,
                "ip": ip,
                "response": f"已连接 {ssid} ({ip})",
            }
        time.sleep(1.0)
    if last_state in ("4WAY_HANDSHAKE", "DISCONNECTED"):
        return {"ok": False, "error": "连接失败，请检查 Wi-Fi 密码是否正确"}
    return {"ok": False, "error": "连接超时，请确认路由器信号后重试"}
