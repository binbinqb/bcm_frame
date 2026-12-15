# CAN 通信矩阵工具

双击 [open_matrix.cmd](open_matrix.cmd) 打开默认 RGB 项目。Python 需要带 Tk 的发行版，依赖固定为 cantools 45.3.1。也可从仓库根目录执行以下命令。

~~~powershell
python -m pip install -r tool/dbc_gen_tool/requirements.txt
python tool/dbc_gen_tool/matrix.py project/can_rgb_dbc/network.json
python tool/dbc_gen_tool/generate.py project/can_rgb_dbc/network.json
python tool/dbc_gen_tool/generate.py project/can_rgb_dbc/network.json --check
~~~

## 配置操作

1. 选择 CAN0 或 CAN1。每条总线有自己的 DBC 和以通道命名的 C 文件。报文名和 ID 可以跨通道重复。
2. 选择报文，编辑波特率、TX 邮箱数、发送周期、允许事件、接收超时及信号原始值。点击“刷新分析”查看 16 个邮箱的分配和周期负载。切换通道或报文时保留尚未保存的编辑。
3. “选择 DBC”替换所选通道的矩阵，并清空该通道的覆盖值。“重新读取”放弃未保存的配置。“保存并生成”更新 network.json 和 generated，不改 DBC 或业务源码。ID、位布局、缩放和节点关系由 DBC 编辑器维护。
4. 检查生成的 dbc_routes.h，按声明实现新增回调。重新编译并运行回归。更改总线编号或新增总线还需同步控制器、收发器、引脚、自动配置头和工程文件。示例工程已接入 CAN0 和 CAN1。

## 配置约定

[示例](../../project/can_rgb_dbc/network.json) 的 ecu 是本机节点。channels 中 dbc 路径相对于 JSON。每条 DBC 报文须与本机方向唯一对应，发送者为本机时 TX，信号接收者包含本机时 RX。每条 DBC 自动纳入全部报文。messages 按报文名覆盖参数，可用空对象。当前工程至少一条 RX 和一条 TX。

| 字段 | 含义 |
|---|---|
| period_ms | 0 禁用周期，省略时继承 DBC 周期。1 至 65535 ms |
| event | 允许 request_ 事件。默认无周期时启用，有周期时关闭。周期和事件至少启用一个 |
| timeout_ms | RX 超时，0 或省略表示不监控。上限 65535 ms |
| initial | 按信号名设置原始整数。未配置时取 DBC 初值，随后回退到 0 |
| substitute | RX 超时替代值。未单独指定的信号继承对应初值 |
| tx_mailboxes | auto 为有发送业务分配 2 个 TX 邮箱，否则 1 个。手动支持 1 至 4 |

## 运行行为与资源

- cfg_can.c 引用框架公共 periph/cfg_can.h。每个 RX 消息分配一个精确匹配滤波器，以 DBC 记录顺序连续编号。纯发送控制器因 HAL 要求占一个 RX 邮箱，无业务回调。TX 邮箱位于 RX 段之后，由 HAL 共享使用。控制器可用中断覆盖 MB0 至 MB15，CAN0 的 RX 硬件上限 34，CAN1/2 为 14。超限时停止生成。资源图显示配置的逻辑位置，硬件实际落帧邮箱可能不同。
- resources.json 报告邮箱和周期负载。标准帧与扩展帧按每帧 47 或 67 位加数据位估算，包含帧间隔。未计位填充、重发、错误、事件和其他节点流量。达到 100% 的周期负载下限会阻止生成。剩余邮箱不代表剩余总线带宽。
- 厂家 DbcComm 完成消息表初始化、计数上限换算、接收分发和恢复时清除超时。生成层用 HAL 毫秒时基和 ISR 时间戳调度，避免主循环频率影响周期。不要再调用 DbcComm_Run。采用无符号毫秒差值，跨回绕有效。超期积压帧及错误 IDE、DLC 不刷新计时。厂家按节点和数值 ID 分发，同一通道同方向的标准帧与扩展帧不能同号。
- 初始化时 on_ 收到 RX 初值。超时后调用一次替代值，收到有效帧自动恢复。发送打包先填初值，fill_ 可按业务更新。事件与同一轮到期的周期合并，漏掉多个周期时只发最新一次。邮箱满时下轮重试，其他提交错误增加 submit_errors。异步完成由 HAL 通知。单主循环调用，禁止回调递归轮询。
- 限经典 CAN、DLC 1 至 8、非复用整数信号，使用原始值。暂不支持 CAN FD、自动掩码合并、通道间网关或 DBC 位布局编辑。周期精度受主循环和总线仲裁影响。

## 回归

~~~powershell
python -B tool/dbc_gen_tool/test_generate.py
python -B tool/dbc_gen_tool/test_matrix.py
python -B tool/dbc_gen_tool/test_runtime.py
~~~

生成器用例检查两路同名同号、超限和篡改。GUI 用例在临时目录测试保存与重载。运行时用例使用 MinGW GCC、本地 CVA SDK 的 dbc_comm.c 及模拟 HAL，覆盖非零初值和替代、错误长度、过期帧、超时恢复、计时回绕、邮箱忙和跳过错过的周期。
