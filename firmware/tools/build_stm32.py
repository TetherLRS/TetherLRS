#!/usr/bin/env python3
#*******************************************************
# Copyright (c) TetherLRS project
# GPL3
# https://www.gnu.org/licenses/gpl-3.0.html
#*******************************************************
# Builds the STM32 firmware, with the arm-none-eabi-gcc on the PATH:
#   python build_stm32.py [NAME ...] [--define X] [--version v2.0] [--gcc DIR]
# NAME: only the builds with it in their name, !NAME: only those without it. What comes out is in build/firmware: a .hex,
# or an .elrs for a board with the ExpressLRS bootloader.
# A board is its pins in src/common/hal/stm32, and a line of BOARDS here. ST's drivers and startup code are used from
# st-drivers as ST made them; the clocks are in src/common/hal/stm32-start.h, the memory in stm32-conf/flash.ld.
#*******************************************************
import argparse
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
SRC = os.path.join(ROOT, 'src')
ST = os.path.join(ROOT, 'tools', 'st-drivers')
OUT = os.path.join(ROOT, 'tools', 'build')


#-------------------------------------------------------
# Chips
#-------------------------------------------------------

CORTEX_M3 = '-mcpu=cortex-m3 -mfloat-abi=soft'
CORTEX_M4 = '-mcpu=cortex-m4 -mfloat-abi=soft'
CORTEX_M4F = '-mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard'

# family, ST's name for it, core, kB of flash and of RAM, crystal in MHz (0: none)
CHIPS = {
    'f103c8': ('f1', 'STM32F103xB', CORTEX_M3, 128, 20, 12), # sold as 64 kB, they all have 128
    'f103cb': ('f1', 'STM32F103xB', CORTEX_M3, 128, 20, 8),
    'f103rb': ('f1', 'STM32F103xB', CORTEX_M3, 128, 20, 24),
    'f303cc': ('f3', 'STM32F303xC', CORTEX_M4F, 256, 40, 12),
    'g431kb': ('g4', 'STM32G431xx', CORTEX_M4F, 128, 32, 8),
    'g441kb': ('g4', 'STM32G441xx', CORTEX_M4F, 128, 32, 8),
    'g473ce': ('g4', 'STM32G473xx', CORTEX_M4F, 512, 128, 8),
    'g491re': ('g4', 'STM32G491xx', CORTEX_M4F, 512, 112, 8),
    'l433cb': ('l4', 'STM32L433xx', CORTEX_M4F, 128, 48, 0),
    'wle5cc': ('wl', 'STM32WLE5xx', CORTEX_M4, 256, 64, 32),
    'wle5jc': ('wl', 'STM32WLE5xx', CORTEX_M4, 256, 64, 32),
}

# what the firmware calls of ST's HAL and what these need; not called, not linked
HAL = '''hal hal_cortex hal_dma hal_exti hal_flash hal_flash_ex hal_gpio hal_i2c hal_pwr hal_rcc hal_rcc_ex
    ll_adc ll_dma ll_exti ll_gpio ll_pwr ll_rcc ll_spi ll_tim ll_usart ll_utils'''.split()
HAL_OF = {
    'f1': 'll_dac',
    'f3': 'hal_i2c_ex hal_pwr_ex ll_dac',
    'g4': 'hal_dma_ex hal_fdcan hal_i2c_ex hal_pcd hal_pcd_ex hal_pwr_ex ll_dac ll_lpuart ll_rng ll_usb',
    'l4': 'hal_i2c_ex hal_pwr_ex ll_dac ll_lpuart ll_rng',
    'wl': 'hal_dma_ex hal_i2c_ex hal_pwr_ex ll_dac ll_lpuart ll_rng',
}


#-------------------------------------------------------
# Boards
#-------------------------------------------------------

E77 = 'TLRS_FEATURE_E77_XTAL' # the module's version with a crystal, the others have an oscillator
E77_900 = 'TLRS_FEATURE_868_MHZ TLRS_FEATURE_915_MHZ_FCC'
E77_400 = 'TLRS_FEATURE_433_MHZ'
ONE = 'TLRS_FEATURE_NO_DIVERSITY'
TWO = 'TLRS_FEATURE_DIVERSITY'
ELRS = 'TLRS_FEATURE_ELRS_BOOTLOADER'
USB = 'STDSTM32_USE_USB'

