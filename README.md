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

## 相关项目

同时开源了基于 **XDP** 的用户态协议栈（集成阿里 xquic）：

→ [xdp_project](https://github.com/359547629/xdp_project)

## 状态说明

当前为可运行的工程实践版本。后续计划补充：

- 更详细的架构与状态机说明
- 性能 Benchmark 数据
- 与其他可靠 UDP 方案的对比

## License

目前暂未明确开源协议，使用前请先联系作者。

## 联系方式

欢迎通过 GitHub Issue 进行技术交流。
