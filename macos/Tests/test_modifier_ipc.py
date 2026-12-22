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
                engine_flags = [
                    ('system4', ['-DALICEHUB_MODIFIER_SYSTEM4']),
                    ('system35', []),
                    ('system3', ['-DALICEHUB_MODIFIER_SYSTEM3']),
                ]
                arch = os.environ.get('ALICEHUB_MAC_ARCH', '').strip()
                clang_arch = ['-arch', arch, '-mmacosx-version-min=13.0'] if arch else []
                swift_arch = ['-target', f'{arch}-apple-macos13.0'] if arch else []
                for engine, flags in engine_flags:
                    binary=base/engine
                    subprocess.run(['clang',*clang_arch,'-fobjc-arc',*flags,str(ROOT/'macos/Tests/modifier-host.m'),str(ROOT/'cmake/macos/game_modifier.m'),'-framework','AppKit','-o',str(binary)],check=True)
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
                for engine in ['system4','system35','system3']:
                    self.assertEqual(send(engine,'state')['engine'],engine)
                    self.assertEqual(send(engine,'getLocks')['value'],0)
                self.assertEqual(send('system3','state')['game'],'rance41')
                send('system4','setLocks',game=6,mask=17)
                self.assertEqual(send('system4','getLocks',game=6)['value'],17)
                self.assertEqual(send('system35','getLocks')['value'],0)
                send('system35','setLocks',mask=9)
                self.assertEqual(send('system35','getLocks')['value'],9)
                send('system3','setGameLocks',gameID='rance41',mask=3)
                self.assertEqual(send('system3','getGameLocks',gameID='rance41')['value'],3)
                self.assertIn('error',send('system4','setLocks',mask={},game=6))
                self.assertIn('error',send('system4','setGameLocks'))
                self.assertIn('error',send('system3','setGameLocks'))
                self.assertIn('error',send('system4','setLocks',mask=999,expires=0))
                self.assertEqual(send('system4','getLocks',game=6)['value'],17)
                send('system4','action',action={'test':1})
                time.sleep(.15) # Identical request is polled repeatedly, but applied once.
                self.assertEqual(json.loads(send('system4','state')['state'])['actions'],1)
                send('system35','action35',action='test')
                self.assertEqual(json.loads(send('system35','state')['state'])['actions'],1)
                send('system3','action3',action='r41_heal')
                self.assertEqual(json.loads(send('system3','state')['state'])['actions'],1)
                send('system3','restart')
                self.assertEqual(json.loads(send('system3','state')['state'])['actions'],2)
                self.assertTrue(send('system4','gamepad',json='{"physical":{"enabled":true}}')['value'])
                self.assertTrue(send('system35','gamepad',json='{"physical":{"enabled":true}}')['value'])
                self.assertIn('error',send('system3','gamepad',json='{}'))
                swift=base/'client-checks'
                subprocess.run(['xcrun','swiftc',*swift_arch,str(ROOT/'macos/App/MacModifierClient.swift'),str(ROOT/'macos/Tests/ModifierClientChecks.swift'),'-o',str(swift)],check=True)
                subprocess.run([str(swift),str(base/'system4-ipc'),str(base/'system35-ipc'),str(base/'system3-ipc')],check=True)
                send('system4','setLocks',game=6,mask=17)
                for _ in range(2):
                    os.kill(procs[0].pid,signal.SIGSTOP);time.sleep(.05);os.kill(procs[0].pid,signal.SIGCONT)
                    self.assertEqual(send('system4','getLocks',game=6)['value'],17)
                os.kill(procs[0].pid,signal.SIGSTOP)
                resume=threading.Timer(.3, lambda: os.kill(procs[0].pid,signal.SIGCONT));resume.start()
                self.assertIn('error',send('system4','setLocks',mask=999,expires=time.time()+.1))
                resume.join()
                self.assertEqual(send('system4','getLocks',game=6)['value'],17)
                for engine in ['system4','system35']:
                    send(engine,'speed',speed=200);send(engine,'skip',enabled=True)
                    self.assertEqual(send(engine,'getControls')['speed'],200)
                    self.assertTrue(send(engine,'getControls')['skip'])
                    send(engine, 'fontAdjustments', font=115, letterSpacing=105, lineSpacing=125, overflowGuard=False)
                    send(engine, 'fontAdjustments', letterSpacing=110)
                    settings = send(engine, 'getFontAdjustments')
                    self.assertEqual((settings['font'], settings['letterSpacing'], settings['lineSpacing'], settings['overflowGuard']),
                                     (115, 110, 125, False))
                    self.assertIn('error', send(engine, 'fontAdjustments', lineSpacing='bad'))
                    mix=json.loads(send(engine,'getAudioMixer')['json'])
                    self.assertTrue(mix['supported'])
                    set_reply=send(engine,'setAudioMixer',master=85,bgm=60,se=130,voice=140,muteMask=6)
                    self.assertTrue(set_reply['value'])
                    updated=json.loads(set_reply['json'])
                    self.assertEqual((updated['master'],updated['bgm'],updated['se'],updated['voice'],updated['muteMask']),(85,60,130,140,6))
                    fetched=json.loads(send(engine,'getAudioMixer')['json'])
                    self.assertEqual((fetched['master'],fetched['bgm'],fetched['se'],fetched['voice'],fetched['muteMask']),(85,60,130,140,6))
                    self.assertIn('error',send(engine,'setAudioMixer',master='bad'))
                qs4=json.loads(send('system4','quicksaveList')['json'])
                self.assertTrue(qs4['supported'])
                self.assertEqual(qs4['maxSlots'],10)
                for slot in (3, 10):
                    for op in ['quicksaveSave','quicksaveLoad','quicksaveDelete']:
                        res=json.loads(send('system4',op,slot=slot)['json'])
                        self.assertTrue(res['ok'])
                        self.assertEqual(res['slot'],slot)
                self.assertIn('error',send('system4','quicksaveSave',slot='bad'))
                qs35=json.loads(send('system35','quicksaveList')['json'])
                self.assertFalse(qs35['supported'])
                for op in ['quicksaveSave','quicksaveLoad','quicksaveDelete']:
                    res=json.loads(send('system35',op,slot=1)['json'])
                    self.assertFalse(res['ok'])
                    self.assertEqual(res['error'],'unsupported')
                s4_up_before=json.loads(send('system4','state')['state'])['upscalerReloads']
                self.assertTrue(send('system4','setUpscaler',config={'mode':'anime4k','strength':120,'deblur':35,'edgeThreshold':15,'softness':0,'antiRing':1,'vibrance':10,'gamma':100,'minScale':110})['value'])
                s4_state_after=json.loads(send('system4','state')['state'])
                self.assertEqual(s4_state_after['upscalerMode'],'anime4k')
                self.assertEqual(s4_state_after['upscalerReloads'],s4_up_before+1)
                self.assertTrue(send('system4','setUpscaler',mode='cas',strength=80)['value'])
                self.assertEqual(json.loads(send('system4','state')['state'])['upscalerMode'],'cas')
                self.assertTrue(send('system4','reloadUpscaler')['value'])
                self.assertEqual(json.loads(send('system4','state')['state'])['upscalerReloads'],s4_up_before+3)
                self.assertTrue(send('system35','scale',font=135,scrollbar=100)['value'])
                self.assertIn('error',send('system35','scale',font='bad'))
                s35_up_before=json.loads(send('system35','state')['state'])['upscalerReloads']
                self.assertTrue(send('system35','setUpscaler',config={'mode':'fsr','strength':95,'edgeThreshold':15,'softness':0,'antiRing':1,'vibrance':5,'gamma':100,'minScale':100})['value'])
                s35_state_after=json.loads(send('system35','state')['state'])
                self.assertEqual(s35_state_after['upscalerMode'],'fsr')
                self.assertEqual(s35_state_after['upscalerReloads'],s35_up_before+1)
                self.assertTrue(send('system35','reloadUpscaler')['value'])
                self.assertEqual(json.loads(send('system35','state')['state'])['upscalerReloads'],s35_up_before+2)
                self.assertIn('error',send('system3','scale',font=120))
                self.assertIn('error',send('system3','reloadUpscaler'))
                for engine, ext, sig in [('system4', '.png', b'\x89PNG'), ('system35', '.png', b'\x89PNG'), ('system3', '.png', b'\x89PNG')]:
                    self.assertIn('error',send(engine,'screenshot'))
                    self.assertIn('error',send(engine,'screenshot',path=''))
                    shot_path=base/f'{engine}-clean{ext}'
                    shot_reply=send(engine,'screenshot',path=str(shot_path))
                    shot_payload=json.loads(shot_reply['json'])
                    self.assertTrue(shot_payload['ok'])
                    self.assertEqual(shot_payload['path'],str(shot_path))
                    self.assertTrue(shot_path.is_file())
                    self.assertTrue(shot_path.read_bytes().startswith(sig))
            finally:
                for p in procs:
                    if p.poll() is None: os.kill(p.pid,signal.SIGCONT);p.terminate()
                    p.wait(timeout=5)
if __name__=='__main__':unittest.main()
