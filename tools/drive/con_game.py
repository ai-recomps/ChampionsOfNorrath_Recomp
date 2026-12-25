"""Reads Champions of Norrath's state from a RAM snapshot taken through con_drive: objects, players, dialogs, flags."""
import math
import struct
import subprocess

GP = 0x4879F0
PLAYERS, PLAYER_SIZE, PLAYER_COUNT = 0x408600, 0x5DB0, GP - 0x34B8
OBJECT_GRID, GRID_CELLS, OFF_GRID = 0x4FC0C0, 120 * 120, 0x486890
GAME_FLAGS, GAME_FLAGS_SIZE = 0x7D35E8, 0x2000
LEVEL_NAME, NEXT_LEVEL = 0x37F988, 0x34B660
CAMERA, WORLD = 0x484F50, 0x4844A0
DIALOG, DIALOG_OPTIONS_SHOWN, DIALOG_OPTION_COUNT, DIALOG_OPTION, DIALOG_OPTION_TABLE = (
    0x486B80, 0x486B24, 0x486B64, 0x486B34, 0x7D0CA0)
CUTSCENE, LOADING_SCREEN, LOADING, LEVEL_LOADING, SHOP = 0x484318, 0x4866CC, 0x486680, 0x484CD4, 0x483F2C
POKE_PROMPT, CONTROL_PAUSED, FRAME_NUMBER = 0x4085E0, 0x483F1C, 0x4844A4
HELP_MESSAGE, HELP_MESSAGES = 0x483F55, 0x483F38
ROUTE_NODES, ROUTE_NODE_SIZE, ROUTE_NODE_LIMIT, ROUTE_NODE_HEIGHT, ROUTE_NODE_COUNT = 0x438F08, 0x40, 512, 36.0, 0x48655C
PLOT_ROUTE, FIND_HEIGHT = 0x17D5C0, 0x176378
YAW_OFFSET = 0x41C2

DEAD, CREATURE, PLAYER, POKEABLE = 0x8, 0x20, 0x40, 0x100000


def class_names(elf):
    names = {}
    for line in subprocess.run(['readelf', '-sW', elf], capture_output=True, text=True, check=True).stdout.splitlines():
        fields = line.split()
        if len(fields) >= 8 and fields[7].startswith('_vt$'):
            names[int(fields[1], 16)] = fields[7][4:].lstrip('0123456789')
    return names


class Snapshot:
    def __init__(self, data, classes):
        self.data, self.classes = data, classes

    def unpack(self, layout, address):
        return struct.unpack_from('<' + layout, self.data, address & 0x1FFFFFF)

    def u8(self, a):
        return self.data[a & 0x1FFFFFF]

    def s8(self, a):
        return self.unpack('b', a)[0]

    def s16(self, a):
        return self.unpack('h', a)[0]

    def u32(self, a):
        return self.unpack('I', a)[0]

    def s32(self, a):
        return self.unpack('i', a)[0]

    def f32(self, a):
        return self.unpack('f', a)[0]

    def text(self, a, limit=96):
        if not 0x100000 <= a < 0x2000000:
            return ''
        return self.data[a:a + limit].split(b'\0', 1)[0].decode('latin-1')

    def level(self):
        return self.text(LEVEL_NAME)

    def clock(self):
        """The level's frame count: it restarts when a level starts."""
        return self.s32(FRAME_NUMBER)

    def flags(self):
        out, at, end = {}, GAME_FLAGS, GAME_FLAGS + GAME_FLAGS_SIZE
        while at < end and self.data[at]:
            stop = self.data.index(b'\0', at)
            out[self.data[at:stop].decode('latin-1')] = self.s8(stop + 1)
            at = stop + 2
        return out

    def objects(self):
        heads = list(self.unpack(f'{GRID_CELLS}I', OBJECT_GRID)) + [self.u32(OFF_GRID)]
        seen, out = set(), []
        for node in heads:
            steps = 0
            while 0x100000 <= node < 0x2000000 and steps < 4000:
                address = self.u32(node + 0xC)
                if 0x100000 <= address < 0x2000000 and address not in seen and self.u32(address + 0x48) in self.classes:
                    seen.add(address)
                    out.append(Object(self, address))
                node = self.u32(node)
                steps += 1
        return out

    def players(self):
        count = min(self.u32(PLAYER_COUNT), 4)
        return [Player(self, slot) for slot in range(count)]

    def camera_yaw(self):
        return self.s16(self.u32(CAMERA) + 0x68)

    def dialog(self):
        packet = self.u32(DIALOG)
        if not packet:
            return None
        options = []
        if self.u32(DIALOG_OPTIONS_SHOWN):
            for shown in range(min(self.u32(DIALOG_OPTION_COUNT), 8)):
                k = self.s32(DIALOG_OPTION_TABLE + shown * 4)
                options.append(self.text(packet + k * 0x54 + 0x88, 32))
        return {'options': options, 'index': self.s32(DIALOG_OPTION)}

    def route_nodes(self):
        """The level's route lattice: {index: (x, y, floor z, [linked indices])}, the level's own route points with
        the links the game follows, made two-way."""
        out = {}
        for index in range(min(self.s32(ROUTE_NODE_COUNT), ROUTE_NODE_LIMIT)):
            address = ROUTE_NODES + index * ROUTE_NODE_SIZE
            if self.unpack('h', address + 0x3A)[0] != -1:
                continue
            x, y, z = self.unpack('3f', address)
            count = max(0, min(12, self.unpack('h', address + 0x34)[0]))
            out[index] = (x, y, z - ROUTE_NODE_HEIGHT, [link & 0x7FFF for link in self.unpack('12H', address + 0xC)[:count]])
        for index, node in out.items():
            node[3][:] = [link for link in node[3] if link in out and link != index]
        for index, node in out.items():
            for link in node[3]:
                if index not in out[link][3]:
                    out[link][3].append(index)
        return out

    def busy(self):
        """Why the player has no control: 'cutscene', 'loading', 'dialog', 'message' (a box to confirm), 'shop',
        or ''."""
        if self.s8(LOADING_SCREEN) or self.u32(LOADING) or self.u32(LEVEL_LOADING):
            return 'loading'
        if self.s8(CUTSCENE):
            return 'cutscene'
        if self.u32(DIALOG):
            return 'dialog'
        if self.s8(HELP_MESSAGE) or self.u32(HELP_MESSAGES):
            return 'message'
        if self.u32(SHOP):
            return 'shop'
        return ''


