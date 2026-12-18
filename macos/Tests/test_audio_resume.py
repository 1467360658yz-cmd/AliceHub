#!/usr/bin/env python3
"""Real SDL/CoreAudio callbacks across hide/ack/SIGSTOP/SIGCONT/show cycles.
Produces silence. Requires a macOS output device (run locally, not headless CI).
"""
from pathlib import Path
import os,signal,subprocess,tempfile,time,uuid
root=Path(__file__).resolve().parents[2]
stage=root/'build-macos-deps/stage'
with tempfile.TemporaryDirectory(prefix='alicehub-audio-') as folder:
    directory=Path(folder);binary=directory/'fixture'
    flags=subprocess.check_output([str(stage/'bin/sdl2-config'),'--static-libs'],text=True).split()
    arch=os.environ.get('ALICEHUB_MAC_ARCH','').strip()
    clang_arch=['-arch',arch,'-mmacosx-version-min=13.0'] if arch else []
    subprocess.run(['xcrun','clang',*clang_arch,'-fobjc-arc','-I'+str(stage/'include/SDL2'),'-framework','AppKit','-framework','AudioToolbox',str(root/'macos/Tests/audio-resume-host.m'),str(root/'cmake/macos/game_visibility.m'),str(root/'cmake/macos/game_audio.c'),*flags,'-o',str(binary)],check=True)
    child=subprocess.Popen([str(binary)],env=dict(os.environ,ALICEHUB_VISIBILITY_DIR=folder))
    def count():
        return int((directory/'callbacks').read_text()) if (directory/'callbacks').exists() else 0
    def request(kind):
        value=kind+':'+uuid.uuid4().hex
        temp=directory/'next';temp.write_text(value);temp.replace(directory/'request')
        deadline=time.monotonic()+5
        while time.monotonic()<deadline:
            assert child.poll() is None, 'audio fixture exited'
            if (directory/'ack').exists() and (directory/'ack').read_text()==value:return
            time.sleep(.03)
        raise AssertionError('audio/visibility acknowledgment timed out: '+kind)
    try:
        time.sleep(1);assert count()>0, 'no playback callbacks'
        for duration in [.2, 2, .2]:
            request('hide');time.sleep(.2)
            paused=count();time.sleep(.2)
            assert count()==paused, 'hidden audio continues rendering'
            os.kill(child.pid,signal.SIGSTOP);time.sleep(duration)
            os.kill(child.pid,signal.SIGCONT);request('show')
            before=count();time.sleep(.4)
            assert count()>before, 'audio callbacks did not resume'
        (directory/'user-paused').touch();time.sleep(.2)
        request('hide');os.kill(child.pid,signal.SIGSTOP);time.sleep(.2)
        os.kill(child.pid,signal.SIGCONT);request('show')
        before=count();time.sleep(.3)
        assert count()==before, 'restore overrode user-paused audio'
        (directory/'user-paused').unlink();time.sleep(.3)
        assert count()>before, 'user-unpaused audio failed to resume'
        print('PASS: real SDL/CoreAudio callbacks paused and resumed in three process-suspension cycles; user-paused state preserved')
    finally:
        if child.poll() is None:
            os.kill(child.pid,signal.SIGCONT)
            (directory/"quit").touch()
            try: child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                child.kill();child.wait()
