#!/usr/bin/env python3
"""RikuGame's markers: every change to an upstream file carries one, files
that are wholly ours carry none. Compares the working tree with where it
left the upstream branch (the merge base with RIKUGAME_BASE, default
origin/main), so a fetch of newer upstream work doesn't count as our changes;
skips when that branch is missing.

A change is a hunk of git diff -U0. It is marked when one of its added lines
holds "RikuGame"; when it follows a marked hunk within four lines (git splits
one change at a shared brace or blank line); or when an added marker line sits
at most ten lines above it, for lines that can't carry a comment (a continued
command, a define block)."""
import os
import re
import subprocess
import sys

BASE = os.environ.get('RIKUGAME_BASE', 'origin/main')
CODE = re.compile(r'(\.(c|h|sh|mk|py|init)$|(^|/)Makefile$|/init\.d/)')
MARK = re.compile(r'(/\*|#|//|^\s*\*)\s*RikuGame\b')


def git(*args):
    return subprocess.run(['git'] + list(args), capture_output=True, text=True).stdout


def files(kind):
    return [f for f in git('diff', BASE, '--name-only', '--diff-filter=' + kind).split('\n')
            if f and CODE.search(f) and not f.startswith('vendor/')]


def unmarked(path):
    """Yields (new-file line, count) of each unmarked hunk"""
    prev_end, prev_ok, marks = -99, False, []
    for h in re.split(r'\n(?=@@)', git('diff', BASE, '-U0', '--', path))[1:]:
        m = re.search(r'\+(\d+)(?:,(\d+))?', h.split('\n')[0])
        start, count = int(m.group(1)), int(m.group(2) or 1)
        added = [l for l in h.split('\n')[1:] if l.startswith('+')]
        ok = any('RikuGame' in l for l in added) or (prev_ok and start - prev_end <= 4) or \
            any(0 < start - m <= 10 for m in marks)
        marks += [start + k for k, l in enumerate(added) if 'RikuGame' in l]
        if not ok:
            yield start, count
        prev_ok, prev_end = ok, start + count


def main():
    global BASE
    if subprocess.run(['git', 'rev-parse', '-q', '--verify', BASE],
                      capture_output=True).returncode:
        print('rikugame-marks: no %s here, skipped' % BASE)
        return 0
    BASE = git('merge-base', 'HEAD', BASE).strip() or BASE
    fails = 0
    for f in files('M'):
        for start, count in unmarked(f):
            print('%s:%d: a change without a RikuGame marker' % (f, start))
            fails += 1
    for f in files('A'):
        for n, line in enumerate(open(f, errors='replace'), 1):
            if MARK.search(line):
                print('%s:%d: a marker in a file that is wholly ours' % (f, n))
                fails += 1
    if fails:
        print('%d marker problem(s)' % fails)
        return 1
    print('ok: every change to an upstream file is marked, ours carry none')
    return 0


if __name__ == '__main__':
    sys.exit(main())
