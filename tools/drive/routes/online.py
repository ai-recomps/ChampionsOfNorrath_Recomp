#!/usr/bin/env python3
"""Online play from the title screen: two games and a private relay on this machine, Multiplayer > Online Multiplayer > Start on each.

    python3 tools/drive/routes/online.py build/sweep/online

Checks that a net.ini with mode=off or mode=host (rc12 to rc17 wrote those) still boots to the title screen, that joining
a room nobody opened stays on the Online page, that two games with different mods.ini files do not start, that Back in the character selection leaves the room, that each player
makes a character of their own, that the game waits for both, and that both games then have the same two characters at the
same positions in Kelethin."""
import concurrent.futures
import os
import struct
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import con_game as G  # noqa: E402
from con_bot import SELECT_MODE, make_characters, multiplayer_page, on_title, to_title  # noqa: E402
from con_drive import Game  # noqa: E402

PORT = 33001
NETWORK_MODE, PEERS = G.GP - 0x41C7, G.GP - 0x4194
PEER_TABLE, PEER_SIZE = 0x4E2280, 0x44E0


def boot(run_dir, name, ini, mods='', arguments=(), least=4):
    path = os.path.join(run_dir, name)
    os.makedirs(path, exist_ok=True)
    with open(os.path.join(path, 'mods.ini'), 'w') as file:
        file.write(mods)
    with open(os.path.join(path, 'net.ini'), 'w') as file:
        file.write(f'{ini}\nrelay=127.0.0.1:{PORT}\n')
    game = Game(os.environ['CON_DRIVE_EXE'], os.environ['CON_DRIVE_ELF'], os.environ['CON_DRIVE_ISO'], path, arguments=arguments,
                environment={'CON_NET_CONFIG': os.path.join(path, 'net.ini'), 'CON_NET': '', 'CON_NET_MODE': '',
                             'CON_MODS': os.path.join(path, 'mods.ini')})
    game.run(360)
    to_title(game, least)
    assert not game.u8(NETWORK_MODE), f'{name}: online at the title screen'
    online_page(game)
    return game


def online_page(game):
    multiplayer_page(game)
    game.press('DOWN', 6, 30)
    game.press('CROSS', 6, 60)  # Online Multiplayer: the Online page, on its Start row


def start(game, seconds=1.0):
    game.press('CROSS', 6, 0)
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        game.run(5)
        time.sleep(0.02)
    return 'kelsel2' in (game.text(G.LEVEL_NAME), game.text(G.NEXT_LEVEL))  # on to the character selection


def selection(game):
    for _ in range(60):
        if game.text(G.LEVEL_NAME) == 'kelsel2' and game.u32(SELECT_MODE) == 1:
            game.run(120)
            return
        game.run(20)
    raise AssertionError(f'no character selection: {game.text(G.LEVEL_NAME)}')


def choose(game, race):
    """The race `race` steps on from the first, then the screens' first choices, to the waiting screen."""
    selection(game)
    assert not game.u8(NETWORK_MODE), 'online during the selection'
    for _ in range(race):
        game.press('RIGHT', 6, 40)
    make_characters(game, 1, lambda: game.u8(NETWORK_MODE))
    game.run(60)


def back_out(game):
    """Back on the first screen, Yes to its question: the title screen again, and the Online page's Start row."""
    selection(game)
    for button in ('CIRCLE', 'LEFT', 'CROSS'):
        game.press(button, 6, 60)
    for n in range(12):
        if on_title(game):
            break
        game.press('CROSS' if n % 2 else 'START', 6, 114)
    assert on_title(game) and not game.u8(NETWORK_MODE), 'Back did not lead to the title screen'
    online_page(game)


def characters(game):
    return [struct.unpack('<2I', game.read(G.PLAYERS + i * G.PLAYER_SIZE + 0x50, 8)) for i in range(game.u32(G.PLAYER_COUNT))]


def positions(game, seen, count=2):
    for n in range(1500):
        game.pad(ly=20 if n > 700 and (n // 80) % 2 else 128)
        game.run(1)
        objects = [game.u32(G.PLAYERS + i * G.PLAYER_SIZE + 0x5570) for i in range(count)]
        if all(objects):
            seen.add(tuple(game.read(o + 0x10, 12) for o in objects))


def together(games):
    for _ in range(40):
        for game in games:
            game.run(5)
        time.sleep(0.02)


def unlike(run_dir):
    """Two games with other loot in their mods.ini would drift apart at the first find: they must not start."""
    games = [boot(run_dir, 'unlike-host', 'mode=host\nroom=BCDEFG', '# mine\n')]
    try:
        games.append(boot(run_dir, 'unlike-join', 'mode=join\nroom=BCDEFG', '[legendary]\nchance = 50\n'))
        for game in games:
            assert start(game), 'Start did not go online'
        for game in games:
            choose(game, 1)
        together(games)
        games[0].press('CROSS', 6, 30)
        together(games)
        assert [game.u32(PEERS) for game in games] == [1, 1], 'games with other loot found each other'
        assert all(game.text(G.LEVEL_NAME) == 'kelsel2' for game in games), 'started with other loot'
    finally:
        for game in games:
            game.process.kill()


def main():
    run_dir = sys.argv[1]
    pool = concurrent.futures.ThreadPoolExecutor(1)
    relay = subprocess.Popen([sys.executable, os.path.join(HERE, '../../relay/relay.py'), '--port', str(PORT)],
                             stdout=subprocess.DEVNULL)
    games = []
    try:
        apart = pool.submit(unlike, run_dir)  # a room of its own, meanwhile
        old = boot(run_dir, 'off', 'mode=off')
        old.close()
        games = [boot(run_dir, 'host', 'mode=host\nroom=ABCDEF'), boot(run_dir, 'join', 'mode=join\nroom=ABCDEF')]
        host, join = games
        assert not start(join), 'joined a room nobody opened'
        assert start(host), 'Start did not lead on'
        back_out(host)
        assert not start(join), 'the room stayed open after the host backed out'
        assert start(host) and start(join), 'Start did not go online'
        choose(host, 2)
        host.press('CROSS', 6, 30)
        assert host.u32(PEERS) == 1 and host.text(G.LEVEL_NAME) == 'kelsel2', 'started without the other player'
        choose(join, 4)
        together(games)
        assert host.u32(PEERS) == join.u32(PEERS) == 2, 'the games did not find each other'
        host.press('CROSS', 6, 0)
        seen = [set(), set()]
        threads = [threading.Thread(target=positions, args=pair) for pair in zip(games, seen)]
        [t.start() for t in threads], [t.join() for t in threads]
        made = [characters(game) for game in games]
        local = [next(i for i in range(2) if game.u8(PEER_TABLE + i * PEER_SIZE + 0x44D4)) for game in games]
        assert local == [0, 1], f'players {local}: without player 0 the game ends for everyone, so that is the host'
        assert made[0] == made[1] and len(set(made[0])) == 2 and (0, 1) not in made[0], f'characters {made}'
        both = len(seen[0] & seen[1])
        assert both > 100 and both >= 0.95 * max(map(len, seen)), f'out of step: {len(seen[0])}, {len(seen[1])}, {both} shared'
        apart.result()
        print(f'online: pass, (class, character) {made[0]}, {both} positions seen by both players')
    finally:
        for game in games:
            game.process.kill()
        relay.kill()


if __name__ == '__main__':
    main()
