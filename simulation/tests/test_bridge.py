# SPDX-License-Identifier: Apache-2.0
"""Serve the browser's calibration module through the real bridge handler."""
import http.client
import sys
import threading
import unittest
from types import SimpleNamespace
from unittest.mock import patch
from pathlib import Path
from http.server import ThreadingHTTPServer

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from bridge import Hub, Telemetry, make_handler
import bridge


class DetectionTimeoutTest(unittest.TestCase):
    def test_usb_accepts_a_reply_after_firmware_wait_and_retry(self):
        clock = [0.0]

        class Serial:
            def reset_input_buffer(self): pass
            def write(self, command):
                self.command = command
            def read(self, size):
                clock[0] += 1
                return b'@camera_detect {"ok":true,"payload":{"count":0}}\n' if clock[0] == 20 else b''

        serial = Serial()
        with patch.object(bridge.time, "monotonic", side_effect=lambda: clock[0]):
            result, _ = bridge.detect_once(serial, b'')
        self.assertEqual(serial.command, b'>camera_detect\r\n')
        self.assertTrue(result['ok'])
        self.assertEqual(clock[0], 20)

    def test_wifi_waits_for_firmware_and_publishes_the_result(self):
        hub, stop = Hub(), threading.Event()
        subscriber = hub.add()
        result = {"ok": True, "payload": {"count": 0}}

        def detect(conn, auth):
            stop.set()
            return result

        with patch.object(bridge.http.client, 'HTTPConnection') as connection, \
             patch.object(bridge, 'detect_http', side_effect=detect):
            bridge.http_loop(SimpleNamespace(box3='192.0.2.1', gap=0), hub, stop, 'test')
        timeout = connection.call_args.kwargs['timeout']
        self.assertGreaterEqual(timeout, 25)
        events = []
        while not subscriber.empty(): events.append(subscriber.get_nowait())
        self.assertTrue(any(e.get('type') == 'detect' and e['result'] == result for e in events))
        connection.return_value.close.assert_called()


class BridgeAssetsTest(unittest.TestCase):
    def test_page_and_calibration_asset_are_served_without_opening_serial(self):
        remote = {"key": "1234", "lan": False, "url": "unused"}
        server = ThreadingHTTPServer(("127.0.0.1", 0), make_handler(Hub(), Telemetry(), remote))
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            for path, ctype, expected in [("/", "text/html", b'<script src="calibration.js">'),
                                           ("/calibration.js", "text/javascript", b"followBoxCalibration.v2"),
                                           ("/remote", "text/html", b"remote/cmd")]:
                conn = http.client.HTTPConnection("127.0.0.1", server.server_port, timeout=3)
                conn.request("GET", path, headers={"Connection": "Keep-Alive"})
                response = conn.getresponse()
                self.assertEqual(response.status, 200)
                self.assertIn(ctype, response.getheader("Content-Type"))
                self.assertEqual(response.getheader("Connection"), "close")
                self.assertIn(expected, response.read())
                conn.close()
            conn = http.client.HTTPConnection("127.0.0.1", server.server_port, timeout=3)
            conn.request("GET", "/../calibration.js")
            self.assertEqual(conn.getresponse().status, 404)
            conn.close()
        finally:
            server.shutdown()
            server.server_close()
            thread.join(timeout=3)

    def test_remote_posts_explicitly_close_connections_for_android_clients(self):
        server = ThreadingHTTPServer(("127.0.0.1", 0),
                                     make_handler(Hub(), Telemetry(), {"key": "1234"}))
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            for key, expected in [("1234", 200), ("wrong", 403)]:
                conn = http.client.HTTPConnection("127.0.0.1", server.server_port, timeout=3)
                conn.request("POST", "/remote/cmd", body=bridge.json.dumps({"key": key, "dirs": []}),
                             headers={"Content-Type": "application/json", "Connection": "Keep-Alive"})
                response = conn.getresponse()
                self.assertEqual(response.status, expected)
                self.assertEqual(response.getheader("Connection"), "close")
                self.assertEqual(bridge.json.loads(response.read())["ok"], expected == 200)
                conn.close()
        finally:
            server.shutdown()
            server.server_close()
            thread.join(timeout=3)
