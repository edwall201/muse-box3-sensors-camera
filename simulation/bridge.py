#!/usr/bin/env python3
"""Stream the BOX-3's camera.detect results to the person-following simulation page.

The BOX-3 runs the Grove Vision AI V2 model through its USB console
(`>camera_detect`); this bridge polls it back to back while a browser has the
page open, and pushes each result to the page as a Server-Sent Event.

    python simulation/bridge.py            # finds the BOX-3's USB port
    python simulation/bridge.py --port COM3
    open http://127.0.0.1:8765/

Polling stops while no page is connected, so the BOX-3's own presence checks
run as usual. While the page is open the two share the camera.
"""

import argparse
import json
import os
import queue
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
ESPRESSIF_VID = 0x303A
REPLY_PREFIX = "@camera_detect "
REPLY_TIMEOUT_S = 3.0


class Hub:
    """Fan events out to every connected page."""

    def __init__(self):
        self._lock = threading.Lock()
        self._clients = []
        self.last_status = {"type": "status", "ok": False, "error": "starting"}

    def add(self):
        q = queue.Queue(maxsize=200)
        with self._lock:
            self._clients.append(q)
        q.put(self.last_status)
        return q

    def remove(self, q):
        with self._lock:
            if q in self._clients:
                self._clients.remove(q)

    def count(self):
        with self._lock:
            return len(self._clients)

    def publish(self, event):
        if event.get("type") == "status":
            self.last_status = event
        with self._lock:
            clients = list(self._clients)
        for q in clients:
            try:
                q.put_nowait(event)
            except queue.Full:
                pass  # a stalled page misses events rather than blocking the bridge


def find_port():
    from serial.tools import list_ports
    for p in list_ports.comports():
        if p.vid == ESPRESSIF_VID:
            return p.device
    return None


def open_serial(port):
    import serial
    s = serial.Serial()
    s.port = port
    s.baudrate = 115200
    s.timeout = 0.05
    # Leave DTR/RTS low: toggling them on the ESP32-S3's USB port resets the chip.
    s.dtr = False
    s.rts = False
    s.open()
    return s


def detect_once(s, buf):
    """Send one >camera_detect and wait for its reply line. Returns (result, buf)."""
    s.reset_input_buffer()
    s.write(b">camera_detect\r\n")
    deadline = time.monotonic() + REPLY_TIMEOUT_S
    while time.monotonic() < deadline:
        buf += s.read(4096)
        while b"\n" in buf:
            raw, buf = buf.split(b"\n", 1)
            line = raw.decode("utf-8", "replace").strip()
            if line.startswith(REPLY_PREFIX):
                try:
                    return json.loads(line[len(REPLY_PREFIX):]), buf
                except ValueError:
                    return {"ok": False, "error": "unreadable reply"}, buf
    return {"ok": False, "error": "no reply within %.0f s" % REPLY_TIMEOUT_S}, buf


def serial_loop(args, hub, stop):
    import serial
    while not stop.is_set():
        port = args.port or find_port()
        if not port:
            hub.publish({"type": "status", "ok": False, "error": "BOX-3 not found on USB"})
            stop.wait(2)
            continue
        try:
            s = open_serial(port)
        except (serial.SerialException, OSError) as e:
            hub.publish({"type": "status", "ok": False, "port": port, "error": str(e)})
            stop.wait(2)
            continue
        hub.publish({"type": "status", "ok": True, "port": port})
        print("bridge: connected to %s" % port, flush=True)
        buf = b""
        try:
            while not stop.is_set():
                if hub.count() == 0:
                    stop.wait(0.2)
                    continue
                t0 = time.monotonic()
                result, buf = detect_once(s, buf)
                buf = buf[-4096:]
                hub.publish({
                    "type": "detect",
                    "t": time.time(),
                    "rtt_ms": round((time.monotonic() - t0) * 1000),
                    "result": result,
                })
                stop.wait(args.gap)
        except (serial.SerialException, OSError) as e:
            hub.publish({"type": "status", "ok": False, "port": port, "error": str(e)})
            print("bridge: %s: %s" % (port, e), flush=True)
        finally:
            try:
                s.close()
            except Exception:
                pass
        stop.wait(1)


def make_handler(hub):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *a):
            pass

        def do_GET(self):
            path = self.path.split("?", 1)[0]
            if path in ("/", "/index.html"):
                with open(os.path.join(HERE, "index.html"), "rb") as f:
                    body = f.read()
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(body)
            elif path == "/events":
                self.stream()
            else:
                self.send_error(404)

        def stream(self):
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            q = hub.add()
            try:
                while True:
                    try:
                        event = q.get(timeout=10)
                        self.wfile.write(b"data: " + json.dumps(event).encode() + b"\n\n")
                    except queue.Empty:
                        self.wfile.write(b": ping\n\n")
                    self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError, OSError):
                pass
            finally:
                hub.remove(q)

    return Handler


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--port", help="BOX-3 serial port (default: the first Espressif USB device)")
    ap.add_argument("--http", type=int, default=8765, help="local web port (default 8765)")
    ap.add_argument("--host", default="127.0.0.1", help="address to serve on (default 127.0.0.1)")
    ap.add_argument("--gap", type=float, default=0.05, help="seconds between detections (default 0.05)")
    args = ap.parse_args()

    try:
        import serial  # noqa: F401
    except ImportError:
        sys.exit("bridge: pyserial is missing; install it with: python -m pip install pyserial")

    hub = Hub()
    stop = threading.Event()
    threading.Thread(target=serial_loop, args=(args, hub, stop), daemon=True).start()
    server = ThreadingHTTPServer((args.host, args.http), make_handler(hub))
    server.daemon_threads = True
    print("bridge: open http://%s:%d/" % (args.host, args.http), flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        stop.set()
        server.server_close()


if __name__ == "__main__":
    main()
