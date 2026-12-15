"""Isolated CVM0146 bench. CH2 sends buttons, CH1 receives pin states."""
from contextlib import ExitStack
import sys
import time

import can

count = int(sys.argv[1]) if len(sys.argv) > 1 else 100
if not 1 <= count <= 1000:
    raise ValueError("count must be 1..1000")
with ExitStack() as stack:
    out, inp = [stack.enter_context(can.Bus(interface="kvaser", channel=i, bitrate=rate,
                receive_own_messages=False)) for i, rate in enumerate((250000, 500000))]
    for bus in (out, inp):
        if "Hybrid" not in bus.channel_info or bus.recv(.1) is not None:
            raise RuntimeError("Check isolated Kvaser channels")

    def send(bus, value, ident=0x18DA1EF1, length=8):
        bus.send(can.Message(arbitration_id=ident, is_extended_id=True,
                             data=bytes([value])+bytes([0xAA])*(length-1)), timeout=.2)

    for bus, ident, size in [(inp, 0x18DA1EF0, 8), (inp, 0x18DA1EF1, 7),
                              (out, 0x18DA1EF1, 8)]:
        send(bus, 7, ident, size)
        if out.recv(.08) or inp.recv(.03):
            raise RuntimeError("Unexpected response to invalid input")
    for n in range(count):
        for bits in (1, 2, 4, 3, 5, 6, 7, 0):
            send(inp, bits | (0xF8 if n % 2 else 0))
            msg = out.recv(.25)
            if (msg is None or msg.is_error_frame or msg.is_remote_frame or
                    not msg.is_extended_id or msg.arbitration_id != 0x18DA1E1A or
                    msg.dlc != 8 or msg.data != bytes([bits])+bytes(7)):
                raise RuntimeError((n, bits, str(msg)))
            time.sleep(.002)
    if out.recv(.05) or inp.recv(.05):
        raise RuntimeError("Unexpected extra frame")
    print("PASS", count*8, "status frames, 3 negative cases, final RGB off")
