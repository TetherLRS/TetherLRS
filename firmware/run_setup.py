#!/usr/bin/env python3
#*******************************************************
# Copyright (c) TetherLRS project
# GPL3
# https://www.gnu.org/licenses/gpl-3.0.html
#*******************************************************
# Gets what a build needs and the repository does not have:
#   python run_setup.py [-g] [-m] [-d]
# -g the submodules, -m the MAVLink library, -d the DroneCAN library (needs empy 3.3.4, pexpect, dronecan); all without any.
#*******************************************************
import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
COMMON = os.path.join(HERE, 'src', 'common')

parser = argparse.ArgumentParser()
parser.add_argument('-g', '--submodules', action='store_true')
parser.add_argument('-m', '--mavlink', action='store_true')
parser.add_argument('-d', '--dronecan', action='store_true')
args = parser.parse_args()
everything = not (args.submodules or args.mavlink or args.dronecan)

if args.submodules or everything:
    subprocess.check_call(['git', 'submodule', 'update', '--init', '--recursive'], cwd=HERE)
if args.mavlink or everything:
    subprocess.check_call([sys.executable, 'fmav_generate_c_library.py'], cwd=os.path.join(COMMON, 'mavlink'))
if args.dronecan or everything:
    subprocess.check_call([sys.executable, 'dronecan_generate_c_library.py', '-np'], cwd=os.path.join(COMMON, 'dronecan'))
