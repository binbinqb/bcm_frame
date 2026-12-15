"""Run the shared generator for this Keil project."""
from pathlib import Path
import subprocess
import sys
import json

import cantools

here = Path(__file__).resolve().parent
tool = here.parents[1] / "tool/dbc_gen_tool/generate.py"
# 保留 RGB 业务要求，通用工具本身允许其他整数信号和标准帧。
network = json.loads((here / "network.json").read_text(encoding="utf8"))
paths = {b["channel"]:here / b["dbc"] for b in network["channels"]}
for name, signals in (("ButtonsCmd", ("Btn1", "Btn2", "Btn3")),
                      ("LedStatus", ("Red", "Green", "Blue"))):
    db = cantools.database.load_file(paths[1 if name == "ButtonsCmd" else 0])
    msg = db.get_message_by_name(name)
    if not msg.is_extended_frame or msg.length != 8:
        sys.exit(f"{name}: expected extended DLC 8")
    for key in signals:
        sig = msg.get_signal_by_name(key)
        if sig.is_signed or sig.length != 1 or sig.scale != 1 or sig.offset != 0:
            sys.exit(f"{name}.{key}: expected unsigned 1-bit signal")
sys.exit(subprocess.call([sys.executable, str(tool), str(here / "network.json"), *sys.argv[1:]]))
