#!/usr/bin/env python3
"""Plays Act III from save state to save state: act3.py STATES_DIR --begin STATE [--from N] [--to N].

Needs CON_DRIVE_EXE, CON_DRIVE_ELF and CON_DRIVE_ISO. Begins on the beach of Act III, where act2.py ends. Every step
saves STATES_DIR/act3_<n>_<step>.state, so a run can be taken up at any step."""
import math
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from con_bot import Stuck  # noqa: E402
from con_route import play  # noqa: E402


def trigger(bot, script):
    return bot.find(kind='Trigger', tag=('t', script))[0]


def beach_davel(bot):
    if not bot.flag('bh_talkedtoDavel'):
        bot.talk(bot.find(name='davel')[0], wanted={'setvce93'})
    assert {'obtaint78ae', 'explore451d'} <= set(bot.me().quests())


def beach_caves(bot):
    bot.exit('newWorld8e12', 'islcaves')


def caves_rondo(bot):
    """Rondo's warning starts the ambush."""
    bot.enter(trigger(bot, 'callScriabde'), limit=30000)
    bot.talk(bot.find(name='rondo')[0], wanted={'callScric1b9'}, limit=15000)
    bot.await_flag('is_gotwarned')
    bot.hunt(lambda: bot.flag('is_savedRondo'), match=lambda monster: monster.name == 'darkelf')
    bot.release(120)
    bot.settle()
    assert 'findlazecc2' in bot.me().quests()


def caves_portal(bot):
    bot.gate('kerriel')
    assert 'explore451d' not in bot.me().quests()


# The ledge between the rocks and the sea at Kerriel's, from the north beach to the rock, counted from the rock's trigger.
LEDGE = [(-14, 1592), (-26, 1452), (-24, 1292), (51, 1255), (76, 1232), (86, 1172), (86, 852), (92, 801), (195, 746), (195, 681), (86, 618),
         (66, 387)]


def kerriel_way(bot, points):
    """Points counted from the rock, on the map: the whole island is turned by quarters, differently in each game."""
    rock, beach = trigger(bot, 'callScri5fe6'), trigger(bot, 'callScri209a')
    x, y = beach.x - rock.x, beach.y - rock.y  # (-285, 1436) as the points were measured
    for _ in range(4):
        if math.hypot(x + 285, y - 1436) < 60:
            return [(rock.x + px, rock.y + py) for px, py in points]
        x, y, points = y, -x, [(-py, px) for px, py in points]
    raise AssertionError(f'the beach is at ({x:.0f}, {y:.0f}) from the rock')


def kerriel_meet(bot):
    """Along the ledge between the rocks and the sea, down from the north beach."""
    rock = trigger(bot, 'callScri5fe6')
    beach, *ledge = kerriel_way(bot, LEDGE)
    bot.goto(*beach, None, 40.0, limit=15000)
    bot.walk(ledge)
    bot.enter(rock, limit=15000)
    bot.await_flag('ki_metKerriel')
    assert 'findacd51d' in bot.me().quests()


def kerriel_beach(bot):
    bot.gate('beachhub')


def beach_shell(bot):
    """Babik, home from the island, has the shell Kerriel asks for."""
    bot.talk(bot.find(name='g_naviga')[0], wanted={'if3411'}, limit=15000)
    assert bot.look() and bot.has('shell')


def beach_kerriel(bot):
    bot.walk([(2244, 2008), (1426, 1998)], limit=4000)  # back the way the player came, clear of the water
    bot.gate('kerriel', down=1)


def kerriel_blessing(bot):
    bot.talk(bot.find(name='mermaid')[0], wanted={'callScric037'}, limit=15000)
    bot.await_flag('ki_gotblessing')
    assert 'findacd51d' not in bot.me().quests() and not bot.has('shell')


def kerriel_caves(bot):
    bot.exit('newWorldea33', 'islcaves', limit=30000)


def caves_island(bot):
    bot.exit('newWorld557', 'island2', limit=60000)


def island_babik(bot):
    bot.enter(trigger(bot, 'callScri3a3c'), limit=15000, dialog={'callScri4924'})
    assert 'killthe4646' in bot.me().quests()


def island_slavers(bot):
    bot.hunt(lambda: bot.flag('is_islandclean'), match=lambda monster: monster.name == 'slaver', limit=60000)


def island_cave1(bot):
    bot.exit('newWorldff72', 'islcaves')


def cave1_slavers(bot):
    # The counter: the level sets is_cave4clean only when it is entered again.
    bot.hunt(lambda: bot.flag('is_slaver4count') == 12 or bot.flag('is_killedAllSlavers'),
             match=lambda monster: monster.name == 'slaver4', limit=90000)


def cave1_island(bot):
    bot.exit('newWorld557', 'island2', limit=60000)


def island_cave2(bot):
    bot.exit('newWorldf626', 'islcaves')


