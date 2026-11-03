# stm32-dvr-cockpit

**行车记录仪模拟系统 —— 三进程 Qt 桌面应用 + STM32 传感器节点**

一块 STM32 采集真实的倾角、温度与红外信号，经串口送入测试台，封装成 28 字段数据帧推给服务端落库并转发，最终在一台**只读**仪表盘上呈现。

整套系统可以完全脱离硬件运行 —— 鼠标模拟的数据一样能跑通全链路。硬件的意义是让数据变"真"：转角来自 MPU6050 的物理倾角，温度来自片内传感器，雷达来自红外遮挡。

![测试台](docs/screenshots/testbench.png)

---

## 架构

```mermaid
flowchart LR
    A["STM32F103C8T6<br/>FreeRTOS"] -->|"USART1 115200-8-N-1"| B["DVRTestTool<br/>测试台 / 激励源"]
    B -->|"TCP 10086"| C["GameServer<br/>落库 + 转发"]
    C -->|"TCP"| D["GameClient<br/>只读仪表盘"]

    E["common/ 共享层<br/>protocol.h · theme.qss · 5 个自绘控件"]
    E -.-> A
    E -.-> B
    E -.-> C
    E -.-> D
```

四段职责，边界清楚：

| 段 | 角色 | 数据方向 |
|---|---|---|
| **STM32 节点** | 传感器 + 执行器 | 上行 `B` 帧 / 下行 `P` 帧 |
| **DVRTestTool** | 台架激励源，把人的操作变成数据 | 单向发送 |
| **GameServer** | 网关 + 记录仪主机，唯一碰数据库的进程 | 接收 → 落库 → 转发 |
| **GameClient** | 座舱显示，只读 | 单向接收 |

---

## 三个可执行程序

### DVRTestTool —— 测试台

- **纵向动力学**：按档位齿比、风阻、滚阻、发动机制动、路面附着系数 μ 计算车速
- **路面条件**：干沥青 μ=0.85 / 湿滑 0.55 / 积雪 0.25 / 结冰 0.10，直接影响制动距离与驱动力上限
- **车身面板**：11 组车灯、4 门、4 座安全带，带现实互锁规则（远光自动带近光、双闪清转向、雾灯需示廓或近光）
- **倒车雷达影像**：纯 `QPainter` 绘制，动态轨迹线随方向盘角度变化
- **行车日志**：9 类事件自动判定（超速 / 急刹 / 猛打 / 车门未关 / 未系安全带 / 路面切换 / 故障）
- **车载音乐**：`QMediaPlayer`，四种播放模式，音量随车速联动
- **开发板接入**：串口热插拔、自动重连、数据接管

### GameServer —— 服务端

![服务端](docs/screenshots/server.png)

- TCP 监听，同时服务车辆端与仪表盘端
- **四态状态机**：监听失败（红）/ 车辆在线（绿）/ 仅仪表盘（黄）/ 无连接（灰）
- 工作线程落库，**变化触发存储**：值变了或距上次写入满 10 秒才落一条
- 实时会话窗口 + 历史回填 + CSV 导出

### GameClient —— 仪表盘

![仪表盘](docs/screenshots/dashboard.png)

- 车速表、挡位、方向盘姿态、车身俯视图、车道线
- 方向盘与挡位牌 `setEnabled(false)`，鼠标拖不动 —— 它只能显示，不能操作

### 车身灯态

![车身面板](docs/screenshots/body-panel.png)

车身不是贴图切换。`killAllLamps()` 以**相对饱和度** `sat = (max−min)/max` 判断哪些像素是"灯芯"、哪些是"车漆"：车漆 `sat≈0.05` 原样保留，尾灯芯 `sat≈0.68` 整体压暗。所以任意一张车身底图放进去都能自动"熄灯"，再按状态逐块点亮并叠加辉光。

---

## 技术栈

