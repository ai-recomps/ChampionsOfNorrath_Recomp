"""Client for `con-headless --drive`: steps the game frame by frame, holds pad states, reads and writes its memory."""
import os
import struct
import subprocess

BUTTONS = {
    'SELECT': 1 << 0, 'L3': 1 << 1, 'R3': 1 << 2, 'START': 1 << 3, 'UP': 1 << 4, 'RIGHT': 1 << 5, 'DOWN': 1 << 6,
    'LEFT': 1 << 7, 'L2': 1 << 8, 'R2': 1 << 9, 'L1': 1 << 10, 'R1': 1 << 11, 'TRIANGLE': 1 << 12, 'CIRCLE': 1 << 13,
    'CROSS': 1 << 14, 'SQUARE': 1 << 15,
}
RAM_SIZE = 0x2000000


class Ended(Exception):
    pass


class Game:
    def __init__(self, exe, elf, iso, run_dir, load_state=None, arguments=(), environment=None):
        os.makedirs(os.path.join(run_dir, 'user'), exist_ok=True)
        env = dict(os.environ, PS2X_USER_DIR=os.path.join(run_dir, 'user'), PS2X_NO_DIALOGS='1',
                   PS2X_WINDOW_NO_FOCUS='1')
        env.update(environment or {})
        command = [exe, '--elf', elf, '--iso', iso, '--drive', '--no-sound', '--report', '0', *arguments]
        if load_state:
            command += ['--load-state', load_state]
        self.log = open(os.path.join(run_dir, 'drive.log'), 'w')
        self.process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.log,
                                        text=True, env=env)
        self.frame = int(self._reply().split()[1])

    def _reply(self):
        for line in self.process.stdout:
            if line.startswith('@ '):
                text = line[2:].rstrip('\n')
                if text.startswith('error'):
                    raise ValueError(text)
                return text
            self.log.write(line)
        self.log.flush()
        raise Ended(f'the game ended (exit code {self.process.wait()}), see {self.log.name}')

    def command(self, text):
        self.process.stdin.write(text + '\n')
        self.process.stdin.flush()
        return self._reply()

    def run(self, frames=1):
        self.frame = int(self.command(f'run {frames}').split()[1])
        return self.frame

    def pad(self, buttons=(), lx=128, ly=128, rx=128, ry=128, player=0):
        bits = 0
        for name in ([buttons] if isinstance(buttons, str) else buttons):
            bits |= BUTTONS[name]
        clamp = lambda v: max(0, min(255, int(round(v))))
        self.command(f'pad {player} {bits:x} {clamp(lx)} {clamp(ly)} {clamp(rx)} {clamp(ry)}')

    def press(self, buttons, frames=6, after=6, player=0, **sticks):
        self.pad(buttons, player=player, **sticks)
        self.run(frames)
        self.pad(player=player)
        if after:
            self.run(after)

    def read(self, address, length):
        return bytes.fromhex(self.command(f'r {address & (RAM_SIZE - 1):x} {length:x}'))

    def write(self, address, data):
        self.command(f'w {address & (RAM_SIZE - 1):x} {bytes(data).hex()}')

    def unpack(self, layout, address):
        return struct.unpack('<' + layout, self.read(address, struct.calcsize('<' + layout)))

    def u8(self, address):
        return self.read(address, 1)[0]

    def u16(self, address):
        return self.unpack('H', address)[0]

    def s16(self, address):
        return self.unpack('h', address)[0]

    def u32(self, address):
        return self.unpack('I', address)[0]

    def s32(self, address):
        return self.unpack('i', address)[0]

    def f32(self, address):
        return self.unpack('f', address)[0]

    def text(self, address, limit=64):
        if not address:
            return ''
        return self.read(address, limit).split(b'\0', 1)[0].decode('latin-1')

    def save(self, path):
        reply = self.command(f'save {path}')
        if not reply.startswith('state ok'):
            raise RuntimeError(reply)

    def load(self, path):
        reply = self.command(f'load {path}')
        if not reply.startswith('state ok'):
            raise RuntimeError(reply)

    def dump(self, path):
        self.command(f'dump {path}')

    def call(self, address, *arguments):
        """Calls the game function at `address` at the next frame end: ints go to a0..t3, floats to f12..f15, bytes
        are copied below the stack and passed by address. Returns (v0, f0)."""
        words = []
        for a in arguments:
            words.append(f'f{a!r}' if isinstance(a, float) else '@' + bytes(a).hex() if isinstance(a, (bytes, bytearray))
                         else f'0{a & 0xffffffff:x}')  # the 0: a leading f marks a float
        reply = self.command(f'call {address:x} ' + ' '.join(words)).split()
        self.frame += 1
        return int(reply[1], 16), float(reply[2])

    def status(self):
        words = self.command('stat').split()
        return {'frame': int(words[1]), 'batches3d': int(words[3]), 'batches2d': int(words[5]),
                'loop': words[7] if len(words) > 7 else ''}

    def close(self):
        if self.process.poll() is None:
            try:
                self.command('quit')
            except (Ended, BrokenPipeError):
                pass
            self.process.wait(timeout=30)
        self.log.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()
