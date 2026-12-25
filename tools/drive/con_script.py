"""Prints a level's story script (compiled Small/Pawn, AMX) from a RAM snapshot: con_script.py RAM.bin [FUNCTION...].

What a route's author needs: which trigger, dialog reply or death sets which flag, and what each checks first."""
import struct
import sys

LABELS, OPCODES = 0x333710, 131  # amx_Exec's jump table: the loader replaces opcodes with these addresses
NAMES = ('NONE LOAD.pri LOAD.alt LOAD.S.pri LOAD.S.alt LREF.pri LREF.alt LREF.S.pri LREF.S.alt LOAD.I LODB.I CONST.pri '
         'CONST.alt ADDR.pri ADDR.alt STOR.pri STOR.alt STOR.S.pri STOR.S.alt SREF.pri SREF.alt SREF.S.pri SREF.S.alt STOR.I '
         'STRB.I LIDX LIDX.B IDXADDR IDXADDR.B ALIGN.pri ALIGN.alt LCTRL SCTRL MOVE.pri MOVE.alt XCHG PUSH.pri PUSH.alt PUSH.R '
         'PUSH.C PUSH PUSH.S POP.pri POP.alt STACK HEAP PROC RET RETN CALL CALL.pri JUMP JREL JZER JNZ JEQ JNEQ JLESS JLEQ '
         'JGRTR JGEQ JSLESS JSLEQ JSGRTR JSGEQ SHL SHR SSHR SHL.C.pri SHL.C.alt SHR.C.pri SHR.C.alt SMUL SDIV SDIV.alt UMUL '
         'UDIV UDIV.alt ADD SUB SUB.alt AND OR XOR NOT NEG INVERT ADD.C SMUL.C ZERO.pri ZERO.alt ZERO ZERO.S SIGN.pri SIGN.alt '
         'EQ NEQ LESS LEQ GRTR GEQ SLESS SLEQ SGRTR SGEQ EQ.C.pri EQ.C.alt INC.pri INC.alt INC INC.S INC.I DEC.pri DEC.alt DEC '
         'DEC.S DEC.I MOVS CMPS FILL HALT BOUNDS SYSREQ.pri SYSREQ.C FILE LINE SYMBOL SRANGE JUMP.pri SWITCH CASETBL').split()
ONE = set('LOAD.pri LOAD.alt LOAD.S.pri LOAD.S.alt LREF.pri LREF.alt LREF.S.pri LREF.S.alt LODB.I CONST.pri CONST.alt ADDR.pri '
          'ADDR.alt STOR.pri STOR.alt STOR.S.pri STOR.S.alt SREF.pri SREF.alt SREF.S.pri SREF.S.alt STRB.I LIDX.B IDXADDR.B '
          'ALIGN.pri ALIGN.alt LCTRL SCTRL PUSH.R PUSH.C PUSH PUSH.S STACK HEAP CALL JUMP JREL JZER JNZ JEQ JNEQ JLESS JLEQ '
          'JGRTR JGEQ JSLESS JSLEQ JSGRTR JSGEQ SHL.C.pri SHL.C.alt SHR.C.pri SHR.C.alt ADD.C SMUL.C ZERO ZERO.S EQ.C.pri '
          'EQ.C.alt INC INC.S DEC DEC.S MOVS CMPS FILL HALT BOUNDS SYSREQ.C SWITCH'.split())
JUMPS = {'JUMP', 'JZER', 'JNZ', 'JEQ', 'JNEQ', 'JLESS', 'JLEQ', 'JGRTR', 'JGEQ', 'JSLESS', 'JSLEQ', 'JSGRTR', 'JSGEQ'}
OPERATORS = {'EQ': '==', 'NEQ': '!=', 'SLESS': '<', 'SLEQ': '<=', 'SGRTR': '>', 'SGEQ': '>=', 'LESS': '<', 'LEQ': '<=',
             'GRTR': '>', 'GEQ': '>=', 'ADD': '+', 'SUB': '-', 'AND': '&', 'OR': '|', 'SMUL': '*', 'XOR': '^'}
COMPARED = {'EQ': '==', 'NEQ': '!=', 'LESS': '<', 'LEQ': '<=', 'GRTR': '>', 'GEQ': '>='}


