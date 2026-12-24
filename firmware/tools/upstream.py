#!/usr/bin/env python
#*******************************************************
# Copyright (c) TetherLRS project
# GPL3
# https://www.gnu.org/licenses/gpl-3.0.html
#*******************************************************
'''
What is new at mLRS and ExpressLRS since they were last looked at: mLRS's commits and boards, ExpressLRS's boards.
  python firmware/tools/upstream.py              all of it
  python firmware/tools/upstream.py <commit>     that commit of mLRS
Our tree is no longer laid out as mLRS's, so their patches do not apply: each commit is read, and what it repairs is
looked for in our code. firmware/UPSTREAM.md holds the last commit looked at, what came of the ones before and the
boards left out; it is updated by hand. ExpressLRS's boards come from its targets repo, our submodule elrs-targets.
'''
import json
import os
import re
import subprocess
import sys

FIRMWARE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
NOTES = os.path.join(FIRMWARE, 'UPSTREAM.md')
ELRS = os.path.join(FIRMWARE, 'elrs-targets')
MLRS_URL = 'https://github.com/olliw42/mLRS'
ELRS_URL = 'https://github.com/ExpressLRS/targets'
REF = 'refs/mlrs/main' # not a branch: it is never pushed
NOT_OURS = re.compile(r'^(lua|firmware|docs|esp|tools)/|/tools/|\.(lua|md|png|ioc|cproject|project|hex|bin)$|/Drivers/')
BOARD = re.compile(r'^\s*#if(?:def| defined)\s+((?:RX|TX)_\w+)', re.M)


def git(*args, repo=FIRMWARE):
    return subprocess.run(('git', '-C', repo) + args, check=True, capture_output=True, encoding='utf-8', errors='replace').stdout


def read(*path):
    with open(os.path.join(FIRMWARE, *path), encoding='utf-8') as f:
        return f.read()


def mlrs_commits(notes):
    last = re.search(r'Last commit looked at: `([0-9a-f]+)`', notes).group(1)
    others = 0
    for commit in reversed(git('log', '--no-merges', '--format=%h %ad %s', '--date=short', last + '..' + REF).splitlines()):
        files = git('show', '--format=', '--name-only', commit.split()[0]).split('\n')
        files = [f for f in files if f and not NOT_OURS.search(f)]
        if not files:
            others += 1
            continue
        print(commit)
        for f in files[:12]:
            print('    ' + f)
        if len(files) > 12:
            print('    and', len(files) - 12, 'more')
    print(others, 'more with scripts, tools, binaries or documents only')


def mlrs_boards(notes):
    # a receiver's build is also a Tx here, and the ESP ones have ELRS_ in the name
    def key(name):
        return re.sub(r'^(RX|TX)_(ELRS_)?', '', name)
    ours = {key(b) for path in (('hal', 'device_conf.h'), ('hal', 'esp', 'esp-device_conf.h')) for b in re.findall(r'\b(?:RX|TX)_\w+', read('src', 'common', *path))}
    left_out = re.findall(r'`(\w+)`', notes.split('## Boards left out')[1].split('\n## ')[0])
    for path in ('mLRS/Common/hal/device_conf.h', 'mLRS/Common/hal/esp/esp-device_conf.h'):
        for board in BOARD.findall(git('show', REF + ':' + path)):
            if key(board) not in ours and not any(word in board for word in left_out):
                print(board)


def elrs_boards():
    def products(commit):
        out = {}
        for vendor in json.loads(git('show', commit + ':targets.json', repo=ELRS)).values():
            for category, boards in (vendor.items() if isinstance(vendor, dict) else ()):
                for board in (boards.values() if isinstance(boards, dict) else ()):
                    if isinstance(board, dict) and 'product_name' in board:
                        out[category[:2].upper() + ' ' + board['product_name']] = board
        return out
    git('fetch', '--quiet', '--no-tags', ELRS_URL, 'master', repo=ELRS)
    new = git('rev-parse', 'FETCH_HEAD', repo=ELRS).strip()
    here = git('rev-parse', 'HEAD', repo=ELRS).strip()
    if new == here:
        return print('elrs-targets is up to date')
    before, now = products(here), products(new)
    for name in sorted(now):
        if name not in before:
            print('new     ', name, '(' + now[name].get('firmware', '?') + ')')
        elif now[name] != before[name]:
            print('changed ', name)
    for name in sorted(set(before) - set(now)):
        print('gone    ', name)
    print(f'to take them: git -C firmware/elrs-targets checkout {new[:10]}, then the scripts of tools/README.md')


if __name__ == '__main__':
    subprocess.run(('git', '-C', FIRMWARE, 'fetch', '--quiet', '--no-tags', MLRS_URL, '+main:' + REF), check=True)
    if len(sys.argv) > 1:
        print(git('show', '--stat', '--patch', sys.argv[1], '--', ':/', ':!*.lua'))
        sys.exit()
    notes = read('UPSTREAM.md')
    print('== mLRS, commits to read')
    mlrs_commits(notes)
    print('== mLRS, boards without a build here')
    mlrs_boards(notes)
    print('== ExpressLRS, boards')
    elrs_boards()
