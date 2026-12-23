"""Exercise each level independently using the in-game warp list and a Kelethin checkpoint."""
import argparse
import math
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from con_bot import Bot
from con_drive import Game


def warp_levels(game):
    for i in range(64):
        name = game.u32(0x37F320 + 16 * i)
        if not name:
            break
        level = game.text(name)
        if not level or not level.replace('_', '').isalnum():
            raise ValueError(f'invalid warp destination {level!r}')
        yield level


def exercise(args, level):
    directory = os.path.join(args.directory, level)
    with Game(os.environ['CON_DRIVE_EXE'], os.environ['CON_DRIVE_ELF'], os.environ['CON_DRIVE_ISO'], directory,
              load_state=args.state, environment={'CON_WARP': level + '@5', 'CON_INVULNERABLE': '1'}) as game:
        bot = Bot(game, os.environ['CON_DRIVE_ELF'], directory)
        bot.travel(limit=5400)
        for _ in range(20):
            game.run(15)
            bot.settle(limit=1800)
        name = bot.snapshot.level()
        assert name == level or level.startswith(name + '_'), f'arrived in {name}'
        me = bot.me()
        picture = game.status()
        assert me.object and not me.dead and math.isfinite(me.z) and me.z > -10000, f'player z={me.z}'
        assert picture['batches3d'] > 0, 'empty 3D frame'
        if args.save:
            game.save(os.path.join(directory, 'arrival.state'))
        print(f'{level} frame {picture["frame"]} in {name} at {me.x:.0f} {me.y:.0f} {me.z:.0f} '
              f'3D {picture["batches3d"]} 2D {picture["batches2d"]}', flush=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('state')
    parser.add_argument('directory')
    parser.add_argument('--save', action='store_true')
    parser.add_argument('--from', dest='first', type=int, default=0)
    parser.add_argument('--levels', nargs='+')
    args = parser.parse_args()
    with Game(os.environ['CON_DRIVE_EXE'], os.environ['CON_DRIVE_ELF'], os.environ['CON_DRIVE_ISO'], args.directory,
              load_state=args.state) as game:
        names = list(warp_levels(game))
    if not names or args.levels and set(args.levels) - set(names):
        parser.error(f'expected levels from the warp menu: {names}')
    selected = args.levels or names
    if not 0 <= args.first < len(selected):
        parser.error(f'choose a starting index from 0 to {len(selected) - 1}')
    failed = []
    for level in selected[args.first:]:
        try:
            exercise(args, level)
        except Exception as error:
            failed.append(level)
            print(f'{level} failed: {error}', flush=True)
    if failed:
        sys.exit(f'Failed levels: {failed}')


if __name__ == '__main__':
    main()
