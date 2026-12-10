# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

import urllib.request,json,time,concurrent.futures
base='http://127.0.0.1:8765'
def remote():
    for n in range(3):
        try:
            req=urllib.request.Request(base+'/remote/cmd',data=json.dumps({'key':'<SIMULATION_REMOTE_KEY>','dirs':[]}).encode(),headers={'Content-Type':'application/json'})
            with urllib.request.urlopen(req,timeout=4) as r: print('REMOTE',r.status,r.read().decode()[:1000],flush=True)
        except Exception as e:print('REMOTE',type(e).__name__,str(e),flush=True)
        time.sleep(.2)
def events():
    try:
        with urllib.request.urlopen(base+'/events',timeout=25) as r:
            start=time.monotonic();detects=0
            for line in r:
                if line.startswith(b'data: '):
                    ev=json.loads(line[6:]); typ=ev.get('type')
                    if typ in ['status','detect']:
                        print('EVENT',round(time.monotonic()-start,1),json.dumps(ev)[:1000],flush=True)
                        if typ=='detect':detects+=1
                if detects>=4 or time.monotonic()-start>35:break
    except Exception as e: print('EVENT',type(e).__name__,str(e),flush=True)
with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
    jobs=[pool.submit(events),pool.submit(remote)]
    for j in jobs:j.result()