# the build's name, with the chip in it; the board in src/common/hal/device_conf.h; more defines
BOARDS = [
    # Matek
    ('rx-matek-mr24-30-g431kb', 'RX_MATEK_MR24_30_G431KB', ''),
    ('rx-matek-mr24-30c-g431kb', 'RX_MATEK_MR24_30C_G431KB', ''),
    ('rx-matek-mr900-22-wle5cc', 'RX_MATEK_MR900_22_WLE5CC', ''),
    ('rx-matek-mr900-30-g431kb', 'RX_MATEK_MR900_30_G431KB', ''),
    ('rx-matek-mr900-30c-g431kb', 'RX_MATEK_MR900_30C_G431KB', ''),
    ('tx-matek-mr24-30-g431kb', 'TX_MATEK_MR24_30_G431KB', USB),
    ('tx-matek-mr900-30-g431kb', 'TX_MATEK_MR900_30_G431KB', USB),
    # XRC
    ('rx-xrc-novalink433-g473ce', 'RX_XRC_NOVALINK433_G473CE', ''),
    ('rx-xrc-novalink924-g473ce', 'RX_XRC_NOVALINK924_G473CE', ''),
    ('tx-xrc-novalink433-g473ce', 'TX_XRC_NOVALINK433_G473CE', USB),
    ('tx-xrc-novalink924-g473ce', 'TX_XRC_NOVALINK924_G473CE', USB),
    # FrSky R9
    ('rx-R9M-f103c8', 'RX_R9M_868_F103C8', ''),
    ('rx-R9M-f103c8-elrs-bl', 'RX_R9M_868_F103C8', ELRS),
    ('rx-R9MM-f103rb', 'RX_R9MM_868_F103RB', ''),
    ('rx-R9MM-f103rb-elrs-bl', 'RX_R9MM_868_F103RB', ELRS),
    ('rx-R9MX-l433cb', 'RX_R9MX_868_L433CB', ''),
    ('rx-R9MX-l433cb-elrs-bl', 'RX_R9MX_868_L433CB', ELRS),
    ('rx-R9MLitePro-v15-f303cc', 'RX_R9MLITEPRO_F303CC', ''),
    ('tx-R9M-f103c8', 'TX_R9M_868_F103C8', ''),
    ('tx-R9M-f103c8-elrs-bl', 'TX_R9M_868_F103C8', ELRS),
    # Wio-E5
    ('rx-Wio-E5-Mini-wle5jc', 'RX_WIO_E5_MINI_WLE5JC', ''),
    ('tx-Wio-E5-Mini-wle5jc', 'TX_WIO_E5_MINI_WLE5JC', ''),
    # E77 MBL kit
    ('rx-E77-MBLKit-wle5cc-900-tcxo', 'RX_E77_MBLKIT_WLE5CC', E77_900),
    ('rx-E77-MBLKit-wle5cc-900-xtal', 'RX_E77_MBLKIT_WLE5CC', E77_900 + ' ' + E77),
    ('rx-E77-MBLKit-wle5cc-400-tcxo', 'RX_E77_MBLKIT_WLE5CC', E77_400),
    ('rx-E77-MBLKit-wle5cc-400-xtal', 'RX_E77_MBLKIT_WLE5CC', E77_400 + ' ' + E77),
    ('tx-E77-MBLKit-wle5cc-900-tcxo', 'TX_E77_MBLKIT_WLE5CC', E77_900),
    ('tx-E77-MBLKit-wle5cc-900-xtal', 'TX_E77_MBLKIT_WLE5CC', E77_900 + ' ' + E77),
    ('tx-E77-MBLKit-wle5cc-400-tcxo', 'TX_E77_MBLKIT_WLE5CC', E77_400),
    ('tx-E77-MBLKit-wle5cc-400-xtal', 'TX_E77_MBLKIT_WLE5CC', E77_400 + ' ' + E77),
    # easy to solder: E77 with an E22, or with an E28 for two bands
    ('rx-easysolder-E77-E22-dual-wle5cc-tcxo', 'RX_DIY_E77_E22_WLE5CC', ONE),
    ('rx-easysolder-E77-E22-dual-wle5cc-xtal', 'RX_DIY_E77_E22_WLE5CC', ONE + ' ' + E77),
    ('rx-easysolder-E77-E22-dual-wle5cc-diversity-tcxo', 'RX_DIY_E77_E22_WLE5CC', TWO),
    ('rx-easysolder-E77-E22-dual-wle5cc-diversity-xtal', 'RX_DIY_E77_E22_WLE5CC', TWO + ' ' + E77),
    ('rx-easysolder-E77-E22-dual-wle5cc-dualband-tcxo', 'RX_DIY_E77_E22_DUALBAND_WLE5CC', ''),
    ('rx-easysolder-E77-E22-dual-wle5cc-dualband-xtal', 'RX_DIY_E77_E22_DUALBAND_WLE5CC', E77),
    ('rx-easysolder-E77-E28-dualband-wle5cc-tcxo', 'RX_DIY_E77_E28_DUALBAND_WLE5CC', ''),
    ('rx-easysolder-E77-E28-dualband-wle5cc-xtal', 'RX_DIY_E77_E28_DUALBAND_WLE5CC', E77),
    ('tx-easysolder-E77-E22-dual-wle5cc-tcxo', 'TX_DIY_E77_E22_WLE5CC', ONE),
    ('tx-easysolder-E77-E22-dual-wle5cc-xtal', 'TX_DIY_E77_E22_WLE5CC', ONE + ' ' + E77),
    ('tx-easysolder-E77-E22-dual-wle5cc-diversity-tcxo', 'TX_DIY_E77_E22_WLE5CC', TWO),
    ('tx-easysolder-E77-E22-dual-wle5cc-diversity-xtal', 'TX_DIY_E77_E22_WLE5CC', TWO + ' ' + E77),
    ('tx-easysolder-E77-E22-dual-wle5cc-dualband-tcxo', 'TX_DIY_E77_E22_DUALBAND_WLE5CC', ''),
    ('tx-easysolder-E77-E22-dual-wle5cc-dualband-xtal', 'TX_DIY_E77_E22_DUALBAND_WLE5CC', E77),
    ('tx-easysolder-E77-E28-dualband-wle5cc-tcxo', 'TX_DIY_E77_E28_DUALBAND_WLE5CC', ''),
    ('tx-easysolder-E77-E28-dualband-wle5cc-xtal', 'TX_DIY_E77_E28_DUALBAND_WLE5CC', E77),
    # to make oneself
    ('rx-diy-e22-g441kb', 'RX_DIY_E22_G441KB', ''),
    ('rx-diy-e28-g441kb', 'RX_DIY_E28_G441KB', ''),
    ('rx-diy-e28dual-board02-f103cb', 'RX_DIY_E28DUAL_BOARD02_F103CB', ''),
    ('rx-diy-NiceRF-LR2021-g431kb', 'RX_DIY_NICERF_LR2021_G431KB', ''),
    ('rx-diy-WioE5-E22-dual-wle5jc', 'RX_DIY_WIOE5_E22_WLE5JC', ''),
    ('tx-diy-e22-g431kb', 'TX_DIY_E22_G431KB', ''),
    ('tx-diy-e22dual-module02-g491re', 'TX_DIY_E22DUAL_MODULE02_G491RE', ''),
    ('tx-diy-e28dual-board02-f103cb', 'TX_DIY_E28DUAL_BOARD02_F103CB', ''),
    ('tx-diy-e28dual-module02-g491re', 'TX_DIY_E28DUAL_MODULE02_G491RE', ''),
    ('tx-diy-NiceRF-LR2021-g431kb', 'TX_DIY_NICERF_LR2021_G431KB', ''),
    ('tx-diy-WioE5-E22-dual-wle5jc', 'TX_DIY_WIOE5_E22_WLE5JC', ''),
]

