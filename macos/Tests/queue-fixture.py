# Manual UI integration fixture. Run with a NEW isolated data-directory argument.
# Launch a test-only app with ALICEHUB_TEST_DATA_DIR pointing there, then resume both jobs.
# Uses local HTTP test bytes only; never point at the user's Application Support directory.
from pathlib import Path
import base64,hashlib,json,uuid,time,sys
from http.server import ThreadingHTTPServer,BaseHTTPRequestHandler
root=Path(sys.argv[1]).resolve()
assert not (root/'Downloads/queue.json').exists(), 'Use a fresh isolated test directory'
data=b'AliceHub queue test only\n'*180000
records=[]
for label in ['A','B']:
 directory=root/'Games'/('QueueTest'+label);directory.mkdir(parents=True,exist_ok=True)
 manifest=dict(version='1',gameId='test'+label,title='QueueTest'+label,summary='Local test fixture',fileName='AliceHubUncensoredCG.afa',key='test.afa',size=len(data),sha256=hashlib.sha256(data).hexdigest(),cgCount=0,updatedAt='',downloadUrl='http://127.0.0.1:18874/test.afa')
 request=dict(kind='patch',patch=manifest,directory=directory.resolve().as_uri())
 records.append(dict(id=str(uuid.uuid4()).upper(),key='patch:'+str(directory.resolve()),title='隊列測試 '+label,state='waiting',detail='',payload=base64.b64encode(json.dumps(request).encode()).decode()))
(root/'Downloads').mkdir(exist_ok=True)
(root/'Downloads/queue.json').write_text(json.dumps(records))
class Handler(BaseHTTPRequestHandler):
 def do_GET(self):
  start=int(self.headers.get('Range','bytes=0-').split('=')[-1].split('-')[0]); body=data[start:]
  self.send_response(206 if start else 200);self.send_header('Content-Length',str(len(body)))
  if start:self.send_header('Content-Range',f'bytes {start}-{len(data)-1}/{len(data)}')
  self.end_headers()
  try:
   for i in range(0,len(body),32768):self.wfile.write(body[i:i+32768]);self.wfile.flush();time.sleep(.1)
  except (BrokenPipeError,ConnectionResetError):pass
 def log_message(self,*args):pass
print('Local queue fixtures ready',flush=True)
ThreadingHTTPServer(('127.0.0.1',18874),Handler).serve_forever()
