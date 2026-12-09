#!/usr/bin/env python3
"""Exercise the actual per-engine mailbox: isolation, duplicate/expired input, resume and malformed requests."""
import json, os, signal, subprocess, tempfile, time, unittest, uuid, threading
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
class ModifierIPC(unittest.TestCase):
    def test_two_engines(self):
        with tempfile.TemporaryDirectory() as tmp:
            base=Path(tmp); procs=[]
            try:
                for engine in ['system4','system35']:
                    binary=base/engine
                    flags=['-DALICEHUB_MODIFIER_SYSTEM4'] if engine=='system4' else []
                    subprocess.run(['clang','-fobjc-arc',*flags,str(ROOT/'macos/Tests/modifier-host.m'),str(ROOT/'cmake/macos/game_modifier.m'),'-framework','AppKit','-o',str(binary)],check=True)
                    directory=base/(engine+'-ipc');directory.mkdir(mode=0o700)
                    procs.append(subprocess.Popen([str(binary)],env={**os.environ,'ALICEHUB_VISIBILITY_DIR':str(directory)},stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL))
                def send(engine, op, **args):
                    directory=base/(engine+'-ipc');q={'id':str(uuid.uuid4()),'op':op,'expires':time.time()+2,**args}
                    temp=directory/'temp';temp.write_text(json.dumps(q));temp.replace(directory/'modifier-request.json')
                    end=time.monotonic()+3
                    while time.monotonic()<end:
                        try: result=json.loads((directory/'modifier-response.json').read_text())
                        except (FileNotFoundError,json.JSONDecodeError): result={}
                        if result.get('id')==q['id']:return result
                        time.sleep(.02)
                    self.fail('No reply: '+op)
                for engine in ['system4','system35']:
                    self.assertEqual(send(engine,'state')['engine'],engine)
                    self.assertEqual(send(engine,'getLocks')['value'],0)
                send('system4','setLocks',game=6,mask=17)
                self.assertEqual(send('system4','getLocks',game=6)['value'],17)
                self.assertEqual(send('system35','getLocks')['value'],0)
                send('system35','setLocks',mask=9)
                self.assertEqual(send('system35','getLocks')['value'],9)
                self.assertIn('error',send('system4','setLocks',mask={},game=6))
                self.assertIn('error',send('system4','setGameLocks'))
                self.assertIn('error',send('system4','setLocks',mask=999,expires=0))
                self.assertEqual(send('system4','getLocks',game=6)['value'],17)
                send('system4','action',action={'test':1})
                time.sleep(.15) # Identical request is polled repeatedly, but applied once.
                self.assertEqual(json.loads(send('system4','state')['state'])['actions'],1)
                send('system35','action35',action='test')
                self.assertEqual(json.loads(send('system35','state')['state'])['actions'],1)
                swift=base/'client-checks'
                subprocess.run(['xcrun','swiftc',str(ROOT/'macos/App/MacModifierClient.swift'),str(ROOT/'macos/Tests/ModifierClientChecks.swift'),'-o',str(swift)],check=True)
                subprocess.run([str(swift),str(base/'system4-ipc'),str(base/'system35-ipc')],check=True)
                send('system4','setLocks',game=6,mask=17)
                for _ in range(2):
                    os.kill(procs[0].pid,signal.SIGSTOP);time.sleep(.05);os.kill(procs[0].pid,signal.SIGCONT)
                    self.assertEqual(send('system4','getLocks',game=6)['value'],17)
                os.kill(procs[0].pid,signal.SIGSTOP)
                resume=threading.Timer(.3, lambda: os.kill(procs[0].pid,signal.SIGCONT));resume.start()
                self.assertIn('error',send('system4','setLocks',mask=999,expires=time.time()+.1))
                resume.join()
                self.assertEqual(send('system4','getLocks',game=6)['value'],17)
                send('system4','speed',speed=200);send('system4','skip',enabled=True)
                self.assertEqual(send('system4','getControls')['speed'],200)
                self.assertTrue(send('system4','getControls')['skip'])
            finally:
                for p in procs:
                    if p.poll() is None: os.kill(p.pid,signal.SIGCONT);p.terminate()
                    p.wait(timeout=5)
if __name__=='__main__':unittest.main()