ELRS_KB = {'f103c8': 16, 'f103rb': 32, 'l433cb': 32} # of flash, the ExpressLRS bootloader's


#-------------------------------------------------------
# Sources
#-------------------------------------------------------

LIBS = '''
    common/libs/utils.cpp
    common/common_types.cpp
    common/crypto.cpp
    common/thirdparty/monocypher/src/monocypher.c
    common/thirdparty/monocypher/src/optional/monocypher-ed25519.c
    modules/sx12xx-lib/src/sx126x.cpp
    modules/sx12xx-lib/src/sx127x.cpp
    modules/sx12xx-lib/src/sx128x.cpp
    modules/sx12xx-lib/src/lr11xx.cpp
    modules/sx12xx-lib/src/lr20xx.cpp
    modules/stm32ll-lib/src/stdstm32.c'''.split()
CAN_LIBS = '''
    modules/stm32-dronecan-lib/libcanard/canard.c
    modules/stm32-dronecan-lib/stm32-dronecan-driver-g4.c'''.split()
CAN_MESSAGES = 'common/dronecan/out/src' # made by dronecan_generate_c_library.py
USB_LIBS = ['modules/stm32-usb-device/' + f for f in ('usbd_cdc_if.c', 'usbd_conf.c', 'usbd_desc.c')]
USB_ST = ['Class/CDC/Src/usbd_cdc.c'] + ['Core/Src/' + f for f in ('usbd_core.c', 'usbd_ctlreq.c', 'usbd_ioreq.c')]
USB_INCLUDES = [os.path.join(ST, 'STM32_USB_Device_Library', d, 'Inc') for d in ('Class/CDC', 'Core')] + [os.path.join(SRC, 'modules/stm32-usb-device')]


