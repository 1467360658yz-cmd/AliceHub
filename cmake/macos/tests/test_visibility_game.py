"""Exercise the built engine with a local game and isolated saves/configuration."""
import os, plistlib, shutil, signal, subprocess, sys, tempfile, time
from pathlib import Path
engine, game, resources = map(lambda s: Path(s).resolve(), sys.argv[1:4])
with tempfile.TemporaryDirectory(prefix='alicehub-visibility-regression-') as tmp:
    root = Path(tmp); binary = root/'Regression.app/Contents/MacOS/Regression'
    binary.parent.mkdir(parents=True); shutil.copy2(engine, binary)
    (binary.parents[1]/'Info.plist').write_bytes(plistlib.dumps(dict(CFBundleExecutable='Regression', CFBundlePackageType='APPL', CFBundleIdentifier='io.github.tomorrowx6.visibility.regression', LSUIElement=True)))
    control = root/'control'; control.mkdir(); saves=root/'saves'; saves.mkdir()
    env = dict(os.environ, ALICEHUB_VISIBILITY_DIR=str(control), SDL_MAC_BACKGROUND_APP='1', SDL_AUDIODRIVER='dummy', ALICEHUB_ROOT=tmp, ALICEHUB_DATA_DIR=tmp, ALICEHUB_GAME_DIR=str(game), ALICEHUB_ASSET_DIR=str(resources), XSYS4_DATA_DIR=str(resources), XSYSTEM4_HOME=tmp, XSYS4_MOD_CONFIG_FILE=str(root/'modifier.json'))
    for name,font in [('GOTHIC','VL-Gothic-Regular.ttf'),('MINCHO','HanaMinA.ttf'),('FALLBACK','HanaMinA.ttf')]:env['XSYSTEM4_FONT_'+name]=str(resources/'fonts'/font)
    with (root/'engine.log').open('w') as log:
        p=subprocess.Popen([str(binary),'--save-folder',str(saves),str(game)],cwd=game,env=env,stdout=log,stderr=log)
        def request(value):
            (control/'next').write_text(value); (control/'next').replace(control/'request')
            for _ in range(200):
                if p.poll() is not None:raise AssertionError('Engine exited: '+str(p.returncode))
                if (control/'ack').exists() and (control/'ack').read_text()==value:return
                time.sleep(.03)
            raise AssertionError('No acknowledgement: '+value)
        try:
            time.sleep(4)
            for i in range(20):
                request('hide:'+str(i)); p.send_signal(signal.SIGSTOP);time.sleep(.15)
                assert 'T' in subprocess.check_output(['ps','-o','state=','-p',str(p.pid)],text=True)
                p.send_signal(signal.SIGCONT);request('show:'+str(i));time.sleep(.15)
            assert p.poll() is None
            print('PASS: actual '+game.name+' engine survived 20 hide/suspend/resume/show cycles; saves/config isolated')
        finally:
            if p.poll() is None:p.send_signal(signal.SIGCONT);p.terminate();p.wait(timeout=10)
            if p.returncode not in (0,-15):print((root/'engine.log').read_text())
