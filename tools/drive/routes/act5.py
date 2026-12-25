#!/usr/bin/env python3
"""Plays Act V from save state to save state: act5.py STATES_DIR --begin STATE [--from N] [--to N].

Needs CON_DRIVE_EXE, CON_DRIVE_ELF and CON_DRIVE_ISO. Begins on the Plane of Air, where act4.py ends. Every step
saves STATES_DIR/act5_<n>_<step>.state, so a run can be taken up at any step."""
import math
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from con_bot import Stuck  # noqa: E402
from con_route import play  # noqa: E402
from quests import hate3  # noqa: E402


def trigger(bot, script):
    return bot.find(kind='Trigger', tag=('t', script))[0]


def air_natasla(bot):
    """Natasla opens the shop first and the way to the Plane of Hate when asked again."""
    for _ in range(6):
        bot.talk(bot.find(name='natasla')[0], wanted={'changeSw15d0'}, limit=15000)
        if bot.flag('ap_wentToHate') or bot.look().level() != 'airhub':
            break
    bot.travel('hate1', left=True)


def hate1_minion(bot):
    bot.enter(trigger(bot, 'door'), limit=60000)
    bot.await_flag('hp_doorcheck')
    bot.enter(trigger(bot, 'minion'), limit=60000)
    bot.await_flag('hp_sawminion')
    bot.hunt(lambda: bot.flag('hp_minionDead'), match=lambda monster: monster.name == 'minion')


def hate1_down(bot):
    bot.exit('newWorld8f15', 'hate4')


def unplug(bot, names, x, y):
    """Puts souls back that stand in a doorway with a demon behind it: they do not move while it is near, being sturdy they
    do not die, and the player cannot reach past them."""
    me = bot.me()
    away = lambda at: math.dist(at[:2], (x, y))
    back = min((node for node in bot.look().route_nodes().values()
                if away(node) > away((me.x, me.y)) and math.dist(node[:2], (me.x, me.y)) > 60 and abs(node[2] - me.z) < 30),
               key=lambda node: math.dist(node[:2], (me.x, me.y)))
    for name in names:
        for soul in bot.find(name=name):
            if soul.distance(me.x, me.y) < 80:
                bot.game.write(soul.address + 0x10, struct.pack('<2f', *back[:2]))


def souls(bot):
    """The souls follow to the way down and through the caves to the Plane of Air. Six have to arrive."""
    assert 'destroyc547' in bot.me().quests()
    while not bot.flag('ap_freedAllSouls'):
        if bot.look().level() == 'airhub':
            bot.gate('hate4', down=1)
        names = 'soul1', 'soul2', 'soul3'
        bot.lead(names, -969, 600, None, until=lambda: bot.me() and math.dist((bot.me().x, bot.me().y), (-969, 600)) < 60)
        bot.exit('newWorld154e', 'hate2')
        way = trigger(bot, 'callScri7ff5')
        # The way out opens once every living soul stands in front of it. Demons go for the souls: make those as sturdy as
        # the player of these runs is.
        for name in names:
            for soul in bot.find(name=name):
                bot.game.write(soul.address + 0x230, struct.pack('<2f', 1e6, 1e6))
        left, bottom, right, top = bot.snapshot.unpack('4f', way.address + 0x4C)
        opened = lambda: bot.flag('hp_unlockAirDoor')
        for _ in range(8):
            try:
                bot.lead(names, (left + right) / 2, (bottom + top) / 2, None, until=opened, leash=150)
                break
            except Stuck as error:  # souls that stand still when fetched do come after a player who walks on
                print(f'  {error}', flush=True)
                bot.fetched.clear()
                try:
                    bot.goto((left + right) / 2, (bottom + top) / 2, None, 30.0, limit=6000, until=opened)
                except Stuck:
                    unplug(bot, names, (left + right) / 2, (bottom + top) / 2)
        bot.exit('newWorld2d91', 'airhub')
        for _ in range(60):
            bot.wait(30)
            bot.settle()
            if not bot.flag('hp_soulsAlive'):
                break
        print('  souls free:', bot.flag('ap_freedSouls'), flush=True)
    assert 'destroyc547' not in bot.me().quests()


def air_hate4(bot):
    bot.gate('hate4', down=1)


def hate4_down(bot):
    bot.exit('newWorld491c', 'hate3')


def hate3_seals(bot):
    hate3(bot)


def air_weapon(bot):
    bot.use('callScriaefc')
    bot.await_flag('ap_gotWeapon')
    bot.release(60)
    bot.settle()


def air_battle(bot):
    portal = trigger(bot, 'callScri4d7e')
    bot.goto(portal.x, portal.y, None, 20.0, limit=15000,
             until=lambda: bot.snapshot.level() != 'airhub' or bot.snapshot.busy() == 'loading')
    if bot.look().level() == 'airhub' and bot.snapshot.busy() != 'loading':
        return bot.gate('hate3')
    bot.travel('hate3', left=True)


def hate3_innoruuk(bot):
    """The last fight. The game starts its end film by itself, 4500 frames after Innoruuk's death."""
    bot.await_flag('sawfinal2')
    bot.hunt(lambda: bot.snapshot.level() != 'hate3' or not any(o.monster for o in bot.find(name='innoruukb')),
             match=lambda monster: monster.name == 'innoruukb', limit=60000)
    end = bot.game.frame + 6000
    while bot.look().level() != 'actintro' and bot.game.frame < end:
        bot.release(30)
    assert bot.snapshot.level() == 'actintro' and bot.flag('whichAct') == -2, bot.snapshot.flags()


STEPS = [air_natasla, hate1_minion, hate1_down, souls, air_hate4, hate4_down, hate3_seals, air_weapon, air_battle,
         hate3_innoruuk]

if __name__ == '__main__':
    play(__doc__, 'act5', STEPS, begin=True)
