#!/usr/bin/env python
'''
*******************************************************
 Copyright (c) MLRS project
 GPL3
 https://www.gnu.org/licenses/gpl-3.0.de.html
 OlliW @ www.olliw.eu
*******************************************************
 python script to generate esp-uartX.h librarires
********************************************************
'''
templatefname = "esp-uart-template.h"
    
with open(templatefname, "r") as F:
    templatecode = F.read()

def generate(code, periphname):
    outfname = "esp-"+periphname+".h"
    print('generate', outfname)
    code1 = code.replace('UART$',periphname.upper())
    code2 = code1.replace('uart$',periphname)
    code3 = code2.replace('CONV$','0')
    with open(outfname, "w") as F:
        F.write(code3)

generate(templatecode, 'uart')
generate(templatecode, 'uartb')
generate(templatecode, 'uartc')
generate(templatecode, 'uartd')
generate(templatecode, 'uarte')
generate(templatecode, 'uartf')
