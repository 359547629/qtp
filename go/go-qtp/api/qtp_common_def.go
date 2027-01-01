package api

const (
	// xpoll I/O事件
	QtpIORead  = 0x0001
	QtpIOWrite = 0x0002

	// 用于EpSend的flag位, 表示应发尽发
	QtpSFlagSndN = 0x0001
	// 用于EpRecv的flag位, 表示应收尽收
	QtpRFlagRcvN = 0x0001
)

// Qtp的文件描述符(file descriptor)
type QtpFd int

const (
	QtpErrFd QtpFd = -1
)

// 拥塞控制模式
type EQtpCCMode int

const (
	EQtpCCModeBBR EQtpCCMode = iota
	EQtpCCModeFixRate
	EQtpCCModeBBR2
)

// 超时重传模式
type EQtpRtoRetransMode int

const (
	EQtpRtoRetransModeNormal EQtpRtoRetransMode = iota
	EQtpRtoRetransMode1
)

// 快速重传模式
type EQtpFastRetransMode int

const (
	EQtpFastRetransModeNormal EQtpFastRetransMode = iota
	EQtpFastRetransMode1
	EQtpFastRetransMode2
)

// channel配置项
type EQtpChOptName int

const (
	// int, I
	EQtpChOptNameBacklog EQtpChOptName = 1 + iota
	// int, I
	EQtpChOptNameMaxSndBufsize
	// int, I
	EQtpChOptNameMaxRcvBufsize
	// *int, O
	EQtpChOptNameOsSocket
	_ // EQtpChOptNameCallbackList, 暂不开放
	_ // EQtpChOptNameCBBeforeSnd, 暂不开放
	_ // EQtpChOptNameCBAfterRcv, 暂不开放
	_ // EQtpChOptNameCBBeforeClose, 暂不开放
	_ // EQtpChOptNameCBRefresh, 暂不开放
	_ // EQtpChOptNameCBQuit, 暂不开放
	// unsafe.Pointer, IO
	EQtpChOptNameUserData
)

// endpoint配置项
type EQtpEpOptName int

const (
	// int, I
	EQtpEpOptNameDebugInfo EQtpEpOptName = 1 + iota
	// int, I
	EQtpEpOptNameDebug
	// unsafe.Pointer, IO
	EQtpEpOptNameUserData
	// *int, O
	EQtpEpOptNameStatus
	// struct QtpOptCCMode, I
	EQtpEpOptNameCCMode
	// int, I
	EQtpEpOptNameMaxSndBufsize
	// int, I
	EQtpEpOptNameMaxRcvBufsize
	// int, I
	EQtpEpOptNameRtoRetransMode
	// int, I
	EQtpEpOptNameFastRetransMode
	// int, I
	EQtpEpOptNameFecEnable
	// int, I
	EQtpEpOptNameMergeEnable
	_ //EQtpEpOptNamePreHeaderLen, 暂不开放
	_ //EQtpEpOptNameRemoteAddr, 暂不开放
	// int, I
	EQtpEpOptNameMss
	// int, I
	EQtpEpOptNameKeepaliveTmo
	// int, I
	EQtpEpOptNameStatInfo
	// *int, O
	EQtpEpOptNameSndRate
	// *int, O
	EQtpEpOptNameRcvRate
	// *int, O
	EQtpEpOptNameAckRate
	// *uint64, O
	EQtpEpOptNameAckBytes
	// int, I
	EQtpEpOptNameMaxRateLimit
	// *int, O
	EQtpEpOptNameAvailBytes
)

// channel类型
type EQtpChType int

const (
	EQtpChTypeUdp EQtpChType = iota
	EQtpChTypeQeudp
)

// 事件驱动模式
type EQtpEvldModel int

const (
	EQtpEvldModelSelect EQtpEvldModel = iota
	EQtpEvldModelQevent
)

// 协议类型
type EQtpProtocol int

const (
	EQtpProtocolIp EQtpProtocol = iota
)

// xpoll触发模式
type EQtpXpollFlag int

const (
	// 单次触发模式: 每次触发后需要重新注册监听事件
	EQtpXpollFlagOneshot EQtpXpollFlag = iota
)

// QtpLogConfig配置日志
type QtpLogConfig struct {
	// 日志等级 0: 不写日志
	Level int
	// 日志写入方式 0: 不写日志  1: 控制台  2:文件 3: 控制台和文件
	Opt int
	// 日志文件名, 目录必须已存在
	Fn string
	// 指定日志文件最大大小(字节), 超出后将清空文件
	MaxFileLen int
}

// QtpPoolConfig配置内存池
type QtpPoolConfig struct {
	Enable      bool
	LowWaterMB  int
	HighWaterMB int
}

// QtpGlobalConfig是Qtp协议栈的全局配置项
type QtpGlobalConfig struct {
	// =0 表示使用默认值
	FdTableInitSize int
	// 可选, 不填写表示不启用log
	Log QtpLogConfig
	// 内存池选项
	Pool QtpPoolConfig
}

// QtpInsConfig配置QtpIns
type QtpInsConfig struct {
	Protocol  EQtpProtocol
	EvldModel EQtpEvldModel
	// 定时器队列初始化size, =0: 默认
	TqSize int
	// cycle
	CycleRdCnt int
	CycleWrCnt int
	// 每个cycle处理读的时间上限(单位: us)
	CycleRdLimitedUS int
	// 每个cycle处理写的时间上限(单位: us)
	CycleWrLimitedUS int
	// 每个cycle处理定时器队列的时间上限(单位: us)
	CycleTqLimitedUS int
	// 是否由global托管; 如果被托管, 则无需调用stop,wait,destroy
	// ins在qtpapi_env_uninit()时会由系统自动destroy
	Bind bool
	// 是否开启非实时唤醒, 用于大并发/时延不敏感的场合
	NotRealtimeWakeup bool
	Debug             bool
}

// QtpChParam是创建channel时的配置参数
type QtpChParam struct {
	// 外部传入的socket, 一般nat穿透或者turn中转时使用, 不用时请赋值-1
	OsSocket int
	UseIpv6  bool
	// for EQtpChTypeQeudp
	QeWrqHighwater int
	QeRdqHighwater int
}

// QtpOptCCMode配置拥塞控制模块的参数
type QtpOptCCMode struct {
	Mode EQtpCCMode
	// for EQtpCCModeFixRate
	FixrateSndInterUS int
	// for EQtpCCModeBBR2 -- 0:自动模式 1:强制有线模式 2:强制wifi时延优先模式 3:强制wifi速率优先模式
	BBR2Mode int
}

// QtpEpParam是创建endpoint时的配置参数
type QtpEpParam struct {
	CCMode QtpOptCCMode
}
