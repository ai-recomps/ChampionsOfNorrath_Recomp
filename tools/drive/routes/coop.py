"""Start local co-op from boot and verify independent controller input in Kelethin."""
import argparse
import math
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from con_bot import create_party
from con_drive import Game
from con_game import LEVEL_NAME, PLAYER_COUNT, PLAYER_SIZE, PLAYERS

ENTRIES, ENTRY_SIZE = 0x438910, 41  # the selection screens' record of each new character, name first


def start(game, count):
    create_party(game, count)
    game.run(400)
    assert game.text(LEVEL_NAME) == 'kelethin', game.text(LEVEL_NAME)
    assert game.u32(PLAYER_COUNT) == count
    objects = [game.u32(PLAYERS + i * PLAYER_SIZE + 0x5570) for i in range(count)]
    assert all(objects) and len(set(objects)) == count, objects
    for i in range(count):  # everyone got what they picked on their own panel (con_bot.panel_presses)
        class_id, character = struct.unpack('<2I', game.read(PLAYERS + i * PLAYER_SIZE + 0x50, 8))
        assert (character, class_id) == (2 * i + 1, i), (i, character, class_id)
        assert game.text(ENTRIES + i * ENTRY_SIZE) == 'ABCD'[i] + 'abcd'[i] * 2, game.text(ENTRIES + i * ENTRY_SIZE)
    return objects


def check_pads(game, objects):
    def positions():
        return [struct.unpack('<2f', game.read(address + 0x10, 8)) for address in objects]

    for slot in range(len(objects)):
        before = positions()
        game.press((), frames=30, after=20, player=slot, ly=255)
        moved = [math.dist(a, b) for a, b in zip(before, positions())]
        print(f'pad {slot + 1} displacements {[round(d, 1) for d in moved]}', flush=True)
        # a pad's own player walks far; the others only get nudged where the party's formation touches
        assert moved[slot] > 10 and all(d < moved[slot] / 4 for i, d in enumerate(moved) if i != slot), moved


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('directory')
    parser.add_argument('--players', type=int, choices=[2, 3, 4], default=4)
    args = parser.parse_args()
    with Game(os.environ['CON_DRIVE_EXE'], os.environ['CON_DRIVE_ELF'], os.environ['CON_DRIVE_ISO'], args.directory) as game:
        objects = start(game, args.players)
        check_pads(game, objects)
        game.save(os.path.join(args.directory, f'coop{args.players}.state'))


if __name__ == '__main__':
    main()
