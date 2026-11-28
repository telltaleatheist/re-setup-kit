#!/usr/bin/env python3
"""The files a catalog source unpacks to, as a game's own list (rekit/shared_original.h; DESIGN.md, Original files two
games share are fetched once). Games sharing a source ship the same list from one run of this.

  source_files.py <file.zip> [--sha256 <hex>] [--name <name>] [--cpp <Name>]   the list (or a C++ header holding it)
  source_files.py --check <list> <install folder>                             each listed file there, its size and SHA-256

The list holds every file in the zip, at its path with the one top folder they all share left out (as an unpacked
download's game folder). --sha256 refuses a zip of another SHA-256 (the catalog's). --check exits 1 on any file missing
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


def make(zip_path, want_sha, name):
    sha = sha_file(zip_path)
    if want_sha and sha != want_sha.lower():
        sys.exit(f'{zip_path}: SHA-256 {sha}, not {want_sha}')
    with zipfile.ZipFile(zip_path) as z:
        entries = [i for i in z.infolist() if not i.is_dir()]
        names = [i.filename for i in entries]
        tops = {n.split('/', 1)[0] for n in names}
        strip = len(tops) == 1 and all('/' in n for n in names)
        lines = [f'source {sha} {name or os.path.basename(zip_path)}']
        rows = []
        for i in entries:
            p = i.filename.split('/', 1)[1] if strip else i.filename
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
    text = make(zip_path, opts.get('--sha256', ''), opts.get('--name', ''))
    if '--cpp' in opts:
        text = ('// Made by re-setup-kit tools/source_files.py from the catalog\'s file: do not edit.\n#pragma once\n'
                f'inline constexpr const char k{opts["--cpp"]}SourceFiles[] = R"(\n{text})";\n')
    sys.stdout.write(text)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
