import importlib.util
import pathlib
import unittest

spec = importlib.util.spec_from_file_location("relay", pathlib.Path(__file__).parent.parent / "tools" / "relay" / "relay.py")
relay = importlib.util.module_from_spec(spec)
spec.loader.exec_module(relay)

CODE = b"K7M2QX"


def hello(code=CODE, create=0):
    return bytes([1, create]) + code


class RelayTests(unittest.TestCase):
    def setUp(self):
        self.r = relay.Relay()
        self.t = 0.0

    def send(self, data, addr):
        return self.r.handle(data, addr, self.t)

    def test_join_forward_and_limits(self):
        self.assertEqual(self.send(hello(create=0), "a"), [(bytes([0x84, 2]) + b"No such room: the host has not opened it", "a")])
        self.assertEqual(self.send(hello(create=1), "a")[0], (bytes([0x81, 0, 1]), "a"))
        self.assertEqual(self.send(hello(create=1), "x")[0][0][:2], bytes([0x84, 4]))  # code in use
        out = self.send(hello(), "b")
        self.assertIn((bytes([0x81, 1, 3]), "b"), out)
        self.assertIn((bytes([0x82, 3]), "a"), out)
        self.assertEqual(self.send(hello(), "b")[0], (bytes([0x81, 1, 3]), "b"))  # repeated HELLO: same slot
        self.assertEqual(self.send(b"\x02\xffhi", "a"), [(b"\x83\x00hi", "b")])
        self.assertEqual(self.send(b"\x02\x00yo", "b"), [(b"\x83\x01yo", "a")])
        self.assertEqual(self.send(b"\x02\xffnope", "stranger"), [])
        self.send(hello(), "c")
        self.send(hello(), "d")
        self.assertEqual(self.send(hello(), "e")[0][0][:2], bytes([0x84, 3]))  # a fifth: room full
        self.assertEqual(self.send(hello(b"K7M2Q0"), "f")[0][0][:2], bytes([0x84, 1]))  # bad code
        self.assertEqual(self.send(b"\x05" + CODE, "z"), [(bytes([0x85, 1, 15]), "z")])

    def test_leave_and_expiry(self):
        self.send(hello(create=1), "a")
        self.send(hello(), "b")
        self.assertEqual(self.send(b"\x04", "a"), [(bytes([0x82, 2]), "b")])
        self.send(hello(), "c")  # takes the freed slot 0
        self.assertEqual(self.r.where["c"][1], 0)
        self.t = 31
        self.send(b"\x03", "b")  # b keeps alive, c goes quiet
        out = self.r.expire(self.t)
        self.assertEqual(out, [(bytes([0x82, 2]), "b")])
        self.t = 100
        self.r.expire(self.t)
        self.assertEqual(self.r.rooms, {})


if __name__ == "__main__":
    unittest.main()
