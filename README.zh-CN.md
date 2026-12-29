[English](README.md) · **简体中文**

# esphome-panasonic-erv

松下新风 —— 全热交换器 / 新风系统 / 能量(全热)回收换气机(ERV / HRV)—— 的 Home Assistant 与苹果
HomeKit **全本地**控制。不要专用模块、不碰云端、不用订阅:**一块约 ¥30 的 ESP32** 顶替原厂模块,直接和
机器通信。

![License: MIT](https://img.shields.io/badge/license-MIT-blue)
![ESPHome](https://img.shields.io/badge/ESPHome-external_component-black)
![No cloud](https://img.shields.io/badge/cloud-not_required-success)
![Cost](https://img.shields.io/badge/hardware-~%245_ESP32-success)
![Verified on hardware](https://img.shields.io/badge/status-verified_on_FY--25ZDP1C-success)

松下给这些机器配了两种选购模块:Wi-Fi 模块(App + 云端)和 RS485 模块(给楼宇自控的 Modbus),两者都插在
同一个 **CN12** 口上。本项目**两个都不需要**。一块跑 [ESPHome](https://esphome.io) 的 ESP32-S3 占住那个位置,
直接对主板讲 CN12 私有协议,所有数据都留在你自己的局域网里。

相比其它做法 —— 接哑巴继电器(只能开关 / 增压)、或保留 RS485 模块再加一个 Modbus/TCP 网关(如有人
USR)—— 本项目直接讲机器的原生协议,所以只用一块 ESP 就能完整控制 开关 / 模式 / 风速。

**亮点**

- 💸 **成本极低** —— 整套就一块 ESP32(约 **¥30**)加几根杜邦线。原厂 Wi-Fi / RS485 模块贵好几倍,还把你
  绑在云端或楼宇系统上。
- 🔌 **不需要任何原厂模块** —— 顶替 Wi-Fi 模块**或** RS485 模块,直接和机器通信。
- ☁️ **不碰云端、不用 App** —— 控制全程不出局域网。
- 🔄 **状态双向** —— 墙面板上的改动约 1 秒内同步到 Home Assistant。
- 🍎 **原生支持 HomeKit** —— 一个 HA package 就把它变成苹果家庭里带风速和模式的风扇。

<p align="center">
  <img src="docs/images/demo.gif" width="280" alt="在苹果家庭里控制新风">
  <br><em>在苹果家庭里一开,墙上的原厂控制器立刻亮灯响应 —— 全程本地,不碰云端。</em>
</p>

<p align="center">
  <img src="docs/images/homekit.jpg" width="250" alt="苹果 HomeKit">
  &nbsp;&nbsp;&nbsp;
  <img src="docs/images/home-assistant.jpg" width="250" alt="Home Assistant 设备页">
  <br><em>同一台机器在苹果家庭(左)和 Home Assistant(右)里。</em>
</p>

```
   ┌────────────┐    CN12     ┌──────────┐   Wi-Fi    ┌────────────────┐     ┌──────────┐
   │  新风主板  │  9600 8N1   │ ESP32-S3 │  原生 API   │ Home Assistant │     │  苹果    │
   │            │◄═══════════►│ ESPHome  │◄══════════►│                │◄═══►│ HomeKit  │
   └────────────┘             └──────────┘            └────────────────┘     └──────────┘
         ▲ ESP 占住原厂 Wi-Fi / RS485 模块的位置,直接和主板通信
```

CN12 协议未公开,这里用逻辑分析仪逆向,并在真机 **FY-25ZDP1C** 上验证。只想用起来,照下面的步骤走就行;
想知道原理,翻到末尾的[工作原理](#工作原理)和[逆向是怎么做的](#逆向是怎么做的)。

## 目录

- [仓库结构](#仓库结构)
- [需要什么](#需要什么)
- [兼容性](#兼容性)
- [安装与接线](#安装与接线)
- [Home Assistant 与 HomeKit](#home-assistant-与-homekit)
- [实体](#实体)
- [配置](#配置)
- [排错](#排错)
- [工作原理](#工作原理)
- [逆向是怎么做的](#逆向是怎么做的)
- [状态同步与开销](#状态同步与开销)
- [贡献与反馈](#贡献与反馈)
- [致谢](#致谢)
- [许可](#许可)

## 仓库结构

| 路径 | 是什么 | 什么时候用 |
|------|--------|------------|
| [`panasonic-erv.yaml`](panasonic-erv.yaml) | ESPHome 设备配置(实体、UART、引脚) | **烧这个**到你的 ESP32 |
| [`components/panasonic_erv/`](components/panasonic_erv) | 驱动本体 —— C++ 协议 + Python 代码生成 | 由配置自动引入;要扩展协议时改它 |
| [`homeassistant/packages/panasonic_erv.yaml`](homeassistant/packages/panasonic_erv.yaml) | Home Assistant 模板风扇 package | **拷到 HA** `config/packages/`,给 HomeKit 用 |
| [`tools/decode.py`](tools/decode.py) | CN12 帧解码 + 命令构造(纯 Python) | 适配其它机型时解码抓包 / 构造测试命令 |
| [`secrets.yaml.example`](secrets.yaml.example) | 密钥模板 | 拷成 `secrets.yaml`,填 Wi-Fi + 密钥 |
| [`docs/PROTOCOL.zh-CN.md`](docs/PROTOCOL.zh-CN.md) · [EN](docs/PROTOCOL.md) | 逆向出的协议 + 官方寄存器表 | 想读懂或扩展协议 |
| [`docs/WIRING.zh-CN.md`](docs/WIRING.zh-CN.md) · [EN](docs/WIRING.md) | 接线 + 供电指南 | 把 ESP 接到 CN12 时 |

---

## 需要什么

全部物料清单:

- **1 块 ESP32-S3 开发板** —— 示例用常见的 `esp32-s3-devkitc-1`,约 **¥30**。
- **几根杜邦线** —— 母对母的最好插 CN12 排针。
- **一根 USB-C 线** —— 只在第一次烧录时用。
- **一台电脑**,装 [ESPHome](https://esphome.io) 命令行,或用 Home Assistant 的 ESPHome 加载项。

成本就这么多。不需要松下 Wi-Fi 或 RS485 模块、不需要网关、不需要账号、不需要订阅。只有当你想用机器自身的
5 V 给 ESP 供电(而不是留根 USB 线)时,才需要一把烙铁。

## 兼容性

已在 **松下 FY-25ZDP1C** 上验证。Wi-Fi 模块(FY-WF15ZDP1C)和 RS485 模块(FY-RS15ZDP2C)都插在同一个 CN12
口上,松下说明书也把同一个模块列在整个 ERV 系列上,所以无论你的机器原配哪个模块,下面这些机型理论上都能用。
只有 FY-25ZDP1C 经过真机实测,其余按"理论可用、未实测"看待。**可用模式随机型而不同**(家用薄型的模式 `0x05`
是外循环,寒冷地机型同一数值是严寒模式,见 [`docs/PROTOCOL.zh-CN.md`](docs/PROTOCOL.zh-CN.md))。本组件实现
的是家用薄型的开关/模式/风速控制;更大的机型还有额外功能,暂未涉及。

| 类别 | 机型 |
|------|------|
| **家用薄型** | FY-15ZDP1C、**FY-25ZDP1C** ✅、FY-35ZDP1C、FY-50ZDP1C、FY-15GZD1、FY-25GZD1、FY-35GZD1、FY-50GZD1、FY-RZ18DP1、FY-RZ28DP1、FY-RZ38DP1 |
| **家用薄型·寒冷地** | FY-15ZDP1CX、FY-25ZDP1CX、FY-35ZDP1CX |
| **直流马达** | FY-15ZJD2C、FY-25ZJD2C、FY-35ZJD2C、FY-15GZJP2、FY-25GZJP2、FY-35GZJP2、FY-15ZJP2C、FY-25ZJP2C、FY-35ZJP2C |
| **商用** | FY-15ZY1C、FY-25ZY1C、FY-35ZY1C、FY-50ZY1C、FY-65ZY1C、FY-80ZY1C、FY-1KZY1C、FY-1HZY1C、FY-2KZY1C |
| **柜式** | FY-50ZR1C、FY-70ZR1C |

如果你试了 FY-25ZDP1C 以外的机型,欢迎开个 issue 反馈结果,帮到大家。

> **警告**:这是在市电家电上替换原厂部件、并使用未公开协议。可能影响保修,且风险自负。务必断电操作。
> 原厂模块与 ESP 绝不能同时挂在总线上。详见 [`docs/WIRING.zh-CN.md`](docs/WIRING.zh-CN.md)。

## 安装与接线

软件部分可以先在桌面上全部弄好,再接进机器。一步步来:

**1. 装 ESPHome。**

```bash
pip install esphome      # 或用 Home Assistant 里的 ESPHome 加载项
```

**2. 拿配置、填密钥。**

```bash
git clone https://github.com/shadowzzp/esphome-panasonic-erv
cd esphome-panasonic-erv
cp secrets.yaml.example secrets.yaml      # 然后填你的 Wi-Fi 名和密码
openssl rand -base64 32                     # 输出粘到 panasonic_erv_api_key
openssl rand -base64 32                     # 输出粘到 panasonic_erv_ota_password
```

自带的 [`panasonic-erv.yaml`](panasonic-erv.yaml) 已经指向本地 `components/` 目录,开箱即编。

**3. USB 首刷。** 把 ESP32 插上电脑,运行:

```bash
esphome run panasonic-erv.yaml --device /dev/ttyACM0
```

之后每次升级都走 Wi-Fi,不用插线、不用开盖:

```bash
esphome run panasonic-erv.yaml --device <设备IP>
```

**4. 接到机器上。** 在空开处给新风断电,把原厂模块从 CN12 拔下来。接三根线(完整接线图见
[`docs/WIRING.zh-CN.md`](docs/WIRING.zh-CN.md)):

| ESP32-S3 | | CN12 |
|----------|---|------|
| `GPIO18` | ← | 线 A(主板 TX) |
| `GPIO17` | → | 线 B(主板 RX) |
| `GND` | — | `GND` |

CN12 两根线在主板侧都是 3.3 V,所以 ESP 直连即可 —— 不用电平转换。**绝不要让原厂模块和 ESP 同时插着。**

<p align="center">
  <img src="docs/images/install.jpg" width="560" alt="ESP32 接进吊顶里新风的 CN12">
  <br><em>ESP32-S3(左下)顶替原厂模块,接进新风的 CN12。</em>
</p>

**5. 上电。** 示例默认 `tx_enable_at_boot: true`,ESP 一开机就把自己注册成模块,面板的 `F02` 报错消失,
你就接管了。

## Home Assistant 与 HomeKit

几分钟内,设备会通过 ESPHome 原生 API 出现在 Home Assistant 里(设置 → 设备与服务)。确认它,按提示粘贴
`panasonic_erv_api_key`。你会得到一个 **Power** 开关、**Mode** / **Fan** 两个选择器,外加若干诊断实体。

接苹果家庭,只加一个文件。把
[`homeassistant/packages/panasonic_erv.yaml`](homeassistant/packages/panasonic_erv.yaml)
拷到 HA 的 `config/packages/` 目录,确认 `configuration.yaml` 里有:

```yaml
homeassistant:
  packages: !include_dir_named packages
```

然后重载(开发者工具 → YAML → 模板实体,或重启)。它把开关和两个选择器合成一个 `fan.panasonic_erv`,经
HomeKit Bridge 暴露为带开关、三档风速、模式预设的风扇,双向同步。**文件名一定保留下划线**:HA 会静默忽略
文件名带连字符的 package 文件。

## 实体

| 实体 | 类型 | 说明 |
|------|------|------|
| `switch.panasonic_erv_power` | switch | 开 / 关 |
| `select.panasonic_erv_mode` | select | 热交换 / 内循环 / 外循环 |
| `select.panasonic_erv_fan` | select | 1 / 2 / 3 |
| `fan.panasonic_erv` | fan | HA package 合成的统一实体,供 HomeKit 用 |
| `switch.panasonic_erv_tx_enable` | switch(config) | 总线总闸;重插原厂模块前先关掉 |
| `switch.panasonic_erv_auto_keepalive` | switch(config) | 注册与保活循环 |
| `button.panasonic_erv_send_registration` | button(诊断) | 重放上电握手 |
| `button.panasonic_erv_restart` / `…_safe_mode_ota_recovery` / `…_send_poll` | button(诊断) | 远程恢复 |
| `text.panasonic_erv_raw_tx_hex` | text(config) | 注入任意帧,做协议实验 |
| `number.panasonic_erv_cksum_base` | number(config) | 为协议变体实时微调校验基值 |
| `binary_sensor.panasonic_erv_cn12_status` | 连接状态(诊断) | 最近 10 秒内收到过完整主板状态帧 |
| `sensor.panasonic_erv_*` | sensor(诊断) | Wi-Fi 信号、运行时长、收发帧计数 |

## 配置

```yaml
panasonic_erv:
  id: erv
  uart_id: erv_uart
  tx_enable_at_boot: true   # 默认 false。true = 开机即注册并保活(原厂模块已拔)
  cksum_base: 0xC0BA        # 校验基值(Σ payload + base);默认值已在 FY-25ZDP1C 验证
```

`tx_enable_at_boot` 默认 `false`,即开机先只监听、由你主动开启。这是原厂模块仍插着、你还在旁听总线时的
安全状态。

## 排错

**RX 帧数在增加，但 CN12 Status 显示断开。** RX 统计分帧器输出的所有数据，包括噪声和 Hello 帧。
示例启动时显示断开。只有收到完整的 66 字节 `03 0B` 状态帧，且前导码正确、长度字段为
`36 00 00 00`、RUN 为 0 或 1，才会更新回读并显示连接。待机也算在线，模式和档位允许机型差异。
连续 10 秒未收到状态帧就显示断开，下一帧有效状态可恢复。单独注册不会使它上线。
只监听时仍可能收到状态，请另行检查 *TX Enable* 和 *Auto Keepalive*。

**面板报 `F02`**:主板没看到已注册的模块。检查 `tx_enable_at_boot` 是否为 `true`(或把 *TX Enable* 打开)、
原厂模块是否已拔、TX/RX 是否接反。按一下 *Send Registration*。

**关机状态下改风速或模式没反应**:正常。主板在关机时不会改风速或模式。先开机;HomeKit 那个风扇会自动先开机。

**总线上什么都没有 / 收不到状态**:确认共地,且 `rx_pin` 接在线 A(主板 TX)上。

**连发很多命令后面板变白**:瞬态;给机器断电重来或按一下面板按键。固件里的命令合并就是为了避免这个。

---

下面是给好奇的人看的。风扇已经能用的话,可以不看。

## 工作原理

原厂模块与主板在 CN12 上以 `A5 A5 5A 5A` 帧头、9600 8N1 通信。本组件顶替模块的位置、扮演它的角色:

1. **注册**:开机重放模块的上电握手,随后用约每 2 s 一次的轮询、每 6 s 一次的心跳保活。不这么做面板会报
   `F02`。
2. **读状态**:解析主板的状态帧(`03 0B … RUN MODE FAN`)得到开关/模式/风速,所以在墙面板上的改动也会同步
   到 Home Assistant。
3. **发命令**:构造带正确校验的 66 字节命令帧(`02 0B`),用掩码写,做到只改一个字段而不动其它。

完整逐帧规格、含官方 Modbus 寄存器表,见 [`docs/PROTOCOL.zh-CN.md`](docs/PROTOCOL.zh-CN.md)。

## 逆向是怎么做的

CN12 协议没有公开,所以是在桌面上拿逻辑分析仪从零啃出来的。简版:

1. **找到总线**:拔掉原厂 Wi-Fi 模块,面板报 `F02`(设备连接异常),这就证明模块↔主板这条链路承载控制,
   而 CN12 就是这条链路。
2. **旁听**:逻辑分析仪挂在线 A(主板 3.3 V 的发送线,只读、安全)上,看到 9600 8N1、以 `A5 A5 5A 5A` 分帧
   的数据。
3. **认字段**:在墙面板上按开关/模式/风速,盯着哪些字节变,就定位出 `36 00 00 00 …` payload 里的 RUN、
   MODE、FAN。
4. **破校验**:每条命令带一个 16 位的 `b5 b6`。其中一部分看着每次开机都变 —— 这是个幌子,它其实是主板自己的
   状态序列。真正的*命令*校验是确定性的:`(Σ payload + 0xC0BA) & 0xFFFF`,三条抓到的命令完全一致。用这个
   校验合成一条开机命令发出去,机器物理启动 —— 一切就此对上。
5. **冒充模块**:重放模块的上电握手和保活节奏,主板就把 ESP 当成真模块,面板再不退回 `F02`。

<p align="center">
  <img src="docs/images/reverse-engineering.jpg" width="360" alt="逻辑分析仪在桌面上旁听 CN12 总线">
  <br><em>桌面台架:旁听 CN12 总线,抓包并解码协议。</em>
</p>

完整规格见 [`docs/PROTOCOL.zh-CN.md`](docs/PROTOCOL.zh-CN.md)。

## 状态同步与开销

两个设计让控制跟手,同时不把网络和这条慢速 9600 总线刷爆。

**滑杆洪水**:拖动 HomeKit 风速滑杆会瞬间打出一串设置命令。固件把它们合并,只发最终落定的那个值,所以
总线和面板都不会看到中间的过渡档位。

**空闲开销**:ESPHome 的 `select` 不去重,用轮询会每个周期都往 HA 重发一次状态,不管变没变。这里改用乐观
模式(点一下立即反馈)+ 一个小 `interval` lambda,只在主板状态真的变化、且手头命令已落定时才把真实状态推
回去。效果是:UI 即时响应、墙面板改动约 1 s 同步、空闲时几乎零流量。日志跑在 `INFO`,逐帧 hex 的格式化在
非 `DEBUG` 时被编译掉 —— 所以一台扣死盖子的设备依然能在需要时空中深挖,平时却不为此买单。

## 贡献与反馈

这套东西在我自己的 FY-25ZDP1C 上稳定跑着,拿出来开源是想让后来人不必再从零逆向一遍总线。可以直接用,
也可以当作你自己折腾的参考。

协议只在一个型号上验证过。[兼容](#兼容性)列表里的其它机型理论上也能用,但我没法一台台测 —— 你的机器
要是表现不太一样,很正常,通常改一点点就好([`tools/decode.py`](tools/decode.py) 和
[协议文档](docs/PROTOCOL.zh-CN.md)就是为这个准备的)。

欢迎提 issue 和 PR,尤其是:

- "X 型号能用"或"改了 Y 才行"的反馈,让兼容列表更贴近实际
- 大机型上多出来的寄存器或功能
- bug 修复和各种改进

要是帮你省了时间,点个 star 能让更多人发现它。

## 致谢

"模拟模块"这条路由 [DomiStyle/esphome-panasonic-ac](https://github.com/DomiStyle/esphome-panasonic-ac)
在松下空调上(CN-CNT / CZ-TACG1 协议)跑通并证明可行。新风的 CN12 帧结构不同,所以这套协议是从零逆向的,
但那个项目让我知道这事值得做。基于 [ESPHome](https://esphome.io) 构建。

## 许可

[MIT](LICENSE)
