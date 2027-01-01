// Package api 提供go-qtp的api接口
package api

import (
	"errors"
	"unsafe"
)

var TimeoutError = errors.New("operation timeout")

// QtpAddr包含qtp封装的网络地址, 通过调用MakeIpaddr()方法创建
type QtpAddr interface {
}

// QtpIns包含qtp ins的句柄
type QtpIns interface {
}

// QtpXpoll包含qtp xpoll的句柄
type QtpXpoll interface {
}

// QtpXpollEvent包含qtp xpoll的事件信息
type QtpXpollEvent interface {
	// EpFd返回事件对应endpoint的fd
	EpFd() QtpFd
	// SigEvent返回事件的I/O类型
	SigEvent() int
	// UserData返回注册事件监听时绑定的用户数据指针
	UserData() unsafe.Pointer
}

// QtpXpollEventList是个容器, 包含多个QtpXpollEvent
type QtpXpollEventList interface {
	// Capacity返回List的最大容量
	Capacity() int
	// Len返回List当前包含的事件数量
	Len() int
	// IndexOf返回List的第i个元素
	IndexOf(i int) QtpXpollEvent
	// Destroy用于销毁容器
	Destroy()
}

// QtpApi是go-qtp api的核心接口, 通过CreateQtpApi()获取实例句柄
type QtpApi interface {
	// EnvInit初始化qtp协议栈
	EnvInit(config QtpGlobalConfig) error
	// EnvUninit反初始化qtp协议栈
	EnvUninit()

	// MakeIpaddr创建qtp封装的网络地址
	// ip可以传入空字符串""
	MakeIpaddr(ip string, port int, useIpv6 bool) (QtpAddr, error)
	// MakeEpid创建endpoint本地唯一的标识id
	MakeEpid() string

	// instance

	// InsCreate创建一个qtp实例
	InsCreate(cfg QtpInsConfig) (QtpIns, error)
	// InsStop停止实例的线程
	InsStop(hins QtpIns)
	// InsWait阻塞等待实例线程中止, 一般在调用InsStop()后使用
	InsWait(hins QtpIns)
	// InsDestroy销毁实例
	InsDestroy(hins QtpIns)

	// channel

	// ChCreate创建一个channel
	// localAddr: client端可以为nil, 由系统自动分配; server端的ip若为"", 则绑定本机所有ip地址
	// param可以为nil
	// 成功时返回channel的fd; 失败时返回QtpErrFd和error
	ChCreate(hins QtpIns, chType EQtpChType, localAddr QtpAddr, param *QtpChParam) (QtpFd, error)
	// ChShutDown关闭channel的读写通道
	ChShutDown(chFd QtpFd)
	// ChClose关闭channel并销毁
	ChClose(chFd QtpFd)
	// ChSetOpt设置channel的相关配置项
	// optVal用来传入配置值, 传参类型详见相应optName的注释("I"对应SetOpt可选项)
	ChSetOpt(chFd QtpFd, optName EQtpChOptName, optVal interface{}) error
	// ChGetOpt获取channel的选项值
	// optVal用来接收选项值, 传参类型详见相应optName的注释("O"对应GetOpt可选项)
	ChGetOpt(chFd QtpFd, optName EQtpChOptName, optVal interface{}) error

	// endpoint

	// EpCreate创建一个endpoint
	// epid是本机用于标识endpoint的唯一id, 可以填nil, 由系统自动分配
	// param可以为nil
	// 成功时返回endpoint的fd; 失败时返回QtpErrFd和error
	EpCreate(chFd QtpFd, epid string, param *QtpEpParam) (QtpFd, error)
	// EpListen监听endpoint, 监听来自client端的连接请求
	EpListen(epFd QtpFd) error
	// EpAccept接收新连接
	// epFd应处于监听状态
	// msec: >0 表示超时时间, 单位毫秒; =0 表示非阻塞模式, 可通过xpoll查询操作结果; =-1 表示阻塞, 直到接收到新连接才返回
	// 成功时返回新连接endpoint的fd; 失败时返回QtpErrFd和error, 错误类型中包含TimeoutError
	EpAccept(epFd QtpFd, msec int) (QtpFd, error)
	// EpConnect建立endpoint连接
	// addr为要连接的server的网络地址
	// msec: >0 表示超时时间, 单位毫秒; =0 表示非阻塞模式, 可通过xpoll查询操作结果; =-1 表示阻塞, 直到连接成功才返回
	// 返回的错误类型中包含TimeoutError
	EpConnect(epFd QtpFd, addr QtpAddr, msec int) error
	// EpSend发送数据
	// buf为待发送数据, len为代发送数据的长度
	// msec:
	//   =0 表示非阻塞模式
	//   =-1 表示阻塞, 如果flag == QtpSFlagSndN, 则直到数据全部发完才返回, 否则只要有数据被发送就返回
	//   >0 表示超时时间, 如果flag == QtpSFlagSndN, 则直到数据发完或者超时才返回, 否则只要有数据被发送或超时就返回
	// flag: =QtpSFlagSndN设置尽量将数据发完, 否则填0
	// 成功时返回数据发送长度; 失败时返回0和error, 错误类型中包含TimeoutError
	EpSend(epFd QtpFd, buf []byte, len int, msec int, flag int) (int, error)
	// EpRecv接收数据
	// buf是用于存放接收数据的缓存, len为期望接收的数据长度
	// msec:
	//   =0 表示非阻塞模式
	//   =-1 表示阻塞, 如果flag == QtpRFlagRcvN, 则直到收到长度为@len的数据才返回, 否则只要有收到数据就返回
	//   >0 表示超时时间, 如果flag == QtpRFlagRcvN, 则直到收到长度为@len的数据或者超时才返回, 否则只要有收到数据或超时就返回
	// flag: =QtpRFlagRcvN表示尽量接收@len长度的数据
	// 成功时返回数据接收长度; 失败时返回0和error, 错误类型中包含TimeoutError
	EpRecv(epFd QtpFd, buf []byte, len int, msec int, flag int) (int, error)
	// EpShutDown关闭endpoint连接
	EpShutDown(epFd QtpFd)
	// EpClose关闭endpoint连接并销毁
	EpClose(epFd QtpFd)
	// EpSetOpt设置endpoint的相关配置项
	// optVal用来传入配置值, 传参类型详见相应optName的注释("I"对应SetOpt可选项)
	EpSetOpt(epFd QtpFd, optName EQtpEpOptName, optVal interface{}) error
	// EpGetOpt获取endpoint的选项值
	// optVal用来接收选项值, 传参类型详见相应optName的注释("O"对应GetOpt可选项)
	EpGetOpt(epFd QtpFd, optName EQtpEpOptName, optVal interface{}) error

	// xpoll

	// XpollCreate创建xpoll
	// xpoll是一种IO多路复用机制，可用于高效地管理大量endpoint
	XpollCreate(flag EQtpXpollFlag) (QtpXpoll, error)
	// XpollClose关闭xpoll
	XpollClose(xpoll QtpXpoll)
	// XpollBindEp将endpoint绑定到xpoll
	// 绑定后才可以注册关注的事件
	XpollBindEp(xpoll QtpXpoll, epFd QtpFd) error
	// XpollUnbindEp解绑endpoint
	XpollUnbindEp(xpoll QtpXpoll, epFd QtpFd)
	// XpollAddEvent添加关注事件
	// event可选读事件QtpIORead或写事件QtpIOWrite, 也可以同时注册读写事件QtpIORead|QtpIOWrite
	// 读事件包括: 1)有新数据可读; 2)有新连接可accept; 3)连接已断开
	// 写事件包括: 1)可写; 2)非阻塞式的connect成功; 3)有新连接可accept; 4)连接已断开
	// userData为用户数据指针
	XpollAddEvent(xpoll QtpXpoll, epFd QtpFd, event int, userData unsafe.Pointer) error
	// XpollDelEvent删除关注事件
	XpollDelEvent(xpoll QtpXpoll, epFd QtpFd, event int)
	// XpollWait等待事件
	// evlst是用于存放已触发事件的容器, 可调用CreateQtpXpollEventList()创建容器
	// msec: >0 表示超时时间, 单位毫秒; =0 表示非阻塞模式; =-1 表示阻塞, 直到有新事件触发
	// 成功时返回触发事件的数量; 失败时返回0和error, 错误类型中包含TimeoutError
	XpollWait(xpoll QtpXpoll, evlst QtpXpollEventList, msec int) (int, error)
	// XpollWakeup唤醒xpoll, 将xpoll从等待中强制唤醒
	XpollWakeup(xpoll QtpXpoll)
}
