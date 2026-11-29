"""Shared native C++ test builder using the application's actual qmake flags.

Each run gets a disposable macOS bundle with a unique identity. GUI fixtures
must also use QTemporaryDir/QStandardPaths test mode for their application data.
"""
from pathlib import Path
import os
import plistlib
import shlex
import subprocess
import tempfile
import uuid

ROOT = Path(__file__).resolve().parents[1]


def build_flags():
    subprocess.run(['make', '-j4'], cwd=ROOT, check=True)
    names = ('CXX', 'CXXFLAGS', 'INCPATH', 'LINK', 'LFLAGS', 'OBJECTS', 'LIBS')
    with tempfile.TemporaryDirectory(prefix='sioyek-build-flags-') as tmp:
        helper = Path(tmp) / 'flags.mk'
        helper.write_text('native-test-flags:\n' + ''.join(
            "\t@printf '%s\\n' '$(" + name + ")' > '" + str(Path(tmp) / name) + "'\n"
            for name in names))
        subprocess.run(['make', '-s', '-f', 'Makefile', '-f', str(helper), 'native-test-flags'], cwd=ROOT, check=True)
        return {name: shlex.split((Path(tmp) / name).read_text().strip()) for name in names}


def run_native(source, *, timeout=120, objects=None, arguments=None):
    flags = build_flags()
    source = Path(source)
    if not source.is_absolute():
        source = ROOT / 'tests' / source
    with tempfile.TemporaryDirectory(prefix='sioyek-' + source.stem + '-') as tmp:
        contents = Path(tmp) / 'sioyek.app' / 'Contents'
        binary = contents / 'MacOS' / 'sioyek'
        binary.parent.mkdir(parents=True)
        installed = ROOT / 'build/sioyek.app/Contents'
        info = plistlib.loads((installed / 'Info.plist').read_bytes())
        info['CFBundleIdentifier'] = 'info.sioyek.tests.' + uuid.uuid4().hex
        (contents / 'Info.plist').write_bytes(plistlib.dumps(info))
        for name in ('Resources', 'Frameworks', 'PlugIns'):
            (contents / name).symlink_to(installed / name)
        obj = str(Path(tmp) / 'test.o')
        # Test assertions must stay active even when the application is optimized.
        subprocess.run(flags['CXX'] + ['-c'] + flags['CXXFLAGS'] + ['-UNDEBUG'] + flags['INCPATH'] +
                       ['-o', obj, str(source)], cwd=ROOT, check=True)
        linked = objects if objects is not None else [p for p in flags['OBJECTS'] if p != 'main.o']
        subprocess.run(flags['LINK'] + flags['LFLAGS'] + ['-o', str(binary), obj] + linked + flags['LIBS'],
                       cwd=ROOT, check=True)
        args = [str(ROOT / 'tutorial.pdf')] if arguments is None else arguments
        env = os.environ.copy()
        env.pop('DYLD_INSERT_LIBRARIES', None)
        command = [str(binary), *args]
        if env.get('SIOYEK_TEST_DEBUG'):
            command = ['lldb', '--batch', '-o', 'run', '-k', 'bt all', '--', *command]
        subprocess.run(command, cwd=ROOT, env=env, check=True, timeout=timeout)
