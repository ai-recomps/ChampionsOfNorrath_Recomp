"""Act II played by the bot, one checkpoint a step: act2.py STATES_DIR --begin ACT1_LAST.state, or [--from N] [--to N].

Needs CON_DRIVE_EXE, CON_DRIVE_ELF and CON_DRIVE_ISO. Begins in Gnomehub, where act1.py ends, and ends on the beach of
Act III. tools/drive/con_script.py prints the level scripts the names of triggers, replies and flags come from."""
import math
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from con_route import play  # noqa: E402


def hub_arrive(bot):
    bot.await_flag('sawGhubopen')
    bot.enter(bot.find(kind='Trigger', tag=('t', 'callScri91aa'))[0])
    bot.await_flag('g_metBuilder')
    assert 'killgiaf51d' in bot.me().quests()


def hub_olak(bot):
    bot.talk(bot.find(name='g_olak')[0], wanted={'setvafd6'})
    assert bot.flag('g_metOlak') == 1, bot.snapshot.flags()


def hub_noble(bot):
    bot.talk(bot.find(name='g_nobman')[0], wanted={'setv7280'})
    assert bot.flag('g_talkedToNoble') == 1, bot.snapshot.flags()
    assert 'returnn8e42' in bot.me().quests()


def hub_anthill(bot):
    bot.guard = 60
    bot.exit('newWorld715f', 'anthill1')


# The anthill is one long spiral; its side caves lie close to the next turn.
SPIRAL = [(5220, 680), (4820, 1000), (4700, 1700), (4300, 2200), (3980, 2400), (3000, 2540), (1860, 2440), (1180, 2160),
          (1060, 1400), (900, 1040), (1180, 640), (1260, -200), (1580, -680), (1860, -900), (2900, -960), (3400, -1140),
          (4100, -960), (4560, -860), (4560, 760), (4240, 1040), (4120, 1700), (2700, 1740), (1720, 1700), (1720, 200),
          (1980, -300), (3900, -300), (3900, 180), (3780, 800), (3400, 900), (3340, 1250), (2380, 1270), (2310, 860),
          (2310, 440), (2460, 300), (2900, 300)]


def anthill1_down(bot):
    for x, y in SPIRAL:
        bot.goto(x, y, None, 100.0)
    bot.exit('newWorld4e20', 'anthill2', limit=60000)  # the way in is a long spiral


def anthill2_queen(bot):
    bot.enter(bot.find(kind='Trigger', tag=('t', 'eggsack'))[0], limit=20000)
    bot.await_flag('sawsack')
    bot.hunt(lambda: bot.flag('g_killedAntQueen'), match=lambda monster: monster.kind == 'AntQueen')
    assert 'killgiaf51d' not in bot.me().quests()


def anthill2_leave(bot):
    bot.exit('newWorlda418', 'gnomehub')
    bot.guard = 160


def hub_lava(bot):
    bot.exit('newWorld6d3', 'lava2')


def lava2_assistant(bot):
    bot.talk(bot.find(name='g_assist')[0], wanted={'setvde5'}, limit=15000)
    assert bot.flag('g_metAss') == 1, bot.snapshot.flags()
    assert 'fixpump7a41' in bot.me().quests()


def lava2_down(bot):
    bot.exit('newWorld703e', 'lava1')


def lava1_exchanger(bot):
    bot.collect('exchanger')


def lava1_leave(bot):
    bot.exit('newWorld6d3', 'lava2')


def lava2_pump(bot):
    bot.poke(bot.find(name='pumpswitch')[0], limit=15000)
    bot.await_flag('g_repairedGenerator')
    assert 'fixpump7a41' not in bot.me().quests()


def lava2_wizard(bot):
    bot.enter(bot.find(kind='Trigger', tag=('t', 'callScri63f9'))[0], limit=15000)
    bot.await_flag('g_sawWiz')
    bot.exit('newWorld98c2', 'battle1')


def battle1_tenya(bot):
    bot.enter(bot.find(kind='Trigger', tag=('t', 'callScri7ccb'))[0])
    bot.await_flag('g_metTenya')
    assert 'returntc76' in bot.me().quests()


