#!/usr/bin/env python3
"""Plays Act IV from save state to save state: act4.py STATES_DIR --begin STATE [--from N] [--to N].

Needs CON_DRIVE_EXE, CON_DRIVE_ELF and CON_DRIVE_ISO. Begins in the elf town, where act3.py ends. Every step
saves STATES_DIR/act4_<n>_<step>.state, so a run can be taken up at any step."""
import math
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from con_route import play  # noqa: E402


def trigger(bot, script):
    return bot.find(kind='Trigger', tag=('t', script))[0]


def lower_stairs(bot):
    stairs = bot.find(placed='UWStair')[0]
    bot.poke(stairs, limit=15000)
    bot.wait(150)


def hub_gol(bot):
    bot.talk(bot.find(name='gol')[0], wanted={'addQuestac2', 'addQuest3f83'}, limit=15000)
    assert bot.flag('eh_talkedToGol') and 'gathertc95' in bot.me().quests()


def hub_katone(bot):
    bot.exit('setEntra28ce', 'khathuun', limit=60000)


def katone_trinket(bot):
    bot.collect('trinketpart', limit=60000)


def katone_terrace(bot):
    """The upper door leads to a terrace of the town, which has no other way up: its stairs are lowered from above."""
    bot.exit('setEntrae878', 'elfhub', limit=60000)


def terrace_trinket(bot):
    bot.collect('trinketpart')


def terrace_kattwo(bot):
    bot.exit('setEntra23cf', 'khathuun', limit=30000)


def kattwo_trinkets(bot):
    bot.collect('trinketpart', limit=60000)


def kattwo_hub(bot):
    bot.exit('setEntra2e95', 'elfhub', limit=60000)


def hub_katnn(bot):
    bot.exit('setEntrac08b', 'khathuun', limit=60000)


def katnn_trinket(bot):
    bot.collect('trinketpart', limit=60000)


def katnn_north(bot):
    down = bot.find(kind='PushTrigger', tag=('action', 'setEntra78da'))[0]
    bot.goto(down.x, down.y, None, 400.0, limit=30000)
    # The way down lies in a pit with rims, open on one side; which side differs from game to game.
    x, y, _ = bot.stairs(down.x, down.y, down.z)
    bot.goto(x, y, None, 20.0, limit=30000)
    bot.exit('setEntra78da', 'elfhubn', limit=60000)


def north_trinket(bot):
    bot.collect('trinketpart', limit=30000)


def north_katne(bot):
    bot.exit('setEntra286f', 'khathuun', limit=30000)


def katne_trinket(bot):
    bot.collect('trinketpart', limit=60000)


def katne_hub(bot):
    """Out on the other terrace, whose stairs are lowered the same way."""
    bot.exit('setEntra1962', 'elfhub', limit=60000)
    lower_stairs(bot)


def hub_shard(bot):
    """Gol makes the first shard out of the seven trinkets."""
    bot.talk(bot.find(name='gol')[0], wanted={'setvdf3a'}, limit=30000)
    assert bot.flag('eh_finishedGolQuest') and bot.look() and bot.has('godpart')


def hub_arena(bot):
    bot.enter(trigger(bot, 'if187'), limit=15000)
    bot.await_flag('eh_seenDoors')
    door = trigger(bot, 'ifdbe3')
    bot.goto(door.x, door.y, None, 10.0, limit=15000,
             until=lambda: bot.snapshot.level() != 'elfhub' or bot.snapshot.busy() == 'loading')
    bot.travel('arena1', left=True)


def arena_beast(bot):
    """Dark elves, orcs, then the beast with the second shard."""
    bot.hunt(lambda: bot.flag('eh_killedBeast'), limit=60000)
    assert bot.look() and bot.has('godpart2')


def arena_hub(bot):
    bot.exit('setEntra9711', 'elfhub')


def hub_garden(bot):
    bot.use('callScri1d9f')
    bot.await_flag('eh_opendhate')
    bot.exit('newWorld35ce', 'garden')


def garden_walk(bot):
    # Between the hedges, which stand differently from game to game.
    bot.goto(1110, -1130, None, 60.0, limit=15000)
    bot.thread(630, -2490)
    # Down into the sunken pond, out over its north end and along its west bank. The ghouls would lure the player off the ledge.
    bot.guard = 0
    bot.walk([(352, -2523), (344, -2263), (-408, -2224), (-731, -2315)], limit=4000)
    bot.goto(-755, -2315, None, 40.0, limit=15000)
    bot.walk([(-712, -1968), (-712, -1500), (-702, -874), (-1150, -874), (-1150, -1588), (-1260, -1616), (-1309, -1925), (-1306, -2177),
              (-1289, -2462), (-1160, -2826)], limit=4000)
    # Past the second basin along the south wall; that ledge starts at its far west end.
    bot.goto(-3392, -5017, 0, 40.0, limit=20000)
    bot.walk([(-3464, -5216), (-3410, -5370), (-2937, -5400), (-2697, -5440), (-2456, -5545), (-2143, -5620), (-1858, -5605),
              (-1494, -5490)], limit=4000)


def garden_fall(bot):
    """The fall to the Plane of Hate: Act V."""
    # The points below fit one of the layouts the game puts together; in another the route points must do.
    if any(math.hypot(node[0] + 755, node[1] + 2315) < 50 for node in bot.look().route_nodes().values()):
        garden_walk(bot)
    way = trigger(bot, 'callScri19ac')
    bot.goto(way.x, way.y, None, 10.0, limit=60000,
             until=lambda: bot.flag('whichAct') == 5 or bot.snapshot.busy() == 'cutscene')
    bot.travel('airhub', limit=9000) if bot.snapshot.level() != 'airhub' else bot.settle()
    assert bot.flag('whichAct') == 5, bot.snapshot.flags()


STEPS = [hub_gol, hub_katone, katone_trinket, katone_terrace, terrace_trinket, terrace_kattwo, kattwo_trinkets,
         kattwo_hub, hub_katnn, katnn_trinket, katnn_north, north_trinket, north_katne, katne_trinket, katne_hub,
         hub_shard, hub_arena,
         arena_beast, arena_hub, hub_garden, garden_fall]

if __name__ == '__main__':
    play(__doc__, 'act4', STEPS, begin=True)