class Board:
    def __init__(self, name, define, more, version, defines):
        self.name = name
        self.file = name + '-' + version
        self.chip = next(c for c in CHIPS if '-' + c in name)
        self.family, self.st, self.core, self.flash_kb, self.ram_kb, self.mhz = CHIPS[self.chip]
        self.more = more.split() + defines
        self.define = define
        self.elrs = ELRS in self.more

    def flags(self):
        f, driver = self.family, f'stm32{self.family}xx_hal_driver'
        includes = [
            os.path.join(SRC, 'common/hal/stm32-conf'), os.path.join(ST, driver, 'Inc'), os.path.join(ST, driver, 'Inc/Legacy'),
            os.path.join(ST, 'cmsis_device_' + f, 'Include'), os.path.join(ST, 'cmsis_core/Include')]
        defines = ['USE_HAL_DRIVER', 'USE_FULL_LL_DRIVER', self.st]
        if self.mhz: defines.append(f'HSE_VALUE={self.mhz}000000U')
        if f == 'wl': defines.append('CORE_CM4')
        if f == 'g4': includes += USB_INCLUDES
        return (self.core.split() + ['-mthumb', '--specs=nano.specs', '-Os', '-ffunction-sections', '-fdata-sections', '-Wall', '-MMD', '-MP']
            + ['-D' + d for d in defines] + ['-I' + i for i in includes])

    # what does not know the board is made once for all that have the chip, and goes into a library: the linker takes
    # from it only what a board uses
    def library(self): return os.path.join(OUT, 'obj', f'{self.st}-{self.mhz}')

    def startup(self): return os.path.join(ST, 'cmsis_device_' + self.family, 'Source/Templates/gcc', f'startup_{self.st.lower()}.s')

    def library_jobs(self): # (source, object, flags)
        files = [os.path.join(ST, 'cmsis_device_' + self.family, f'Source/Templates/system_stm32{self.family}xx.c')]
        files += [os.path.join(ST, f'stm32{self.family}xx_hal_driver/Src/stm32{self.family}xx_{h}.c') for h in HAL + HAL_OF[self.family].split()]
        libs = list(LIBS)
        if self.family == 'g4':
            messages = os.path.join(SRC, CAN_MESSAGES)
            if not os.path.isdir(messages): sys.exit('run dronecan_generate_c_library.py in src/common/dronecan first')
            libs += CAN_LIBS + [CAN_MESSAGES + '/' + f for f in sorted(os.listdir(messages)) if f.endswith('.c')] + USB_LIBS
            files += [os.path.join(ST, 'STM32_USB_Device_Library', f) for f in USB_ST]
        files += [os.path.join(SRC, f) for f in libs]
        return [(f, os.path.join(self.library(), os.path.relpath(f, ROOT) + '.o'), self.flags() + ['-D' + USB]) for f in files]

    def jobs(self):
        own, end = os.path.join(OUT, 'obj', self.name), self.name[:2]
        return [(self.startup(), os.path.join(own, 'startup.o'), self.flags()),
            (os.path.join(SRC, end, end + '_main.cpp'), os.path.join(own, 'main.o'), self.flags() + ['-D' + d for d in [self.define] + self.more])]


#-------------------------------------------------------
# Compile and link
#-------------------------------------------------------

def gcc(tool): return os.path.join(args.gcc, 'arm-none-eabi-' + tool)


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def compile_one(job):
    source, obj, flags = job
    kind = os.path.splitext(source)[1]
    if kind == '.s': flags = ['-x', 'assembler-with-cpp'] + [f for f in flags if not f.startswith(('-W', '-O'))]
    if kind == '.c': flags = ['-std=gnu11'] + flags
    if kind == '.cpp': flags = ['-std=gnu++14', '-fno-exceptions', '-fno-rtti', '-fno-use-cxa-atexit'] + flags
    return run([gcc('g++' if kind == '.cpp' else 'gcc'), '-c'] + flags + [source, '-o', obj])


