# QTP - Reliable UDP Transport Protocol

**QTP** 是一套从零设计实现的**可靠 UDP 传输协议**（Reliable UDP）。

它在 UDP 之上提供可靠传输能力，同时支持现代拥塞控制算法和前向纠错（FEC），适合对延迟和弱网表现有较高要求的场景。

作者：Fan Tao Tao

email: 359547629@qq.com

## 核心特性

- **可靠性**：序列号 + ACK、快速重传、RTO 重传，支持多种重传模式
- **拥塞控制**：内置 BBR、BBR2、FixRate
- **前向纠错（FEC）**：集成 OpenFEC（Reed-Solomon / LDPC 等），可动态开关
- **流控**：滑动窗口
- **包合并（Merge）**：减少小包开销
- **0-RTT** 与不可靠数据支持
- **精细连接管理**：Handshake / BYE / RESET，支持 linger 与 close_wait
- **多平台**：Linux / Windows / iOS / Android
- **事件驱动**：支持 select / qevent 等
- **API 风格**：接近 socket（Instance → Channel → Endpoint）
- **Go 绑定**

## 后续规划

  当前版本已经过真实业务验证（文件传输、远程桌面、音视频、IM 信令），并具备较完整的弱网测试数据。接下来的工作将集中在**正确性打磨**和**性能架构升级**两个方向。

  ### 1. 短期：正确性与工程化（进行中）

  - 修复已知边界问题（FEC 开关不一致时的数据长度、Endpoint 对象池状态残留、关闭时序卡死等）
  - 补充自动化回环与弱网回归测试
  - 完善构建系统、Go 绑定与文档一致性
  - 明确各平台实际支持的事件模型与功能矩阵

  ### 2. 中期：AF_XDP 接管 Channel 数据面（重点方向）

  当前架构中，一个 Channel 对应一个操作系统原生 UDP socket。当单个 Channel 下挂载大量 Endpoint 时，无法充分利用网卡多队列和多核能力，成为性能扩展的主要瓶颈。

  计划将 **AF_XDP** 作为 Channel 的一种高性能实现，在保持现有协议层（Endpoint）不变的前提下，替换数据收发路径：


## 架构简图

```
  应用层
    ↓
  QTP API
    ↓
  Endpoint（逻辑连接） ←→ 拥塞控制 + FEC + 重传/ACK
    ↓
  Channel（UDP Socket）
    ↓
  操作系统 UDP
  ```

  主要模块：
  - `nd_core`：自研高性能基础组件库（内存池、定时器、红黑树、队列等）
  - `protocol`：协议核心实现
  - `openfec`：前向纠错库

## 快速开始

### 编译

```bash
mkdir build && cd build
cmake ..
make -j
```

### 基本使用思路

```c
qtpapi_env_init(...);

QTP_INS ins = qtpapi_ins_create(...);
QTP_FD  ch  = qtpapi_ch_create(ins, EQTP_CH_TYPE_UDP, ...);
QTP_FD  ep  = qtpapi_ep_create(ch, epid, ...);

qtpapi_ep_connect(ep, &addr, timeout);
qtpapi_ep_send(ep, data, len, ...);
qtpapi_ep_recv(ep, buf, len, ...);
```

更完整的示例请参考 `test/` 目录。

## 设计文档

- [概要设计](doc/qtp%20v2概要设计.docx)
- [API 接口文档](doc/qtpv2%20api接口文档.docx)

## 性能测试

项目在设计与实现阶段做过较为系统的弱网对比测试，主要数据见 `doc/` 目录。

### 1. 文件传输对比（QTP v1 vs v2）

测试文件大小随场景调整（18.5MB ~ 284MB），每组 5 次取平均。

| 时延 | 丢包率 | QTP v1 平均速度 | QTP v2 平均速度 | 说明 |
|------|--------|-----------------|-----------------|------|
| 10ms | 5%     | 12.24 MB/s      | **13.07 MB/s**  | v2 略优 |
| 10ms | 10%    | 8.93 MB/s       | 8.99 MB/s       | 接近 |
| 10ms | 20%    | 7.14 MB/s       | 6.38 MB/s       | v1 略好 |
| 100ms| 5%     | 2.54 MB/s       | **2.88 MB/s**   | v2 明显更好 |
| 100ms| 10%    | 1.90 MB/s       | **2.44 MB/s**   | v2 明显更好 |
| 100ms| 20%    | 0.96 MB/s       | **1.91 MB/s**   | **v2 约快一倍** |
| 500ms| 5%     | 0.56 MB/s       | **0.73 MB/s**   | v2 更好 |
| 500ms| 20%    | 0.23 MB/s       | **0.46 MB/s**   | **v2 约快一倍** |

结论：高延迟 + 较高丢包场景下，v2 的拥塞控制与恢复机制优势更明显。

### 2. 信令时延对比（QTP v2 vs KCP vs TCP）

测试条件：32 字节 ping，间隔 1s，覆盖 5%/10%/20% 丢包 × 10ms/100ms/500ms 时延。

主要观察：
- 低丢包低延迟时三者差距不大，QTP 经常能打出更低的单次时延
- 丢包升高后，TCP 长尾明显（数百 ms 甚至秒级），KCP 与 QTP 更稳定
- 低时延配置会额外消耗约 50% 流量；KCP 快速模式约多消耗 100% 流量

详细原始数据见：
- `doc/qtp v2,kcp,tcp信令时延对比测试.xlsx`
- `doc/qtp v2,qtp v1,tcp信令时延对比测试.xlsx`
- `doc/qtp传文件对比测试.xlsx`

> 说明：以上测试完成于项目主要开发期（约 2019–2022）。当前开源版本在部分边界场景（FEC 开关不一致、对象池复用、关闭时序）仍有已知问题，正在逐步修复。

## 相关项目

同时开源了基于 **XDP** 的用户态协议栈（集成阿里 xquic）：

→ [xdp_project](https://github.com/359547629/xdp_project)

## License

目前暂未明确开源协议，使用前请先联系作者。

## 联系方式
359547629@qq.com

欢迎通过 GitHub Issue 进行技术交流。