class Script:
    def __init__(self, data):
        self.data = data
        labels = struct.unpack_from(f'<{OPCODES}I', data, LABELS)
        self.opcodes = {address: NAMES[i] for i, address in enumerate(labels)}
        at = -1
        while True:
            at = data.find(b'\xe0\xf1', at + 1)
            if at < 0:
                raise ValueError('no script in this snapshot')
            self.base = at - 4
            if self.base < 0 or self.base % 4:
                continue
            size, _, _, _, _, entry, cod, dat, hea, _, _, count, publics, imports, natives = struct.unpack_from('<iHbbhh9i', data, self.base)
            if entry == 24 and 0 < publics < natives <= cod < dat <= hea < 0x100000 and 0 < count < 2000 and 0 < imports < 200:
                break
        self.code, self.end, self.top = self.base + cod, self.base + dat, hea - dat
        self.functions = {address: name for address, name in self.table(publics, count)}
        self.natives = [name for _, name in self.table(natives, imports)]

    def table(self, start, count):
        for at in range(self.base + start, self.base + start + 24 * count, 24):
            yield self.word(at), self.data[at + 4:at + 24].split(b'\0')[0].decode('latin-1')

    def word(self, at):
        return struct.unpack_from('<i', self.data, at)[0]

    def constant(self, value):
        """A data address that starts a readable string shows as the string."""
        if 0 <= value < self.top and value % 4 == 0:
            packed = b''
            for at in range(self.end + value, self.end + min(self.top, value + 100), 4):
                packed += self.data[at:at + 4][::-1]
                if b'\0' in packed:
                    break
            text = packed.split(b'\0')[0]
            if len(text) > 1 and all(32 <= c < 127 for c in text):
                return repr(text.decode('ascii'))
        return str(value)

    def label(self, target):
        """Jump targets are absolute addresses once the script is loaded."""
        return target - self.code if target >= self.code else target

    def lines(self):
        """(function, code offset, text) for each call, assignment and branch, with its arguments worked out."""
        at, pri, alt, stack, name = self.code, '?', '?', [], '?'
        while at < self.end:
            here = at - self.code
            name = self.functions.get(here, name)
            op = self.opcodes.get(self.word(at), '?')
            at += 4
            count = 1 if op in ONE else 2 if op == 'LINE' else 0
            if op == 'CASETBL':
                count = 2 * self.word(at) + 2
            args = [self.word(at + 4 * i) for i in range(count)]
            at += 4 * count
            value = args[0] if args else 0
            if op == 'PROC':
                stack = []
            elif op in ('CONST.pri', 'CONST.alt', 'ZERO.pri', 'ZERO.alt'):
                text = str(value) if op[0] == 'C' else '0'
                pri, alt = (text, alt) if op.endswith('pri') else (pri, text)
            elif op in ('LOAD.pri', 'LOAD.S.pri', 'ADDR.pri', 'LREF.S.pri'):
                pri = f'{"g" if op == "LOAD.pri" else "v"}{value}'
            elif op in ('LOAD.alt', 'LOAD.S.alt', 'ADDR.alt'):
                alt = f'{"g" if op == "LOAD.alt" else "v"}{value}'
            elif op == 'LOAD.I':
                pri = f'[{pri}]'
            elif op in ('STOR.pri', 'STOR.S.pri'):
                yield name, here, f'{"g" if op == "STOR.pri" else "v"}{value} = {pri}'
            elif op in ('PUSH.C', 'PUSH.pri', 'PUSH.alt', 'PUSH', 'PUSH.S'):
                stack.append({'PUSH.C': value, 'PUSH.pri': pri, 'PUSH.alt': alt}.get(
                    op, f'{"g" if op == "PUSH" else "v"}{value}'))
            elif op == 'POP.pri':
                pri = stack.pop() if stack else '?'
            elif op == 'POP.alt':
                alt = stack.pop() if stack else '?'
            elif op == 'MOVE.pri':
                pri = alt
            elif op == 'MOVE.alt':
                alt = pri
            elif op == 'XCHG':
                pri, alt = alt, pri
            elif op in OPERATORS:
                pri = f'({alt} {OPERATORS[op]} {pri})' if op in ('ADD', 'AND', 'OR', 'SMUL', 'XOR') else f'({pri} {OPERATORS[op]} {alt})'
            elif op == 'SUB.alt':
                pri = f'({alt} - {pri})'
            elif op == 'EQ.C.pri':
                pri = f'({pri} == {value})'
            elif op == 'ADD.C':
                pri = f'({pri} + {value})'
            elif op == 'NOT':
                pri = f'!{pri}'
            elif op in ('INC', 'DEC', 'INC.S', 'DEC.S', 'ZERO', 'ZERO.S'):
                yield name, here, f'{op} {"v" if op.endswith(".S") else "g"}{value}'
            elif op == 'SYSREQ.C' or op == 'CALL':
                size = int(stack.pop()) // 4 if stack and str(stack[-1]).isdigit() else 0
                given = [self.constant(a) if isinstance(a, int) else a for a in (stack.pop() for _ in range(min(size, len(stack))))]
                called = self.natives[value] if op == 'SYSREQ.C' else self.functions.get(self.label(value), f'sub_{self.label(value)}')
                pri = f'{called}({", ".join(given)})'
                yield name, here, pri
            elif op in JUMPS:
                tests = {'JUMP': '', 'JZER': f'if not {pri}: ', 'JNZ': f'if {pri}: '}
                test = tests[op] if op in tests else f'if {pri} {COMPARED[op.lstrip("JS")]} {alt}: '
                yield name, here, f'{test}goto {self.label(value)}'
            elif op == 'SWITCH':
                yield name, here, f'switch {pri}: table at {self.label(value)}'
            elif op == 'CASETBL':
                yield name, here, f'cases {[(args[i], self.label(args[i + 1])) for i in range(2, count, 2)]} else {self.label(args[1])}'
            elif op == 'RETN':
                yield name, here, f'return {pri}'


def main():
    with open(sys.argv[1], 'rb') as file:
        script = Script(file.read())
    last = None
    for name, offset, text in script.lines():
        if sys.argv[2:] and name not in sys.argv[2:]:
            continue
        if name != last:
            print(f'{name}:')
            last = name
        print(f'  {offset:5} {text}')


if __name__ == '__main__':
    main()