def cave2_slavers(bot):
    bot.hunt(lambda: bot.flag('is_slaver2count') == 9 or bot.flag('is_killedAllSlavers'),
             match=lambda monster: monster.name == 'slaver2', limit=90000)


def cave2_island(bot):
    bot.exit('newWorld557', 'island2', limit=60000)


def island_freed(bot):
    """Babik gives the key to Lazlo's cell."""
    bot.await_flag('is_killedAllSlavers')
    assert 'killthe4646' not in bot.me().quests()
    bot.talk(bot.find(name='g_naviga')[0], wanted={'callScri9f12'}, limit=15000)
    bot.await_flag('is_babikHome')
    assert bot.look() and bot.has('cellkey')


def island_caves(bot):
    bot.exit('newWorldb1f9', 'islcaves')


def caves_kerriel(bot):
    bot.exit('newWorld4af3', 'kerriel', limit=60000)


def kerriel_ocean(bot):
    bot.walk(kerriel_way(bot, [(174, 360)] + LEDGE[::-1]), limit=4000)
    bot.exit('newWorld79ba', 'oceanc1')


def ocean_desert(bot):
    bot.gate('desert')


def desert_mormaz(bot):
    bot.exit('newWorld2611', 'des2', limit=60000)


def mormaz_meet(bot):
    """The mummy king wants the braziers of the temple put out and gives his heart for it."""
    bot.enter(trigger(bot, 'callScri9578'), limit=60000)
    bot.await_flag('mt_metMormaz')
    assert 'extinguief41' in bot.me().quests() and bot.has('heart')


def mormaz_desert(bot):
    bot.exit('newWorlda327', 'desert', limit=60000)


def desert_grass(bot):
    bot.gate('grass')


def grass_temple(bot):
    bot.await_flag('gs_seenFiriona')
    # The portal stands on a plateau whose only way up is at its west end.
    bot.goto(343, 401, 71, 40.0, limit=20000)
    # The level is put together at random and not every layout has route points along the plateau.
    portal = next(o for o in bot.find(kind='JumpGate') if o.tags.get('destination') == 'des1')
    try:
        bot.thread(portal.x, portal.y)
    except Stuck:  # so it ends when the portal takes the player along too
        if bot.look().level() == 'grass' and bot.snapshot.busy() != 'loading':
            return bot.gate('des1')
    bot.travel('des1', left=True)


def temple_braziers(bot):
    """Puts out all braziers, the nearest first."""
    out = set()
    while not bot.flag('st_UnlockedTemple'):
        me = bot.me()
        left = [o for o in bot.find(kind='AutoPropLP') if o.pokeable and (round(o.x), round(o.y)) not in out]
        assert left, f'all {len(out)} braziers are out, but the temple is locked'
        brazier = min(left, key=lambda o: math.dist((o.x, o.y), (me.x, me.y)))
        bot.poke(brazier, limit=30000)
        bot.release(20)
        bot.settle()
        out.add((round(brazier.x), round(brazier.y)))
    assert 'extinguief41' not in bot.me().quests()


def temple_desert(bot):
    bot.exit('newWorlda327', 'desert', limit=60000)


def desert_mormaz_again(bot):
    # Around the gate to the Grasslands: it stands on the road and takes whoever touches it. The level is put together
    # at random, so the way round is measured from the gate.
    gate = next(o for o in bot.find(kind='JumpGate') if o.tags.get('destination') == 'grass')
    bot.goto(gate.x - 321, gate.y + 225, None, 60.0, limit=20000)
    bot.walk([(gate.x - 301, gate.y + 15), (gate.x - 271, gate.y - 225), (gate.x + 15, gate.y - 821)])
    bot.exit('newWorld2611', 'des2', limit=60000)


def mormaz_fight(bot):
    bot.talk(bot.find(name='mumyking')[0], wanted={'callScria158'}, limit=60000)
    bot.hunt(lambda: bot.flag('mt_killedMormaz'), match=lambda monster: monster.name == 'mumyking', limit=60000)


def mormaz_clouds(bot):
    bot.release(60)
    bot.settle()
    # The door behind the throne opens by hand.
    bot.goto(1080, 8030, 0, 30.0, limit=6000)
    bot.poke(next(o for o in bot.find(kind='AutoProp') if o.tags.get('lumpname') == 'desanim'))
    bot.walk([(1083, 8230)])
    bot.gate('cloudt')


def clouds_giant(bot):
    bot.enter(trigger(bot, 'callScri9391'), limit=60000)
    bot.hunt(lambda: bot.flag('ct_killedGiant'), match=lambda monster: monster.name == 'giant', limit=60000)


