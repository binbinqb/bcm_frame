"""按官方 CVM0146 UART Flash 例程生成双目标 Keil 工程，同步生成独立的 CanIf 回显表。"""
from copy import deepcopy
from pathlib import Path
from xml.etree import ElementTree as ET
import os
import sys

os.chdir(Path(__file__).resolve().parent)
src = Path("../../src")
cpu = src / "cpu/CVM014x"
sdk = cpu / "CVA_MCU_SDK_M01xx++++KEIL/CVA_MCU_SDK_M01xx_2-3"
device = sdk / "platform/devices/CVM014x"
example = sdk / "examples/CVM0146/driver_examples/uart_interrupt_rx_tx/uart_interrupt_rx_tx.uvprojx"
startup = device / "drivers/cpu/startup"
scatter = device / "linker/CVM0146_flash.sct"
hal = src / "hal"
headers = hal / "include"
cfg = src / "cfg/platform/periph"
ring = src / "kernel/lwrb"
sys.path.insert(0, str(Path("../../tools/cfg_tool/backend").resolve()))
from cfg_tool import gen_canif, store
from cfg_tool.model import Frame

# 沿用常规 PDU 编号，只在本工程增加 CAN0 收帧和两路回显。
matrix, rev = store.load_can(Path("../../tools/cfg_tool/config/bcm_l1/cfg.yaml"))
matrix.frames = [f for f in matrix.frames if not f.when]
for frame in matrix.frames:
    if frame.name in ("can0_if_status", "can0_if_ctrl"):
        frame.pdu_id = 4 if frame.name == "can0_if_status" else 5
        frame.link = "if"
        frame.note = None
for pdu, bus, ident, ide in [(9, "CAN0_BODY", 0x124, "ext"),
                             (10, "CAN1_BODY", 0x622, "std"),
                             (11, "CAN1_BODY", 0x124, "ext")]:
    matrix.frames.append(Frame(name=f"echo_{pdu}", id=ident, id_type=ide, bus=bus,
                               direction="tx", pdu_id=pdu, link="if"))
body = gen_canif.render(matrix, rev)
body = body[body.index('#include "periph/cfg_canif.h"'):]
head = f"""/**
 * @file cfg_canif.c
 * @brief EVK 专用双路回显表，由 create.py 从 {rev} 派生。
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 增加测试接收与回显路由 |
 */
"""
Path("cfg_canif.c").write_bytes((head + body).replace("\n", "\r\n").encode())
boards = "clock irq port cmu uart can adc i2c".split()
drivers = "adc clock cmu flash i2c pins reset spi uart".split()

# 仓库版 FlexCAN 提供 HAL 使用的 ConfigureBounded，不能替换为原版。
groups = {
    "user": [Path("main.c"), Path("ac6.h")],
    "board_cfg": [Path(x) for x in ("autoconf.h", "cfg_canif.c", "cfg_spi.c", "periph/cfg_spi.h")]
                 + [cfg / "cfg_canif.h"] + [cfg / f"cfg_{name}.{ext}" for name in boards for ext in ("c", "h")],
    "trcv": [Path("trcv_tja1042.c"), Path("trcv_tja1042.h")],
    "src/bsw/can/canif": [src / "bsw/can/canif/canif.c", src / "bsw/include/canif.h", src / "bsw/include/det.h"],
    "src/cpu": [startup / x for x in ("startup_M014x.S", "startup.c", "system_M014x.c", "system_M014x.h")]
               + [scatter, device / "drivers/cpu/irq/irq_drv.c"]
               + [device / f"drivers/{x}/{x}_drv.c" for x in drivers]
               + [cpu / f"drivers/flexcan/flexcan_drv.{ext}" for ext in ("c", "h")],
    "src/hal/core": [hal / f"hal_{x}.c" for x in ("comm", "lifecycle", "log")]
                    + [headers / x for x in ("hal.h", "hal_comm.h", "hal_log.h", "hal_types.h", "hal_fwd.h")],
}
modules = {
    "adc": ["adc", "adc0_cvm014x", "adc1_cvm014x"],
    "cache": ["cache_cvm014x"],
    "can": ["can", "can0_cvm014x", "can1_cvm014x"],
    "clock": ["clock_cvm014x"],
    "cmu": ["cmu_cvm014x"],
    "dflash": ["dflash_cvm014x"],
    "dio": ["dio", "dio_cvm014x"],
    "i2c": ["i2c", "i2c0_cvm014x"],
    "irq": ["irq_cvm014x"],
    "osif": ["osif"],
    "port": ["port", "port_cvm014x"],
    "rst": ["reset_cvm014x"],
    "spi": ["spi", "spi1_cvm014x"],
    "tick": ["systick_common_cvm014x", "systick_cvm014x"],
    "uart": ["uart", "uart2_cvm014x"],
}
for name, units in modules.items():
    folder = hal / name
    api = {"rst": "reset", "tick": "systick"}.get(name, name)
    files = [headers / f"hal_{api}.h"] + [folder / f"hal_{x}.c" for x in units]
    if name == "can":
        files.append(headers / "hal_can_rx_match.h")
    groups[f"src/hal/{name}"] = files + sorted(folder.glob("*.h"))
