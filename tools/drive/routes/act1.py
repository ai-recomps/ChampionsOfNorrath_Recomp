"""Act I played by the bot, one checkpoint a step: act1.py STATES_DIR [--from N] [--to N].

Needs CON_DRIVE_EXE, CON_DRIVE_ELF and CON_DRIVE_ISO. Step 0 creates a character.
A run starting at a later step loads the previous checkpoint from STATES_DIR."""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from con_bot import Bot, create_party  # noqa: E402
from con_route import play  # noqa: E402


def new_game(bot):
    create_party(bot.game, 1)
    bot.settle()
    assert bot.look().level() == 'kelethin', bot.snapshot.level()
    assert bot.me().object and bot.me().level == 1


def kelethin_guard(bot):
    guard = bot.find(name='we_guard')[0]
    bot.talk(guard, wanted={'setve316'})
    assert bot.flag('ke_talkedToGuard') == 1, bot.snapshot.flags()
    assert 'vanquish9a8e' in bot.me().quests()


def kelethin_goblins(bot):
    bot.hunt(lambda: bot.flag('ke_goblinQuestDone') == 1)
    assert 'vanquish9a8e' not in bot.me().quests()


def kelethin_exit(bot):
    exit_ = bot.find(kind='PushTrigger', tag=('action', 'newWorldbeaf'))[0]
    bot.poke(exit_)
    bot.travel('faydark1')


def faydark1_scene(bot):
    bot.enter(bot.find(kind='Trigger', tag=('t', 'if4cfb'))[0])
    assert bot.flag('we_firstcut') == 1, bot.snapshot.flags()
    assert 'upgrade2502' in bot.me().quests()


def faydark1_leader(bot):
    bot.enter(bot.find(kind='Trigger', tag=('t', 'cutScene15b6'))[0])
    bot.hunt(lambda: bot.flag('goblinLeader1Dead') == 1, match=lambda monster: 'leader' in monster.placed.lower())


def faydark1_cave(bot):
    bot.exit('newWorldffe4', 'goblin1')


def goblin1_leader(bot):
    boss = lambda monster: monster.placed.lower() == 'goblinleader1'
    for floor in range(4):
        if any(boss(monster) for monster in bot.monsters(include_spared=True)):
            break
        bot.poke(bot.find(kind='PushTrigger', tag=('icon', 'ladddown'))[0])
        bot.travel('goblin1')
    bot.hunt(lambda: not any(boss(monster) for monster in bot.monsters(include_spared=True)), match=boss)
    bot.await_flag('we_gotArmor')
    assert 'upgrade2502' not in bot.me().quests()


def goblin1_leave(bot):
    for floor in range(4):
        if bot.snapshot.level() == 'faydark1':
            break
        bot.poke(bot.find(kind='PushTrigger', tag=('icon', 'laddup'))[0])
        bot.travel()
    assert bot.snapshot.level() == 'faydark1', bot.snapshot.level()


def faydark1_south(bot):
    bot.exit('newWorld7ada', 'faydark2')


def faydark2_scene(bot):
    bot.enter(bot.find(kind='Trigger', tag=('t', 'if7025'))[0])
    bot.await_flag('we_gateShut')
    assert 'openthe46dd' in bot.me().quests()


def faydark2_cave(bot):
    bot.exit('newWorld7493', 'orccave1')


def orccave1_down(bot):
    bot.exit('newWorldf22d', 'orccave2')


def orccave2_down(bot):
    bot.exit('newWorld1af', 'orccave3')


def orccave3_switch(bot):
    bot.poke(bot.find(placed='fayswitch')[0])
    bot.travel('orccave3', limit=7200)
    assert bot.flag('oc_openedGates') == 1, bot.snapshot.flags()
    assert 'openthe46dd' not in bot.me().quests()


def orccave3_leave(bot):
    bot.leave('orccave2')


def orccave2_leave(bot):
    bot.leave('orccave1')


def orccave1_leave(bot):
    bot.leave('faydark2')


def faydark2_gate(bot):
    bot.exit('newWorldca39', 'faydark3')


def faydark3_scout(bot):
    bot.talk(bot.find(name='we_scout2')[0], wanted={'setv9f72'})
    assert bot.flag('we_metOthel') == 1, bot.snapshot.flags()
    assert 'destroy40e' in bot.me().quests()


def faydark3_catapults(bot):
    while bot.flag('we_lastCat') != 1:
        catapults = bot.find(kind='Catapult')
        cart = next(cart for cart in bot.find(placed='ammocart')
                    if any(catapult.distance(cart.x, cart.y) < 260 for catapult in catapults))
        bot.poke(cart, limit=20000)
        for _ in range(40):
            bot.wait(15)
            bot.settle()
            left = bot.find(placed='ammocart', near=(cart.x, cart.y))
            if not left or left[0].distance(cart.x, cart.y) > 1:
                break
            if left[0].pokeable:
                bot.steer(cart.x, cart.y)
                bot.wait(5)
                bot.release(4)
                bot.tap('SQUARE')
        else:
            raise AssertionError(f'{cart} did not blow up')
    scene = bot.find(name='runningscout.cut')[0]
    bot.goto(scene.x, scene.y - 60, scene.z, 50.0, limit=20000,
             until=lambda: bot.flag('we_ran') == 1)
    bot.await_flag('we_ran')
    assert 'destroy40e' not in bot.me().quests()


