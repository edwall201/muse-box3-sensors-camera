# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

import urllib.request,urllib.error,json,time,concurrent.futures

def probe(host,path,data=None):
    try:
        req=urllib.request.Request('http://'+host+':8765'+path,data=None if data is None else json.dumps(data).encode(),headers={'Content-Type':'application/json'})
        with urllib.request.urlopen(req,timeout=5) as r:
            body=r.read(1200)
            print(host,path,r.status,r.headers.get('Content-Type'),repr(body[:450]),flush=True)
    except Exception as e:print(host,path,type(e).__name__,str(e),flush=True)
with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
    jobs=[pool.submit(probe,h,p,d) for h in ['127.0.0.1','192.168.0.123'] for p,d in [('/',None),('/calibration.js',None),('/remote/cmd',{'key':'wrong','dirs':[]})]]
    for job in jobs:job.result()
