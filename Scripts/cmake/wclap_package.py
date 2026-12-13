#!/usr/bin/env python3
"""Makes a WCLAP bundle, and the .tar.gz of it that a WCLAP host fetches. See WCLAP.cmake.

  wclap_package.py --manifest <file> --bundle <Name>.wclap --archive <Name>.wclap.tar.gz
                   [--inject-script <path in bundle>]

The manifest has a line for each file of the bundle: its path in the bundle, then the file to copy
there, separated by a tab. Where there are several files, the bundle gets them joined together.

--inject-script adds a <script> for that file of the bundle to the head of each of the bundle's
.html files, ahead of the page's own scripts.
"""

import argparse
import gzip
import io
import os
import posixpath
import re
import shutil
import sys
import tarfile

MODULE = 'module.wasm'


def fail(message):
    sys.exit(f'wclap_package.py: {message}')


def read_manifest(path):
    """Returns {path in bundle: [source files]}"""
    entries = {}

    with open(path, encoding='utf-8') as f:
        for line in f:
            line = line.rstrip('\r\n')

            if not line:
                continue

            name, *sources = line.split('\t')

            if not sources:
                fail(f'"{name}" has no source in {path}')

            parts = name.split('/')

            if name.startswith('/') or '\\' in name or any(p in ('', '.', '..') for p in parts):
                fail(f'"{name}" is not a path within the bundle')

            # A file that macOS would write for another file's metadata is not one that a host should see
            if parts[-1].startswith('._') or parts[-1] == '.DS_Store':
                continue

            if name in entries:
                fail(f'"{name}" is in the bundle twice')

            entries[name] = sources

    if MODULE not in entries:
        fail(f'there is no {MODULE} in {path}')

    return entries


def inject_script(html, page, script):
    """Adds a <script> for a file of the bundle to a page of the bundle.

    The page is not parsed: the tag goes after the first thing that looks like the start of its
    head, which a comment or a script that has "<head>" in it, ahead of the real one, would be.
    """
    src = posixpath.relpath(script, posixpath.dirname(page))
    tag = f'<script src="{src}"></script>'.encode()

    # The script has to run before any of the page's own, so it goes first in the head
    for pattern in (rb'<head(\s[^>]*)?>', rb'<html(\s[^>]*)?>', rb'<!doctype[^>]*>'):
        match = re.search(pattern, html, re.IGNORECASE)

        if match:
            return html[:match.end()] + b'\n' + tag + html[match.end():]

    return tag + b'\n' + html


def read_entry(name, sources, script):
    data = b''

    for i, source in enumerate(sources):
        try:
            with open(source, 'rb') as f:
                part = f.read()
        except OSError as e:
            fail(f'cannot read {source} for "{name}": {e.strerror}')

        if i and data and not data.endswith(b'\n'):
            data += b'\n'

        data += part

    if script and name != script and name.lower().endswith(('.html', '.htm')):
        data = inject_script(data, name, script)

    return data


def sync_bundle(bundle, files):
    """Makes the bundle folder hold exactly these files, touching only what changed"""
    # Whatever else is in the folder is deleted, so it has to be one that can only be a bundle
    if not os.path.basename(os.path.normpath(bundle)).endswith('.wclap'):
        fail(f'the bundle folder must be named <name>.wclap, not "{bundle}"')

    os.makedirs(bundle, exist_ok=True)

    for root, dirs, names in os.walk(bundle, topdown=False):
        for n in names:
            path = os.path.join(root, n)

            if os.path.relpath(path, bundle).replace(os.sep, '/') not in files:
                os.remove(path)

        for d in dirs:
            path = os.path.join(root, d)

            if os.path.islink(path):
                os.remove(path)
            elif not os.listdir(path):
                os.rmdir(path)

    for name, data in files.items():
        path = os.path.join(bundle, *name.split('/'))

        if os.path.islink(path):
            os.remove(path)  # or the file that it links to is what would be written
        elif os.path.isdir(path):
            shutil.rmtree(path)

        try:
            with open(path, 'rb') as f:
                if f.read() == data:
                    continue
        except OSError:
            pass

        os.makedirs(os.path.dirname(path), exist_ok=True)

        with open(path, 'wb') as f:
            f.write(data)


def write_archive(archive, files):
    """Writes the bundle's files as a .tar.gz, the same bytes for the same files"""
    # A host looks files up by the names in the archive, so they have no "./" in front, and it
    # only wants files, so there are no entries for folders. The module goes first, as what a host wants first.
    names = [MODULE] + sorted(n for n in files if n != MODULE)
    buffer = io.BytesIO()

    with tarfile.open(fileobj=buffer, mode='w', format=tarfile.USTAR_FORMAT) as tar:
        for name in names:
            info = tarfile.TarInfo(name)
            info.size = len(files[name])
            info.mode = 0o644

            try:
                tar.addfile(info, io.BytesIO(files[name]))
            except ValueError as e:  # ustar, which every host reads, has no room for a long name
                fail(f'cannot archive "{name}": {e}')

    os.makedirs(os.path.dirname(os.path.abspath(archive)), exist_ok=True)
    temp = archive + '.tmp'

    with open(temp, 'wb') as f:
        with gzip.GzipFile(filename='', fileobj=f, mode='wb', mtime=0) as gz:
            gz.write(buffer.getvalue())

    os.replace(temp, archive)

    return names


def check_archive(archive, names):
    with tarfile.open(archive, mode='r:gz') as tar:
        members = tar.getmembers()

    if [m.name for m in members] != names:
        fail(f'{archive} does not have the files that were put in it')

    for m in members:
        if not m.isfile() or m.name.startswith(('./', '/')) or posixpath.basename(m.name).startswith('._'):
            fail(f'{archive} has an entry that a WCLAP host would not find: "{m.name}"')


def main():
    parser = argparse.ArgumentParser(description='Makes a WCLAP bundle and its .tar.gz')
    parser.add_argument('--manifest', required=True)
    parser.add_argument('--bundle', required=True)
    parser.add_argument('--archive', required=True)
    parser.add_argument('--inject-script')
    args = parser.parse_args()

    entries = read_manifest(args.manifest)

    if args.inject_script and args.inject_script not in entries:
        fail(f'the script to inject, "{args.inject_script}", is not in the bundle')

    files = {name: read_entry(name, sources, args.inject_script) for name, sources in entries.items()}

    sync_bundle(args.bundle, files)
    check_archive(args.archive, write_archive(args.archive, files))


if __name__ == '__main__':
    main()