| 层 | 选型 |
|---|---|
| 上位机 | C++17 / Qt 6.12.0 / MinGW 13.1 |
| Qt 模块 | Widgets · Network · SerialPort · Sql · Multimedia |
| 绘图 | `QWidget` + `paintEvent` 自绘（5 个座舱控件） |
| 数据库 | SQLite（WAL 模式，28 字段） |
| 固件 | STM32F103C8T6 / HAL / FreeRTOS / Keil MDK 5 |
| 总线 | USART1 115200-8-N-1（文本协议） · TCP 10086（长度前缀分帧） |

---

## 核心设计

### 1. 可替换的数据源

三路输入（鼠标键盘 / 开发板 / 故障注入）**只在一个函数里汇合**：

```cpp
void Widget::readState(CarFrame& f)
{
    f.acc   = ui->accSlider->value();      // ① 默认读界面
    f.wheel = wheel;
    CarLights L = m_vehicleDlg->readUi();

    if (boardOnline) {                     // ② 板子在线才覆盖这 4 个字段
        f.wheel     = boardState.wheel;
        f.acc       = boardState.acc;
        L.leftTurn  = boardState.leftTurn;
        L.rightTurn = boardState.rightTurn;
    }
}
```

只有一个 `if`，没有 `else`。板子拔掉，这段不执行，①读的值自然生效 —— **回退零成本**。

同时配套**单一数据源**：板子一上线就 `setSteerInputEnabled(false)` 禁用方向盘、旋钮、打角按钮、油门滑块，并在槽函数里加 `if (boardOnline) return` 兜底。只覆盖值不禁入口，会变成两个源抢同一个字段。

`CarFrame` 一个字段都没为硬件加过 —— 所以服务端、仪表盘、日志、回放全都不需要知道有块板子。

### 2. 纵向动力学

```
a = 驱动力 − 行驶阻力 − 制动

驱动力 = min(aMax, power / v) × 油门 × 离合系数        扭矩段 / 功率段取小
       ≤ μ × g × 0.6 × 3.6                            前驱车驱动轮载荷 60%
行驶阻力 = 滚阻 + 空气阻力(v²) + 发动机制动
制动   = min(pow(踏板, 1.5) × 34 × μ/0.85, μ × g × 3.6)
```

μ 不只做"天花板"，还缩放制动请求。第一版只用 `min` 时，干沥青和湿滑踩一半刹车完全没区别 —— 因为都没碰到上限。加上 `μ/0.85` 缩放后，轻踩才有差异：同样踩 50%，四种路面实际制动力是 `12 / 7.8 / 3.5 / 1.4`。

### 3. 变化触发存储

10 Hz 帧率下逐帧入库会写出几十万条冗余记录。改成：

```cpp
if (!sameState(prev, cur) || heartbeat)
    insert(cur);
```

`sameState()` 里车速用 `0.05` 阈值而非 `==`（浮点相等是陷阱），另加 10 秒心跳保证"车停着也有记录"。3.8 万行数据只占 2.4 MB。

### 4. 双向看门狗

通信两端都不假设对方活着：

| 方向 | 超时 | 动作 |
|---|---|---|
| 板子侧 | 1 秒没收到下行 `P` 帧 | 所有灯灭、喇叭停 —— 回安全状态 |
| 上位机侧 | 800 ms 没收到上行 `B` 帧 | 判离线、方向盘交还鼠标、传感器显示 `--` |

板子那条尤其重要：上位机崩了而板子还保持 `horn=1`，蜂鸣器会一直响到断电。

---

## 目录结构

