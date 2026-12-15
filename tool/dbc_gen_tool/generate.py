"""Generate classical CAN codecs, DbcComm routes and CVM014x mailbox tables."""
import argparse
from dataclasses import dataclass
import json
from pathlib import Path
import re
import sys

import cantools
from cantools.database.can import c_source

ROOT = Path(__file__).resolve().parent


@dataclass(frozen=True)
class Route:
    node: int
    direction: str
    name: str
    extended: bool
    msg: object
    ms: int
    initial: dict
    substitute: dict
    event: bool

    @property
    def macro(self):
        return self.name.upper()


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def signal_values(msg, values, defaults):
    require(isinstance(values, dict), f"{msg.name}: expected signal map")
    require(not set(values).difference(s.name for s in msg.signals), f"{msg.name}: unknown signal")
    result = {}
    for sig in msg.signals:
        val = values.get(sig.name, defaults[sig.name])
        lo = -(1 << (sig.length - 1)) if sig.is_signed else 0
        hi = (1 << (sig.length - int(sig.is_signed))) - 1
        require(type(val) is int and lo <= val <= hi, f"{msg.name}.{sig.name}: raw value outside {lo}..{hi}")
        result[sig.name] = val
    return result


def resources(routes, channels):
    report = []
    for ch, bus in sorted(channels.items()):
        local = [r for r in routes if r.node == ch]
        rx = [r for r in local if r.direction == "rx"]
        tx = [r for r in local if r.direction == "tx"]
        n = max(1, len(rx))
        m = bus["tx_mailboxes"]
        # Classical CAN, including intermission, before stuffing, retries or event traffic.
        bits = sum((47 + 20 * r.extended + 8 * r.msg.length) * 1000 / r.ms
                   for r in tx if r.ms)
        report.append(dict(channel=ch, rx={r.msg.name:i for i,r in enumerate(rx)},
                           placeholder=not rx, tx=list(range(n, n+m)), used=n+m,
                           free=16-n-m, rx_capacity=min((34,14,14)[ch],16-m),
                           periodic_percent=round(100 * bits / bus["bitrate"], 3)))
    return report


def load(path, config=None, check_capacity=True):
    cfg = config if config is not None else json.loads(path.read_text(encoding="utf-8-sig"))
    require(set(cfg) == {"ecu", "channels"}, "Invalid network fields")
    ecu = cfg["ecu"]
    routes, channels, matrices = [], {}, {}
    for raw in cfg["channels"]:
        bus = dict(raw)
        require(set(bus) == {"channel", "dbc", "bitrate", "tx_mailboxes", "messages"}, "Invalid channel fields")
        ch, baud, tx = bus["channel"], bus["bitrate"], bus["tx_mailboxes"]
        require(type(ch) is int and ch in range(3) and ch not in channels, "Duplicate or invalid channel")
        require(type(baud) is int and 0 < baud <= 1000000, f"CAN{ch}: invalid bitrate")
        require(tx == "auto" or (type(tx) is int and 1 <= tx <= 4), f"CAN{ch}: invalid TX mailbox count")
        db = cantools.database.load_file(path.parent / bus["dbc"], strict=True)
        require(ecu in {n.name for n in db.nodes}, f"CAN{ch}: unknown ECU")
        settings = bus["messages"]
        require(isinstance(settings, dict) and not set(settings).difference(m.name for m in db.messages),
                f"CAN{ch}: unknown message settings")
        require(db.messages and len({m.name for m in db.messages}) == len(db.messages), "Empty or duplicate messages")
        channels[ch], matrices[ch] = bus, db
        seen = set()
        for m in db.messages:
            key = m.name
            opt = settings.get(key, {})
            require(re.fullmatch("[A-Za-z][A-Za-z0-9_]*", key), f"Invalid name: {key}")
            require(not m.is_fd and 1 <= m.length <= 8 and m.signals, f"{key}: classical CAN only")
            require(all(not s.is_float and not s.is_multiplexer and not s.multiplexer_ids
                        for s in m.signals), f"{key}: float or multiplexed signals unsupported")
            send = ecu in m.senders
            receive = any(ecu in s.receivers for s in m.signals)
            require(send != receive, f"{key}: ambiguous or missing direction for {ecu}")
            direction = "tx" if send else "rx"
            require((direction, m.frame_id) not in seen, f"CAN{ch}: ambiguous {direction} ID {m.frame_id:#x}")
            seen.add((direction, m.frame_id))
            keys = {"initial","period_ms","event"} if send else {"initial","timeout_ms","substitute"}
            require(isinstance(opt, dict) and set(opt) <= keys, f"{key}: invalid {direction} settings")
            ms = opt.get("period_ms", m.cycle_time or 0) if send else opt.get("timeout_ms", 0)
            require(type(ms) is int and 0 <= ms <= 65535, f"{key}: time outside 0..65535 ms")
            event = opt.get("event", ms == 0) if send else False
            require(type(event) is bool and (not send or event or ms), f"{key}: TX disabled")
            initial = signal_values(m, opt.get("initial", {}), {s.name:s.raw_initial or 0 for s in m.signals})
            sub = signal_values(m, opt.get("substitute", {}), initial)
            name = f"can{ch}_" + c_source.camel_to_snake_case(key)
            routes.append(Route(ch, direction, name, m.is_extended_frame, m, ms, initial, sub, event))
        if tx == "auto":
            bus["tx_mailboxes"] = 2 if any(r.node == ch and r.direction == "tx" for r in routes) else 1
    require(len({r.macro for r in routes}) == len(routes), "C name collision")
    require({r.direction for r in routes} == {"tx", "rx"}, "Need both RX and TX for this profile")
    if check_capacity:
        for row in resources(routes, channels):
            require(len(row["rx"]) <= row["rx_capacity"], f"CAN{row['channel']}: mailbox overflow")
            require(row["periodic_percent"] < 100, f"CAN{row['channel']}: impossible periodic load")
    return matrices, channels, routes


