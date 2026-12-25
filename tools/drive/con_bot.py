"""A bot that plays Champions of Norrath through con_drive: walks along the game's own routes, fights, talks, uses
exits. It reads the game's memory and answers with pad input only (plus the game's route and floor queries)."""
import atexit
import heapq
import math
import os
import random
import struct

import con_game as G

STEP = 6


SELECT_MODE, SELECT_PLAYER, NAME_LENGTH = 0x486CF8, 0x486CF0, 0x486D10  # playerSelectionTask's globals
ABILITIES, NAME = 3, 4  # two of its screens; race, appearance and class take one CROSS each
SCREEN = G.GP - 0x2E50
MAIN_CURSOR, MULTIPLAYER_ROW, OPTIONS_ROW = 0x428744, 0x4286F0, 0x428710  # con_menu.cpp gives both rows Options' key
EVERYONE, SELECT_FADING = 9, 0x486D88  # a party's mode, in which runtime/con_race_class.cpp has a panel per player


def panel_presses(slot):
    """What `slot` presses on its panel: the other sex, a class of its own, 20 points in an ability, a name of its own."""
    return (['DOWN', 'RIGHT', 'CROSS'] + ['DOWN'] * slot + ['CROSS'] + ['DOWN'] * slot + ['RIGHT'] * 20 + ['CROSS']
            + ['RIGHT'] * slot + ['CROSS'] * 3 + ['UP'] + ['RIGHT'] * (2 - slot // 3) + ['CROSS'])


def press_panels(game, count):
    """Every player on their own panel at the same time, each at their own place in it."""
    lists = [panel_presses(slot) for slot in range(count)]
    for step in range(max(map(len, lists))):
        for slot, presses in enumerate(lists):
            game.pad(*presses[step:step + 1], player=slot)
        game.run(4)
        for slot in range(count):
            game.pad(player=slot)
        game.run(4)


def tap(game, count, button, after):
    for slot in range(count):
        game.pad(button, player=slot)
    game.run(6)
    for slot in range(count):
        game.pad(player=slot)
    game.run(after)


def make_characters(game, count, over):
    """From the new game's intro or its selection level through the selection screens, until over()."""
    spent = set()
    for n in range(80 * count + 80):
        if over():
            break
        level = game.text(G.LEVEL_NAME)
        if level != 'kelsel2':
            tap(game, count, 'START' if level == 'kelsel' and n % 2 else 'CROSS', 60 if level == 'kelsel' else 114)  # START skips the scene
            continue
        assert game.u32(G.PLAYER_COUNT) == count, 'player count menu'
        mode, player = game.u32(SELECT_MODE), game.u32(SELECT_PLAYER)
        if mode == EVERYONE:
            if not game.read(SELECT_FADING, 1)[0]:
                press_panels(game, count)
            game.run(60)
            continue
        if mode == ABILITIES and player not in spent:
            game.run(60)
            for _ in range(24):
                tap(game, count, 'RIGHT', 12)
            spent.add(player)
        elif mode == NAME and not game.u32(NAME_LENGTH):
            game.run(60)
            for button in ['CROSS'] * 3 + ['DOWN'] * 6 + ['RIGHT'] * 5:  # three letters (an empty name is refused), then Done
                tap(game, count, button, 20)
        tap(game, count, 'CROSS', 60)
    assert over(), (game.text(G.LEVEL_NAME), game.u32(SELECT_MODE))


def on_title(game):
    return game.u32(SCREEN) == 0 and game.u32(MULTIPLAYER_ROW) == game.u32(OPTIONS_ROW) != 0


def to_title(game, least=4):
    """From the pictures at boot to the main menu, with the first pad alone. It comes sooner (`least` 2) with a save on the card."""
    for n in range(12):
        if n >= least and on_title(game):
            break
        game.press('CROSS' if n % 2 else 'START', 6, 114)
    assert on_title(game), 'no title screen'


def multiplayer_page(game):
    """From the main menu to Local Co-op, the first row of the Multiplayer page."""
    while game.u32(MAIN_CURSOR) & 127 != 1:
        game.press('DOWN', 6, 30)
    game.press('CROSS', 6, 60)


def create_party(game, count):
    """From boot: a new game for `count` players, each made on the selection screens, into Kelethin."""
    tap(game, count, (), 354)  # a press on frame 301 lands on a screen change and is lost
    to_title(game)
    if count > 1:
        multiplayer_page(game)
        game.press('CROSS', 6, 60)  # Local Co-op, on Two Players
        for _ in range(count - 2):
            game.press('DOWN', 6, 60)
    game.press('CROSS', 6, 200)  # or Singleplayer
    make_characters(game, count, lambda: game.text(G.LEVEL_NAME) == 'kelethin')


class Stuck(Exception):
    pass


class Bot:
    def __init__(self, game, elf, run_dir, log=print):
        self.game, self.log = game, log
        self.classes = G.class_names(elf)
        fast = '/dev/shm' if os.path.isdir('/dev/shm') else run_dir  # memory, not the disk: written every few frames
        self.snapshot_path = os.path.join(fast, f'con_ram_{os.getpid()}.bin')
        atexit.register(lambda: os.path.exists(self.snapshot_path) and os.remove(self.snapshot_path))
        self.random = random.Random(1)
        self.snapshot, self.level = None, None
        self.guard = 160  # goto fights what comes this close; less where a nest never runs dry
        self.avoid, self.spared, self.fetched, self.clock, self.blockers = {}, set(), {}, 0, None
        self.look()

    def look(self):
        self.game.dump(self.snapshot_path)
        with open(self.snapshot_path, 'rb') as file:
            self.snapshot = G.Snapshot(file.read(), self.classes)
        clock = self.snapshot.clock()
        if self.snapshot.level() != self.level or clock < self.clock:
            self.avoid, self.spared, self.fetched, self.ground = {}, set(), {}, {}
            self.level = self.snapshot.level()
        self.clock = clock
        self.blockers = None
        return self.snapshot

    def me(self):
        return self.snapshot.players()[0]

    def flag(self, name):
        return self.snapshot.flags().get(name.lower(), 0)

    def find(self, kind=None, name=None, placed=None, tag=None, near=None):
        """Objects by class, `name=` tag, placed class name or (key, value) tag, nearest first."""
        me = self.me()
        x, y = near or (me.x, me.y)
        out = [o for o in self.snapshot.objects()
               if (kind is None or o.kind == kind) and (name is None or o.name == name)
               and (placed is None or o.placed == placed)
               and (tag is None or (o.tags.get(tag[0]) is not None and (tag[1] is None or o.tags.get(tag[0]) == tag[1])))]
        return sorted(out, key=lambda o: o.distance(x, y))

    def survey(self):
        """What a route's author needs to know of the level: the story state, then exits, triggers, NPCs and named
        or scripted objects, nearest first (at most two of a kind with the same tags)."""
        snapshot, me = self.snapshot, self.me()
        yield f'level {snapshot.level()} at ({me.x:.0f}, {me.y:.0f}, {me.z:.0f}), character level {me.level}'
        yield f'flags {snapshot.flags()}'
        yield f'quests {me.quests()}'
        told, seen = ('t', 'action', 'action1', 'key', 'name', 'level', 'icon', 'message', 'deathscript', 'initscript'), {}
        for thing in sorted(snapshot.objects(), key=lambda o: o.distance(me.x, me.y)):
            tags = {key: value for key, value in thing.tags.items() if key in told}
            if thing.kind in ('PushTrigger', 'Trigger', 'NPC', 'JumpGate') or 'name' in tags or 'deathscript' in tags:
                seen[thing.kind, str(tags)] = seen.get((thing.kind, str(tags)), 0) + 1
                if seen[thing.kind, str(tags)] <= 2:
                    yield f'  {thing.kind} {thing.placed} ({thing.x:.0f}, {thing.y:.0f}, {thing.z:.0f}) {tags}'

    def release(self, frames=1):
        self.game.pad()
        self.game.run(frames)

    def wait(self, frames):
        self.game.run(frames)
        return frames

    def tap(self, button, hold=4, after=8):
        self.game.pad(button)
        self.game.run(hold)
        self.game.pad()
        self.game.run(after)

    def settle(self, limit=3600, dialog=None):
        """Runs until the player has control: skips cutscenes, waits for loads, answers dialogs."""
        waited = 0
        while waited < limit:
            busy = self.look().busy()
            if not busy:
                return
            waited += self.pass_(busy, dialog)
        raise Stuck(f'no control after {limit} frames: {self.snapshot.busy()}')

    def pass_(self, busy, dialog=None):
        """One step through what holds the player: skips a cutscene, answers a dialog, confirms a message, leaves a
        shop, waits for a load. Returns the frames it took."""
        if busy == 'cutscene':
            self.tap('START', 4, 20)
            return 24
        if busy == 'dialog':
            self.answer(dialog)
            return 12
        if busy == 'message':
            self.tap('CROSS', 4, 20)
            return 24
        if busy == 'shop':
            self.tap('CIRCLE', 4, 20)
            return 24
        self.game.run(30)
        return 30

    def answer(self, wanted=None):
        """One step of a dialog: confirms the text, or picks the reply whose script is in `wanted` (else the first
        reply that runs a script, else the first)."""
        dialog = self.snapshot.dialog()
        if not dialog:
            return
        options = dialog['options']
        if not options:
            self.tap('CROSS', 4, 8)
            return
        choice = next((i for i, script in enumerate(options) if wanted and script in wanted), None)
        if choice is None:
            choice = next((i for i, script in enumerate(options) if script), 0)
        if dialog['index'] != choice:
            self.tap('DOWN' if dialog['index'] < choice else 'UP', 3, 6)
            return
        me = self.me()
        self.log(f'  reply {choice} of {options} at ({me.x:.0f}, {me.y:.0f})')
        self.tap('CROSS', 4, 8)

    def route(self, x, y, z=None, close=24.0):
        me = self.me()
        game, buffer = self.game, me.object + 0x244
        game.write(buffer, struct.pack('<2i', 0x5A5A5A5A, 0x5A5A5A5A))
        game.call(G.PLOT_ROUTE, self.snapshot.u32(G.WORLD), struct.pack('<3f', me.x, me.y, me.z),
                  struct.pack('<3f', x, y, me.z if z is None else z), me.object, buffer, 16, float(close))
        for _ in range(20):
            points = struct.unpack('<32i', game.read(buffer, 128))
            if points[0] != 0x5A5A5A5A:
                break
            game.run(2)
        else:
            return []
        out = []
        for i in range(0, 32, 2):
            if points[i] == -1 and points[i + 1] == -1:
                break
            out.append((float(points[i]), float(points[i + 1])))
        return out

    def floor_at(self, x, y, z=None):
        """The height of the floor to stand on near (x, y, z), from the route lattice: an object's own z can be a
        ladder's foot or a box in the air. Without z, the floor of the nearest route point."""
        nodes = self.snapshot.route_nodes().values()
        weight = 0 if z is None else 4
        best = min(nodes, key=lambda n: math.hypot(n[0] - x, n[1] - y) + weight * abs(n[2] - (z or 0)), default=None)
        if best is None or math.hypot(best[0] - x, best[1] - y) > 700:
            return z
        return best[2]

    def game_path(self, x, y, z=None, close=24.0):
        """The game's own route to (x, y), whole: a long one comes back without its beginning, which is asked for in
        turn. [] when the game finds none."""
        points = self.route(x, y, z, close)
        for _ in range(8):
            self.look()
            me = self.me()
            if not points:
                return []
            if math.hypot(points[0][0] - me.x, points[0][1] - me.y) < 80:
                return points
            head = self.route(points[0][0], points[0][1], self.floor_at(points[0][0], points[0][1]))
            if not head:
                return []
            points = head + points
        return []

    def blocked(self, ax, ay, bx, by, short=0.0):
        """Whether the straight walk from a to b crosses a Blocker: the collision circles of scenery put there at run
        time (a catapult, a story gate), which the route lattice does not know. With `short`, b is an object to walk
        up to: the walk stops that far from it, and the blockers that are part of it do not count."""
        if self.blockers is None:
            self.blockers = [(o.x, o.y, o.radius + 14.0) for o in self.snapshot.objects() if o.kind == 'Blocker' and o.radius > 0]
        dx, dy = bx - ax, by - ay
        length = math.hypot(dx, dy)
        if length <= short:
            return False
        reach = (length - short) / length
        for cx, cy, radius in self.blockers:
            if short and math.hypot(cx - bx, cy - by) < 90:
                continue
            along = max(0.0, min(reach, ((cx - ax) * dx + (cy - ay) * dy) / (length * length)))
            if math.hypot(ax + dx * along - cx, ay + dy * along - cy) < radius:
                return True
        return False

    def lattice_path(self, x, y, z=None, close=24.0):
        """The way to (x, y) along the level's route lattice, ending at (x, y); [] when there is none."""
        me = self.me()
        z = me.z if z is None else z
        nodes, joins = self.bridged(self.snapshot.route_nodes(), self.level_ground)

        def near(px, py, pz, short):
            nearest = heapq.nsmallest(12, ((math.hypot(n[0] - px, n[1] - py) + 4 * abs(n[2] - pz), i)
                                          for i, n in nodes.items()))
            return sorted((dist + max(0, dist - 200) * 12 + self.avoid.get(i, 0)
                           + (3000 if self.blocked(*nodes[i][:2], px, py, short) else 0), i)
                          for dist, i in nearest)[:5]

        goals = {index: cost for cost, index in near(x, y, z, close + 40.0)}
        queue = [(cost + (0 if self.level_ground((me.x, me.y, me.z), nodes[index]) else 20000), index, -1)
                 for cost, index in near(me.x, me.y, me.z, 0.0)]
        heapq.heapify(queue)
        came, best, end = {}, None, None
        while queue:
            cost, index, previous = heapq.heappop(queue)
            if index in came:
                continue
            came[index] = previous
            if index in goals and (best is None or cost + goals[index] < best):
                best, end = cost + goals[index], index
            if best is not None and cost > best:
                break
            node = nodes[index]
            for link in node[3]:
                if link not in came:
                    step = math.hypot(nodes[link][0] - node[0], nodes[link][1] - node[1]) + self.avoid.get(link, 0)
                    step += joins.get((index, link), 0)
                    if self.blocked(node[0], node[1], nodes[link][0], nodes[link][1]):
                        step += 3000
                    heapq.heappush(queue, (cost + step, link, index))
        direct = math.hypot(x - me.x, y - me.y) + (3000 if self.blocked(me.x, me.y, x, y, close + 40.0) else 0)
        if end is not None and direct < 280 and direct <= best and abs(z - me.z) < 55:
            return [(float(x), float(y))]
        if end is None:
            return []
        out = []
        while end != -1:
            out.append((nodes[end][0], nodes[end][1]))
            end = came[end]
        out.reverse()
        if len(out) > 1 and math.hypot(out[0][0] - me.x, out[0][1] - me.y) < 60:
            out.pop(0)
        return out + [(float(x), float(y))]

    @staticmethod
    def bridged(nodes, clear=None):
        """The lattice with its separate parts joined at their closest points: the game links only what it can check
        as passable, and a level can be walked across such a gap. Also returns the joins and what to add to their length:
        a spiral's rings lie close together, so a join not needed to connect the parts costs more than going around, and one that
        is not `clear` is the last choice."""
        part, parts, joins = {}, [], {}
        for start in nodes:
            if start in part:
                continue
            part[start], members, stack = len(parts), [start], [start]
            while stack:
                for link in nodes[stack.pop()][3]:
                    if link not in part:
                        part[link] = len(parts)
                        members.append(link)
                        stack.append(link)
            parts.append(members)
        gaps = []
        for first in range(len(parts)):
            for second in range(first + 1, len(parts)):
                # Height counts four times: the join is level ground, not the ledge above a pit.
                gap, a, b = min((math.hypot(nodes[i][0] - nodes[j][0], nodes[i][1] - nodes[j][1])
                                 + 4 * abs(nodes[i][2] - nodes[j][2]), i, j)
                                for i in parts[first] for j in parts[second])
                if clear and (gap > 1500 or not clear(nodes[a], nodes[b])):
                    gap += 3000
                gaps.append((gap, a, b))
        for gap, a, b in sorted(gaps):
            if gap >= 1500 and part[a] == part[b]:
                continue
            nodes[a][3].append(b)
            nodes[b][3].append(a)
            joins[a, b] = joins[b, a] = 2 * gap if part[a] != part[b] else 20000
            if part[a] != part[b]:
                first, second = part[a], part[b]
                for index in parts[second]:
                    part[index] = first
                parts[first].extend(parts[second])
                parts[second].clear()
        return nodes, joins

    def plan(self, x, y, z=None, close=24.0, lattice=False):
        """Waypoints to (x, y): the game's own route, or (when it has none, or `lattice` asks) the route lattice."""
        if not lattice:
            points = self.game_path(x, y, z, close)
            if points:
                while len(points) > 1 and math.hypot(points[-1][0] - x, points[-1][1] - y) < close + 40.0:
                    points.pop()
                if not any(self.blocked(*a, *b) for a, b in zip(points, points[1:])):
                    if not self.blocked(*points[-1], x, y, close + 40.0):
                        return points + [(float(x), float(y))]
        return self.lattice_path(x, y, z, close)

    def height(self, x, y, z):
        """The floor under (x, y), looked for from a step above z."""
        key = round(x), round(y), round(z / 36)
        if key not in self.ground:
            spot = struct.pack('<3f', x, y, z + 36)
            self.game.pad()
            self.ground[key] = self.game.call(G.FIND_HEIGHT, self.snapshot.u32(G.WORLD), spot, 6.0)[1]
        return self.ground[key]

    def level_ground(self, a, b):
        """Whether the straight line between two route points runs over a floor, not through a wall."""
        steps = max(2, int(math.dist(a[:2], b[:2]) / 40))
        z = a[2]
        for n in range(1, steps):
            x, y = (p + (q - p) * n / steps for p, q in zip(a[:2], b[:2]))
            floor = self.height(x, y, z)
            if abs(floor - z) > 40:
                return False
            z = floor
        return abs(b[2] - z) <= 40

    def ground_path(self, x, y, limit=1500):
        """Fill a gap in the route graph with a local search over the game's floor heights."""
        me = self.me()
        start = (round(me.x / 64), round(me.y / 64))
        goal = (round(x / 64), round(y / 64))
        queue, came = [(0, 0, start, None, me.z)], {}
        while queue and len(came) < limit:
            _, cost, at, previous, z = heapq.heappop(queue)
            if at in came:
                continue
            came[at] = previous
            if math.dist(at, goal) <= 1:
                path = []
                while at != start:
                    path.append((at[0] * 64, at[1] * 64))
                    at = came[at]
                return path[::-1]
            for dx, dy in ((1, 0), (0, 1), (-1, 0), (0, -1)):
                point = at[0] + dx, at[1] + dy
                if point in came:
                    continue
                floor = self.height(point[0] * 64, point[1] * 64, z)
                if abs(floor - z) <= 40:
                    heapq.heappush(queue, (cost + 1 + 1.5 * math.dist(point, goal), cost + 1, point, at, floor))
        return []

    def steer(self, x, y, strength=1.0, buttons=()):
        me = self.me()
        lx, ly = G.stick_toward(self.snapshot.camera_yaw(), x - me.x, y - me.y, strength)
        self.game.pad(buttons, lx=lx, ly=ly)

    def monsters(self, within=None, include_spared=False):
        me = self.me()
        out = [o for o in self.snapshot.objects() if o.monster and (include_spared or o.address not in self.spared)
               and (within is None or (o.distance(me.x, me.y) <= within and abs(o.z - me.z) < 150))]
        return sorted(out, key=lambda o: o.distance(me.x, me.y))

    def fight(self, target, limit=600):
        """Attacks one monster until it is dead or gone. One it cannot get to or kill (behind a gate, say) is left
        alone for the rest of the level. Returns the frames it took."""
        spent, closest, since = 0, 10 ** 9, 0
        while spent < limit:
            snapshot = self.look()
            if snapshot.busy():
                self.release()
                return spent
            monster = G.Object(snapshot, target.address)
            if monster.kind != target.kind or not monster.monster:
                self.release()
                return spent
            me = self.me()
            distance = monster.distance(me.x, me.y)
            if distance > max(70, monster.radius + 32):
                if distance < closest - 10:
                    closest, since = distance, spent
                elif spent - since > 150:
                    break
                self.steer(monster.x, monster.y)
                self.game.run(4)
                spent += 4
                continue
            self.steer(monster.x, monster.y, 0.6, ['CROSS'])
            self.game.run(4)
            self.steer(monster.x, monster.y, 0.6)
            self.game.run(4)
            spent += 8
        self.spared.add(target.address)
        self.log(f'  leaving {target} alone')
        self.release()
        return spent

    def goto(self, x, y, z=None, radius=40.0, fight=True, limit=7200, dialog=None, until=None, short=0.0):
        """Walks to (x, y), on the floor at height `z` when the level has several. True when there, or when `until()`
        says so; False when it stays stuck within `short` of it. Raises Stuck after `limit` frames."""
        waypoints, planned, spent, stuck, close, told = [], -10 ** 9, 0, 0, 0, 0
        history, trail, target_z, lattice = [], [], z, False
        gaps = set()
        z = self.floor_at(x, y, target_z)
        while spent < limit:
            snapshot = self.look()
            if spent - told >= 600:
                told = spent
                me = self.me()
                self.log(f'  at ({me.x:.0f}, {me.y:.0f}, {me.z:.0f}) toward ({x:.0f}, {y:.0f}), next {waypoints[:2]}')
            if snapshot.busy():
                self.release()
                self.settle(dialog=dialog)
                waypoints, planned = [], -10 ** 9
                continue
            me = self.me()
            if math.hypot(x - me.x, y - me.y) <= radius and (z is None or abs(z - me.z) < 55) or until and until():
                self.release()
                return True
            if close >= 2:
                self.release()
                return False
            if fight:
                near = self.monsters(self.guard)
                if near:
                    spent += self.fight(near[0]) + STEP
                    if spent >= planned:
                        waypoints, planned = [], -10 ** 9
                    history.clear()
                    continue
            history.append((me.x, me.y))
            if not trail or math.hypot(me.x - trail[-1][0], me.y - trail[-1][1]) > 40:
                trail.append((me.x, me.y))
            if len(history) > 8 and math.hypot(me.x - history[-8][0], me.y - history[-8][1]) < 6:
                stuck += 1
                close += math.hypot(x - me.x, y - me.y) <= short
                # A monster given up on earlier may be what stands in the way now.
                self.spared -= {o.address for o in self.monsters(90, include_spared=True)}
                if fight and any(o.kind == 'WebTrap' and o.distance(me.x, me.y) < 120 and abs(o.z - me.z) < 55
                                 for o in snapshot.objects()):
                    spent += self.escape_web(*(waypoints[0] if waypoints else (x, y)))
                elif self.open_door():
                    spent += 40
                elif fight and self.smash(*(waypoints[0] if waypoints else (x, y))):
                    spent += 48
                else:
                    spent += self.back_off(trail, waypoints, stuck)
                if stuck == 6:  # the route points and the lattice lead into something: over the floor itself, once
                    start = self.game.frame
                    try:
                        self.log(f'  over measured floor to ({x:.0f}, {y:.0f})')
                        self.thread(x, y)
                    except Stuck as error:
                        self.log(f'  {error}')
                    spent += self.game.frame - start
                history.clear()
                # The game's own route can lead over a ledge: after a few tries the lattice is asked three times in four.
                waypoints, planned, lattice = [], -10 ** 9, stuck % 4 > 0 if stuck > 4 else not lattice
                continue
            if spent - planned >= 180 or not waypoints:
                z = self.floor_at(x, y, target_z)
                waypoints = self.plan(x, y, z, max(radius - 8, 24.0), lattice)
                planned = spent
                self.look()
                me = self.me()
                reached = [n for n in range(1, min(4, len(waypoints)))
                           if self.passed(me.x, me.y, waypoints[n - 1], waypoints[n])]
                del waypoints[:max(reached, default=0)]
            while waypoints and math.hypot(waypoints[0][0] - me.x, waypoints[0][1] - me.y) < 36:
                waypoints.pop(0)
            tx, ty = waypoints[0] if waypoints else (x, y)
            far = 800 if len(waypoints) > 1 else 150 if not waypoints else math.inf  # no way known: search the ground
            if math.hypot(tx - me.x, ty - me.y) > far and (tx, ty) not in gaps:
                path = self.ground_path(tx, ty)
                self.look()
                if path:
                    waypoints = path + waypoints
                    planned = spent + len(path) * 36
                    continue
                gaps.add((tx, ty))
            self.steer(tx, ty)
            self.game.run(STEP)
            spent += STEP
        self.release()
        raise Stuck(f'did not reach ({x:.0f}, {y:.0f}) in {limit} frames, at ({self.me().x:.0f}, {self.me().y:.0f})')

    @staticmethod
    def passed(x, y, a, b):
        """Whether (x, y) is already on the way from point a to point b, so that going back to a is wasted."""
        dx, dy = b[0] - a[0], b[1] - a[1]
        length = math.hypot(dx, dy)
        if length < 1:
            return True
        along, aside = ((x - a[0]) * dx + (y - a[1]) * dy) / length, ((x - a[0]) * dy - (y - a[1]) * dx) / length
        return 0 < along < length and abs(aside) < 40

    def open_door(self):
        """Opens a closed door within reach. False when there is none."""
        me = self.me()
        for o in self.look().objects():
            if o.kind.startswith('Door') and o.pokeable and o.distance(me.x, me.y) < 110 and \
                    self.snapshot.s32(G.POKE_PROMPT) != 0:
                self.tap('SQUARE', 4, 40)
                self.look()
                return True
        return False

    def smash(self, x, y):
        """Breaks a crate or keg that stands in the way to (x, y). False when there is none."""
        me = self.me()
        ahead = math.atan2(y - me.y, x - me.x)
        for o in self.look().objects():
            if o.tags.get('breakable') and o.distance(me.x, me.y) < 45 + o.radius and abs(o.z - me.z) < 70:
                if math.cos(math.atan2(o.y - me.y, o.x - me.x) - ahead) > 0.3:
                    for _ in range(6):
                        self.steer(o.x, o.y, 0.6, ['CROSS'])
                        self.game.run(4)
                        self.steer(o.x, o.y, 0.6)
                        self.game.run(4)
                    self.look()
                    return True
        return False

    def walk(self, points, limit=1500, until=None, close=36):
        """Walks straight from point to point, where the level has no route points to plan with."""
        for x, y in points:
            end, last, stalls = self.game.frame + limit, None, 0
            while math.hypot(x - self.look().players()[0].x, y - self.me().y) > close:
                me = self.me()
                if until and until():
                    break
                if self.game.frame > end:
                    raise Stuck(f'did not walk to ({x:.0f}, {y:.0f}), at ({me.x:.0f}, {me.y:.0f})')
                if self.snapshot.busy():
                    self.settle()
                    continue
                near = self.monsters(self.guard)
                if near:
                    self.fight(near[0])
                    continue
                angle = math.atan2(y - me.y, x - me.x)
                if last and math.dist(last, (me.x, me.y)) < (6 if close > 16 else 2) and not self.open_door() and not self.smash(x, y):
                    stalls += 1
                    angle += math.pi / 2 if stalls % 2 else -math.pi / 2
                last = me.x, me.y
                self.steer(me.x + 100 * math.cos(angle), me.y + 100 * math.sin(angle))
                self.game.run(16 if close > 16 else 4)
        self.release()

    def thread(self, x, y, step=30, rise=14, limit=4000):
        """Walks to a point over floor measured with the game's own height test. For mazes put together at random,
        where the route points lead through a hedge."""
        world, heights = self.look().u32(G.WORLD), {}

        def height(cell):
            if cell not in heights:
                point = struct.pack('<3f', float(cell[0] * step), float(cell[1] * step), self.me().z + 60)
                heights[cell] = self.game.call(G.FIND_HEIGHT, world, point, 12.0)[1]
            return heights[cell]

        start, goal = ((round(px / step), round(py / step)) for px, py in ((self.me().x, self.me().y), (x, y)))
        cost, came, queue = {start: 0}, {start: None}, [(0, start)]
        while queue:
            _, cell = heapq.heappop(queue)
            if cell == goal:
                break
            around = [(cell[0] + i, cell[1] + j) for i, j in ((1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (1, -1), (-1, 1), (-1, -1))]
            flat = [height(side) > -500 and abs(height(side) - height(cell)) <= rise for side in around]
            for side, level in zip(around[:4], flat):
                if not level:
                    continue
                price = cost[cell] + 1 + 2 * flat.count(False)  # keep off the hedges and round their corners
                if price < cost.get(side, math.inf):
                    cost[side], came[side] = price, cell
                    heapq.heappush(queue, (price + math.dist(side, goal), side))
        else:
            raise Stuck(f'no floor leads to ({x:.0f}, {y:.0f})')
        path = [goal]
        while came[path[-1]]:
            path.append(came[path[-1]])
        self.walk([(cx * step, cy * step) for cx, cy in path[::-1]] + [(x, y)], limit)

    def escape_web(self, x, y):
        for attempt in range(1, 13):
            self.steer(x, y, buttons=['CROSS'])
            self.game.run(9)
            self.game.pad()
            self.game.run(9)
            if self.look().busy():
                break
        return attempt * 18

    def back_off(self, trail, waypoints, count):
        """Out of a spot where the player no longer moves: back along the way it came, or (every third time) off in a
        random direction; the route point it was heading for costs more from now on. Returns the frames it took."""
        me = self.me()
        if waypoints:
            nodes = self.snapshot.route_nodes()
            index = min(nodes, key=lambda i: math.hypot(nodes[i][0] - waypoints[0][0], nodes[i][1] - waypoints[0][1]), default=None)
            if index is not None and math.hypot(nodes[index][0] - waypoints[0][0], nodes[index][1] - waypoints[0][1]) < 40:
                self.avoid[index] = self.avoid.get(index, 0) * 2 + 400  # soon more than any way round
        while trail and math.hypot(trail[-1][0] - me.x, trail[-1][1] - me.y) < 60:
            trail.pop()
        frames = 20 + 10 * min(count, 6)
        if trail and count % 3:
            self.steer(*trail[-1])
        else:
            angle = self.random.uniform(0, 2 * math.pi)
            self.steer(me.x + 100 * math.cos(angle), me.y + 100 * math.sin(angle))
        self.game.run(frames)
        return frames

    def poke(self, target, limit=7200, dialog=None, front=None):
        """Walks to an object and uses it with the action button. `front`: stand on the side the object faces (NPCs).
        An object the first way does not reach (a ladder in a pit) is tried from the route points around it."""
        if front is None:
            front = bool(target.flags & G.CREATURE)
        x, y, reach = target.x, target.y, 46 + target.radius
        if front:
            angle = target.yaw * 2 * math.pi / 65536
            x, y = x + 42 * math.cos(angle), y + 42 * math.sin(angle)

        def ready():
            me = self.me()
            return self.snapshot.s32(G.POKE_PROMPT) != 0 and abs(target.x - me.x) <= reach and abs(target.y - me.y) <= reach

        blockers = [o for o in self.snapshot.objects() if o.kind == 'Blocker' and o.distance(target.x, target.y) < 600]
        nodes = [n for n in self.snapshot.route_nodes().values()
                 if not any(blocker.distance(n[0], n[1]) < blocker.radius + 14 for blocker in blockers)]
        height = self.floor_at(x, y, target.z)
        sides = sorted(nodes, key=lambda n: math.hypot(n[0] - target.x, n[1] - target.y) + 4 * abs(n[2] - height))
        approaches = [None]
        if target.tags.get('icon') == 'ladddown':
            local = [o for o in blockers if o.distance(x, y) < 90]
            if local:
                choices = [(x + dx, y + dy) for dx, dy in [(120, 0), (-120, 0), (0, 120), (0, -120)]]
                px, py = max(choices, key=lambda a: min(o.distance(*a) - o.radius for o in local))
                approaches.insert(0, (px, py, None))
            else:
                stairs = self.stairs(x, y, target.z)
                approaches[0:0] = [stairs] if stairs else []
        for side in approaches + sides[:4] + ['floor']:
            if side == 'floor':  # some layouts have no route points around the object
                self.log(f'  approaching {target} over measured floor')
                try:
                    self.thread(x, y)
                except Stuck as error:
                    self.log(f'  {error}')
                    continue
            elif side is not None:
                self.log(f'  approaching {target} from ({side[0]:.0f}, {side[1]:.0f})')
                try:
                    self.goto(side[0], side[1], side[2], 16.0 if side[2] is None else 45.0,
                              limit=limit if side[2] is None else min(limit, 2400), dialog=dialog, until=ready)
                except Stuck as error:
                    self.log(f'  {error}')
                    continue
            if side not in (None, 'floor') and side == approaches[0]:
                try:
                    self.walk([(x, y)], limit=240, until=ready)
                except Stuck as error:
                    self.log(f'  {error}')
            self.goto(x, y, target.z, 26.0 if front else 30.0, limit=limit, dialog=dialog, until=ready, short=250.0)
            for attempt in range(10):
                self.release(4)
                self.look()
                if ready():
                    me = self.me()
                    distance = target.distance(me.x, me.y)
                    if not front and attempt < 5 and distance > 20 and any(
                            o.pokeable and o.address != target.address and o.distance(me.x, me.y) < distance + 10
                            and not (target.tags.get('action') and o.tags.get('action') == target.tags['action'])
                            for o in self.snapshot.objects()):
                        self.steer(x, y)
                        self.game.run(4)
                        continue
                    self.tap('SQUARE', 4, 10)
                    return True
        raise Stuck(f'no prompt at {target}')

    def stairs(self, x, y, z):
        """The top of the stairs that lead down to a ladder in a pit: the side with the smallest steps. None when the
        ladder is not in a pit, or no side is even enough."""
        me, best = self.me(), None
        self.game.pad()
        world = self.snapshot.u32(G.WORLD)
        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            line = []
            for n in range(8):
                spot = struct.pack('<3f', x + dx * n * 25, y + dy * n * 25, me.z + 36)
                line.append(self.game.call(G.FIND_HEIGHT, world, spot, 6.0)[1])
            step = max(abs(a - b) for a, b in zip(line, line[1:]))
            if line[-1] - z > 60 and (best is None or step < best[0]):
                best = step, (x + dx * 175, y + dy * 175, None)
        self.look()
        return best[1] if best and best[0] < 50 else None

    def talk(self, target, wanted=None, limit=7200):
        """Talks to an NPC until the dialog ends."""
        for n in range(120):
            if n % 40 == 0:  # a press is lost when the player is hit just then
                self.poke(target, limit, front=True)
            if self.look().dialog():
                break
            self.game.run(5)
        else:
            raise Stuck(f'no dialog from {target}')
        spent = 0
        while self.look().busy() and spent < 3600:
            spent += self.pass_(self.snapshot.busy(), wanted)
        self.release(30)

    def use(self, action, limit=15000):
        """Uses the PushTrigger that runs script `action`."""
        self.poke(self.find(kind='PushTrigger', tag=('action', action))[0], limit=limit)

    def exit(self, action, level, limit=15000):
        """Takes the exit that runs script `action`, to `level`. A press is lost when the player is hit just then, so
        it is given again."""
        here = self.look().level()
        for _ in range(5):
            self.use(action, limit)
            for _ in range(10):
                if self.look().busy() == 'loading' or self.snapshot.level() != here:
                    return self.travel(level, left=True)
                self.game.run(4)
        raise Stuck(f'{action} does not leave {here}')

    def gate(self, level, down=0, limit=60000):
        """Takes a stone portal to `level`. One without a destination of its own asks for it: the entry `down` rows
        below the first. One with a destination takes whoever steps into it."""
        here = self.look().level()
        for portal in self.find(kind='JumpGate'):
            if portal.tags.get('destination') == level:
                self.goto(portal.x, portal.y, None, 10.0, limit=limit,
                          until=lambda: self.snapshot.level() != here or self.snapshot.busy() == 'loading')
                return self.travel(level, left=True)
        for _ in range(5):
            self.poke(self.find(kind='JumpGate')[0], limit=limit)
            self.release(50)
            if self.look().level() == here and not self.snapshot.busy():
                for _ in range(down):
                    self.tap('DOWN', 4, 16)
                self.tap('CROSS', 4, 40)
            for _ in range(20):
                if self.look().busy() == 'loading' or self.snapshot.level() != here:
                    return self.travel(level, left=True)
                self.game.run(4)
        raise Stuck(f'the portal of {here} does not lead to {level}')

    def has(self, item):
        """Whether an item whose name begins with `item` is in the inventory."""
        return any(name.startswith(item) for name in self.me().items())

    def collect(self, item, limit=20000):
        """Picks up a quest item that lies in the level, or that a boss drops shortly after its death."""
        # Only an item the level laid out has a tag; every one keeps the name of its texture.
        named = lambda o: o.tags.get('item') or self.game.text(o.address + 0xA4)
        for _ in range(40):
            things = [o for o in self.find(kind='ItemProp') if named(o).startswith(item)]
            if things:
                break
            self.release(30)
            self.settle()
        else:
            raise Stuck(f'no {item} in the level')
        for thing in things:
            self.poke(thing, limit=limit)
            self.release(20)
            self.settle()
            assert self.look() and self.has(item), f'{item} not picked up'

    def lead(self, name, x, y, z=None, until=None, limit=30000, leash=300):
        """Walks to (x, y) with the followers `name` (one or several) behind. Waits for whoever is farther off than
        `leash`, and goes back for one that stands still: a follower without a clear line to the player does.
        One it had to go back for six times is stuck for good and is left behind."""
        end, level = self.game.frame + limit, self.look().level()
        names = (name,) if isinstance(name, str) else name
        behind = lambda: [o for one in names for o in self.find(name=one)[:1] if self.fetched.get(o.address, 0) < 6]
        near = lambda reach: all(o.distance(self.me().x, self.me().y) < reach for o in behind())
        farthest = lambda: max(behind(), key=lambda o: o.distance(self.me().x, self.me().y))
        there = lambda: until and until()
        while self.game.frame < end and behind() and self.snapshot.level() == level:
            if self.goto(x, y, z, 30.0, limit=limit, until=lambda: there() or not near(leash)) and (there() or not until):
                return
            while behind() and not near(leash * 2 / 3) and self.game.frame < end:
                follower = farthest()
                for _ in range(5):  # a follower may stand still for a few seconds before it comes
                    self.release(40)
                    self.settle()
                    if there():
                        return
                    now = next((o for o in behind() if o.address == follower.address), None)
                    if not now or now.distance(follower.x, follower.y) >= 10:
                        break
                if now and now.distance(follower.x, follower.y) < 10:
                    # Followers freeze while a monster is near, so try again those that were too hard to hit before.
                    self.spared -= {m.address for m in self.monsters(400, include_spared=True)}
                    self.fetched[now.address] = self.fetched.get(now.address, 0) + 1
                    self.log(f'  back for {now}')
                    self.fetch(now, behind, leash, end, there)
                    break
            self.settle()
            self.look()
        raise Stuck(f'{name} was not led to ({x:.0f}, {y:.0f})')

    def fetch(self, follower, followers, leash, end, until):
        """Goes back for a follower without outrunning the others that are near."""
        apart = lambda o: o.distance(self.me().x, self.me().y)
        party = {o.address for o in followers() if apart(o) < leash}
        astray = lambda reach: {o.address for o in followers() if o.address in party and apart(o) > reach}
        while self.game.frame < end and not until():
            self.goto(follower.x, follower.y, follower.z, 40.0, limit=30000, until=lambda: until() or astray(leash))
            if not astray(leash):
                return
            for _ in range(8):
                self.release(20)
                self.settle()
                self.look()
                if not astray(leash * 2 / 3):
                    break
            party -= astray(leash * 2 / 3)  # these stand still: one at a time

    def enter(self, trigger, limit=7200, dialog=None):
        """Walks into a Trigger's box."""
        left, bottom, right, top = self.snapshot.unpack('4f', trigger.address + 0x4C)
        self.goto((left + right) / 2, (bottom + top) / 2, None, 30.0, limit=limit, dialog=dialog)
        self.release(30)
        self.settle(dialog=dialog)

    def hunt(self, done, limit=36000, within=None, match=None):
        """Kills monsters (those `match` accepts, when given), nearest first, until `done()` is true."""
        def left(target):
            now = G.Object(self.snapshot, target.address)
            return now.kind != target.kind or math.hypot(now.x - target.x, now.y - target.y) > 200

        deadline = self.game.frame + limit
        seen = self.game.frame
        while self.game.frame < deadline:
            self.settle()
            if done():
                return True
            monsters = [m for m in self.monsters(within, include_spared=True) if match is None or match(m)]
            if not monsters:
                if self.game.frame - seen > 3600:
                    raise Stuck('nothing left to hunt')
                self.game.run(30)
                continue
            seen = self.game.frame
            target = next((m for m in monsters if m.address not in self.spared), None)
            if target is None:
                self.spared.difference_update(m.address for m in monsters)
                target = monsters[0]
            if target.distance(self.me().x, self.me().y) <= 60 and abs(target.z - self.me().z) < 55:
                self.fight(target)
                continue
            try:
                self.goto(target.x, target.y, target.z, 60.0, limit=3000, until=lambda: done() or left(target))
            except Stuck as error:
                self.log(f'  {error}')
                self.spared.add(target.address)
        raise Stuck('the hunt did not finish')

    def travel(self, level=None, limit=3600, left=False):
        """Waits for the level to change (to `level`, a name prefix, when given) and for control in the new one.
        `left`: the change has already begun."""
        spent, clock, name = 0, self.snapshot.clock(), self.snapshot.level()
        while spent < limit:
            snapshot = self.look()
            left = left or snapshot.clock() < clock or snapshot.level() != name or snapshot.busy() == 'loading'
            there = not level or snapshot.level().startswith(level)
            if left and there and not snapshot.busy() and snapshot.clock() >= 60 and self.me().object:
                return
            spent += self.pass_(snapshot.busy()) if snapshot.busy() else self.wait(15)
        raise Stuck(f'no level change after {limit} frames (in {self.snapshot.level()}, {self.snapshot.busy()})')

    def leave(self, to):
        """Takes the exit next to where the player arrives from level `to`, and waits for that level."""
        arrival = self.find(tag=('from', to))[0]
        self.poke(self.find(kind='PushTrigger', near=(arrival.x, arrival.y))[0])
        self.travel(to)

    def await_flag(self, name, value=1, limit=3600):
        """Waits for a story flag, passing whatever comes up meanwhile."""
        spent = 0
        while spent < limit:
            self.settle()
            if self.flag(name) == value:
                return
            spent += self.wait(30)
        raise Stuck(f'{name} is {self.flag(name)}, not {value}, after {limit} frames')
