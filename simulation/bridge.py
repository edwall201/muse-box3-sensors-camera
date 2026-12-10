#!/usr/bin/env python3
"""Stream the BOX-3's camera.detect results to the person-following simulation page.

The BOX-3 runs the Grove Vision AI V2 model through its USB console
(`>camera_detect`); this bridge polls it back to back while a browser has the
page open, and pushes each result to the page as a Server-Sent Event.

    python simulation/bridge.py            # finds the BOX-3's USB port
    python simulation/bridge.py --port COM3
    python simulation/bridge.py --box3 192.168.1.50   # over Wi-Fi, no USB cable
    open http://127.0.0.1:8765/

With --box3 the detections come from the BOX-3's web page (`GET /detect`,
signed in as box3 with its web password) instead of USB, so the BOX-3 only
needs power. The password is read from BOX3_PASSWORD or asked for.

Polling stops while no page is connected, so the BOX-3's own presence checks
run as usual. While the page is open the two share the camera.

With --host 0.0.0.0 a phone on the same Wi-Fi can drive the simulated car:
open the /remote?key=... address the bridge prints. Its commands reach the
simulation page through the same event stream, and the page's telemetry goes
back to the phone. --no-camera runs the bridge without the BOX-3, for the
simulation's Demo mode.
"""

import argparse
import base64
import getpass
import http.client
import json
import os
import queue
import secrets
import socket
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
ESPRESSIF_VID = 0x303A
REPLY_PREFIX = "@camera_detect "
# grove_camera_detect can wait 5 s for the camera, then spend up to 15 s
# detecting/retrying. Allow transport overhead before declaring it lost.
REPLY_TIMEOUT_S = 25.0
DIRECTIONS = {"up", "down", "left", "right"}
MAX_BODY = 4096


class Telemetry:
    """The simulation page's latest state, handed to the phone remote."""

    def __init__(self):
        self._lock = threading.Lock()
        self._data = None
        self._t = 0.0

    def put(self, data):
        with self._lock:
            self._data, self._t = data, time.monotonic()

    def get(self):
        with self._lock:
            age = time.monotonic() - self._t if self._data is not None else None
            return self._data, age


def lan_address():
    """The address other devices on the network reach this computer at."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("10.255.255.255", 1))   # picks the outgoing interface; sends nothing
        return s.getsockname()[0]
    except OSError:
        return "127.0.0.1"
    finally:
        s.close()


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


def box3_address(text):
    """(host, port) for an address typed as 192.168.1.50, 192.168.1.50:80 or http://..."""
    text = text.strip()
    if "://" in text:
        text = text.split("://", 1)[1]
    text = text.split("/", 1)[0]
    host, _, port = text.partition(":")
    return host, int(port) if port else 80


def detect_http(conn, auth):
    """One GET /detect. Returns the console-style result, or raises PermissionError
    for a wrong password and OSError/HTTPException when the BOX-3 cannot be reached."""
    conn.request("GET", "/detect", headers={"Authorization": auth, "Connection": "keep-alive"})
    r = conn.getresponse()
    body = r.read(64 * 1024)
    if r.status == 401:
        raise PermissionError("wrong BOX-3 web password (HTTP 401)")
    if r.status == 404:
        return {"ok": False, "error": "this BOX-3 firmware has no /detect; update it or use USB"}
    if r.status != 200:
        text = body.decode("utf-8", "replace").strip()[:200]
        return {"ok": False, "error": text or "HTTP %d" % r.status}
    try:
        result = json.loads(body)
    except ValueError:
        return {"ok": False, "error": "unreadable reply"}
    return result if isinstance(result, dict) else {"ok": False, "error": "unreadable reply"}


def http_loop(args, hub, stop, password):
    host, port = box3_address(args.box3)
    where = "Wi-Fi %s" % host
    auth = "Basic " + base64.b64encode(("box3:" + password).encode()).decode()
    conn = None
    while not stop.is_set():
        if hub.count() == 0:
            # Nobody is watching: let the BOX-3's own presence checks have the camera.
            if conn:
                conn.close()
                conn = None
            stop.wait(0.2)
            continue
        if conn is None:
            conn = http.client.HTTPConnection(host, port, timeout=REPLY_TIMEOUT_S)
        t0 = time.monotonic()
        try:
            try:
                result = detect_http(conn, auth)
            except (OSError, http.client.HTTPException):
                # The BOX-3 closes idle sockets (it keeps three at most): reconnect once.
                conn.close()
                result = detect_http(conn, auth)
        except PermissionError as e:
            hub.publish({"type": "status", "ok": False, "port": where, "error": str(e)})
            conn.close()
            conn = None
            stop.wait(5)
            continue
        except (OSError, http.client.HTTPException) as e:
            hub.publish({"type": "status", "ok": False, "port": where,
                         "error": "BOX-3 not reachable at %s: %s" % (host, e)})
            conn.close()
            conn = None
            stop.wait(2)
            continue
        if not hub.last_status.get("ok"):
            hub.publish({"type": "status", "ok": True, "port": where})
            print("bridge: detections from %s" % where, flush=True)
        hub.publish({
            "type": "detect",
            "t": time.time(),
            "rtt_ms": round((time.monotonic() - t0) * 1000),
            "result": result,
        })
        stop.wait(args.gap)
    if conn:
        conn.close()


