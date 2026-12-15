"""CVM0146 isolated EVK. Use python bench.py [frames per format]."""
import contextlib
import json
from pathlib import Path
import re
import sys
import time

import can
import serial

root = Path(__file__).resolve().parent
count = int(sys.argv[1]) if len(sys.argv)>1 else 100
if not 1 <= count <= 1000:
    raise ValueError("1..1000")
log = []
def status(port):
    port.reset_input_buffer()
    port.write(b'?')
    line = port.readline().decode('ascii').strip()
    print(line, flush=True)
    log.append(line)
    values = {k: [int(x) for x in v.split(',')] for k,v in
              re.findall(r'(\w+)=([0-9,-]+)', line)}
    for k,v in dict(hz=120000000,start=0,tick=1,cmu=1,deg=0,pins=24,can=0,uartfail=0,i2c=0,cache=1,df=131072).items():
        if values[k] != [v]:
            raise RuntimeError(k)
    if values['spi'] != [0,0x33] or values['guard'] != [-10,-1,-1]:
        raise RuntimeError('SPI identity or guard check failed')
    if values['trcv'] != [0,0,0]:
        raise RuntimeError('TJA1042 transceiver normal mode check failed')
    if values['dio'][0] or values['adc'][::2] != [0,0] or any(
            not 0 <= x <= 4095 for x in values['adc'][1::2]):
        raise RuntimeError("DIO/ADC")
    return values

def isolation(port, buses, initial):
    def send(ch, ident, ext, size=8, echo=False):
        data = bytes([0xA5, ch, 2, 3, 4, 5, 6, 7])[:size]
        buses[ch].send(can.Message(arbitration_id=ident, is_extended_id=ext, data=data), timeout=.25)
        rx = buses[ch].recv(.08)
        if echo:
            if rx is None or rx.is_extended_id or rx.arbitration_id != 0x622 or rx.data != b'\x5a'+data[1:]:
                raise RuntimeError(("missing echo", ch, str(rx)))
        elif rx is not None:
            raise RuntimeError(("unexpected echo", ch, str(rx)))
        if buses[1-ch].recv(.02) is not None:
            raise RuntimeError("cross-channel leak")

    def command(code, running=1):
        port.write(code)
        time.sleep(.05)
        if status(port)['run'] != [running, 1]:
            raise RuntimeError(code)

    for ch in (0, 1):
        send(ch, 0x621, True)
        send(ch, 0x123, False)
        send(ch, 0x620, False)
        send(ch, 0x621, False, 7)
    for ident in (0x18DA56F9, 0x18DBFFF9):
        send(1, ident, True)
        if status(port)['tp'] != initial['tp']:
            raise RuntimeError("diagnostic ingress on CAN1")
    for ident in (0x18DA56F9, 0x18DBFFF9):
        send(0, ident, True)
    try:
        command(b'o')
        send(0, 0x621, False)
        send(1, 0x621, False, echo=True)
        command(b'r')
        send(0, 0x621, False)
        command(b'n')
        command(b's', 0)
        send(1, 0x621, False, echo=True)
    finally:
        command(b'gn')
    send(0, 0x621, False, echo=True)
    final = status(port)
    # 本板仅 STD 0x123 和 0x620 进入软件未匹配计数，其他负例检查无回显且无交付。
    for key, expected in dict(tp=[1,1], c0=[2,1,0], c1=[2,2,0], lost=[0,0],
                              reject=[2,2,2,1]).items():
        diff = [v-u for u,v in zip(initial[key],final[key])]
        if diff != expected:
            raise RuntimeError((key,diff,expected))
    log.append(dict(isolation="PASS", stop_restart="PASS", diagnostic_rx="PASS"))


def test():
    with contextlib.ExitStack() as stack:
        port = stack.enter_context(serial.Serial('COM4',115200,timeout=1))
        buses = [stack.enter_context(can.Bus(interface='kvaser',channel=i,bitrate=b,
                 receive_own_messages=False)) for i,b in enumerate((250000,500000))]
        for bus in buses:
            print(bus.channel_info)
            if 'Hybrid' not in bus.channel_info or bus.recv(.1) is not None:
                raise RuntimeError("Check isolated test channel")
        before = status(port)
        start = time.monotonic()
        for ext in (False,True):
            for n in range(count):
                for ch,bus in enumerate(buses):
                    payload = bytes([0xA5,ch,int(ext),0x55,0xAA,0xC3])+n.to_bytes(2,'big')
                    msg = can.Message(arbitration_id=0x123 if ext else 0x621,
                                      is_extended_id=ext,data=payload)
                    bus.send(msg,timeout=.25)
                    rx = bus.recv(.25)
                    log.append(dict(channel=ch,seq=n,ext=ext,tx=payload.hex(),
                                    rx=str(rx),time=time.monotonic()-start))
                    if (rx is None or rx.is_error_frame or rx.is_extended_id != ext or
                        rx.arbitration_id != (0x124 if ext else 0x622) or
                        rx.data != b'\x5a'+payload[1:]):
                        raise RuntimeError(log[-1])
                time.sleep(.005)
        time.sleep(.1)
        elapsed = (time.monotonic()-start)*1000
        after = status(port)
        for name in ['c0','c1']:
            diff = [y-x for x,y in zip(before[name],after[name])]
            if diff != [2*count,2*count,0]:
                raise RuntimeError((name,diff))
        dt = after['ms'][0]-before['ms'][0]
        if abs(elapsed-dt)>max(60,elapsed*.03):
            raise RuntimeError((dt,elapsed))
        if after["lost"] != before["lost"]:
            raise RuntimeError("RX queue overflow")
        isolation(port, buses, after)
        log.append(dict(result="PASS",ms=dt,host_ms=elapsed,per_channel=2*count))
        print(log[-1])

try:
    test()
finally:
    (root/'log'/('bench_'+str(count)+'.json')).write_text(
        json.dumps(log,indent=2)+'\n',encoding='utf-8')

