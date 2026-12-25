import os
import struct
import sys
import unittest
from types import SimpleNamespace
from unittest.mock import Mock, call, patch

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'tools', 'drive'))
import con_game as game
from con_bot import Bot, press_panels
from con_drive import Game
from routes import act1, coop, levels


class ControllerTests(unittest.TestCase):
    def test_press_releases_the_same_controller(self):
        client = Game.__new__(Game)
        client.command = Mock()
        client.run = Mock()
        client.press('CROSS', player=2, ly=255)
        self.assertEqual(client.command.call_args_list, [call('pad 2 4000 128 255 128 128'), call('pad 2 0 128 128 128 128')])

    def test_party_panels_are_pressed_at_the_same_time_and_released(self):
        driver = Mock()
        press_panels(driver, 2)
        pads = driver.pad.call_args_list
        self.assertEqual(pads[:4], [call('DOWN', player=0), call('DOWN', player=1), call(player=0), call(player=1)])
        for slot in range(2):
            pressed = [c.args for c in pads if c.kwargs['player'] == slot]
            self.assertEqual(pressed[1::2], [()] * (len(pressed) // 2))
            self.assertGreaterEqual(pressed.count(('RIGHT',)), 20)  # every ability point is spent

    def test_coop_detects_input_leaking_to_another_player(self):
        client = Mock()
        client.read.side_effect = [struct.pack('<2f', x, 0) for x in [0, 0, 50, 20]]
        with self.assertRaises(AssertionError), patch('builtins.print'):
            coop.check_pads(client, [10, 20])


class RouteTests(unittest.TestCase):
    def setUp(self):
        self.bot = Bot.__new__(Bot)
        self.bot.snapshot = Mock()
        self.bot.me = lambda: SimpleNamespace(x=0, y=0, z=0)
        self.bot.avoid = {}
        self.bot.blockers = []
        self.bot.spared = set()
        self.bot.height = lambda x, y, z: 0  # level ground everywhere

    def test_a_join_through_a_wall_is_the_last_choice(self):
        nodes = {0: (0, 0, 0, [1]), 1: (400, 0, 0, [0]), 2: (0, 100, 0, [3]), 3: (400, 200, 0, [2])}
        self.assertIn((0, 2), self.bot.bridged({i: (*n[:3], list(n[3])) for i, n in nodes.items()})[1])
        self.bot.height = lambda x, y, z: 120 if x < 200 and 20 < y < 80 else 0
        self.assertFalse(self.bot.level_ground(nodes[0], nodes[2]))
        self.assertTrue(self.bot.level_ground(nodes[1], nodes[3]))

    def test_lattice_filters_invalid_links_and_adds_reverse_links(self):
        data = bytearray(game.ROUTE_NODE_COUNT + 4)
        struct.pack_into('<i', data, game.ROUTE_NODE_COUNT, 3)
        first = game.ROUTE_NODES
        struct.pack_into('<4H', data, first + 12, 0, 0x8001, 2, 9)
        struct.pack_into('<h', data, first + 0x34, 4)
        for i in [0, 1]:
            struct.pack_into('<h', data, first + i * game.ROUTE_NODE_SIZE + 0x3a, -1)
        nodes = game.Snapshot(data, {}).route_nodes()
        self.assertEqual({i: node[3] for i, node in nodes.items()}, {0: [1], 1: [0]})

    def test_long_route_follows_bend_instead_of_crossing_wall(self):
        self.bot.snapshot.route_nodes.return_value = {
            0: (0, 0, 0, [1]), 1: (0, 180, 0, [0, 2]), 2: (180, 180, 0, [1, 3]),
            3: (360, 180, 0, [2, 4]), 4: (540, 180, 0, [3, 5]), 5: (540, 0, 0, [4]),
        }
        path = self.bot.lattice_path(540, 0)
        self.assertIn((180, 180), path)
        self.assertEqual(path[-1], (540, 0))

    def test_blocker_on_only_route_does_not_disconnect_graph(self):
        self.bot.snapshot.route_nodes.return_value = {i: (i * 200, 0, 0, []) for i in range(14)}
        self.bot.blockers = [(1300, 0, 60)]
        path = self.bot.lattice_path(2600, 0)
        self.assertEqual(path[-1], (2600, 0))

    def test_ground_search_routes_around_a_missing_floor(self):
        def height(address, world, point, radius):
            x, y, _ = struct.unpack('<3f', point)
            return 0, -1000000 if x == 256 and abs(y) <= 64 else 0

        del self.bot.height
        self.bot.game = Mock()
        self.bot.game.call.side_effect = height
        self.bot.ground = {}
        path = self.bot.ground_path(960, 0)
        self.assertTrue(any(x == 256 and abs(y) >= 128 for x, y in path))
        self.assertLessEqual(abs(path[-1][0] - 960), 64)
        self.bot.game.call.reset_mock()
        self.assertEqual(self.bot.ground_path(960, 0), path)
        self.bot.game.call.assert_not_called()

    def test_large_gap_only_bridges_disconnected_parts(self):
        nodes = {0: (0, 0, 0, []), 1: (1600, 0, 0, [2]), 2: (1800, 0, 0, [1])}
        graph, _ = self.bot.bridged(nodes)
        self.assertEqual(graph[0][3], [1])
        self.assertIn(0, graph[1][3])
        self.assertNotIn(0, graph[2][3])

    def test_stopping_short_allows_approach_to_blocked_ladder(self):
        self.bot.blockers = [(390, 0, 40)]
        self.assertTrue(self.bot.blocked(0, 0, 400, 0))
        self.assertFalse(self.bot.blocked(0, 0, 400, 0, short=60))
        self.bot.blockers.append((200, 0, 40))
        self.assertTrue(self.bot.blocked(0, 0, 400, 0, short=60))

    def test_stalled_player_attacks_in_a_web_and_stops_on_dialog(self):
        self.bot.game = Mock()
        self.bot.steer = Mock()
        self.bot.look = Mock(return_value=self.bot.snapshot)
        self.bot.snapshot.busy.side_effect = [False, True]
        self.assertEqual(self.bot.escape_web(100, 200), 36)
        self.assertEqual(self.bot.steer.call_args_list, [call(100, 200, buttons=['CROSS'])] * 2)
        self.assertEqual(self.bot.game.method_calls, [call.run(9), call.pad(), call.run(9)] * 2)

    def test_hunt_retries_spared_enemy_after_others_are_gone(self):
        target = SimpleNamespace(address=42, distance=lambda x, y: 30, z=0)
        self.bot.spared.add(42)
        self.bot.game = SimpleNamespace(frame=0)
        self.bot.settle = Mock()
        self.bot.monsters = Mock(return_value=[target])
        self.bot.fight = Mock()
        self.bot.hunt(lambda: self.bot.fight.called)
        self.bot.fight.assert_called_once_with(target)
        self.assertNotIn(42, self.bot.spared)

    def test_replanning_does_not_walk_back_to_the_last_route_point(self):
        self.assertTrue(self.bot.passed(3234, 8500, (3234, 8381), (3239, 9942)))
        self.assertFalse(self.bot.passed(3234, 8300, (3234, 8381), (3239, 9942)))
        self.assertFalse(self.bot.passed(3400, 8500, (3234, 8381), (3239, 9942)))

    def test_act_one_rejects_empty_or_out_of_range_runs(self):
        for start, stop in [(-1, 0), (3, 2), (0, len(act1.STEPS))]:
            with patch.object(sys, 'argv', ['act1', 'states', '--from', str(start), '--to', str(stop)]), \
                    patch('sys.stderr'), self.assertRaises(SystemExit) as error:
                act1.main()
            self.assertEqual(error.exception.code, 2)

    def test_warp_menu_ends_at_first_null_pointer(self):
        client = Mock()
        client.u32.side_effect = [100, 200, 0]
        client.text.side_effect = ['kelethin', 'islcaves_rondo']
        self.assertEqual(list(levels.warp_levels(client)), ['kelethin', 'islcaves_rondo'])

    def test_warp_menu_cannot_escape_run_directory(self):
        client = Mock()
        client.text.return_value = '../other'
        with self.assertRaises(ValueError):
            list(levels.warp_levels(client))
