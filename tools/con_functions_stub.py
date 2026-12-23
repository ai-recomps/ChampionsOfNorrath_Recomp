"""A stand-in for bozo-recomp's con_functions.h, for compiling CoN's runtime and runners without the disc
(cmake/bozo.cmake, con_compile_check): the declarations of the recompiled functions the sources call by name
(<symbol>_0x<address>) and of bozo-recomp's tables. Nothing here comes from the game: every name is one the sources
already spell.

    python tools/con_functions_stub.py <out.h> <source>...
"""
import re
import sys
from pathlib import Path

NAME = re.compile(r'\b([A-Za-z_]\w*_0x[0-9a-f]{6,8})\b')

HEADER = '''// Written by tools/con_functions_stub.py: a stand-in for bozo-recomp's con_functions.h. Do not edit.
#pragma once

#include "bozo/recomp.h"

#include <cstddef>

'''

TABLES = '''
extern const BozoFunctionEntry con_function_table[];
extern const size_t con_function_count;
extern const BozoResumeEntry con_resume_table[];
extern const size_t con_resume_count;
extern const BozoExternalEntry con_external_table[];
extern const size_t con_external_count;
'''


def main():
    out = Path(sys.argv[1])
    names = set()
    for source in sys.argv[2:]:
        names.update(NAME.findall(Path(source).read_text(encoding='utf-8')))
    text = HEADER + ''.join('void %s(uint8_t *rdram, R5900Context *ctx, Runtime *rt);\n' % n for n in sorted(names)) + TABLES
    if not out.is_file() or out.read_text(encoding='utf-8') != text:
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(text, encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