class Object:
    def __init__(self, snapshot, address):
        s = self.snapshot = snapshot
        self.address = address
        self.flags = s.u32(address + 0xC)
        self.x, self.y, self.z, self.radius = s.unpack('4f', address + 0x10)
        self.yaw = s.s16(address + 0x38)
        self.kind = s.classes.get(s.u32(address + 0x48), '?')
        self.placed = s.text(s.u32(address + 0x34), 40)
        self._tags = None

    @property
    def tags(self):
        if self._tags is None:
            self._tags = {}
            at = self.snapshot.u32(self.address + 0x2C)
            for i in range(40):
                if not 0x100000 <= at < 0x2000000:
                    break
                text = self.snapshot.text(self.snapshot.u32(at + i * 4), 120)
                if not text:
                    break
                key, _, value = text.partition('=')
                self._tags.setdefault(key.lower(), value)
        return self._tags

    @property
    def name(self):
        return self.tags.get('name', '')

    @property
    def dead(self):
        return bool(self.flags & DEAD)

    @property
    def health(self):
        return self.snapshot.f32(self.address + 0x230) if self.flags & CREATURE else 0.0

    @property
    def monster(self):
        """Something to fight. +0x23A bit 8: hidden by the level script (amxHideMonster), out of reach."""
        return not self.snapshot.u8(self.address + 0x23A) & 8 and (self.flags & (CREATURE | PLAYER | DEAD)) == CREATURE and not self.snapshot.s16(self.address + 0x318) \
            and self.health > 0 and not self.snapshot.unpack('Q', self.address + 0xA0)[0] & 0x4000800

    @property
    def pokeable(self):
        return bool(self.flags & POKEABLE)

    def distance(self, x, y):
        return math.hypot(self.x - x, self.y - y)

    def __repr__(self):
        return f'<{self.kind} {self.placed} {self.name} ({self.x:.0f}, {self.y:.0f}, {self.z:.0f}) {self.flags:x}>'


class Player:
    def __init__(self, snapshot, slot):
        s = self.snapshot = snapshot
        self.slot, self.record = slot, PLAYERS + slot * PLAYER_SIZE
        self.object = s.u32(self.record + 0x5570)
        self.level = s.u8(self.record + 0x59)
        self.experience = s.u32(self.record + 0x5C)
        self.health, self.health_max = s.unpack('2f', self.record + 0xAC)
        self.gold = s.u32(self.record + 0xE8)
        if self.object:
            self.x, self.y, self.z = s.unpack('3f', self.object + 0x10)
            self.yaw = s.s16(self.object + 0x38)
            self.dead = bool(s.u32(self.object + 0xC) & DEAD)
        else:
            self.x = self.y = self.z = 0.0
            self.yaw, self.dead = 0, True

    def quests(self):
        s = self.snapshot
        count = min(s.u32(self.record + 0x5568), 64)
        return [s.text(self.record + 0x4568 + i * 0x40, 32) for i in range(count)]

    def items(self):
        """The names of what is in the inventory."""
        s = self.snapshot
        count = min(s.u32(self.record + 0x3758), 64)
        return [s.text(s.u32(s.u32(self.record + 0x2558 + i * 0x48)), 32) for i in range(count)]


def stick_toward(camera_yaw, dx, dy, strength=1.0):
    """The left stick (lx, ly) that walks along the world direction (dx, dy)."""
    heading = math.atan2(dy, dx) + (camera_yaw + YAW_OFFSET) * 2 * math.pi / 65536
    return 128 + 127 * strength * math.sin(heading), 128 + 127 * strength * math.cos(heading)
