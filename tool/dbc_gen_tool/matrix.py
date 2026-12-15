"""CVM014x matrix editor. Edit scheduling and raw values, leaving DBC layout intact."""
from pathlib import Path
from tkinter import filedialog, messagebox, ttk
import tkinter as tk
import json
import sys
import os
import copy

import cantools
import generate

DEFAULT = generate.ROOT.parents[1] / "project/can_rgb_dbc/network.json"
ERRORS = (OSError, ValueError, KeyError, TypeError, cantools.database.Error, cantools.database.UnsupportedDatabaseFormatError)


class Editor:
    def __init__(self, root, path):
        self.root = root
        root.geometry("1120x740")
        root.minsize(960, 640)
        root.title("BCM   /   CAN 通信矩阵")
        self.path = path.resolve()
        self.config = json.loads(self.path.read_text(encoding="utf-8-sig"))
        self.original = self.path.read_bytes()
        self.active = None
        self.fields = {}
        self.key = None
        self.dirty = False
        root.protocol("WM_DELETE_WINDOW", self.close)
        style = ttk.Style()
        style.theme_use("clam")
        style.configure(".", font=("Microsoft YaHei UI", 10), background="#f1f5f9", foreground="#18304a")
        style.configure("Treeview", rowheight=32, fieldbackground="white", background="white")
        style.map("Treeview", background=[("selected","#d0e8ff")], foreground=[("selected","#113355")])
        style.configure("Treeview.Heading", padding=6, background="#dfe8f2")
        style.configure("Action.TButton", foreground="white", background="#116c68", padding=8)
        style.map("Action.TButton", background=[("active","#0a514d")])
        bar = tk.Frame(root, bg="#132e49", padx=20, pady=14)
        bar.pack(fill="x")
        tk.Label(bar, text="CAN   /   通信矩阵", bg="#132e49", fg="white",
                 font=("Microsoft YaHei UI",16,"bold")).pack(side="left")
        ttk.Button(bar, text="保存并生成", style="Action.TButton", command=self.save).pack(side="right")
        ttk.Button(bar, text="重新读取", command=self.reload).pack(side="right", padx=10)
        self.body = ttk.Frame(root, padding=16)
        self.body.pack(fill="both", expand=True)
        self.tabs = ttk.Frame(self.body)
        self.tabs.pack(fill="x")
        self.file = ttk.Label(self.body)
        self.file.pack(fill="x", pady=6)
        self.resources = ttk.Label(self.body)
        self.resources.pack(fill="x", pady=4)
        self.canvas = tk.Canvas(self.body, height=55, bg="#f1f5f9", highlightthickness=0)
        self.canvas.pack(fill="x")
        self.canvas.bind("<Configure>", lambda e: self.draw())
        self.tree = ttk.Treeview(self.body, columns=("dir","name","id","dlc","time","mode","mb"),
                                 show="headings", height=6, selectmode="browse")
        for k,v,w in zip(self.tree["columns"], ["方向","报文","CAN ID","DLC","周期 / 超时 ms","发送模式","邮箱"],[65,180,180,60,135,110,110]):
            self.tree.heading(k,text=v)
            self.tree.column(k,width=w,anchor="center")
        scroll = ttk.Scrollbar(self.body,command=self.tree.yview)
        self.tree.configure(yscrollcommand=scroll.set)
        pane = ttk.Frame(self.body)
        pane.pack(fill="both", expand=True)
        scroll.pack(in_=pane,side="right",fill="y")
        self.tree.pack(in_=pane,fill="both",expand=True)
        self.tree.bind("<<TreeviewSelect>>", self.select)
        self.form = ttk.Frame(self.body)
        self.form.pack(fill="x",pady=8)
        self.signal_canvas = tk.Canvas(self.body,height=145,bg="#ffffff",highlightthickness=0)
        self.signal_canvas.pack(fill="x")
        self.signal_box = tk.Frame(self.signal_canvas, bg="white")
        self.signal_canvas.create_window(0,0,anchor="nw",window=self.signal_box)
        self.signal_box.bind("<Configure>",lambda e:self.signal_canvas.configure(scrollregion=self.signal_canvas.bbox("all")))
        sb = ttk.Scrollbar(self.signal_canvas,command=self.signal_canvas.yview)
        sb.pack(side="right",fill="y")
        self.signal_canvas.configure(yscrollcommand=sb.set)
        self.status = ttk.Label(self.body, text="初值和超时替代值均为信号原始整数。保存前自动校验。")
        self.status.pack(fill="x",pady=6)
        self.refresh(self.config["channels"][0]["channel"])

    def field(self, parent, key, value, width=9, choices=None):
        var = tk.StringVar(value=str(value))
        box = (ttk.Combobox(parent,textvariable=var,values=choices,state="readonly",width=width)
               if choices else ttk.Entry(parent,textvariable=var,width=width))
        self.fields[key] = var
        var.trace_add("write",lambda *_: self.change())
        return box

    def change(self):
        self.dirty = True
        self.status.config(text="有未保存的修改。切换报文时自动暂存，保存并生成后写入磁盘。")

    def collect(self):
        if not self.dirty or not self.fields:
            return
        cfg = copy.deepcopy(self.config)
        bus = next(c for c in cfg["channels"] if c["channel"] == self.active)
        val = lambda key:self.fields[key].get()
        bus["bitrate"] = int(val("baud"))
        bus["tx_mailboxes"] = "auto" if val("mb") == "auto" else int(val("mb"))
        r = self.by_name[self.key]
        opt = {"initial":{s:int(val(("initial",s))) for s in r.initial}}
        if r.direction == "tx":
            opt.update(period_ms=int(val("time")), event=val("event")=="是")
        else:
            opt.update(timeout_ms=int(val("time")), substitute={s:int(val(("substitute",s))) for s in r.initial})
        bus["messages"][r.msg.name] = opt
        generate.load(self.path,cfg,check_capacity=False)
        self.config = cfg

    def refresh(self, ch, key=None):
        _, channels, routes = generate.load(self.path,self.config,check_capacity=False)
        self.active = ch
        self.bus = channels[ch]
        self.by_name = {r.msg.name:r for r in routes if r.node==ch}
        self.row = next(r for r in generate.resources(routes,channels) if r["channel"]==ch)
        for widget in self.tabs.winfo_children():
            widget.destroy()
        for n in sorted(channels):
            ttk.Button(self.tabs,text=f"CAN{n}   ·   {channels[n]['bitrate']//1000} kbit/s",
                       style="Action.TButton" if n==ch else "TButton",
                       command=lambda n=n:self.switch(n)).pack(side="left",padx=3)
        ttk.Button(self.tabs,text="选择 DBC",command=self.browse).pack(side="right")
        self.file.config(text=f"{self.bus['dbc']}     /     ECU  {self.config['ecu']}     /     {self.path}")
        self.draw()
        self.tree.delete(*self.tree.get_children())
        for name,r in self.by_name.items():
            mode = ("混合" if r.ms and r.event else "周期" if r.ms else "事件") if r.direction=="tx" else "—"
            mb = f"MB{self.row['rx'][name]}" if r.direction=="rx" else "共享 TX"
            self.tree.insert("", "end", iid=name, values=(r.direction.upper(), name,
                f"0x{r.msg.frame_id:X}  {'EXT' if r.extended else 'STD'}", r.msg.length, r.ms, mode, mb))
        self.key = key if key in self.by_name else next(iter(self.by_name))
        self.tree.selection_set(self.key)
        self.tree.see(self.key)
        self.edit()

    def draw(self):
        if not hasattr(self,"row"):
            return
        row = self.row
        bad = len(row["rx"])>row["rx_capacity"] or row["periodic_percent"]>=100
        label = "超限" if bad else "可用"
        self.resources.config(foreground="#ae382c" if bad else "#116c68",text=(
            f"{label}    已用 {row['used']}/16    RX {len(row['rx'])}    占位 {int(row['placeholder'])}    "
            f"TX {len(row['tx'])}    剩余 {row['free']}    周期发送负载下限 {row['periodic_percent']}%"))
        c = self.canvas
        c.delete("all")
        w = c.winfo_width()/16
        for i in range(16):
            mode,color = (("TX","#146963") if i in row["tx"] else
                          ("RX","#315b8a") if i in row["rx"].values() else
                          ("占位","#8d6226") if i==0 and row["placeholder"] else ("空","#dce5ed"))
            c.create_rectangle(i*w+1,2,(i+1)*w-2,49,fill=color,outline="")
            c.create_text((i+.5)*w,25,text=f"MB{i}\n{mode}",justify="center",
                          fill="#526579" if mode=="空" else "white")

    def select(self, _):
        selected = self.tree.selection()
        if selected and selected[0] != self.key:
            self.switch(self.active,selected[0])

    def switch(self, ch, key=None):
        try:
            self.collect()
            self.refresh(ch,key)
        except ERRORS as exc:
            self.tree.selection_set(self.key)
            messagebox.showerror("配置错误",str(exc))

    def edit(self):
        self.fields.clear()
        for parent in (self.form,self.signal_box):
            for child in parent.winfo_children():
                child.destroy()
        r = self.by_name[self.key]
        tx = r.direction=="tx"
        bus = next(b for b in self.config["channels"] if b["channel"]==self.active)
        for label,key,value,choices in [("波特率","baud",bus["bitrate"],None),
               ("TX 邮箱","mb",bus["tx_mailboxes"],["auto","1","2","3","4"]),
               ("周期 ms" if tx else "超时 ms","time",r.ms,None),
               ("允许事件","event","是" if r.event else "否",["是","否"])]:
            if key=="event" and not tx:
                continue
            ttk.Label(self.form,text=label).pack(side="left",padx=6)
            self.field(self.form,key,value,choices=choices).pack(side="left")
        ttk.Button(self.form,text="刷新分析",command=lambda:self.switch(self.active,self.key)).pack(side="right")
        for j,text in enumerate(["信号","起始位","位长","字节序","初值","超时替代" if not tx else ""]):
            ttk.Label(self.signal_box,text=text,width=19 if j==0 else 13).grid(row=0,column=j,padx=5,pady=2)
        for i,s in enumerate(r.msg.signals,1):
            for j,text in enumerate([s.name,s.start,s.length,"Intel" if s.byte_order=="little_endian" else "Motorola"]):
                tk.Label(self.signal_box,text=text,bg="white").grid(row=i,column=j,padx=5,pady=2)
            for j,k in enumerate(["initial"] if tx else ["initial","substitute"],4):
                self.field(self.signal_box,(k,s.name),getattr(r,k)[s.name],13).grid(row=i,column=j)
        self.signal_canvas.yview_moveto(0)

    def browse(self):
        file = filedialog.askopenfilename(initialdir=self.path.parent,filetypes=[("DBC","*.dbc")])
        if not file:
            return
        try:
            self.collect()
            cfg = copy.deepcopy(self.config)
            bus = next(b for b in cfg["channels"] if b["channel"]==self.active)
            try:
                bus["dbc"] = Path(os.path.relpath(file,self.path.parent)).as_posix()
            except ValueError:
                bus["dbc"] = Path(file).as_posix()
            if not messagebox.askyesno("更换矩阵","更换本通道 DBC 并清空本通道的时间及信号覆盖值？保存后生效。"):
                return
            bus["messages"] = {}
            generate.load(self.path,cfg,check_capacity=False)
            self.config = cfg
            self.refresh(self.active)
            self.change()
        except ERRORS as exc:
            messagebox.showerror("无法加载",str(exc))

    def save(self):
        try:
            self.collect()
            if self.path.read_bytes()!=self.original:
                raise ValueError("配置已被外部修改，请重新读取。")
            files = generate.render(self.path,self.config)
            data = (json.dumps(self.config,ensure_ascii=False,indent=2)+"\n").encode()
            generate.save_outputs(self.path,files)
            self.path.write_bytes(data)
            self.original = data
            self.dirty = False
            self.refresh(self.active,self.key)
            self.status.config(text="已保存配置并更新 generated。请重新编译并验证。")
        except ERRORS as exc:
            messagebox.showerror("生成失败",str(exc))

    def reload(self):
        if self.dirty and not messagebox.askyesno("重新读取","放弃未保存的修改？"):
            return
        try:
            data = self.path.read_bytes()
            cfg = json.loads(data)
            _, channels, _ = generate.load(self.path,cfg,check_capacity=False)
            self.config, self.original, self.dirty = cfg, data, False
            self.refresh(self.active if self.active in channels else min(channels))
        except ERRORS as exc:
            messagebox.showerror("重新读取失败",str(exc))

    def close(self):
        if not self.dirty or messagebox.askyesno("退出","放弃未保存的修改？"):
            self.root.destroy()


if __name__ == "__main__":
    root = tk.Tk()
    try:
        Editor(root,Path(sys.argv[1]) if len(sys.argv)>1 else DEFAULT)
    except ERRORS as exc:
        root.withdraw()
        messagebox.showerror("无法打开通信矩阵", str(exc))
        root.destroy()
        sys.exit(1)
    root.mainloop()
