#!/usr/bin/env python3
"""Test sleep/wake and display-change composition guards without reconfiguring the Mac."""
import os
import sys
from pathlib import Path
import plistlib
import shlex
import subprocess
import tempfile
policy_only = '--policy-only' in sys.argv
root = Path(__file__).resolve().parents[1]
os.chdir(root)
subprocess.run(['make', '-j4'], check=True)
# Let make evaluate qmake's architecture expressions instead of parsing them.
variables = ('CXX', 'CXXFLAGS', 'INCPATH', 'LINK', 'LFLAGS', 'OBJECTS', 'LIBS', 'QMAKE')
with tempfile.TemporaryDirectory(prefix='sioyek-build-flags-') as tmp:
    helper = Path(tmp) / 'flags.mk'
    helper.write_text('display-sleep-test-flags:\n' + ''.join(
        "\t@printf '%s\\n' '$(" + name + ")' > '" + str(Path(tmp) / name) + "'\n"
        for name in variables))
    subprocess.run(['make', '-s', '-f', 'Makefile', '-f', str(helper), 'display-sleep-test-flags'], check=True)
    expanded = {name: (Path(tmp) / name).read_text().strip() for name in variables}
def flags(name):
    return shlex.split(expanded[name])
policy_env = {}
if policy_only:
    plugin_dir = subprocess.check_output(flags('QMAKE') + ['-query', 'QT_INSTALL_PLUGINS'], text=True).strip()
    policy_env = {'QT_QPA_PLATFORM': 'offscreen', 'QT_QPA_PLATFORM_PLUGIN_PATH': str(Path(plugin_dir) / 'platforms')}
with tempfile.TemporaryDirectory(prefix='sioyek-display-sleep-test-') as tmp:
    contents = Path(tmp) / 'sioyek.app' / 'Contents'
    binary = contents / 'MacOS' / 'sioyek'
    binary.parent.mkdir(parents=True)
    info = plistlib.loads((root / 'build/sioyek.app/Contents/Info.plist').read_bytes())
    info['CFBundleIdentifier'] = 'info.sioyek.display-sleep-test'
    (contents / 'Info.plist').write_bytes(plistlib.dumps(info))
    (contents / 'Resources').symlink_to(root / 'build/sioyek.app/Contents/Resources')
    (contents / 'Frameworks').symlink_to(root / 'build/sioyek.app/Contents/Frameworks')
    (contents / 'PlugIns').symlink_to(root / 'build/sioyek.app/Contents/PlugIns')
    obj = str(Path(tmp) / 'main-test.o')
    subprocess.run(flags('CXX') + ['-c'] + flags('CXXFLAGS') + flags('INCPATH') +
                   ['-o', obj, 'tests/test-display-transition.cpp' if policy_only else 'tests/test-display-sleep.mm'], check=True)
    objects = ['OpenWithApplication.o', 'moc_OpenWithApplication.o']
    if not policy_only:
        objects.append('macos_specific.o')
    subprocess.run(flags('LINK') + flags('LFLAGS') + ['-o', str(binary), obj] + objects + flags('LIBS'), check=True)
    subprocess.run([str(binary), str(root / 'tutorial.pdf')], check=True,
                   timeout=90, env={**os.environ, **policy_env})
