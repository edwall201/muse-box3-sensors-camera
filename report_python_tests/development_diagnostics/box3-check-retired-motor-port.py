# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

import socket
try:
 s=socket.create_connection(('192.168.0.130',81),timeout=2)
except (ConnectionRefusedError, TimeoutError):
 print('Old motor port 81: not accepting connections.',flush=True)
else:
 s.close()
 raise RuntimeError('Old motor port 81 is still accepting connections')