def make_handler(hub, telemetry, remote):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *a):
            pass

        def send_body(self, status, body, ctype):
            # This handler uses HTTP/1.0 and closes after each finite reply.
            # OkHttp sends keep-alive by default and otherwise may pool the
            # closed socket, failing its next POST with unexpected EOF.
            self.close_connection = True
            self.send_response(status)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def send_json(self, status, obj):
            self.send_body(status, json.dumps(obj).encode(), "application/json")

        def send_file(self, name, ctype="text/html; charset=utf-8"):
            with open(os.path.join(HERE, name), "rb") as f:
                self.send_body(200, f.read(), ctype)

        def do_GET(self):
            path = self.path.split("?", 1)[0]
            if path in ("/", "/index.html"):
                self.send_file("index.html")
            elif path in ("/remote", "/remote.html"):
                self.send_file("remote.html")
            elif path == "/calibration.js":
                self.send_file("calibration.js", "text/javascript; charset=utf-8")
            elif path == "/remote-info":
                # The phone address and key, only for a page open on this computer.
                if self.client_address[0] not in ("127.0.0.1", "::1"):
                    self.send_error(403)
                else:
                    self.send_json(200, remote)
            elif path == "/events":
                self.stream()
            else:
                self.send_error(404)

        def read_json(self):
            try:
                n = int(self.headers.get("Content-Length", "0"))
            except ValueError:
                n = 0
            if not 0 < n <= MAX_BODY:
                return None
            try:
                data = json.loads(self.rfile.read(n))
            except ValueError:
                return None
            return data if isinstance(data, dict) else None

        def do_POST(self):
            path = self.path.split("?", 1)[0]
            data = self.read_json()
            if data is None:
                self.send_error(400)
            elif path == "/telemetry":
                telemetry.put(data)
                self.send_json(200, {"ok": True})
            elif path == "/remote/cmd":
                if not secrets.compare_digest(str(data.get("key", "")), remote["key"]):
                    self.send_json(403, {"ok": False, "error": "wrong key"})
                    return
                event = {"type": "remote",
                         "dirs": [d for d in data.get("dirs", []) if d in DIRECTIONS][:4]}
                speed = data.get("speed")
                if isinstance(speed, (int, float)):
                    event["speed"] = max(20, min(100, int(speed)))
                if data.get("drive") in ("auto", "remote"):
                    event["drive"] = data["drive"]
                if data.get("action") == "reset":
                    event["action"] = "reset"
                hub.publish(event)
                state, age = telemetry.get()
                self.send_json(200, {"ok": True, "telemetry": state,
                                     "age_s": None if age is None else round(age, 2)})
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
    ap.add_argument("--box3", metavar="ADDRESS",
                    help="get detections from the BOX-3 over Wi-Fi at this address instead of USB")
    ap.add_argument("--http", type=int, default=8765, help="local web port (default 8765)")
    ap.add_argument("--host", default="127.0.0.1", help="address to serve on (default 127.0.0.1)")
    ap.add_argument("--gap", type=float, default=0.05, help="seconds between detections (default 0.05)")
    ap.add_argument("--no-camera", action="store_true",
                    help="run without the BOX-3 (Demo mode and the phone remote only)")
    ap.add_argument("--key", help="phone remote key (default: a new random 4-digit key)")
    args = ap.parse_args()

    hub = Hub()
    stop = threading.Event()
    if args.no_camera:
        hub.publish({"type": "status", "ok": False, "error": "camera off (--no-camera)"})
    elif args.box3:
        password = os.environ.get("BOX3_PASSWORD") or getpass.getpass("BOX-3 web password: ")
        if not password:
            sys.exit("bridge: --box3 needs the BOX-3 web password (BOX3_PASSWORD or the prompt)")
        threading.Thread(target=http_loop, args=(args, hub, stop, password), daemon=True).start()
    else:
        try:
            import serial  # noqa: F401
        except ImportError:
            sys.exit("bridge: pyserial is missing; install it with: python -m pip install pyserial"
                     " (or run with --no-camera for Demo mode)")
        threading.Thread(target=serial_loop, args=(args, hub, stop), daemon=True).start()

    lan = args.host not in ("127.0.0.1", "localhost", "::1")
    phone_host = lan_address() if args.host in ("0.0.0.0", "", "::") else args.host
    key = args.key or "%04d" % (1000 + secrets.randbelow(9000))
    remote = {"key": key, "lan": lan,
              "url": "http://%s:%d/remote?key=%s" % (phone_host, args.http, key)}
    server = ThreadingHTTPServer((args.host, args.http), make_handler(hub, Telemetry(), remote))
    server.daemon_threads = True
    print("bridge: open http://127.0.0.1:%d/" % args.http, flush=True)
    if lan:
        print("bridge: phone remote: %s" % remote["url"], flush=True)
        try:
            import qrcode   # optional: prints the phone address as a QR code
            qr = qrcode.QRCode(border=1)
            qr.add_data(remote["url"])
            qr.print_ascii(invert=True)
        except ImportError:
            pass
    else:
        print("bridge: for a phone remote, restart with --host 0.0.0.0", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        stop.set()
        server.server_close()


if __name__ == "__main__":
    main()