def battle1_kittens(bot):
    """Each kitten follows once found; it counts when it stands with the player in the trigger by Tenya."""
    mound = bot.find(kind='Trigger', tag=('t', 'return523c'))[0]
    left, bottom, right, top = bot.snapshot.unpack('4f', mound.address + 0x4C)
    for n in range(5):
        if bot.flag(f'kitten{n}'):
            continue
        kitten = bot.find(name=f'kitten{n}')[0]
        bot.goto(kitten.x, kitten.y, kitten.z, 50, limit=15000, until=lambda: bot.flag(f'g_fouKit{n}'))
        bot.await_flag(f'g_fouKit{n}')
        bot.lead(f'kitten{n}', (left + right) / 2, (bottom + top) / 2, mound.z,
                 until=lambda: bot.flag(f'kitten{n}'))
    bot.await_flag('g_returnedDaughter')
    assert 'returntc76' not in bot.me().quests()


def battle1_leave(bot):
    bot.exit('newWorld8164', 'battle3')


def battle3_army(bot):
    # The trench across the field has one gentle way out to the north, in the west.
    bot.goto(674, 4500, None, 40.0, limit=20000)
    bot.walk([(664, 4568), (664, 4700), (664, 5000), (664, 5212)])
    bot.enter(bot.find(kind='Trigger', tag=('t', 'callScria0f1'))[0], limit=15000)
    bot.await_flag('s_armycome')
    # The knight stands there hidden until the army is dead.
    bot.hunt(lambda: bot.flag('s_deadArmyDead'), match=lambda monster: monster.name == 'deadarmy')
    bot.hunt(lambda: bot.flag('s_killedHorsemen'), match=lambda monster: monster.name == 'undeadknight')
    bot.release(300)
    bot.settle()
    assert 'unlockt1584' not in bot.me().quests()


def battle3_leave(bot):
    bot.exit('setEntraaa72', 'gothic1')


def gothic1_cells(bot):
    """The captive navigator is shown only to a player who carries the bloodvine."""
    bot.enter(bot.find(kind='Trigger', tag=('t', 'callScric44e'))[0], limit=20000)
    bot.await_flag('g_sawNavcut')
    assert 'getcellcc72' in bot.me().quests()


def gothic1_sylea(bot):
    if not bot.flag('g_metSylea'):
        bot.enter(bot.find(kind='Trigger', tag=('t', 'callScri2d3c'))[0], limit=30000)
    bot.await_flag('g_metSylea')
    assert 'findbloe4ff' in bot.me().quests()


# The harbor has no route points.
HARBOR = [(3300, 1780), (3300, 1180), (3180, 1090), (3140, 1030), (3260, 1000), (3325, 700), (3325, 460), (3240, 400),
          (3180, 460), (1780, 460), (1780, 1220), (1960, 1220)]


# From the crypt's gate over land to the quay where the boat lies.
RAMP = [(3323, 900), (3350, 840), (3385, 790), (3430, 772), (3500, 768), (3560, 730)]
QUAY = [(3480, 660), (3468, 180), (3180, 120), (2830, 90), (2730, 50), (2720, -40), (2560, -60), (2228, -60)]
# From the boat up to the noble.
TOWN = [(1980, -60), (2228, -60), (2560, -60), (2725, -50), (2950, -50), (3060, 0), (3300, 45)]


def gothic1_harbor(bot):
    """The bloodvine Sylea wants grows at Gnomehub's harbor, which only the crypt leads to."""
    bot.exit('newWorlda418', 'gnomehub')


def harbor_vine(bot):
    bot.walk(HARBOR)
    bot.collect('bloodvine')


def harbor_back(bot):
    bot.walk(HARBOR[::-1])
    bot.exit('setEntra39cc', 'gothic1')


def gothic1_meeting(bot):
    bot.enter(bot.find(kind='Trigger', tag=('t', 'callScriff40'))[0], limit=15000)
    bot.await_flag('g_sawMeeting')
    assert 'findbloe4ff' not in bot.me().quests() and not bot.has('bloodvine')


def gothic1_up(bot):
    bot.exit('setEntradb56', 'gothic2')


