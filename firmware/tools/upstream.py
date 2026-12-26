#!/usr/bin/env python
#*******************************************************
# Copyright (c) TetherLRS project
# GPL3
# https://www.gnu.org/licenses/gpl-3.0.html
#*******************************************************
'''
What is new at mLRS and ExpressLRS since they were last looked at: their commits and their boards.
  python firmware/tools/upstream.py              all of it
  python firmware/tools/upstream.py <commit>     that commit of mLRS
Our tree is no longer laid out as mLRS's, so their patches do not apply: each commit is read, and what it repairs is
looked for in our code. firmware/UPSTREAM.md holds the last commits looked at, what came of the ones before and the
boards left out; it is updated by hand. ExpressLRS's boards come from its targets repo, our submodule elrs-targets.
'''
import json
import os
import re
import subprocess
import sys
import tempfile

FIRMWARE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
NOTES = os.path.join(FIRMWARE, 'UPSTREAM.md')
ELRS = os.path.join(FIRMWARE, 'elrs-targets')
MLRS_URL = 'https://github.com/olliw42/mLRS'
ELRS_URL = 'https://github.com/ExpressLRS/'
REF = 'refs/mlrs/main' # not a branch: it is never pushed
# where ExpressLRS keeps what is ours too: the radios, the power, the channels, what a layout may say
ELRS_PATHS = ('src/lib/SX1280Driver', 'src/lib/SX127xDriver', 'src/lib/LR1121Driver', 'src/lib/LR2021Driver',
              'src/lib/SX12xxDriverCommon', 'src/lib/POWERMGNT', 'src/lib/FHSS', 'src/lib/LBT', 'src/include/hardware.h')
NOT_OURS = re.compile(r'^(lua|firmware|docs|esp|tools)/|/tools/|\.(lua|md|png|ioc|cproject|project|hex|bin)$|/Drivers/')
BOARD = re.compile(r'^\s*#if(?:def| defined)\s+((?:RX|TX)_\w+)', re.M)


def git(*args, repo=FIRMWARE):
    return subprocess.run(('git', '-C', repo) + args, check=True, capture_output=True, encoding='utf-8', errors='replace').stdout


def read(*path):
    with open(os.path.join(FIRMWARE, *path), encoding='utf-8') as f:
        return f.read()


def commits(notes, whose, to, wanted, *options, repo=FIRMWARE):
    last = re.search('Last commit looked at, ' + whose + r': `([0-9a-f]+)`', notes).group(1)
    out, others = [], 0
    for commit in git('log', '--reverse', '--no-merges', '--name-only', '--format=%x00%h %ad %s', '--date=short', *options, last + '..' + to, repo=repo).split('\0')[1:]:
        title, *files = filter(None, commit.split('\n'))
        files = [f for f in files if wanted(f)]
        if not files:
            others += 1
            continue
        out.append(title)
        out += ['    ' + f for f in files[:12]]
        if len(files) > 12:
            out.append(f'    and {len(files) - 12} more')
    return out + ([f'{others} more that touch nothing we have'] if out and others else [])


def elrs_commits(notes):
    # without the files' contents it is 4 MB; not into our repo, whose settings such a fetch would change
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as clone:
        git('clone', '--quiet', '--bare', '--single-branch', '--filter=blob:none', ELRS_URL + 'ExpressLRS', clone)
        return commits(notes, 'ExpressLRS', 'HEAD', lambda f: f.startswith(ELRS_PATHS), '--no-renames', repo=clone)


def mlrs_boards(notes):
    # a receiver's build is also a Tx here, and the ESP ones have ELRS_ in the name
    def key(name):
        return re.sub(r'^(RX|TX)_(ELRS_)?', '', name)
    ours = {key(b) for path in (('hal', 'device_conf.h'), ('hal', 'esp', 'esp-device_conf.h')) for b in re.findall(r'\b(?:RX|TX)_\w+', read('src', 'common', *path))}
    left_out = re.findall(r'`(\w+)`', notes.split('## Boards left out')[1].split('\n## ')[0])
    theirs = [b for path in ('device_conf.h', 'esp/esp-device_conf.h') for b in BOARD.findall(git('show', REF + ':mLRS/Common/hal/' + path))]
    return [b for b in theirs if key(b) not in ours and not any(word in b for word in left_out)]


def elrs_boards():
    def said_of(commit, category, board):
        # the board's own lines, its file, and what the product changes in it
        text = git('show', f'{commit}:{category}/{board["layout_file"]}', repo=ELRS) if 'layout_file' in board else '{}'
        return {**board, **json.loads(text), **board.get('overlay', {}), 'overlay': None}

    def products(commit):
        out = {}
        for vendor in json.loads(git('show', commit + ':targets.json', repo=ELRS)).values():
            for category, boards in (vendor.items() if isinstance(vendor, dict) else ()):
                for board in (boards.values() if isinstance(boards, dict) else ()):
                    if isinstance(board, dict) and 'product_name' in board:
                        out[category[:2].upper() + ' ' + board['product_name']] = board
        return out
    if not os.path.exists(os.path.join(ELRS, 'targets.json')):
        sys.exit('firmware/elrs-targets is empty: git submodule update --init firmware/elrs-targets')
    git('fetch', '--quiet', '--no-tags', ELRS_URL + 'targets', 'master', repo=ELRS)
    new = git('rev-parse', 'FETCH_HEAD', repo=ELRS).strip()
    here = git('rev-parse', 'HEAD', repo=ELRS).strip()
    out = []
    before, now = products(here), products(new)
    touched = git('diff', '--name-only', '--no-renames', here, new, repo=ELRS).splitlines()
    for name in sorted(now):
        if name not in before:
            out.append(f'new      {name} ({now[name].get("firmware", "?")})')
            continue
        if now[name] == before[name] and f'{name[:2]}/{now[name].get("layout_file")}' not in touched:
            continue
        old, board = said_of(here, name[:2], before[name]), said_of(new, name[:2], now[name])
        said = [f'    {k}: {old.get(k, "-")} -> {board.get(k, "-")}' for k in sorted({*old, *board}) if old.get(k) != board.get(k)]
        if said:
            out += ['changed  ' + name] + said
    out += ['gone     ' + name for name in sorted(set(before) - set(now))]
    if out:
        out.append(f'to take them: git -C firmware/elrs-targets checkout {new[:10]}, then the scripts of tools/README.md')
    return out


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8') # the names of people and boards, also into a file on Windows
    subprocess.run(('git', '-C', FIRMWARE, 'fetch', '--quiet', '--no-tags', MLRS_URL, '+main:' + REF), check=True)
    if len(sys.argv) > 1:
        print(git('show', '--stat', '--patch', sys.argv[1], '--', ':/', ':!*.lua'))
        sys.exit()
    notes = read('UPSTREAM.md')
    for title, lines in (('mLRS, commits to read', commits(notes, 'mLRS', REF, lambda f: not NOT_OURS.search(f))), ('mLRS, boards without a build here', mlrs_boards(notes)),
                         ('ExpressLRS, commits to read', elrs_commits(notes)), ('ExpressLRS, boards', elrs_boards())):
        print('==', title)
        print('\n'.join(lines or ['nothing new']))