```
.
├── common/                    三端共享层
│   ├── protocol.h             CarFrame 28 字段 + 序列化 + 端口常量
│   ├── theme.qss              全局暗色主题（732 行，三端共用）
│   ├── themehelper.h          applyTheme()
│   ├── resources.qrc          图片与样式清单
│   ├── images/                方向盘 / 表盘 / 挡位 / 车身 / 踏板底图
│   └── cockpit/               5 个自绘控件
│       ├── steerwheelwidget   方向盘（拖动旋转 / 打角回显）
│       ├── speeddialwidget    车速表（指针惯性）
│       ├── gearplatewidget    H 型挡位槽
│       ├── cartopwidget       车身俯视图（像素级灯态）
│       └── cockpitdial        转角精调旋钮
├── DVRTestTool/               测试台（主程序）
│   ├── widget.*               控制面板 · 动力学 · readState 汇合点
│   ├── boardlink.*            串口适配器
│   ├── vehiclestatusdialog.*  车身控制面板
│   ├── reverseradardialog.*   倒车雷达影像
│   ├── musicplayerdialog.*    车载音乐
│   ├── eventlog.*             事件判定引擎
│   └── eventlogdialog.*       行车日志窗口
├── GameServer/                服务端
│   ├── widget.*               监听 · 四态状态机 · 角色识别 · 转发
│   ├── dbworker.*             落库线程（独立 QSqlDatabase 连接）
│   └── sessionwindow.*        实时会话表格
├── GameClient/                只读仪表盘
│   ├── dashwindow.*           座舱
│   └── loginwidget.*          服务器地址输入
├── stm32_projects/drv_board/  固件（CubeMX + Keil）
│   ├── Core/Src/main.c        FreeRTOS 任务 · 串口协议 · 外设初始化
│   └── Drivers/DshanMCU-F103/ 驱动层
├── tests/cartop_preview/      自绘控件独立预览工具
└── docs/screenshots/          界面截图
```

---

## 构建与运行

### 上位机

要求 Qt 6.12 及以上，并安装 `serialport`、`multimedia`、`sql` 三个模块。

```bash
# 三个工程分别构建
cd GameServer  && qmake && mingw32-make
cd GameClient  && qmake && mingw32-make
cd DVRTestTool && qmake && mingw32-make
```

也可以用 Qt Creator 分别打开 `.pro` 直接运行。

> **启动顺序必须是 GameServer → GameClient → DVRTestTool。**
> 服务端按接入顺序认角色：第一个连上来的当仪表盘，第二个当车辆。顺序反了，座舱被当成仪表盘，数据不会落库也不弹会话窗口。
> 开发板要在三者都起来、确认能跑之后再插 —— 一上线就接管方向盘和油门。

### 固件

STM32CubeMX 打开 `drv_board.ioc` 可修改引脚配置，Keil MDK 打开 `MDK-ARM/drv_board.uvprojx` 编译烧录。

串口接线：USART1 `PA9(TX)` / `PA10(RX)`，经 USB-TTL（CH340 / CP2102）接到电脑，参数 115200-8-N-1，无流控。

---

## 通信协议

**串口（板子 ↔ 测试台）** —— 文本协议，按 `\n` 分帧，便于用串口助手手工验证：

```
B,<转角>,<油门>,<左转>,<右转>,<温度×10>,<红外>     上行 10 Hz
P,<左转>,<右转>,<近光>,<远光>,<刹车灯>,<喇叭>      下行 10 Hz
```

**TCP（三端之间）** —— 长度前缀 + 结构体序列化，`PROTOCOL_H` 中 28 字段定义三端共用一份。

**加字段的唯一姿势是追加在末尾。** 串口按位置解析，中间插一个字段会让旧版把温度读成转向灯；两端都写了双格式兼容（上位机认 5 段和 7 段，固件先试 6 段再退 5 段）。

---

## 已知限制

诚实列一下，这些是设计时明确取舍过的：

- **服务端靠接入顺序认角色**，没有显式握手。正确做法是客户端连上后自报身份
- **协议无版本号**，加字段只能靠"追加在末尾 + 双格式兼容"，字段多了会失控
- **配置是编译期常量**（端口、数据库路径、动力学参数），改一项要重新编译
- **没有单元测试**。动力学模型、序列化、灯组归一化这些纯逻辑本该有
- 开发板通过 USB-TTL 连接，需要一块 CH340/CP2102 模块

---

## 文档

- [docs/demo-guide.pdf](docs/demo-guide.pdf) —— 演示流程、故障预案、常见提问
