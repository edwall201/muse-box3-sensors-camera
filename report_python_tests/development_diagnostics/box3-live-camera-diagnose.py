# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

import base64,json,time,urllib.request,urllib.error,threading
import serial
stop=threading.Event()
def logs():
    s=serial.Serial();s.port='COM10';s.baudrate=115200;s.timeout=.2;s.dtr=False;s.rts=False
    try:
        s.open()
        while not stop.is_set():
            line=s.readline().decode(errors='replace').strip()
            if any(x in line for x in ['link.grove','I2C read failed','no INFO','no INVOKE','no BREAK','no SENSOR']):print('LOG',line[:400],flush=True)
    except Exception as e:print('Serial log unavailable:',str(e),flush=True)
    finally:
        if s.is_open:s.close()
t=threading.Thread(target=logs,daemon=True);t.start()
auth='Basic '+base64.b64encode(b'box3:<BOX3_WEB_PASSWORD>').decode()
try:
    for n in range(8):
        start=time.monotonic()
        try:
            req=urllib.request.Request('http://192.168.0.130/detect',headers={'Authorization':auth})
            with urllib.request.urlopen(req,timeout=24) as r:body=r.read().decode()
            print('DETECT',n+1,round(time.monotonic()-start,2),'s',body[:650],flush=True)
        except urllib.error.HTTPError as e:print('DETECT',n+1,round(time.monotonic()-start,2),'s HTTP',e.code,e.read().decode()[:400],flush=True)
        except Exception as e:print('DETECT',n+1,round(time.monotonic()-start,2),'s',str(e),flush=True)
        time.sleep(.15)
finally:stop.set();t.join(2)
