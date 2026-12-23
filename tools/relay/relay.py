#!/usr/bin/env python3
"""Room relay for CoN online play (runtime/con_net.cpp). One UDP port; stdlib only.

  relay.py [--port 3001] [--verbose]

Datagrams, first byte the type. Client to relay:
  01 flags code(6)   HELLO: join the room `code`; flags bit 0 creates it (the host), otherwise it must exist
  02 dest payload    DATA: to slot `dest` (0-3) or every other member (ff)
  03                 PING: keepalive (any datagram counts)
  04                 BYE
  05 code(6)         STATUS: is the room open, and who is in it
Relay to client:
  81 slot mask       WELCOME (mask: bit per occupied slot); also the answer to a repeated HELLO
  82 mask            MEMBERS: someone joined or left
  83 src payload     DATA from slot `src`
  84 reason text     REFUSED: 1 bad code, 2 no such room, 3 room full, 4 code in use
  85 exists mask     STATUS answer
Rooms hold 4. A member silent for MEMBER_TTL seconds is dropped; a room with no traffic for ROOM_TTL is removed.
"""
import argparse
import re
import select
import socket
import time

MEMBER_TTL, ROOM_TTL, MAX_MEMBERS = 30.0, 60.0, 4
CODE = re.compile(rb"^[A-HJ-NP-Z2-9]{6}$")  # no 0 O 1 I


class Relay:
    def __init__(self):
        self.rooms = {}  # code -> {"slots": {slot: addr}, "seen": {slot: time}, "last": time}
        self.where = {}  # addr -> (code, slot)

    @staticmethod
    def mask(room):
        return sum(1 << s for s in room["slots"])

    def refuse(self, addr, reason, text):
        return [(bytes([0x84, reason]) + text.encode(), addr)]

    def handle(self, data, addr, now):
        """One datagram in; the [(datagram, address)] to send out."""
        if not data:
            return []
        kind = data[0]
        if kind == 0x05 and len(data) >= 7:
            room = self.rooms.get(bytes(data[1:7]))
            return [(bytes([0x85, 1 if room else 0, self.mask(room) if room else 0]), addr)]
        if kind == 0x01 and len(data) >= 8:
            return self.hello(bytes(data[2:8]), data[1] & 1, addr, now)
        member = self.where.get(addr)
        if not member:
            return []
        code, slot = member
        room = self.rooms[code]
        room["seen"][slot] = room["last"] = now
        if kind == 0x04:
            return self.drop(code, slot)
        if kind == 0x02 and len(data) >= 2:
            dest = data[1]
            targets = [s for s in room["slots"] if s != slot] if dest == 0xFF else [dest] if dest in room["slots"] else []
            return [(bytes([0x83, slot]) + bytes(data[2:]), room["slots"][s]) for s in targets]
        return []

    def hello(self, code, create, addr, now):
        if not CODE.match(code):
            return self.refuse(addr, 1, "Room codes are 6 letters and digits (no 0, O, 1, I)")
        if addr in self.where:
            held, slot = self.where[addr]
            if held == code:  # a repeated HELLO (its WELCOME was lost)
                self.rooms[code]["seen"][slot] = now
                return [(bytes([0x81, slot, self.mask(self.rooms[code])]), addr)]
            self.drop(held, slot)  # it moved to another room
        room = self.rooms.get(code)
        if room is None:
            if not create:
                return self.refuse(addr, 2, "No such room: the host has not opened it")
            room = self.rooms[code] = {"slots": {}, "seen": {}, "last": now}
        elif create:
            return self.refuse(addr, 4, "That room code is already in use")
        if len(room["slots"]) >= MAX_MEMBERS:
            return self.refuse(addr, 3, "Room full (4 players)")
        slot = min(s for s in range(MAX_MEMBERS) if s not in room["slots"])
        room["slots"][slot], room["seen"][slot], room["last"] = addr, now, now
        self.where[addr] = (code, slot)
        out = [(bytes([0x81, slot, self.mask(room)]), addr)]
        out += [(bytes([0x82, self.mask(room)]), a) for s, a in room["slots"].items() if s != slot]
        return out

    def drop(self, code, slot):
        room = self.rooms[code]
        self.where.pop(room["slots"].pop(slot), None)
        room["seen"].pop(slot, None)
        if not room["slots"]:
            del self.rooms[code]
            return []
        return [(bytes([0x82, self.mask(room)]), a) for a in room["slots"].values()]

    def expire(self, now):
        out = []
        for code in list(self.rooms):
            room = self.rooms[code]
            if now - room["last"] > ROOM_TTL:
                for a in room["slots"].values():
                    self.where.pop(a, None)
                del self.rooms[code]
                continue
            for slot in [s for s, t in room["seen"].items() if now - t > MEMBER_TTL]:
                out += self.drop(code, slot)
                if code not in self.rooms:
                    break
        return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--port", type=int, default=3001)
    ap.add_argument("--verbose", action="store_true")
    args = ap.parse_args()
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("", args.port))
    print(f"con-relay: listening on UDP {args.port}", flush=True)
    relay, swept = Relay(), time.monotonic()
    while True:
        if select.select([sock], [], [], 1.0)[0]:
            data, addr = sock.recvfrom(2048)
            out = relay.handle(data, addr, time.monotonic())
            if args.verbose and data[:1] != b"\x02":
                print(f"{addr} {data[:8].hex()} -> {len(out)} out", flush=True)
        else:
            out = []
        if time.monotonic() - swept > 1.0:
            swept = time.monotonic()
            out += relay.expire(swept)
        for packet, to in out:
            sock.sendto(packet, to)


if __name__ == "__main__":
    main()
