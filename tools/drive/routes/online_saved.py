#!/usr/bin/env python3
"""Online play with saved characters: a private relay and two to four games on this machine, each with a character it picks.

    python3 tools/drive/routes/online_saved.py RUN_DIR CARDS PLAYER PLAYER [PLAYER [PLAYER]] [--port N] [--save]

The first PLAYER hosts. A PLAYER is `new`, or the name of a memory card's folder in CARDS (as --card-dir takes it, with a
game in the first save), whose character the Character row of the Online page then picks. Checks that nobody can start
before all have each other's characters, that the first player's save decides the level, that every game has the same
players, each as saved, at the same positions, and with --save that a joining player's own save afterwards has their
character first. The cards are copied to RUN_DIR."""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import online as O  # noqa: E402
from online import G  # noqa: E402

SAVE = 'mc0/BASLUS-20565/BASLUS-20565_slot0'
RECORD, SAVED = 0x132E, 0x5DB0
ITEMS = 0x32B320  # the game's table of item types
SAVE_GAME = 0x2506B8  # MC_SaveGameBrowser(player), as a save point calls it


def who(record):
    """Name, class and character, level, experience."""
    return record[:32].split(b'\0')[0].decode(), struct.unpack_from('<2I', record, 0x50), record[0x59], struct.unpack_from('<I', record, 0x5C)[0]


def items(record):
    """The item types in the three bags: numbers in a save, addresses in the game."""
    bags = []
    for bag in range(3):
        at = 0x148 + bag * 0x1208
        kinds = [struct.unpack_from('<I', record, at + i * 0x48)[0] for i in range(struct.unpack_from('<I', record, at + 0x1200)[0])]
        bags.append([(kind - ITEMS) // 0x40 if kind >= ITEMS else kind for kind in kinds])
    return bags


def players(game):
    return [game.read(G.PLAYERS + i * G.PLAYER_SIZE, G.PLAYER_SIZE) for i in range(game.u32(G.PLAYER_COUNT))]


def run_all(games, frames):
    threads = [threading.Thread(target=lambda g=g: [g.run(5) for _ in range(frames // 5)]) for g in games]
    [t.start() for t in threads], [t.join() for t in threads]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('run_dir'), parser.add_argument('cards'), parser.add_argument('player', nargs='+')
    parser.add_argument('--port', type=int, default=33002), parser.add_argument('--save', action='store_true')
    args = parser.parse_args()
    O.PORT = args.port
    count = len(args.player)
    relay = subprocess.Popen([sys.executable, os.path.join(HERE, '../../relay/relay.py'), '--port', str(args.port)],
                             stdout=subprocess.DEVNULL)
    games, saves, cards = [], [], []
    try:
        for i, player in enumerate(args.player):
            card = os.path.abspath(os.path.join(args.run_dir, f'card{i}'))
            shutil.rmtree(card, ignore_errors=True)
            if player == 'new':
                os.makedirs(card)
                saves.append(None)
            else:
                shutil.copytree(os.path.join(args.cards, player, 'mc0'), os.path.join(card, 'mc0'))
                with open(os.path.join(card, SAVE), 'rb') as file:
                    saves.append(file.read())
            cards.append(card)
            game = O.boot(args.run_dir, f'game{i}', f'mode={"join" if i else "host"}\nroom=ABCDEF', arguments=('--card-dir', card), least=2 if saves[i] else 4)
            games.append(game)
            if saves[i]:
                for button in ('DOWN', 'RIGHT', 'UP'):
                    game.press(button, 6, 30)
            selection = O.start(game)
            assert selection == (not saves[i]), f'player {i}: selection {selection}'
        for i, game in enumerate(games):  # all in the room now
            if not saves[i]:
                O.choose(game, 2 + i)
            game.run(60)
            assert game.u8(O.NETWORK_MODE), f'player {i} is not on the waiting screen'
            if not i:
                game.press('CROSS', 6, 30)
                assert game.text(G.LEVEL_NAME) in ('', 'kelsel2'), f'started before the others were ready: {game.text(G.LEVEL_NAME)}'
        for _ in range(2):
            O.together(games)
        assert [game.u32(O.PEERS) for game in games] == [count] * count, 'the games did not find each other'
        games[0].press('CROSS', 6, 0)
        seen = [set() for _ in games]
        threads = [threading.Thread(target=O.positions, args=(*pair, count)) for pair in zip(games, seen)]
        [t.start() for t in threads], [t.join() for t in threads]

        level = saves[0][:20].split(b'\0')[0].decode() if saves[0] else 'gameComplete'
        level = 'kelethin' if level == 'gameComplete' else level
        made = [players(game) for game in games]
        for i, records in enumerate(made):
            with open(os.path.join(args.run_dir, f'players{i}.bin'), 'wb') as file:
                file.write(b''.join(records))
        for i, game in enumerate(games):
            assert game.text(G.LEVEL_NAME) == level, f'game {i} is in {game.text(G.LEVEL_NAME)}, not {level}'
            assert len(made[i]) == count and [who(r) for r in made[i]] == [who(r) for r in made[0]], [who(r) for r in made[i]]
            assert [items(r) for r in made[i]] == [items(r) for r in made[0]], 'different items'
        for i, save in enumerate(saves):
            if save:
                saved = save[RECORD:RECORD + SAVED]
                assert who(made[0][i])[:3] == who(saved)[:3], f'player {i} is {who(made[0][i])}, saved {who(saved)}'
                assert items(made[0][i])[:2] == items(saved)[:2], f"player {i}'s items changed"
        both = len(set.intersection(*seen))
        assert both > 100 and both >= 0.95 * max(map(len, seen)), f'out of step: {list(map(len, seen))}, {both} shared'
        print(f'{" + ".join(args.player)}: pass in {level}, {[who(r) for r in made[0]]}, {both} positions seen by all')
        if args.save:
            mine = count - 1
            path = os.path.join(cards[mine], SAVE)
            before = open(path, 'rb').read() if os.path.isfile(path) else b''
            for game in games:
                game.call(SAVE_GAME, mine)
            for n in range(150):
                games[mine].pad(['CROSS'] if n % 6 == 0 else [])
                run_all(games, 10)
            after = open(path, 'rb').read() if os.path.isfile(path) else b''
            assert after and after != before, 'nothing saved'
            assert who(after[RECORD:RECORD + SAVED])[:3] == who(made[0][mine])[:3], who(after[RECORD:])
            assert after[76:100].split(b'\0')[0].decode() == who(made[0][mine])[0], f'the save is called {after[76:100]}'
            assert struct.unpack_from('<I', after, 0x131C)[0] == 1, 'more than one player saved'
            seen = [set() for _ in games]
            threads = [threading.Thread(target=O.positions, args=(*pair, count)) for pair in zip(games, seen)]
            [t.start() for t in threads], [t.join() for t in threads]
            both = len(set.intersection(*seen))
            assert both > 20 and both >= 0.95 * max(map(len, seen)), f'out of step after saving: {list(map(len, seen))}, {both} shared'
            print(f'  saved: {who(after[RECORD:])} in {after[:20].split(bytes(1))[0].decode()}')
    finally:
        for game in games:
            game.process.kill()
        relay.kill()


if __name__ == '__main__':
    main()