groups["src/bsw/mode"] = [src / "bsw/mode/mode_types.h",
                         src / "bsw/mode/cantrcv.h",
                         src / "bsw/mode/cantrcv.c"]
groups["src/kernel/lwrb"] = [ring / "lwrb.c", ring / "lwrb.h"]

# 先查仓库设备目录以选择带有超时扩展的 FlexCAN 头。
includes = [Path("."), src / "bsw/mode", src / "bsw/include", headers, src / "cfg/platform", cpu, device / "reg",
            device / "drivers/cpu/cmsis", device / "drivers/cpu/cva", ring]
ET.register_namespace("xsi", "http://www.w3.org/2001/XMLSchema-instance")
sample = ET.parse(example).find("./Targets/Target[TargetName='Debug_FLASH']")
doc = ET.fromstring('''<Project xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance"
    xsi:noNamespaceSchemaLocation="project_projx.xsd">
    <SchemaVersion>2.1</SchemaVersion><Header>### uVision Project, (C) Keil Software</Header>
    <Targets/></Project>''')
for target, opt in (("Debug", "2"), ("Release", "3")):
    t = deepcopy(sample)
    t.find("TargetName").text = target
    t.find("pCCUsed").text = "6240000::V6.24::ARMCLANG"
    common = t.find("TargetOption/TargetCommonOption")
    common.find("PackID").text = "CVA.M01.1.8.0"
    common.find("OutputName").text = "hal_evk"
    common.find("CreateHexFile").text = "1"
    for field in ("OutputDirectory", "ListingPath"):
        common.find(field).text = f".\\{target}\\"
    for flag in t.findall(".//RunUserProg1") + t.findall(".//RunUserProg2"):
        flag.text = "0"
    arm = t.find("TargetOption/TargetArmAds")
    arm.find("Cads/Optim").text = opt
    arm.find("ArmAdsMisc/useUlib").text = "1"
    c = arm.find("Cads/VariousControls")
    c.find("Define").text = "MCU_CVM0146FMLQ,_USE_EXT_OSC_,START_FROM_FLASH,BCM_CANIF_EVK"
    c.find("IncludePath").text = ";".join(p.as_posix() for p in includes)
    c.find("MiscControls").text = "-std=c11 -Wall -Wextra -include ac6.h -Wno-unused-parameter -fdata-sections"
    arm.find("LDads/ScatterFile").text = str(scatter)
    arm.find("LDads/Misc").text = '--predefine="-D__stack_size__=0x2000" --keep=cfg_port.o(port_pins) --keep=cfg_spi.o(port_pins)'
    tree = t.find("Groups")
    tree.clear()
    seen = set()
    for label, paths in groups.items():
        group = ET.SubElement(tree, "Group")
        ET.SubElement(group, "GroupName").text = label
        entries = ET.SubElement(group, "Files")
        for p in paths:
            if not p.is_file() or p.name in seen:
                raise ValueError(p)
            seen.add(p.name)
            item = ET.SubElement(entries, "File")
            ET.SubElement(item, "FileName").text = p.name
            ET.SubElement(item, "FileType").text = {".c": "1", ".S": "2"}.get(p.suffix, "5")
            ET.SubElement(item, "FilePath").text = str(p)
    doc.find("Targets").append(t)
ET.indent(doc)
ET.ElementTree(doc).write("hal_evk.uvprojx", encoding="utf-8", xml_declaration=True)


