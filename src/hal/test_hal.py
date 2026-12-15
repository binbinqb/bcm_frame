"""在主机提取 HAL 实际函数，以模拟寄存器检查边界和故障路径。运行 python test_hal.py。"""
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent


def function(path, name):
    source = (ROOT / path).read_text(encoding="utf-8")
    match = re.search(r"(?m)^[\w \*]+" + name + r"\([^;{}]*\)\s*\{", source)
    if not match:
        raise ValueError(name)
    return source[match.start():source.index("\n}", match.end()) + 2] + "\n"


def suite():
    yield "dwt", """
static struct {unsigned DEMCR;} debug;
static struct {unsigned CTRL; volatile unsigned CYCCNT;} counter;
#define CoreDebug (&debug)
#define DWT (&counter)
#define CoreDebug_DEMCR_TRCENA_Msk 1U
#define DWT_CTRL_CYCCNTENA_Msk 1U
static unsigned s_core_hz;
""" + function("tick/hal_systick_common_cvm014x.c", "hal_systick_impl_core_setup"), """
CHECK(hal_systick_impl_core_setup(120000000)!=0 && s_core_hz==0);
""", ("DWT->CYCCNT != 0U", "true")

    yield "tick", """
static unsigned s_tick_ms, reload;
static int SysTick_Config(unsigned ticks) {reload=ticks; return 0;}
int hal_systick_impl_core_setup(uint32_t hz) {return hz==0;}
""" + function("tick/hal_systick_cvm014x.c", "hal_systick_init"), """
CHECK(hal_systick_init(120000000,1)==0 && reload==120000);
CHECK(hal_systick_init(120000000,2)!=0);
CHECK(hal_systick_init(999,1)!=0);
""", ("period_ms != 1U", "period_ms == 0U")

    yield "spi", """
#include "hal_spi.h"
#define SPIDRV_TX_FIFO_SIZE 16
static struct {int reg;} s_drv;
static uint32_t now;
static int tx=16, empty=1;
static int SpiReg_GetTxFifoCounter(int reg) {(void)reg; return tx;}
static bool SpiReg_GetRxFifoEmptyState(int reg) {(void)reg; return empty;}
static uint32_t hal_systick_ms(void) {return now;}
""" + function("tick/hal_systick_common_cvm014x.c", "hal_systick_elapsed") + function(
        "spi/hal_spi0_cvm014x.c", "wait_fifo"), """
uint32_t left=3;
CHECK(!wait_fifo(0,&left,false) && left==0);
left=2;
CHECK(!wait_fifo(0,&left,true) && left==0);
left=4; tx=0; empty=0;
CHECK(wait_fifo(UINT32_MAX-5,&left,true) && left==3);
now=94;
CHECK(!wait_fifo(UINT32_MAX-5,&left,false));
""", ("*remaining > 0U", "*remaining >= 0U")

    parse_c = "../middleware/shell/sh_parse.c"
    parsers = "".join(function(parse_c, name) for name in
                      ("sh_is_digit", "sh_take_u32", "sh_parse_u32",
                       "sh_parse_hex", "sh_parse_u32_auto"))
    yield "parse", parsers, """
uint32_t v=0;
CHECK(!sh_parse_u32(NULL,&v));
CHECK(sh_parse_u32("12",&v) && v==12);
CHECK(!sh_parse_u32("12a",&v));
CHECK(!sh_parse_u32("4294967296",&v));
CHECK(sh_parse_hex("ff",&v) && v==255);
CHECK(sh_parse_hex("0x1A",&v) && v==26);
CHECK(sh_parse_hex("1A",&v) && v==26);
CHECK(!sh_parse_hex("12g",&v));
CHECK(!sh_parse_hex("0x",&v));
CHECK(!sh_parse_hex("",&v));
CHECK(sh_parse_u32_auto("010",&v) && v==10);
CHECK(sh_parse_u32_auto("0x10",&v) && v==16);
CHECK(!sh_parse_u32_auto("zz",&v));
""", ("return sh_parse_hex(s, val);", "return sh_parse_u32(s, val);")

    cmd = "spi/cmd/hal_spi_cmd.c"
    yield "spi_cmd", """
#include "hal_spi.h"
#include <string.h>
#define hal_sh_print(...) ((void)0)
static unsigned reads;
static hal_status_t receive(hal_spi_t *bus,void *data,uint32_t count) {
    (void)bus;(void)data;reads+=count;return HAL_OK;
}
static const hal_spi_ops_t ops={.read=receive};
static hal_spi_t bus={.ops=&ops,.initialized=1,.frame_bits=16};
static hal_spi_t *bus_from_arg(int argc,char *argv[],uint8_t *idx){
    (void)argc;(void)argv;*idx=0;return &bus;
}
""" + parsers + "".join(function(cmd, name) for name in
              ("parse_bytes", "spi_cmd_read")), """
char *args[]={"spi","r","0","32"};
uint8_t data[2];
spi_cmd_read(4,args);
CHECK(!reads);
bus.frame_bits=8;spi_cmd_read(4,args);
CHECK(reads==32);
args[3]="33";spi_cmd_read(4,args);
CHECK(reads==32);
args[3]="100";CHECK(parse_bytes(4,args,3,data,2)==0);
args[3]="ff";CHECK(parse_bytes(4,args,3,data,2)==1 && data[0]==255);
""", ("u->frame_bits != HAL_SPI_FRAME_8BIT", "false")

    yield "uart_cmd", """
#include "hal_uart.h"
#define hal_sh_print(...) ((void)0)
static hal_uart_t u0={0},u1={0};
static const struct { const char *name; hal_uart_t *uart; unsigned cfg; }
    cfg_uart_channels[] = {{"U0",&u0,0},{"U1",&u1,0}};
static const uint8_t cfg_uart_channel_count=2U;
""" + parsers + function("uart/cmd/hal_uart_cmd.c", "ch_from_arg"), """
char *bad[]={"uart","send","abc"};
char *ok[]={"uart","send","1"};
char *big[]={"uart","send","999999999999"};
uint8_t idx=9;
CHECK(ch_from_arg(3,bad,&idx)==NULL && idx==9);
CHECK(ch_from_arg(3,big,&idx)==NULL && idx==9);
CHECK(ch_from_arg(3,ok,&idx)==&u1 && idx==1);
""", ("if (!sh_parse_u32(argv[2], &n)) {", "if (false) {")

    yield "i2c", """
#include "hal_i2c.h"
#define I2CDRV_FASTSPEED_UPPER_FREQ_VALUE 1000000U
#define HAL_CLOCK_I2C 0
#define I2C 0
#define I2CDRV_NODE_MODE_AS_MASTER 0
#define I2CDRV_ADDR_MODE_7BIT 0
#define I2CDRV_SPEED_MODE_STANDARD_100KBIT 1
#define I2CDRV_SPEED_MODE_FAST_400KBIT_1000KBIT 2
#define I2CDRV_ISR_SRC_ALL 0
typedef struct {struct {unsigned busClockFreq,sclFreq,nodeMode,addressMode,ownAddress,
targetAddress,restartBitEn,speedMode;} basicParameters;} I2cDrv_InitCfgType;
static int s_drv, calls;
static bool recovered;
static bool i2c_bus_recover(void) {return recovered;}
static int hal_clock_enable(int id,uint32_t *freq){(void)id;*freq=60000000;return HAL_OK;}
static void I2cDrv_Init(int *d,int base){*d=base;}
static void I2cDrv_GetDefaultConfig(I2cDrv_InitCfgType *cfg){(void)cfg;}
static void I2cDrv_SetConfig(int *d,I2cDrv_InitCfgType *cfg){(void)d;(void)cfg;calls++;}
static void I2cDrv_SetInterruptReq(int *d,int id,bool state){(void)d;(void)id;(void)state;}
""" + function("i2c/hal_i2c0_cvm014x.c", "i2c_init") + function(
        "i2c/hal_i2c0_cvm014x.c", "i2c_set_baudrate"), """
hal_i2c_t bus={0};
CHECK(i2c_init(&bus,0)==HAL_ERR_PARAM);
CHECK(i2c_init(&bus,1)==HAL_ERR_PARAM);
CHECK(i2c_init(&bus,1000001)==HAL_ERR_PARAM);
CHECK(i2c_init(&bus,100000)==HAL_OK && calls==1);
CHECK(i2c_init(&bus,100000)==HAL_OK && calls==1);
CHECK(i2c_init(&bus,400000)==HAL_ERR_ALREADY_INIT);
bus.faulted=1;
CHECK(i2c_init(&bus,100000)==HAL_ERR_HARDWARE && bus.faulted && calls==1);
CHECK(i2c_set_baudrate(&bus,400000)==HAL_ERR_HARDWARE && calls==1);
recovered=true;
CHECK(i2c_init(&bus,100000)==HAL_OK && !bus.faulted && calls==2);
CHECK(i2c_set_baudrate(&bus,0)==HAL_ERR_PARAM);
CHECK(i2c_set_baudrate(&bus,400000)==HAL_OK && bus.baudrate==400000);
""", ("&& !i2c_bus_recover()", "&& false")

    yield "uart", """
#include "hal_uart.h"
typedef size_t lwrb_sz_t;
static unsigned s_rx_pending=1,s_rx_ring=18,total;
static size_t lwrb_get_full(unsigned *ring){return *ring;}
static size_t lwrb_read(unsigned *ring,uint8_t *buf,size_t n){
    (void)buf; if(n>*ring)n=*ring; *ring-=n; return n;
}
static void deliver(const uint8_t *buf,uint32_t n){
    (void)buf;total+=n;if(total==16){s_rx_ring+=3;s_rx_pending=1;}
}
static hal_uart_rx_callback_t s_rx_cb=deliver;
""" + function("uart/hal_uart0_cvm014x.c", "uart_poll"), """
uart_poll(NULL);
CHECK(total==18 && s_rx_ring==3 && s_rx_pending);
uart_poll(NULL);
CHECK(total==21 && !s_rx_ring);
""", ("remaining -= n;", "remaining = lwrb_get_full(&s_rx_ring);")

    yield "boot", """
#include "hal.h"
#define HAL_LC_TICK_FAIL 0U
#define HAL_LC_TICK_OK 1U
#define HAL_LC_TICK_PROBE_US 10000U
#define HAL_LC_TICK_MIN_MS 10U
static hal_boot_info_t s_info;
static unsigned s_core_clk_hz, reports, now, advance;
static int fail;
static int hal_cmu_init(void){return 0;}
static int hal_systick_init(unsigned hz,unsigned ms){(void)hz;(void)ms;return fail;}
static unsigned hal_systick_ms(void){return now;}
static void hal_systick_delay_us(unsigned us){(void)us;now+=advance;}
void hal_boot_report_hook(hal_boot_stage_t stage){(void)stage;reports++;}
""" + function("hal_lifecycle.c", "Hal_Start"), """
CHECK(Hal_Start()==HAL_ERR_NOT_INIT);
s_core_clk_hz=120000000;fail=1;advance=10;
CHECK(Hal_Start()==HAL_ERR_HARDWARE && reports==1 && now==0);
fail=0;advance=0;
CHECK(Hal_Start()==HAL_ERR_HARDWARE && reports==2);
advance=10;
CHECK(Hal_Start()==HAL_OK && reports==3);
""", ("return HAL_ERR_HARDWARE;", "return HAL_OK;")


def run():
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder)
        (path / "autoconf.h").write_text("#define CFG_USE_RTOS 0\n")
        for label, code, checks, (before, after) in suite():
            if code.count(before) != 1:
                raise ValueError(label)
            for mutant in (False, True):
                case_dir = path / f"{label}_{int(mutant)}"
                case_dir.mkdir()
                source = code.replace(before, after) if mutant else code
                program = '#include "hal_comm.h"\n#define CHECK(x) if(!(x))return 17\n'
                program += source + "\nint main(void){\n" + checks + "\nreturn 0;}\n"
                c_file, exe = case_dir / "check.c", case_dir / "check.exe"
                c_file.write_text(program, encoding="utf-8")
                subprocess.run(["gcc", "-std=c99", "-O1", "-Werror", "-I", path, "-I", ROOT / "include",
                                c_file, "-o", exe], check=True)
                try:
                    rc = subprocess.run([exe], timeout=2).returncode
                except subprocess.TimeoutExpired:
                    if not mutant or label != "spi":
                        raise
                    rc = 17
                if rc != (17 if mutant else 0):
                    raise RuntimeError((label, mutant, rc))
            print(label, "PASS, mutation rejected")


if __name__ == "__main__":
    run()

