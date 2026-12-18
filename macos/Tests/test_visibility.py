#!/usr/bin/env python3
"""Exercise the actual in-process AppKit visibility bridge with an owned fixture."""
from pathlib import Path
import os,signal,subprocess,tempfile,time,uuid
root=Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix='alicehub-visibility-') as folder:
    directory=Path(folder); binary=directory/'fixture'
    arch=os.environ.get('ALICEHUB_MAC_ARCH','').strip()
    clang_arch=['-arch',arch,'-mmacosx-version-min=13.0'] if arch else []
    subprocess.run(['xcrun','clang',*clang_arch,'-fobjc-arc','-framework','AppKit',str(root/'macos/Tests/visibility-host.m'),str(root/'cmake/macos/game_visibility.m'),str(root/'cmake/macos/game_audio.c'),'-framework','AudioToolbox','-o',str(binary)],check=True)
    child=subprocess.Popen([str(binary)],env=dict(os.environ,ALICEHUB_VISIBILITY_DIR=folder))
    def request(kind):
        value=kind+':'+uuid.uuid4().hex
        (directory/'request').write_text(value)
        deadline=time.monotonic()+5
        while time.monotonic()<deadline:
            assert child.poll() is None, 'visibility fixture exited'
            if (directory/'ack').exists() and (directory/'ack').read_text()==value:return
            time.sleep(.03)
        raise AssertionError('visibility acknowledgment timed out: '+kind)
    try:
        for _ in range(3):
            request('hide');os.kill(child.pid,signal.SIGSTOP)
            time.sleep(.1);os.kill(child.pid,signal.SIGCONT);request('show')
        print('PASS: three AppKit hide/ack/suspend/resume/show cycles')
    finally:
        if child.poll() is None:
            os.kill(child.pid,signal.SIGCONT);child.terminate();child.wait(timeout=5)