def archive(folder, objects): return run([gcc('ar'), 'rcs', folder + '.a'] + sorted(objects))


def link(board):
    out = os.path.join(OUT, 'obj', board.name, board.file)
    start_kb = ELRS_KB[board.chip] if board.elrs else 0
    flags = board.core.split() + ['-mthumb', '--specs=nano.specs', '--specs=nosys.specs', '-nostartfiles', '-Wl,--gc-sections', '-Wl,-Map=' + out + '.map',
        '-Wl,--defsym=FLASH_START=0x%08X' % (0x08000000 + 1024 * start_kb), f'-Wl,--defsym=FLASH_SIZE={1024 * (board.flash_kb - start_kb)}',
        f'-Wl,--defsym=RAM_SIZE={1024 * board.ram_kb}', '-T' + os.path.join(SRC, 'common/hal/stm32-conf/flash.ld')]
    code, text = run([gcc('g++')] + flags + [obj for _, obj, _ in board.jobs()] + [board.library() + '.a', '-o', out + '.elf'])
    if code: return code, text
    form, ending = ('binary', '.elrs') if board.elrs else ('ihex', '.hex')
    code, more = run([gcc('objcopy'), '-O', form, out + '.elf', os.path.join(OUT, 'firmware', board.file + ending)])
    return code, text + more


def sizes(board): # of the flash, what is left before the settings, and of the RAM
    elf = os.path.join(OUT, 'obj', board.name, board.file + '.elf')
    text, data, bss = [int(n) for n in run([gcc('size'), elf])[1].splitlines()[1].split()[:3]]
    at = {l.split()[2]: int(l.split()[0], 16) for l in run([gcc('nm'), elf])[1].splitlines() if len(l.split()) == 3}
    return text + data, at['SETTINGS_START'] - at['_sidata'] - (at['_edata'] - at['_sdata']), data + at['_end'] - at['_sbss']


def version(): # of a build that is not a release
    with open(os.path.join(SRC, 'common/common_conf.h'), encoding='utf-8') as f: v = re.search(r'VERSIONONLYSTR\s+"(\S+)"', f.read())[1]
    code, commit = run(['git', '-C', ROOT, 'rev-parse', '--short', 'HEAD'])
    return v if code else v + '-@' + commit.strip()


def wanted(name):
    return all((n[1:].lower() not in name.lower()) if n[0] == '!' else (n.lower() in name.lower()) for n in args.name if n)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description='Builds the STM32 firmware')
    p.add_argument('name', nargs='*', help='only the builds with it in their name; !NAME: only those without it')
    p.add_argument('--define', '-D', action='append', default=[], help='one more, for all of them')
    p.add_argument('--version', '-v', default='', help='for the names of the files')
    p.add_argument('--gcc', default='', help="the folder with arm-none-eabi-gcc, else it is the PATH's")
    args = p.parse_args()
    if not shutil.which(gcc('gcc')): sys.exit('no arm-none-eabi-gcc on the PATH')

    boards = [Board(*b, args.version or version(), args.define) for b in BOARDS if wanted(b[0])]
    if not boards: sys.exit('no build has such a name')
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(os.path.join(OUT, 'firmware'))

    failed = 0
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        libraries = {b.library(): b.library_jobs() for b in boards}
        jobs = [j for b in boards for j in b.jobs()] + [j for l in libraries.values() for j in l]
        for folder in {os.path.dirname(obj) for _, obj, _ in jobs}: os.makedirs(folder, exist_ok=True)
        for code, text in pool.map(compile_one, jobs):
            if text: print(text)
            failed += (code != 0)
        if failed: sys.exit(f'error: {failed} files do not compile')

        list(pool.map(lambda l: archive(l, [obj for _, obj, _ in libraries[l]]), libraries))
        for b, (code, text) in zip(boards, pool.map(link, boards)):
            if text: print(text)
            failed += (code != 0)
            if not code: print('%-56s flash %7d, %6d left  ram %6d of %d' % ((b.file,) + sizes(b) + (1024 * b.ram_kb,)))
    if failed: sys.exit(f'error: {failed} builds do not link')
    print(len(boards), 'builds in', os.path.join(OUT, 'firmware'))
