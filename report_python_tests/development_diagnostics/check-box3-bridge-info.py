# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

import urllib.request,urllib.error,socket
try:
    with urllib.request.urlopen('http://127.0.0.1:8765/remote-info',timeout=2) as r:
        print('Running bridge:',r.read(4096).decode())
except (OSError,urllib.error.URLError):
    print('No simulation bridge responded on Windows localhost:8765.')
s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
try:
    s.connect(('192.168.0.130',80))
    print('Computer LAN address toward BOX-3:',s.getsockname()[0])
finally:s.close()
