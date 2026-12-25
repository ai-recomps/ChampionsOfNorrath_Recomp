"""Quest and transition checks for Acts II to V from levels.py --save checkpoints."""
import argparse
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from con_bot import Bot
from con_drive import Game


def gnomehub(bot):
    bot.talk(bot.find(name='g_olak')[0], wanted={'setvafd6'})
    bot.settle()
    assert 'killgiaf51d' in bot.me().quests()


def islcaves_rondo(bot):
    bot.poke(bot.find(name='beachhubexit')[0])
    bot.travel('beachhub')
    assert {'obtaint78ae', 'explore451d'} <= set(bot.me().quests())


def elfhub(bot):
    bot.talk(bot.find(name='gol')[0], wanted={'addQuestac2', 'addQuest3f83'})
    bot.settle()
    assert bot.flag('eh_talkedToGol') and 'gathertc95' in bot.me().quests()


def hate3(bot):
    seen = set()
    for count in range(1, 6):
        seal = next(o for o in bot.find(placed='hateicon') if o.address not in seen)
        seen.add(seal.address)
        for attempt in range(4):  # a monster in between takes the blows
            bot.goto(seal.x, seal.y, seal.z, 90, limit=3000, fight=attempt > 0)
            bot.release(8)
            for _ in range(45):
                bot.steer(seal.x, seal.y, 0.65, ['CROSS'])
                bot.wait(5)
                bot.release(5)
                bot.look()
                if bot.flag('hp_sealCounter') >= count:
                    break
            if bot.flag('hp_sealCounter') >= count:
                break
        bot.await_flag('hp_sealCounter', count, limit=600)
    bot.await_flag('hp_sealBroken')
    portal = bot.find(name='tele')[0]
    for _ in range(120):  # straight at it: going round Innoruuk, who follows, leads nowhere
        if bot.flag('hp_savedfir'):
            break
        bot.steer(portal.x, portal.y)
        bot.wait(5)
        bot.look()
    bot.goto(portal.x, portal.y, portal.z, 35, fight=False, until=lambda: bot.flag('hp_savedfir'))
    if bot.look().level() == 'hate3' and bot.snapshot.busy() != 'loading':
        bot.gate('airhub')  # it opened before the player stood in it
    else:
        bot.travel('airhub', left=True)
    bot.await_flag('ap_talkedToFiriona')


CHECKS = {check.__name__: check for check in (gnomehub, islcaves_rondo, elfhub, hate3)}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('directory')
    parser.add_argument('--levels', choices=CHECKS, nargs='+', default=list(CHECKS))
    args = parser.parse_args()
    for level in args.levels:
        source = os.path.join(args.directory, level, 'arrival.state')
        run = os.path.join(args.directory, level, 'quest')
        with Game(os.environ['CON_DRIVE_EXE'], os.environ['CON_DRIVE_ELF'], os.environ['CON_DRIVE_ISO'], run,
                  load_state=source, environment={'CON_INVULNERABLE': '1', 'CON_ONE_HIT_KILL': '1'}) as game:
            bot = Bot(game, os.environ['CON_DRIVE_ELF'], run)
            bot.settle()
            CHECKS[level](bot)
            print(f'{level} passed at frame {game.frame} in {bot.snapshot.level()}', flush=True)


if __name__ == '__main__':
    main()
