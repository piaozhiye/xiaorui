#!/usr/bin/env python3
"""QPlay voice transport control tests."""
import sys
import unittest
from io import BytesIO
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "board-server" / "pkg"))

from core.utils import qplay_control  # noqa: E402


class QPlayControlTests(unittest.TestCase):
    def setUp(self):
        self.conn = SimpleNamespace(config={"plugins": {"qplay": {
            "enabled": True, "friendly_name": "Xiaorui"}}})
        self.renderer = qplay_control.Renderer(
            location="http://192.0.2.177:49494/description.xml",
            avtransport_url="http://192.0.2.177:49494/upnp/control/rendertransport1",
            rendering_url="http://192.0.2.177:49494/upnp/control/rendercontrol1",
            avtransport_actions=frozenset({
                "Play", "Pause", "Stop", "GetTransportInfo", "GetMediaInfo",
                "GetPositionInfo", "GetCurrentTransportActions",
            }),
            rendering_actions=frozenset({"GetVolume", "SetVolume"}),
        )

    def test_active_qplay_session_routes_pause_to_avtransport(self):
        with patch.object(qplay_control, "_discover_renderer", return_value=self.renderer), \
             patch.object(qplay_control, "_soap_action", side_effect=[
                {"CurrentTransportState": "PLAYING"},
                {"CurrentURI": "http://qq.example/song.mp3",
                  "CurrentURIMetaData": '<DIDL-Lite xmlns:dc="urn:dc"><item><dc:title>晴天</dc:title></item></DIDL-Lite>'},
                 {},
             ]) as soap:
            result = qplay_control.control_if_active(self.conn, "pause")

        self.assertEqual(result["ok"], True)
        self.assertEqual(result["response"], "好，暂停了")
        self.assertEqual([call.args[1:3] for call in soap.call_args_list], [
            ("AVTransport", "GetTransportInfo"),
            ("AVTransport", "GetMediaInfo"),
            ("AVTransport", "Pause"),
        ])

    def test_qplay_status_returns_state_and_current_track(self):
        with patch.object(qplay_control, "_discover_renderer", return_value=self.renderer), \
             patch.object(qplay_control, "_soap_action", side_effect=[
                {"CurrentTransportState": "PAUSED_PLAYBACK"},
                {"CurrentURI": "http://qq.example/song.mp3",
                  "CurrentURIMetaData": '<DIDL-Lite xmlns:dc="urn:dc"><item><dc:title>晴天</dc:title></item></DIDL-Lite>'},
             ]):
            result = qplay_control.control_if_active(self.conn, "status")

        self.assertTrue(result["active"])
        self.assertEqual(result["state"], "paused")
        self.assertEqual(result["track"], "晴天")
        self.assertEqual(result["response"], "晴天，已暂停")

    def test_transitioning_qplay_status_is_not_reported_as_paused(self):
        with patch.object(qplay_control, "_discover_renderer", return_value=self.renderer), \
             patch.object(qplay_control, "_soap_action", side_effect=[
                {"CurrentTransportState": "TRANSITIONING"},
                {"CurrentURI": "", "CurrentURIMetaData": ""},
             ]):
            result = qplay_control.control_if_active(self.conn, "status")

        self.assertTrue(result["active"])
        self.assertEqual(result["state"], "transitioning")
        self.assertEqual(result["response"], "QPlay 音乐正在切换")

    def test_qplay_next_is_reported_unsupported_without_false_success(self):
        with patch.object(qplay_control, "_discover_renderer", return_value=self.renderer), \
             patch.object(qplay_control, "_soap_action", side_effect=[
                 {"CurrentTransportState": "PLAYING"},
                 {"CurrentURI": "http://qq.example/song.mp3", "CurrentURIMetaData": ""},
             ]) as soap:
            result = qplay_control.control_if_active(self.conn, "next")

        self.assertFalse(result["ok"])
        self.assertEqual(result["error"],
                         "当前 QPlay 接收器不能远程切换下一首，请在手机 QQ 音乐操作")
        self.assertEqual(soap.call_count, 2)

    def test_qplay_previous_has_clear_phone_fallback_message(self):
        with patch.object(qplay_control, "_discover_renderer", return_value=self.renderer), \
             patch.object(qplay_control, "_soap_action", side_effect=[
                 {"CurrentTransportState": "PLAYING"},
                 {"CurrentURI": "http://qq.example/song.mp3", "CurrentURIMetaData": ""},
             ]):
            result = qplay_control.control_if_active(self.conn, "previous")

        self.assertFalse(result["ok"])
        self.assertEqual(result["error"],
                         "当前 QPlay 接收器不能远程切换上一首，请在手机 QQ 音乐操作")

    def test_empty_next_queue_returns_actionable_chinese_error(self):
        renderer = self.renderer.__class__(
            self.renderer.location, self.renderer.avtransport_url,
            self.renderer.rendering_url,
            self.renderer.avtransport_actions | {"Next", "Previous"},
            self.renderer.rendering_actions)
        with patch.object(qplay_control, "_discover_renderer", return_value=renderer), \
             patch.object(qplay_control, "_soap_action", side_effect=[
                 {"CurrentTransportState": "PLAYING"},
                 {"CurrentURI": "http://qq.example/song.mp3", "CurrentURIMetaData": ""},
                 qplay_control.QPlayError("No next track is queued"),
             ]):
            result = qplay_control.control_if_active(self.conn, "next")

        self.assertFalse(result["ok"])
        self.assertEqual(result["error"],
                         "当前接收器没有收到 QQ 播放列表，只收到正在播放的曲目；请在手机 QQ 音乐切歌")

    def test_next_and_previous_call_renderer_transport_actions(self):
        for command, soap_name in (("next", "Next"), ("previous", "Previous")):
            renderer = self.renderer
            capable_renderer = renderer.__class__(
                renderer.location, renderer.avtransport_url,
                renderer.rendering_url,
                renderer.avtransport_actions | {"Next", "Previous"},
                renderer.rendering_actions)
            self.assertIn(soap_name, capable_renderer.avtransport_actions)
            with self.subTest(command=command), \
                 patch.object(qplay_control, "_discover_renderer", return_value=capable_renderer), \
                 patch.object(qplay_control, "_soap_action", side_effect=[
                     {"CurrentTransportState": "PLAYING"},
                     {"CurrentURI": "http://qq.example/song.mp3",
                      "CurrentURIMetaData": ""}, {},
                 ]) as soap:
                result = qplay_control.control_if_active(self.conn, command)

            self.assertTrue(result["ok"], result)
            self.assertEqual(soap.call_args_list[-1].args[1:3],
                             ("AVTransport", soap_name))

    def test_named_song_play_is_not_misrouted_to_qplay_renderer(self):
        with patch.object(qplay_control, "_discover_renderer", return_value=self.renderer), \
             patch.object(qplay_control, "_soap_action", side_effect=[
                 {"CurrentTransportState": "PLAYING"},
                 {"CurrentURI": "http://qq.example/song.mp3", "CurrentURIMetaData": ""},
             ]) as soap:
            result = qplay_control.control_if_active(self.conn, "play", query="晴天")

        self.assertFalse(result["ok"])
        self.assertIn("手机 QQ 音乐", result["error"])
        self.assertEqual(soap.call_count, 2)

    def test_relative_volume_uses_renderer_volume_control_and_clamps(self):
        with patch.object(qplay_control, "_discover_renderer", return_value=self.renderer), \
             patch.object(qplay_control, "_soap_action", side_effect=[
                 {"CurrentTransportState": "PLAYING"},
                 {"CurrentURI": "http://qq.example/song.mp3", "CurrentURIMetaData": ""},
                 {"CurrentVolume": "98"},
                 {},
             ]) as soap:
            result = qplay_control.control_if_active(self.conn, "volume_up")

        self.assertTrue(result["ok"])
        self.assertEqual(result["response"], "音量调大了")
        self.assertEqual(result["volume"], 100)
        self.assertEqual(soap.call_args_list[-2].args[1:3], ("RenderingControl", "GetVolume"))
        self.assertEqual(soap.call_args_list[-1].args[1:3], ("RenderingControl", "SetVolume"))
        self.assertEqual(soap.call_args_list[-1].args[3]["DesiredVolume"], "100")

    def test_relative_volume_changes_by_fifteen_percentage_points(self):
        for action, initial, expected in (
                ("volume_up", 50, "65"), ("volume_down", 80, "65")):
            with self.subTest(action=action), \
                 patch.object(qplay_control, "_discover_renderer", return_value=self.renderer), \
                 patch.object(qplay_control, "_soap_action", side_effect=[
                    {"CurrentTransportState": "PLAYING"},
                    {"CurrentURI": "http://qq.example/song.mp3", "CurrentURIMetaData": ""},
                    {"CurrentVolume": str(initial)}, {},
                 ]) as soap:
                result = qplay_control.control_if_active(self.conn, action)

            self.assertTrue(result["ok"])
            self.assertEqual(soap.call_args_list[-1].args[3]["DesiredVolume"], expected)

    def test_inactive_renderer_falls_through_to_existing_music_backend(self):
        with patch.object(qplay_control, "_discover_renderer", return_value=self.renderer), \
             patch.object(qplay_control, "_soap_action", side_effect=[
                {"CurrentTransportState": "NO_MEDIA_PRESENT"},
                {"CurrentURI": "", "CurrentURIMetaData": ""},
             ]):
            result = qplay_control.control_if_active(self.conn, "pause")

        self.assertIsNone(result)

    def test_stopped_qplay_session_falls_through_without_reading_stale_media(self):
        # STOPPED means QPlay no longer owns the active playback session.
        with patch.object(qplay_control, "_discover_renderer", return_value=self.renderer), \
             patch.object(qplay_control, "_soap_action", return_value={
                 "CurrentTransportState": "STOPPED"}) as soap:
            result = qplay_control.control_if_active(self.conn, "pause")

        self.assertIsNone(result)
        self.assertEqual(soap.call_count, 1)

    def test_disabled_qplay_does_not_probe_network(self):
        self.conn.config["plugins"]["qplay"]["enabled"] = False
        with patch.object(qplay_control, "_discover_renderer") as discover:
            result = qplay_control.control_if_active(self.conn, "pause")
        self.assertIsNone(result)
        discover.assert_not_called()

    def test_soap_action_sends_upnp_headers_and_extracts_response(self):
        payload = b'''<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/">
          <s:Body><u:GetTransportInfoResponse xmlns:u="urn:schemas-upnp-org:service:AVTransport:1">
            <CurrentTransportState>PLAYING</CurrentTransportState>
            <CurrentTransportStatus>OK</CurrentTransportStatus>
          </u:GetTransportInfoResponse></s:Body></s:Envelope>'''

        class Response:
            status = 200
            def __enter__(self):
                return self
            def __exit__(self, *_args):
                return False
            def read(self, _size=-1):
                return payload

        with patch("core.utils.qplay_control.urllib.request.urlopen", return_value=Response()) as opened:
            result = qplay_control._soap_action(
                self.renderer, "AVTransport", "GetTransportInfo", {"InstanceID": "0"})

        self.assertEqual(result["CurrentTransportState"], "PLAYING")
        request = opened.call_args.args[0]
        self.assertEqual(request.method, "POST")
        self.assertEqual(request.get_header("Soapaction"),
                         '"urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo"')
        self.assertIn(b"<InstanceID>0</InstanceID>", request.data)

    def test_control_urls_cannot_escape_to_another_host(self):
        with self.assertRaises(qplay_control.QPlayError):
            qplay_control._local_url(self.renderer.location,
                                     "http://192.0.2.10:49494/control", "192.0.2.177")

    def test_ssdp_discovery_selects_only_local_renderer_by_friendly_name(self):
        descriptor = qplay_control.ET.fromstring('''<root><device>
          <friendlyName>Xiaorui</friendlyName><serviceList>
            <service><serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>
              <controlURL>/upnp/control/rendertransport1</controlURL>
              <SCPDURL>/upnp/rendertransportSCPD.xml</SCPDURL></service>
            <service><serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType>
              <controlURL>/upnp/control/rendercontrol1</controlURL>
              <SCPDURL>/upnp/rendercontrolSCPD.xml</SCPDURL></service>
          </serviceList></device></root>''')
        scpd = qplay_control.ET.fromstring(
            "<scpd><action><name>Play</name></action><action><name>Pause</name></action>"
            "<action><name>SetVolume</name></action><action><name>GetVolume</name></action></scpd>")

        class SearchSocket:
            def settimeout(self, _value):
                pass
            def sendto(self, _payload, _address):
                pass
            def recvfrom(self, _size):
                return (b"HTTP/1.1 200 OK\r\nLOCATION: http://192.0.2.177:49494/description.xml\r\n\r\n",
                        ("192.0.2.177", 1900))
            def close(self):
                pass

        def get_xml(url):
            return descriptor if url.endswith("description.xml") else scpd

        with patch.object(qplay_control, "_local_address", return_value="192.0.2.177"), \
             patch("core.utils.qplay_control.socket.socket", return_value=SearchSocket()), \
             patch.object(qplay_control, "_http_xml", side_effect=get_xml):
            found = qplay_control._discover_renderer()

        self.assertEqual(found.location, "http://192.0.2.177:49494/description.xml")
        self.assertIn("Pause", found.avtransport_actions)
        self.assertNotIn("Next", found.avtransport_actions)
        self.assertIn("SetVolume", found.rendering_actions)

    def test_ssdp_discovery_continues_until_matching_local_renderer_is_found(self):
        other = qplay_control.ET.fromstring(
            "<root><device><friendlyName>Legacy Renderer</friendlyName></device></root>")
        target = qplay_control.ET.fromstring('''<root><device>
          <friendlyName>Xiaorui</friendlyName><serviceList>
            <service><serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>
              <controlURL>/av</controlURL><SCPDURL>/av.xml</SCPDURL></service>
            <service><serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType>
              <controlURL>/rc</controlURL><SCPDURL>/rc.xml</SCPDURL></service>
          </serviceList></device></root>''')
        scpd = qplay_control.ET.fromstring("<scpd><action><name>Pause</name></action></scpd>")

        class SearchSocket:
            def __init__(self):
                self.responses = iter([
                    b"HTTP/1.1 200 OK\r\nLOCATION: http://192.0.2.177:49494/legacy.xml\r\n\r\n",
                    b"HTTP/1.1 200 OK\r\nLOCATION: http://192.0.2.177:49495/description.xml\r\n\r\n",
                ])
            def settimeout(self, _value):
                pass
            def sendto(self, _payload, _address):
                pass
            def recvfrom(self, _size):
                try:
                    return next(self.responses), ("192.0.2.177", 1900)
                except StopIteration:
                    raise TimeoutError
            def close(self):
                pass

        def get_xml(url):
            if url.endswith("legacy.xml"):
                return other
            if url.endswith("description.xml"):
                return target
            return scpd

        with patch.object(qplay_control, "_local_address", return_value="192.0.2.177"), \
             patch("core.utils.qplay_control.socket.socket", return_value=SearchSocket()), \
             patch.object(qplay_control, "_http_xml", side_effect=get_xml):
            found = qplay_control._discover_renderer(timeout=0.1)

        self.assertIsNotNone(found)
        self.assertEqual(found.location,
                         "http://192.0.2.177:49495/description.xml")

    def test_malformed_ssdp_location_is_ignored(self):
        class SearchSocket:
            def __init__(self):
                self.responses = iter([
                    b"HTTP/1.1 200 OK\r\nLOCATION: http://[broken/desc.xml\r\n\r\n",
                    b"HTTP/1.1 200 OK\r\nLOCATION: http://192.0.2.177:49494/description.xml\r\n\r\n",
                ])
            def settimeout(self, _value):
                pass
            def sendto(self, _payload, _address):
                pass
            def recvfrom(self, _size):
                try:
                    return next(self.responses), ("192.0.2.177", 1900)
                except StopIteration:
                    raise TimeoutError
            def close(self):
                pass

        descriptor = qplay_control.ET.fromstring('''<root><device>
          <friendlyName>Other</friendlyName></device></root>''')
        with patch.object(qplay_control, "_local_address", return_value="192.0.2.177"), \
             patch("core.utils.qplay_control.socket.socket", return_value=SearchSocket()), \
             patch.object(qplay_control, "_http_xml", return_value=descriptor):
            found = qplay_control._discover_renderer(timeout=0.01)

        self.assertIsNone(found)


if __name__ == "__main__":
    unittest.main()
