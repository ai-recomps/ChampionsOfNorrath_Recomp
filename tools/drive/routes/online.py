#!/usr/bin/env python3
"""Online play from the title screen: two games and a private relay on this machine, Multiplayer > Start on each.

    python3 tools/drive/routes/online.py build/sweep/online

Checks that a net.ini with mode=off or mode=host (rc12 to rc17 wrote those) still boots to the title screen, that joining
a room nobody opened stays on the Online page, and that both players then see the same positions in Kelethin."""
import os
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import con_game as G  # noqa: E402
from con_drive import Game  # noqa: E402

PORT = 33001
NETWORK_MODE, PEERS, SCREEN = G.GP - 0x41C7, G.GP - 0x4194, G.GP - 0x2E50
MAIN_CURSOR, MULTIPLAYER_ROW, OPTIONS_ROW = 0x428744, 0x4286F0, 0x428710  # con_menu.cpp gives both rows Options' key


def on_title(game):
    return game.u32(SCREEN) == 0 and game.u32(MULTIPLAYER_ROW) == game.u32(OPTIONS_ROW) != 0


def boot(run_dir, name, ini):
    path = os.path.join(run_dir, name)
    os.makedirs(path, exist_ok=True)
    with open(os.path.join(path, 'net.ini'), 'w') as file:
        file.write(f'{ini}\nrelay=127.0.0.1:{PORT}\n')
    game = Game(os.environ['CON_DRIVE_EXE'], os.environ['CON_DRIVE_ELF'], os.environ['CON_DRIVE_ISO'], path,
                environment={'CON_NET_CONFIG': os.path.join(path, 'net.ini'), 'CON_NET': '', 'CON_NET_MODE': ''})
    game.run(360)
    for n in range(12):
        if n >= 4 and on_title(game):
            break
        game.press('CROSS' if n % 2 else 'START', 6, 114)
    assert on_title(game) and not game.u8(NETWORK_MODE), f'{name}: no title screen'
    while game.u32(MAIN_CURSOR) & 127 != 1:
        game.press('DOWN', 6, 30)
    game.press('CROSS', 6, 60)  # Multiplayer: the Online page, on its Start row
    return game


def start(game, seconds=1.0):
    game.press('CROSS', 6, 0)
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        game.run(5)
        time.sleep(0.02)
    return game.u8(NETWORK_MODE)


def positions(game, seen):
    for n in range(1500):
        game.pad(ly=20 if n > 700 and (n // 80) % 2 else 128)
        game.run(1)
        objects = [game.u32(G.PLAYERS + i * G.PLAYER_SIZE + 0x5570) for i in range(2)]
        if all(objects):
            seen.add(tuple(game.read(o + 0x10, 12) for o in objects))


def main():
    run_dir = sys.argv[1]
    relay = subprocess.Popen([sys.executable, os.path.join(HERE, '../../relay/relay.py'), '--port', str(PORT)],
                             stdout=subprocess.DEVNULL)
    games = []
    try:
        old = boot(run_dir, 'off', 'mode=off')
        old.close()
        games = [boot(run_dir, 'host', 'mode=host\nroom=ABCDEF'), boot(run_dir, 'join', 'mode=join\nroom=ABCDEF')]
        host, join = games
        assert not start(join), 'joined a room nobody opened'
        assert start(host) and start(join), 'Start did not go online'
        for _ in range(20):
            host.run(5), join.run(5)
            time.sleep(0.02)
        assert host.u32(PEERS) == join.u32(PEERS) == 2, 'the games did not find each other'
        host.press('CROSS', 6, 0)
        seen = [set(), set()]
        threads = [threading.Thread(target=positions, args=pair) for pair in zip(games, seen)]
        [t.start() for t in threads], [t.join() for t in threads]
        both = len(seen[0] & seen[1])
        assert both > 100 and both >= 0.95 * max(map(len, seen)), f'out of step: {len(seen[0])}, {len(seen[1])}, {both} shared'
        print(f'online: pass, {both} positions seen by both players')
    finally:
        for game in games:
            game.process.kill()
        relay.kill()


if __name__ == '__main__':
    main()
