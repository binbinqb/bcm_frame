# Bcm_Frame

CVM014x 车身控制器工程。开发板入口见 [Keil 工程说明](project/hal_evk/readme.md)。

## 本地依赖

使用已获授权的 CVA M01xx SDK 2-3，将 Keil 版解压至
`src/cpu/CVM014x/CVA_MCU_SDK_M01xx++++KEIL/CVA_MCU_SDK_M01xx_2-3/`。
确认该目录下包含 `platform/devices/CVM014x`，再打开已有的
[hal_evk.uvprojx](project/hal_evk/hal_evk.uvprojx)。保留项目适配过的 FlexCAN 驱动。

完整厂商 SDK、芯片手册、根目录 `doc/` 和本机台架日志留在本地。
当前快照不含 `tools/cfg_tool`，运行 create.py 重新生成工程前需另备配置工具和矩阵。