def initializer(values):
    fields = []
    for name, value in values.items():
        key = c_source.camel_to_snake_case(name)
        require(re.fullmatch("[a-z_][a-z0-9_]*", key), f"Invalid signal name: {name}")
        literal = str(value)
        if value == -(1 << 63):
            literal = "(-9223372036854775807LL - 1LL)"
        elif value >= 1 << 63:
            literal += "ULL"
        fields.append(f".{key} = {literal}")
    return "{ " + ", ".join(fields) + " }"


def hal_config(channels, routes):
    lines = []
    for ch, bus in sorted(channels.items()):
        local = [r for r in routes if r.node == ch]
        # HAL requires one RX slot even on a transmit-only controller.
        filters = [r for r in local if r.direction == "rx"] or local[:1]
        lines.append(f"static const hal_can_mb_filter_t filters{ch}[] = {{")
        for r in filters:
            kind = "EXT" if r.extended else "STD"
            lines.append(f"    {{ .id = {r.macro}_FRAME_ID, .mask = HAL_CAN_ID_MAX_{kind}, .id_type = HAL_CAN_ID_{kind} }},")
        n, tx = len(filters), bus["tx_mailboxes"]
        lines += ["};", f'_Static_assert({n}U <= HAL_CAN{ch}_RX_MB_CAP, "RX cap");',
                  f'_Static_assert({tx}U <= HAL_CAN_TX_MB_CAP, "TX cap");',
                  f'_Static_assert({n+tx}U <= HAL_CAN_MB_IRQ_COVER, "IRQ coverage");',
                  f"static const hal_can_mb_cfg_t bus{ch} = {{",
                  f"    .rx_filter = filters{ch}, .rx_filter_num = {n}U,",
                  f'    .tx_mb_num = {tx}U, .baudrate = {bus["bitrate"]}U', "};", ""]
    lines.append("const cfg_can_channel_t cfg_can_channels[CFG_CAN_COUNT] = {")
    for ch in sorted(channels):
        lines.append(f'    [{ch}] = {{ .name = "CAN{ch}", .bus = &hal_can{ch}, .enabled = 1U, .mb = &bus{ch} }},')
    return "\n".join(lines + ["};", ""])


