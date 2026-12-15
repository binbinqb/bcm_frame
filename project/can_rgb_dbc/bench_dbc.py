"""Isolated EVK regression for the delivered CAN0/CAN1 demo settings."""
from contextlib import ExitStack
from pathlib import Path
import json
import sys
import time

import can
import cantools

root = Path(__file__).resolve().parent
count = int(sys.argv[1]) if len(sys.argv)>1 else 10
if not 1 <= count <= 1000:
    raise ValueError("Count must be in 1..1000")
cfg = json.loads((root / "network.json").read_text(encoding="utf8"))
buses = {b["channel"]:b for b in cfg["channels"]}
cmd = cantools.database.load_file(root/buses[1]["dbc"]).get_message_by_name("ButtonsCmd")
status = cantools.database.load_file(root/buses[0]["dbc"]).get_message_by_name("LedStatus")
if (buses[0]["messages"]["LedStatus"]["period_ms"] != 100 or
        buses[1]["messages"]["ButtonsCmd"]["timeout_ms"] != 500):
    raise ValueError("This regression requires the 100/500 ms demo settings")

with ExitStack() as stack:
    rx, tx = [stack.enter_context(can.Bus(interface="kvaser",channel=i,
              bitrate=buses[i]["bitrate"],receive_own_messages=False)) for i in (0,1)]
    if not all("Hybrid" in b.channel_info for b in (rx,tx)) or tx.recv(.05):
        raise RuntimeError("Check isolated Kvaser channels")

    def send(bits, length=8, ident=cmd.frame_id):
        signals = {f"Btn{i+1}":(bits>>i)&1 for i in range(3)}
        data = cmd.encode(signals)
        tx.send(can.Message(arbitration_id=ident,is_extended_id=True,data=data[:length]),timeout=.2)

    def receive(timeout=.25):
        frame = rx.recv(timeout)
        if (not frame or frame.is_error_frame or frame.is_remote_frame or not frame.is_extended_id
                or frame.arbitration_id != status.frame_id or frame.dlc != 8):
            raise RuntimeError(str(frame))
        decoded = status.decode(frame.data)
        value = sum(decoded[name]<<i for i,name in enumerate(("Red","Green","Blue")))
        if frame.data != bytes([value])+bytes(7):
            raise RuntimeError(frame)
        return value,frame.timestamp

    def event(value,previous):
        send(value)
        end = time.monotonic()+.075
        while time.monotonic()<end:
            actual, stamp = receive(max(.001,end-time.monotonic()))
            if actual == value:
                return stamp
            if actual != previous:
                raise RuntimeError((actual,previous,value))
        raise RuntimeError("Missing event")

    # Allow the previous run to expire and skip any pending startup frame.
    time.sleep(.65)
    while rx.recv(0) is not None:
        pass
    periodic = [receive() for _ in range(7)]
    periods = [round((b[1]-a[1])*1000,2) for a,b in zip(periodic,periodic[1:])]
    if any(v for v,_ in periodic) or not all(90 < dt < 110 for dt in periods):
        raise RuntimeError(periodic)
    start = event(7,0)
    for _ in range(3):
        if receive()[0] != 7:
            raise RuntimeError("early timeout")
    send(0,7)
    send(0,8,cmd.frame_id-1)
    for _ in range(6):
        v,ts = receive()
        if v==0:
            break
    delay = round(1000*(ts-start),2)
    if v or not 480 <= delay <= 525:
        raise RuntimeError(("timeout",delay))
    prev = 0
    for _ in range(count):
        for value in (1,2,4,3,5,6,7,0):
            event(value,prev)
            prev = value
            time.sleep(.002)
    if tx.recv(.03) is not None:
        raise RuntimeError("Unexpected transmission on CAN1")
    print("PASS",count*8,"events; periods ms",periods,"timeout ms",delay)
