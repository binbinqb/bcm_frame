"""Smoke-test GUI editing and regeneration without writing the project."""
from pathlib import Path
import json
import shutil
import tempfile
from unittest.mock import patch

import matrix

with tempfile.TemporaryDirectory() as tmp, patch.object(matrix.messagebox,"showerror",
                                                       side_effect=AssertionError):
    work = Path(tmp)
    for name in ("network.json","can0.dbc","can1.dbc"):
        shutil.copyfile(matrix.DEFAULT.parent/name,work/name)
    path = work / "network.json"
    root = matrix.tk.Tk()
    root.withdraw()
    gui = matrix.Editor(root,path)
    root.update()
    gui.fields["time"].set("250")
    gui.fields["mb"].set("3")
    gui.tree.selection_set("LedStatus")
    gui.switch(1)
    root.update()
    gui.fields["time"].set("750")
    gui.fields["substitute","Btn2"].set("1")
    gui.save()
    root.update()
    buses = json.loads(path.read_text(encoding="utf8"))["channels"]
    assert buses[0]["messages"]["LedStatus"]["period_ms"]==250
    assert buses[1]["messages"]["ButtonsCmd"]["timeout_ms"]==750
    assert buses[1]["messages"]["ButtonsCmd"]["substitute"]["Btn2"]==1
    assert b".tx_mb_num = 3U" in (work/"generated/cfg_can.c").read_bytes()
    gui.reload()
    gui.switch(0)
    assert gui.row["used"]==4
    root.destroy()
    print("PASS GUI edit, save, reload and regenerate")
