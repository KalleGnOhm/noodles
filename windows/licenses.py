#!/usr/bin/env python3
"""The licenses and sources of everything the Windows package bundles (make-package.sh).

  python -I licenses.py harvest <deps-win> <GOPATH> <npm dir>
      once, on the PC that built maiden: the license texts of the Go modules in maiden.exe and
      of the script builder's two web packages, from the local caches into <deps-win>/licenses.
  python -I licenses.py collect <package> <repo> <SuperCollider> <msys root>
      <package>/Licenses: PACKAGES.txt (version, license, source of every part) and the license
      texts. stops if a bundled library belongs to no known part.

The MSYS2 files are found by asking pacman which package owns them.
"""
import os
import re
import shutil
import subprocess
import sys

TEXT_RE = re.compile(r'^(copying|license|licence|copyright|notice|gpl|lgpl|mit|bsd)', re.I)
# libraries linked into the plugin itself (static), beside what is found as a .dll
PLUGIN_STATIC = ['cairo', 'pixman', 'freetype', 'fontconfig', 'expat', 'libpng', 'zlib', 'bzip2', 'harfbuzz',
                 'glib2', 'gettext-runtime', 'libiconv', 'pcre2', 'graphite2', 'brotli', 'gcc-libs', 'winpthreads']
# bundled files that are not from MSYS2, and the part they belong to
OTHERS = {
    'noodles.exe': 'noodles', 'ws-wrapper.exe': 'noodles', 'daw-bridge.exe': 'noodles',
    'scsynth.exe': 'supercollider', 'libjack64.dll': 'jack2', 'libjackserver64.dll': 'jack2',
    'vcruntime140.dll': 'msvc', 'vcruntime140_1.dll': 'msvc', 'msvcp140.dll': 'msvc',
}


def run(*cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, encoding='utf-8', errors='replace', **kw)


def copy_texts(source, to):
    """the license files directly in a folder; returns how many"""
    n = 0
    if os.path.isdir(source):
        for f in os.listdir(source):
            path = os.path.join(source, f)
            if os.path.isfile(path) and TEXT_RE.match(f) and not f.endswith(('.go', '.py', '.c', '.h')):
                os.makedirs(to, exist_ok=True)
                shutil.copyfile(path, os.path.join(to, f))
                n += 1
    return n


def go_modules(exe, msys):
    """(path, version) of the modules built into a Go program"""
    env = dict(os.environ, GOROOT=os.path.join(msys, 'ucrt64', 'lib', 'go'))
    out = run(os.path.join(msys, 'ucrt64', 'bin', 'go.exe'), 'version', '-m', exe, env=env)
    mods = [tuple(l.split()[1:3]) for l in out.stdout.splitlines() if l.split()[:1] == ['dep']]
    if not mods:
        raise SystemExit('licenses: no modules read from %s: %s' % (exe, out.stderr.strip()))
    return mods


def harvest(deps, gopath, npm):
    to = os.path.join(deps, 'licenses')
    msys = os.environ.get('MSYS_ROOT', r'C:\msys64')
    exe = os.path.join(os.path.dirname(deps), 'norns-home', 'maiden', 'maiden.exe')
    listed, missing = [], []
    for path, version in go_modules(exe, msys):
        # the module cache writes capitals as ! and the small letter
        folder = re.sub(r'[A-Z]', lambda m: '!' + m.group().lower(), path) + '@' + version
        ok = copy_texts(os.path.join(gopath, 'pkg', 'mod', *folder.split('/')),
                        os.path.join(to, 'maiden-go', path.replace('/', '_')))
        listed.append('%s %s' % (path, version))
        if not ok:
            missing.append(path)
    for name in os.listdir(npm):
        copy_texts(os.path.join(npm, name), os.path.join(to, name))
    with open(os.path.join(to, 'maiden-go', 'MODULES.txt'), 'w', encoding='utf-8') as f:
        f.write('\n'.join(listed) + '\n')
    print('licenses: %d Go modules, without a text: %s' % (len(listed), ', '.join(missing) or 'none'))