def bindings(routes):
    api, callbacks, tables, enable = [], [], [], []
    defaults, timeouts, checks = [], [], []
    for direction, typ, action, field in [("rx", "Rx", "unpack", "timeout"), ("tx", "Tx", "pack", "period")]:
        rows = [r for r in routes if r.direction == direction]
        info, slots = [], []
        for i, r in enumerate(rows):
            name, macro = r.name, r.macro
            api.append(f"#define {macro}_CHANNEL ({r.node}U)")
            if direction == "rx":
                defaults.append(f"    apply_{name}(false);")
                timeouts.append(f"    apply_{name},")
                checks.append(f"    {{ {macro}_IS_EXTENDED, {macro}_LENGTH }},")
                api.append(f"void on_{name}(const struct {name}_t *signals);")
                callbacks.append(f"""static void apply_{name}(bool expired)
{{
    static const struct {name}_t initial = {initializer(r.initial)};
    static const struct {name}_t replacement = {initializer(r.substitute)};

    on_{name}(expired ? &replacement : &initial);
}}

static void unpack_{name}(DbcCommType *obj, const DbcComm_CanMsgType *msg)
{{
    struct {name}_t signals;
    (void)obj;
    if ((msg->extended == {macro}_IS_EXTENDED) && (msg->length == {macro}_LENGTH) &&
        ({name}_unpack(&signals, msg->data, msg->length) == 0)) {{
        on_{name}(&signals);
    }}
}}
""")
            else:
                api += [f"void fill_{name}(struct {name}_t *signals);", f"void request_{name}(void);", f"#define {macro}_EVENT {int(r.event)}U"]
                callbacks.append(f"""static void pack_{name}(DbcCommType *obj, DbcComm_CanMsgType *msg)
{{
    struct {name}_t signals = {initializer(r.initial)};
    (void)obj;
    fill_{name}(&signals);
    msg->id = {macro}_FRAME_ID;
    msg->extended = {macro}_IS_EXTENDED;
    msg->length = 0U;
    if ({name}_pack(msg->data, &signals, sizeof(msg->data)) == (int){macro}_LENGTH) {{
        msg->length = {macro}_LENGTH;
    }}
}}

void request_{name}(void)
{{
    if ({macro}_EVENT != 0U) {{
        pending[{i}] = true;
    }}
}}
""")
            info.append(f"    {{ .node = DBCCOMM_NODE_{r.node}, .id = {macro}_FRAME_ID, .{field}_ms = {r.ms}.0F, .{action}Msg = {action}_{name} }},")
            slots.append(f"    {{ .pInfo = &{direction}_info[{i}] }},")
        tables += [f"static const DbcComm_{typ}MsgInfoType {direction}_info[] = {{", *info, "};",
                   f"static DbcComm_{typ}MsgType {direction}[] = {{", *slots, "};", ""]
        for ch in sorted({r.node for r in rows}):
            enable.append(f"    DbcComm_Enable{typ}(&dbc, DBCCOMM_NODE_{ch}, true);")
            if direction == "rx":
                enable.append(f"    hal_can_set_rx_callback(&hal_can{ch}, receive);")
    return dict(api=api, callbacks=callbacks, tables=tables, enable=enable,
                defaults=defaults, timeouts=timeouts, checks=checks,
                rx_count=[str(len(defaults))], tx_count=[str(len(routes)-len(defaults))])


def render(path, config=None):
    matrices, channels, routes = load(path, config)
    files = {}
    includes = []
    for ch, db in sorted(matrices.items()):
        prefix = f"can{ch}"
        h, c, _, _ = c_source.generate(db, prefix, prefix+".h", prefix+".c", "fuzzer.c",
                                      floating_point_numbers=False)
        files[prefix+".h"], files[prefix+".c"] = h, c
        includes.append(f'#include "{prefix}.h"')
        for r in routes:
            if r.node == ch:
                require(f"#define {r.macro}_FRAME_ID " in h, f"Codec name mismatch: {r.name}")
    values = {k: "\n".join(v) for k, v in bindings(routes).items()}
    values["includes"] = "\n".join(includes)
    files["resources.json"] = json.dumps(resources(routes, channels), indent=2) + "\n"
    values["filters"] = hal_config(channels, routes).rstrip()
    for name in ("cfg_can.c", "dbc_routes.c", "dbc_routes.h"):
        text = (ROOT / (name + ".in")).read_text(encoding="utf-8")
        for k, v in values.items():
            text = text.replace("@"+k+"@", v)
        files[name] = text
    return {name: text.encode() if name.endswith(".json") else re.sub(r"(generated by cantools version [\d.]+) [^\n]+", r"\1", text)
            .replace("\n", "\r\n").encode() for name, text in files.items()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("config", type=Path)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    save_outputs(args.config, render(args.config), args.check)


def save_outputs(config, files, check=False):
    out = config.resolve().parent / "generated"
    stale = []
    for name, data in files.items():
        path = out / name
        if path.exists() and path.read_bytes() == data:
            continue
        if check:
            stale.append(name)
        else:
            out.mkdir(exist_ok=True)
            path.write_bytes(data)
    if stale:
        sys.exit("Stale generated files: " + ", ".join(stale))
    print("PASS" if check else "Generated", *files)


if __name__ == "__main__":
    main()
