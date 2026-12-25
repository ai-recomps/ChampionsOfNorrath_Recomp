"""Plays a route: a list of steps, each a function of the bot, with a save state after each to go on from."""
import argparse
import os

from con_bot import Bot
from con_drive import Game


def play(description, name, steps, begin=False):
    """The command line of a route: STATES_DIR [--from N] [--to N], and with `begin` a save state for the first step."""
    parser = argparse.ArgumentParser(description=description, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('states')
    if begin:
        parser.add_argument('--begin', help='the save state the first step played starts from')
    parser.add_argument('--from', dest='first', type=int, default=0)
    parser.add_argument('--to', dest='last', type=int, default=len(steps) - 1)
    parser.add_argument('--level', type=int, help='give the character this level first: a new one misses strong monsters')
    parser.add_argument('--survey', action='store_true', help='describe the level the last step ends in')
    arguments = parser.parse_args()
    if not 0 <= arguments.first <= arguments.last < len(steps):
        parser.error(f'choose an ordered range of steps from 0 to {len(steps) - 1}')

    def state(n):
        return os.path.join(arguments.states, f'{name}_{n:02d}_{steps[n].__name__}.state')

    source = begin and arguments.begin or (state(arguments.first - 1) if arguments.first else None)
    if begin and not source:
        parser.error('step 0 needs --begin')
    run_dir = os.path.join(arguments.states, 'run')
    os.makedirs(run_dir, exist_ok=True)
    cheats = {'CON_INVULNERABLE': '1', 'CON_ONE_HIT_KILL': '1'}
    with Game(os.environ['CON_DRIVE_EXE'], os.environ['CON_DRIVE_ELF'], os.environ['CON_DRIVE_ISO'], run_dir,
              load_state=source, environment=cheats) as game:
        bot = Bot(game, os.environ['CON_DRIVE_ELF'], run_dir)
        if arguments.level:
            bot.settle()
            game.write(bot.me().record + 0x59, bytes([arguments.level]))
        for n in range(arguments.first, arguments.last + 1):
            start = game.frame
            print(f'step {n} {steps[n].__name__}: from frame {start} in {bot.snapshot.level()}', flush=True)
            try:
                if n or source:
                    bot.settle()
                steps[n](bot)
            except Exception:
                game.pad()
                game.run(2)
                game.save(os.path.join(arguments.states, 'failed.state'))
                me = bot.look().players()[0]
                print(f'step {n} failed at frame {game.frame} in {bot.snapshot.level()} at ({me.x:.0f}, {me.y:.0f}, {me.z:.0f})',
                      flush=True)
                raise
            bot.release(2)
            game.save(state(n))
            me = bot.look().players()[0]
            print(f'step {n} passed: {game.frame - start} frames, level {me.level}, {me.experience} xp, {me.gold} gold',
                  flush=True)
        if arguments.survey:
            print('\n'.join(bot.survey()), flush=True)
