#!/usr/bin/env python
#*******************************************************
# Copyright (c) TetherLRS project
# GPL3
# https://www.gnu.org/licenses/gpl-3.0.html
#*******************************************************
'''
What mLRS changed since it was last looked at. Our tree is no longer laid out as theirs, so their patches do not apply:
each commit is read, and what it repairs is looked for in our code.
  python firmware/tools/mlrs_upstream.py              the commits to read, with their files
  python firmware/tools/mlrs_upstream.py <commit>     that commit
firmware/MLRS_UPSTREAM.md holds the last commit looked at and what came of the ones before; both are updated by hand.
'''
import os
import re
import subprocess
import sys

URL = 'https://github.com/olliw42/mLRS'
REF = 'refs/mlrs/main' # not a branch: it is never pushed
NOTES = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'MLRS_UPSTREAM.md')
NOT_OURS = re.compile(r'^(lua|firmware|docs|esp|tools)/|/tools/|\.(lua|md|png|ioc|cproject|project|hex|bin)$|/Drivers/')


def git(*args):
    return subprocess.run(('git',) + args, check=True, capture_output=True, encoding='utf-8', errors='replace').stdout


if len(sys.argv) > 1:
    print(git('show', '--stat', '--patch', sys.argv[1], '--', '.', ':!*.lua'))
    sys.exit()

last = re.search(r'Last commit looked at: `([0-9a-f]+)`', open(NOTES, encoding='utf-8').read()).group(1)
subprocess.run(('git', 'fetch', '--quiet', '--no-tags', URL, '+main:' + REF), check=True)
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