def gothic2_drop(bot):
    """The floor gives way: Nas is below."""
    trigger = bot.find(kind='Trigger', tag=('t', 'callScriadd4'))[0]
    left, bottom, right, top = bot.snapshot.unpack('4f', trigger.address + 0x4C)
    bot.goto((left + right) / 2, (bottom + top) / 2, None, 30.0, limit=20000,
             until=lambda: bot.snapshot.level() == 'nas' or bot.flag('g_gotDropped'))
    bot.travel('nas') if bot.snapshot.level() != 'nas' else bot.settle()


def nas_up(bot):
    bot.exit('setEntra11f0', 'gothic2')


def gothic2_vanarhost(bot):
    bot.enter(bot.find(kind='Trigger', tag=('t', 'callScrif064'))[0], limit=60000)
    bot.await_flag('g_vampgo')
    bot.hunt(lambda: bot.flag('g_killedVanarhost'), match=lambda monster: monster.name == 'vanarhost')
    bot.release(120)
    bot.settle()
    assert bot.look() and bot.has('cellkey')


def gothic2_down(bot):
    bot.exit('setEntra93f0', 'gothic1')


def gothic1_cell(bot):
    bot.poke(bot.find(name='cellloc2eed')[0], limit=15000)
    bot.await_flag('g_openedCell')
    assert 'protect2a40' in bot.me().quests()


def gothic1_navigator(bot):
    """The navigator follows to the way out and has to live. He stops where the way he came by begins."""
    left, bottom, right, top = bot.snapshot.unpack('4f', bot.find(kind='Trigger', tag=('t', 'navigScript'))[0].address + 0x4C)
    for index, (x, y, *_) in bot.snapshot.route_nodes().items():
        if left - 40 < x < right + 40 and bottom - 40 < y < top + 40:
            bot.avoid[index] = 1000000
    out = bot.find(kind='Trigger', tag=('t', 'navExitScript'))[0]
    bot.lead('g_naviga', out.x, out.y, None, until=lambda: bot.flag('g_exitNav'))
    bot.exit('newWorlda418', 'gnomehub')


def hub_navigator(bot):
    brought = lambda: bot.flag('g_broughtNavigator')
    for x, y in [(3300, 1780), (3300, 1180), RAMP[0]]:
        bot.lead('g_naviga', x, y, None, until=lambda: brought() or math.dist((bot.me().x, bot.me().y), (x, y)) < 40)
    for point in RAMP + QUAY:
        bot.walk([point], until=brought)
        bot.wait(60)
    bot.await_flag('g_broughtNavigator', limit=15000)
    bot.settle()


def hub_ruby(bot):
    bot.walk(TOWN[:1])
    bot.talk(bot.find(name='g_boatbu')[0], wanted={'setv7d9d', 'addQuest7e08'}, limit=15000)
    assert bot.flag('g_noBoat') == 1, bot.snapshot.flags()
    bot.walk(TOWN)
    bot.talk(bot.find(name='g_nobman')[0], wanted={'setvb2cc'}, limit=15000)
    assert bot.flag('g_finishedNoble') == 1, bot.snapshot.flags()
    assert bot.has('mistruby')


def hub_boat(bot):
    """The boat leaves for Act III."""
    bot.walk(TOWN[::-1])
    bot.talk(bot.find(name='g_boatbu')[0], wanted={'setv4d14', 'setv4e8f'}, limit=15000)
    bot.travel('beachhub', limit=9000, left=True)
    assert bot.flag('whichAct') == 3, bot.snapshot.flags()


STEPS = [hub_arrive, hub_olak, hub_anthill, anthill1_down, anthill2_queen, anthill2_leave, hub_noble, hub_lava,
         lava2_assistant, lava2_down, lava1_exchanger, lava1_leave, lava2_pump, lava2_wizard, battle1_tenya, battle1_kittens,
         battle1_leave, battle3_army, battle3_leave, gothic1_sylea, gothic1_harbor, harbor_vine, harbor_back, gothic1_cells,
         gothic1_meeting, gothic1_up, gothic2_drop, nas_up, gothic2_vanarhost, gothic2_down, gothic1_cell,
         gothic1_navigator, hub_navigator, hub_ruby, hub_boat]

if __name__ == '__main__':
    play(__doc__, 'act2', STEPS, begin=True)
