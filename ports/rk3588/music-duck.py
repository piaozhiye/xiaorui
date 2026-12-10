#!/usr/bin/env python3
import json
import subprocess
import urllib.request

SNAP_RPC = "http://127.0.0.1:1780/jsonrpc"
HOST_ID = "xiaorui-rk3588"
DUCK_VOL = 15

def snap_rpc(method, params=None):
    body = {"id": 1, "jsonrpc": "2.0", "method": method}
    if params is not None:
        body["params"] = params
    req = urllib.request.Request(
        SNAP_RPC,
        data=json.dumps(body).encode("utf-8"),
        headers={"Content-Type": "application/json"},
    )
    with urllib.request.urlopen(req, timeout=2) as r:
        return json.loads(r.read().decode("utf-8", "replace"))

def get_client_vol():
    try:
        res = snap_rpc("Server.GetStatus")
        for g in res.get("result", {}).get("server", {}).get("groups", []):
            for c in g.get("clients", []):
                if c.get("id") == HOST_ID or c.get("host", {}).get("name") == HOST_ID:
                    v = c.get("config", {}).get("volume", {})
                    return c.get("id"), int(v.get("percent", 0)), bool(v.get("muted", False))
    except Exception as e:
        print(f"[duck] get_client_vol err: {e}", flush=True)
    return None, None, False

def set_client_vol(cid, percent, muted=False):
    try:
        snap_rpc("Client.SetVolume", {"id": cid, "volume": {"percent": int(percent), "muted": muted}})
    except Exception as e:
        print(f"[duck] set_client_vol err: {e}", flush=True)

ducked = False
saved_cid = None
saved_vol = None

def duck_on():
    global ducked, saved_cid, saved_vol
    if ducked:
        return
    cid, vol, muted = get_client_vol()
    if cid and not muted and vol is not None and vol > DUCK_VOL:
        saved_cid, saved_vol = cid, vol
        set_client_vol(cid, DUCK_VOL, False)
        ducked = True
        print(f"[duck] ON: {cid} {saved_vol}% -> {DUCK_VOL}%", flush=True)

def duck_off():
    global ducked, saved_cid, saved_vol
    if not ducked:
        return
    if saved_cid and saved_vol is not None:
        _, cur_vol, cur_muted = get_client_vol()
        if cur_vol is not None and cur_vol != DUCK_VOL:
            delta = cur_vol - DUCK_VOL
            target = max(5, min(100, saved_vol + delta))
            set_client_vol(saved_cid, target, cur_muted)
            print(f"[duck] OFF: {saved_cid} apply delta {delta:+d}%: {saved_vol}% -> {target}%", flush=True)
        else:
            set_client_vol(saved_cid, saved_vol, cur_muted)
            print(f"[duck] OFF: {saved_cid} restore -> {saved_vol}%", flush=True)
    ducked = False
    saved_cid = None
    saved_vol = None

def main():
    cid, vol, muted = get_client_vol()
    print(f"[duck] ready: client={cid} vol={vol}% muted={muted}", flush=True)
    proc = subprocess.Popen(
        ["journalctl", "-u", "xiaorui-live", "-f", "-n", "0", "--no-pager"],
        stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, bufsize=1
    )
    for line in proc.stdout:
        if ("KWS 命中" in line or "sentence_start" in line):
            duck_on()
        elif ("回答完毕" in line or "收轮" in line or "放弃" in line or "跟说窗超时" in line or "撤销声学临时窗口" in line or "[xr] bye" in line):
            duck_off()

if __name__ == "__main__":
    main()