class Msys:
    def __init__(self, root):
        self.root = root
        self.pacman = os.path.join(root, 'usr', 'bin', 'pacman.exe')

    def owner(self, unix_path):
        out = run(self.pacman, '-Qqo', unix_path)
        return out.stdout.strip() if out.returncode == 0 else None

    def info(self, package):
        out = run(self.pacman, '-Qi', package, env=dict(os.environ, LC_ALL='C'))
        return {k.strip(): v.strip() for k, _, v in (l.partition(' : ') for l in out.stdout.splitlines()) if v}

    def documents(self, package):
        files = run(self.pacman, '-Qlq', package).stdout.splitlines()
        return [os.path.join(self.root, *f.strip('/').split('/'))
                for f in files if '/share/doc/' in f and os.path.basename(f).upper().startswith('COPYING')]

    def texts(self, package):
        files = run(self.pacman, '-Qlq', package).stdout.splitlines()
        return [os.path.join(self.root, *f.strip('/').split('/'))
                for f in files if '/share/licenses/' in f and not f.endswith('/')]


def collect(package, repo, sc, root):
    top = os.path.dirname(repo)
    out = os.path.join(package, 'Licenses')
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    msys = Msys(root)

    # which MSYS2 packages the bundled programs come from
    packages, unknown = set(), []
    for folder, _, files in os.walk(package):
        rel = os.path.relpath(folder, package).replace('\\', '/')
        if rel.startswith('runtime/supercollider') or rel.startswith('noodles/third-party'):
            continue  # SuperCollider's own installation; sources with their own license files
        for f in files:
            if not f.lower().endswith(('.exe', '.dll')) or f.lower() in OTHERS:
                continue
            if rel.startswith('runtime/msys'):
                found = msys.owner('/usr/bin/' + f)
            elif rel == 'noodles/build-windows':
                found = msys.owner('/ucrt64/bin/' + f)
            elif rel.startswith('deps-win') or rel.startswith('runtime/jack') or rel == 'norns-home/maiden' or rel == '.':
                continue  # SuperCollider's DLLs, JACK2's own, maiden, the starter
            else:
                found = None
            if found:
                packages.add(found)
            else:
                unknown.append(rel + '/' + f)
    if unknown:
        raise SystemExit('licenses: no known origin for: ' + ', '.join(sorted(unknown)))
    for name in PLUGIN_STATIC:
        full = 'mingw-w64-ucrt-x86_64-' + name
        if msys.info(full):
            packages.add(full)

    # some MSYS2 packages carry no license text of their own: take the one among their documents,
    # or one kept by hand in deps-win/notices/<package>
    rows, bare = [], []
    for name in sorted(packages):
        info = msys.info(name)
        short = name.replace('mingw-w64-ucrt-x86_64-', '')
        texts = msys.texts(name) or msys.documents(name)
        kept = os.path.join(top, 'deps-win', 'notices', short)
        if os.path.isdir(kept):
            texts = texts + [os.path.join(kept, f) for f in os.listdir(kept)]
        for path in texts:
            to = os.path.join(out, short, os.path.basename(path))
            os.makedirs(os.path.dirname(to), exist_ok=True)
            shutil.copyfile(path, to)
        if not texts:
            bare.append(short)
        rows.append((short, info.get('Version', '?'), info.get('Licenses', '?'),
                     'https://packages.msys2.org/packages/' + name))

    # the rest: name, version, license, source, folders with its texts
    deps = os.path.join(top, 'deps-win')
    harvested = os.path.join(deps, 'licenses')
    if not os.path.isfile(os.path.join(harvested, 'maiden-go', 'MODULES.txt')):
        raise SystemExit('licenses: run "licenses.py harvest" first (%s is missing)' % harvested)
    skin = os.path.join(repo, 'matron', 'src', 'platform', 'macos', 'device_skin.h')
    with open(skin, encoding='utf-8') as f:
        version = re.search(r'NOODLES_VERSION "([^"]*)"', f.read()).group(1)
    own = [
        ('Noodles (norns, Verdandi)', version, 'GPL-3.0', 'in noodles\\ (https://github.com/KalleGnOhm/noodles)', [repo]),
        ('sc3-plugins', '3.14.1', 'GPL-2.0-or-later, parts GPL-3.0', 'https://github.com/supercollider/sc3-plugins',
         []),
        ('SuperCollider', '3.14.1', 'GPL-3.0; Qt 6 with it: LGPL-3.0 (https://download.qt.io/)',
         'https://github.com/supercollider/supercollider, changes in sources\\', [sc]),
        ('JACK2', '1.9.22', 'GPL-2.0-or-later, library LGPL-2.1-or-later', 'https://github.com/jackaudio/jack2', []),
        ('maiden', '1.1.5', 'GPL-3.0', 'https://github.com/monome/maiden, changes in sources\\',
         [os.path.join(deps, 'maiden')]),
        ('libmonome', 'see sources', 'ISC', 'in sources\\libmonome', [os.path.join(deps, 'libmonome')]),
        ('VST3 SDK', '3.8', 'MIT', 'https://github.com/steinbergmedia/vst3sdk', [os.path.join(deps, 'vst3sdk')]),
        ('Microsoft Visual C++ runtime', '14', 'Microsoft redistributable', 'Visual Studio Build Tools', []),
    ]
    for name, version, license_, source, folders in own:
        n = sum(copy_texts(f, os.path.join(out, name.split(' (')[0])) for f in folders)
        if folders and not n:
            raise SystemExit('licenses: no license text for ' + name)
        rows.append((name, version, license_, source))
    # the standard texts, for the parts that only name their license (JACK2's installer, and some
    # MSYS2 packages): as other MSYS2 packages carry them
    standard = os.path.join(out, 'standard texts')
    os.makedirs(standard)
    for source, as_ in (('ucrt64/share/licenses/flac/COPYING.GPL', 'GPL-2.0.txt'),
                        ('ucrt64/share/licenses/glib2/COPYING', 'LGPL-2.1.txt'),
                        ('ucrt64/share/licenses/binutils/COPYING3.LIB', 'LGPL-3.0.txt')):
        shutil.copyfile(os.path.join(root, *source.split('/')), os.path.join(standard, as_))
    shutil.copyfile(os.path.join(repo, 'LICENSE.txt'), os.path.join(standard, 'GPL-3.0.txt'))
    shutil.copytree(harvested, os.path.join(out, 'maiden parts'))
    rows.append(('maiden: Go modules', 'see MODULES.txt', 'MIT, BSD, Apache ...', 'https://proxy.golang.org'))
    copy_texts(os.path.join(root, 'ucrt64', 'share', 'licenses', 'go'), os.path.join(out, 'maiden parts', 'go'))
    web = os.path.join(deps, 'maiden', 'web', 'package.json')
    shutil.copyfile(web, os.path.join(out, 'maiden parts', 'web-package.json'))
    rows.append(('maiden: web packages', 'see web-package.json', 'MIT, BSD, ISC ...', 'https://registry.npmjs.org'))

    with open(os.path.join(out, 'PACKAGES.txt'), 'w', encoding='utf-8', newline='\r\n') as f:
        f.write('What this package contains, with the license and the source of each part.\n'
                'The license texts are in the folders beside this file; a part without a folder\n'
                'is under one of the licenses in "standard texts".\n\n')
        for r in rows:
            f.write('%s %s\n    license: %s\n    source:  %s\n' % r)
    shutil.copyfile(os.path.join(repo, 'LICENSE.txt'), os.path.join(package, 'LICENSE.txt'))
    # a standard text is enough for these; a BSD license needs the authors' own notice
    needed = [name for name in bare if name in ('libpcre', 'libvorbis')]
    print('licenses: %d parts listed; under a standard text: %s'
          % (len(rows), ', '.join(n for n in bare if n not in needed) or 'none'))
    if needed:
        print('licenses: MISSING the authors\' notice, put it in deps-win/notices/<name>: ' + ', '.join(needed))


if __name__ == '__main__':
    what, args = sys.argv[1], sys.argv[2:]
    {'harvest': harvest, 'collect': collect}[what](*args)