def clouds_lazlo(bot):
    """Lazlo walks to the portal after the player has opened the cell with the key Babik gave (`island_freed`)."""
    bot.release(300)  # he still walks through his cell after the scene with the giant
    bot.settle()
    bot.talk(bot.find(name='lazlo')[0], wanted={'setv79e4', 'setvc79b', 'followPae3c7'}, limit=30000)
    end = bot.game.frame + 30000
    while not bot.flag('ct_LazloAtPortal') and bot.game.frame < end:  # he stands still when the player is far away
        lazlo = bot.find(name='lazlo')[0]
        bot.goto(lazlo.x, lazlo.y, lazlo.z, 80.0, limit=6000)
        bot.release(30)
        bot.settle()
    assert bot.flag('ct_LazloAtPortal')


def clouds_sea(bot):
    bot.gate('frozesea')


def sea_raft(bot):
    bot.await_flag('fs_onRaftQuest')
    while not bot.flag('fs_fullraft'):
        me = bot.me()
        parts = [o for o in bot.find(kind='ItemProp') if o.tags.get('item', '').startswith('raftpart')]
        bot.poke(min(parts, key=lambda o: math.dist((o.x, o.y), (me.x, me.y))), limit=60000)
        bot.release(30)
        bot.settle()


def sea_lazlo(bot):
    bot.talk(bot.find(name='lazlo')[0], wanted={'changeSw7a26'}, limit=60000)
    bot.await_flag('fs_lazloHome')


def sea_heights(bot):
    bot.enter(trigger(bot, 'newWorld1f16'), limit=15000)
    bot.travel('bronzeht', left=True)


def heights_raft(bot):
    bot.enter(trigger(bot, 'callScri1ec7'), limit=60000)
    bot.await_flag('bh_builtraft')
    bot.settle()
    bot.use('callScri172b')
    bot.travel('ocefloor')


def floor_ocean(bot):
    # The way down lies in a wide pit with steep rims, and rocks close some of the slopes into it: try each in turn.
    down = bot.find(kind='PushTrigger', tag=('action', 'newWorld7cc4'))[0]
    nodes = bot.snapshot.route_nodes()
    deep = {i for i, node in nodes.items() if abs(node[2] - down.z) < 45}
    # The floor has other hollows as deep: only the one around the exit counts.
    inside, edge = set(), [min(deep, key=lambda i: math.dist(nodes[i][:2], (down.x, down.y)))]
    while edge:
        i = edge.pop()
        inside.add(i)
        edge += [j for j in deep - inside if j in nodes[i][3] or i in nodes[j][3]]
    slopes = [(nodes[i], nodes[j]) for i in nodes if i not in inside for j in nodes[i][3] if j in inside]
    for top, foot in slopes:
        bot.goto(*top[:3], limit=30000)
        try:
            bot.walk([foot[:2]], limit=1500)
            break
        except Stuck as error:
            bot.log(f'  no way down here: {error}')
    bot.exit('newWorld7cc4', 'oceanc2', limit=60000)


def ocean_monster(bot):
    """The sea monster carries the horn."""
    bot.hunt(lambda: not [o for o in bot.find(kind='SeaMonster') if o.monster],
             match=lambda monster: monster.kind == 'SeaMonster', limit=60000)
    bot.collect('horn')


def ocean_beach(bot):
    """With the horn, Davel's scene starts on arrival, and it can end in Act IV before the player gets control."""
    bot.gate('')
    assert bot.look().level() in ('beachhub', 'elfhub')


def beach_true_davel(bot):
    """Davel shows who he is, and Act IV begins. The walls of the porch are not in the route points."""
    if bot.look().level() == 'elfhub':
        return
    bot.goto(72, 4900, None, 40.0, limit=30000)
    bot.walk([(72, 5000), (72, 5800), (100, 6850), (100, 6980), (-20, 6990)])
    bot.talk(bot.find(name='davel')[0], wanted={'removeQu4c76'}, limit=15000)
    bot.travel('elfhub', limit=30000) if bot.look().level() != 'elfhub' else bot.settle()


STEPS = [beach_davel, beach_caves, caves_rondo, caves_portal, kerriel_meet, kerriel_caves, caves_island, island_babik,
         island_slavers, island_cave1, cave1_slavers, cave1_island, island_cave2, cave2_slavers, cave2_island,
         island_freed, island_caves, caves_kerriel, kerriel_beach, beach_shell, beach_kerriel,
         kerriel_blessing, kerriel_ocean, ocean_desert, desert_mormaz, mormaz_meet, mormaz_desert,
         desert_grass, grass_temple, temple_braziers, temple_desert, desert_mormaz_again, mormaz_fight,
         mormaz_clouds, clouds_giant, clouds_lazlo, clouds_sea, sea_raft, sea_lazlo, sea_heights, heights_raft,
         floor_ocean, ocean_monster, ocean_beach, beach_true_davel]

if __name__ == '__main__':
    play(__doc__, 'act3', STEPS, begin=True)
