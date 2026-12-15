"""Exercise generated firmware with real DbcComm, synthetic HAL and a wrapping clock."""
from pathlib import Path
import json
import subprocess
import tempfile

import generate

repo = generate.ROOT.parents[1]
sample = repo / "project/can_rgb_dbc"
sdk = repo / "src/cpu/CVM014x/CVA_MCU_SDK_M01xx++++KEIL/CVA_MCU_SDK_M01xx_2-3/middleware/dbc"
path = sample / "network.json"
config = json.loads(path.read_text(encoding="utf8"))
tx = config["channels"][0]["messages"]["LedStatus"]
rx = config["channels"][1]["messages"]["ButtonsCmd"]
rx.update(initial={"Btn1":1}, substitute={"Btn1":0,"Btn2":1})
tx.update(initial={"Blue":1})
files = generate.render(path, config)

with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    for name,data in files.items():
        (work/name).write_bytes(data)
    (work/"hal_comm.h").write_text("""#pragma once
#include <stdint.h>
#include <stdbool.h>
typedef enum {HAL_OK, HAL_ERR_CAN_TX_FULL, HAL_ERR_NOT_READY, HAL_ERR_PARAM} hal_status_t;
""")
    (work/"hal_systick.h").write_text("#include <stdint.h>\nuint32_t hal_systick_ms(void);\n")
    (work/"hal_can.h").write_text("""#include "hal_comm.h"
#define HAL_CAN_ID_STD 0
#define HAL_CAN_ID_EXT 1
#define HAL_CAN_MAX_DLC 8
extern int hal_can1;
typedef struct { uint32_t id; uint8_t id_type,dlc,data[8]; } hal_can_frame_t;
typedef struct { uint8_t controller; uint32_t rx_at_ms; hal_can_frame_t frame; } hal_can_rx_event_t;
void hal_can_set_rx_callback(int *,void (*)(const hal_can_rx_event_t *));
hal_status_t hal_can_send_ch(uint8_t,const hal_can_frame_t *);
""")
    (work/"main.c").write_text("""#include "hal_can.h"
#include "dbc_routes.h"
#include <assert.h>
int hal_can1;
static uint32_t now=UINT32_MAX-49;
static int seen, calls, sent, busy;
static void (*receive)(const hal_can_rx_event_t *);
uint32_t hal_systick_ms(void){return now;}
void hal_can_set_rx_callback(int *p,void (*cb)(const hal_can_rx_event_t *)){
    assert(p==&hal_can1); receive=cb;
}
void on_can1_buttons_cmd(const struct can1_buttons_cmd_t *s){
    seen=s->btn1+2*s->btn2+4*s->btn3; calls++;
}
void fill_can0_led_status(struct can0_led_status_t *s){(void)s;}
hal_status_t hal_can_send_ch(uint8_t ch,const hal_can_frame_t *f){
    assert(ch==0 && f->id==0x18DA1E1A && f->data[0]==4);
    if(busy)return HAL_ERR_CAN_TX_FULL;
    sent++;return HAL_OK;
}
int main(void){
    dbc_routes_init();assert(calls==1 && seen==1);
    now+=99;dbc_routes_poll();assert(!sent);
    now++;dbc_routes_poll();assert(sent==1);
    hal_can_rx_event_t e={1,now,{0x18DA1EF1,1,8,{7}}};
    receive(&e);assert(calls==2 && seen==7);
    now+=499; e.rx_at_ms=now;e.frame.dlc=7;receive(&e);
    dbc_routes_poll();assert(calls==2 && sent==2);
    now++;dbc_routes_poll();assert(calls==3 && seen==2 && sent==3);
    now+=700;dbc_routes_poll();assert(calls==3 && sent==4);
    e.frame.dlc=8;receive(&e);assert(calls==3);
    e.rx_at_ms=now;receive(&e);assert(calls==4 && seen==7);
    busy=1;request_can0_led_status();dbc_routes_poll();assert(sent==4);
    busy=0;dbc_routes_poll();assert(sent==5);
    now+=500;dbc_routes_poll();assert(calls==5 && seen==2);
}
""")
    subprocess.run(["gcc","-std=c11","-I.", "-I",sdk,"main.c","dbc_routes.c","can0.c",
                    "can1.c",sdk/"dbc_comm.c","-o","test.exe"],cwd=work,check=True)
    subprocess.run([work/"test.exe"],cwd=work,check=True,timeout=5)
    print("PASS initial, timeout, recovery, stale, wrap, busy and missed periods")
