#!/usr/bin/env python3
"""The files a catalog source unpacks to, as a game's own list (rekit/shared_original.h; DESIGN.md, Original files two
games share are fetched once). Games sharing a source ship the same list from one run of this.

  source_files.py <file.zip> [--sha256 <hex>] [--name <name>] [--program <FILE>] [--leave-out <A,B>] [--cpp <Name>]
                                                                              the list (or a C++ header holding it)
  source_files.py --check <list> <install folder>                             each listed file there, its size and SHA-256

The list holds every file in the zip, at its path with the one top folder they all share left out (as an unpacked
download's game folder); with --program, the files under the shallowest folder holding that file (any case), at their
paths from there (as a game's install takes its game folder); --leave-out names files the installs never take (any
case, any folder). --sha256 refuses a zip of another SHA-256 (the catalog's). --check exits 1 on any file missing
or different: run it on a fresh install each game made from the source, so the list matches what the installs hold.
Only reads: nothing is unpacked to disk.
"""
import hashlib
import os
import sys
import zipfile


def sha_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


def safe(p):
    parts = p.split('/')
    return p and not p.startswith('/') and '\\' not in p and ':' not in p and all(x not in ('', '.', '..') for x in parts)


def make(zip_path, want_sha, name, program='', leave_out=()):
    sha = sha_file(zip_path)
    if want_sha and sha != want_sha.lower():
        sys.exit(f'{zip_path}: SHA-256 {sha}, not {want_sha}')
    with zipfile.ZipFile(zip_path) as z:
        entries = [i for i in z.infolist() if not i.is_dir()]
        names = [i.filename for i in entries]
        if program:
            homes = [n.rsplit('/', 1)[0] + '/' if '/' in n else '' for n in names if n.rsplit('/', 1)[-1].upper() == program.upper()]
            if not homes:
                sys.exit(f'{zip_path}: no {program}')
            prefix = min(homes, key=lambda h: h.count('/'))
        else:
            tops = {n.split('/', 1)[0] for n in names}
            prefix = names[0].split('/', 1)[0] + '/' if len(tops) == 1 and all('/' in n for n in names) else ''
        skip = {x.upper() for x in leave_out}
        lines = [f'source {sha} {name or os.path.basename(zip_path)}']
        rows = []
        for i in entries:
            if not i.filename.startswith(prefix) or i.filename.rsplit('/', 1)[-1].upper() in skip:
                continue
            p = i.filename[len(prefix):]
            if not safe(p):
                sys.exit(f'{zip_path}: unsafe entry {i.filename!r}')
            h = hashlib.sha256()
            with z.open(i) as f:
                for b in iter(lambda: f.read(1 << 20), b''):
                    h.update(b)
            rows.append((p, f'{h.hexdigest()} {i.file_size} {p}'))
    return '\n'.join(lines + [r for _, r in sorted(rows)]) + '\n'


def check(list_path, folder):
    bad = n = 0
    with open(list_path, encoding='utf-8') as f:
        for line in f:
            line = line.rstrip('\r\n')
            if not line or line.startswith(('#', '//', 'source ', 'inline ', ')')):
                continue
            sha, size, p = line.split(' ', 2)
            n += 1
            full = os.path.join(folder, *p.split('/'))
            if not os.path.isfile(full) or os.path.islink(full):
                print(f'missing  {p}')
                bad += 1
            elif os.path.getsize(full) != int(size) or sha_file(full) != sha:
                print(f'changed  {p}')
                bad += 1
    print(f'{n} listed, {bad} missing or changed')
    return 1 if bad or not n else 0


def main(a):
    if len(a) == 3 and a[0] == '--check':
        return check(a[1], a[2])
    if not a or a[0].startswith('-'):
        sys.exit(__doc__)
    zip_path, opts = a[0], dict(zip(a[1::2], a[2::2]))
    text = make(zip_path, opts.get('--sha256', ''), opts.get('--name', ''), opts.get('--program', ''),
                [x for x in opts.get('--leave-out', '').split(',') if x])
    if '--cpp' in opts:
        text = ('// Made by re-setup-kit tools/source_files.py from the catalog\'s file: do not edit.\n#pragma once\n'
                f'inline constexpr const char k{opts["--cpp"]}SourceFiles[] = R"(\n{text})";\n')
    sys.stdout.write(text)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
