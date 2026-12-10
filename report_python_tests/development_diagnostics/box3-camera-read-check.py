# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

import base64,json,urllib.request,urllib.error
import serial.tools.list_ports
print('Serial ports:', ', '.join(p.device+' '+str(p.description) for p in serial.tools.list_ports.comports()),flush=True)
auth='Basic '+base64.b64encode(b'box3:<BOX3_WEB_PASSWORD>').decode()
for path in ['/detect','/photo.jpg']:
    try:
        req=urllib.request.Request('http://192.168.0.130'+path,headers={'Authorization':auth})
        with urllib.request.urlopen(req,timeout=18) as r:
            body=r.read(2*1024*1024)
            print(path,'HTTP',r.status,'bytes',len(body),flush=True)
            if path=='/detect':
                print(json.dumps(json.loads(body)),flush=True)
            else: print('JPEG valid markers:',body.startswith(b'\xff\xd8') and body.endswith(b'\xff\xd9'),flush=True)
    except Exception as e: print(path,type(e).__name__,str(e),flush=True)