def faydark3_commander(bot):
    for _ in range(2):
        if bot.flag('we_metCommander'):
            break
        bot.talk(bot.find(name='we_commd')[0], wanted={'setv7ff7'}, limit=15000)
    assert bot.flag('we_metCommander') == 1, bot.snapshot.flags()
    assert 'retrieve41ff' in bot.me().quests()


def faydark3_ruins(bot):
    bot.exit('newWorldcc64', 'ruinint1')


def ruins_leader(bot):
    bot.enter(bot.find(kind='Trigger', tag=('t', 'cutScene7838'))[0], limit=15000)
    bot.await_flag('sawLeader1')
    bot.spared.update(o.address for o in bot.find(name='orcleader2'))
    bot.hunt(lambda: not any(o.monster for o in bot.find(name='orcleader1')),
             match=lambda o: o.name == 'orcleader1', limit=6000)


def ruins_plans(bot):
    drop = bot.me()
    bot.spared.update(o.address for o in bot.find(name='orcleader2'))
    bot.wait(90)
    bot.settle()
    for _ in range(10):
        bot.tap('SQUARE', 4, 15)
        bot.settle()
    for _ in range(8):
        if bot.flag('we_openedPel'):
            break
        items = [o for o in bot.find(kind='ItemProp') if o.pokeable and o.distance(drop.x, drop.y) < 400]
        if items:
            bot.poke(items[0])
            bot.settle()
        bot.enter(bot.find(kind='Trigger', tag=('t', 'if4a21'))[0])
        if not items:
            break
    bot.await_flag('we_openedPel')


def ruins_leave(bot):
    bot.exit('newWorldca39', 'faydark3')


def faydark3_return(bot):
    for _ in range(3):
        bot.settle(dialog={'setv2fcc', 'addQuest1810'})
        if bot.flag('we_delivered'):
            break
        bot.talk(bot.find(name='we_commd')[0], wanted={'setv2fcc', 'addQuest1810'})
    bot.await_flag('we_delivered')
    assert bot.flag('we_returnedScroll') and 'killorca27f' in bot.me().quests()


def faydark3_shaman(bot):
    if not bot.flag('gate2open'):
        bot.poke(bot.find(placed='fayswitch')[0])
        bot.await_flag('gate2open')
        bot.release(180)
    bot.enter(bot.find(kind='Trigger', tag=('t', 'deleteMoab5c'))[0])
    bot.await_flag('shaBlockGone')
    for _ in range(12):
        bot.settle()
        if bot.flag('we_checkedOrcs'):
            break
        boss = bot.find(placed='goblinshaman', tag=('deathscript', 'callScria6d6'))[0]
        bot.spared.discard(boss.address)
        bot.goto(boss.x, boss.y, boss.z, 65, limit=3600, until=lambda: bot.flag('we_checkedOrcs') or
                 any(o.distance(boss.x, boss.y) > 90 for o in bot.find(placed='goblinshaman') if o.address == boss.address))
        if not bot.flag('we_checkedOrcs'):
            bot.fight(boss)
    bot.await_flag('we_checkedOrcs')
    assert 'killorca27f' not in bot.me().quests()


def faydark3_underworld(bot):
    bot.talk(bot.find(name='we_commd')[0], wanted={'setv5908'}, limit=12000)
    bot.await_flag('we_findUnderworld')
    assert 'locateu4bcb' in bot.me().quests()
    faydark3_ruins(bot)


def ruins_scout(bot):
    bot.talk(bot.find(name='we_scout')[0], wanted={'setve60'})
    bot.await_flag('we_metScout')
    bot.exit('newWorld97a1', 'ruinint2')
    bot.await_flag('we_keepAlive')


def ruins_escort(bot):
    bot.enter(bot.find(kind='Trigger', tag=('t', 'callScric4e2'))[0], limit=15000)
    bot.await_flag('we_foundUnderworld')
    assert 'locateu4bcb' not in bot.me().quests()


def ruins_queen(bot):
    bot.enter(bot.find(kind='Trigger', tag=('t', 'cutScene8a70'))[0])
    bot.hunt(lambda: bot.flag('we_deadqueen'), match=lambda monster: monster.kind == 'SpiderQueen')


def enter_act2(bot):
    bot.poke(bot.find(kind='PushTrigger', tag=('action', 'callScrie0b2'))[0])
    bot.travel('gnomehub', limit=12000)
    bot.await_flag('whichAct', 2)


STEPS = [new_game, kelethin_guard, kelethin_goblins, kelethin_exit, faydark1_scene, faydark1_leader, faydark1_cave, goblin1_leader,
         goblin1_leave, faydark1_south, faydark2_scene, faydark2_cave, orccave1_down, orccave2_down, orccave3_switch,
         orccave3_leave, orccave2_leave, orccave1_leave, faydark2_gate, faydark3_scout,
         faydark3_catapults, faydark3_commander, faydark3_ruins,
         ruins_leader, ruins_plans, ruins_leave, faydark3_return, faydark3_shaman, faydark3_underworld,
         ruins_scout, ruins_escort, ruins_queen, enter_act2]


def main():
    play(__doc__, 'act1', STEPS)


if __name__ == '__main__':
    main()
