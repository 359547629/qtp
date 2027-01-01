#ifndef __ND_QTP_COMMEN_DEF_H_20190322__
#define __ND_QTP_COMMEN_DEF_H_20190322__

#ifdef __cplusplus
extern "C" {
#endif

/// 地址类型
#define QTP_ADDR_TYPE_IP			0
#define QTP_ADDR_TYPE_BLURTOOTH		1

/// io event
#define QTP_IO_READ			0x0001
#define QTP_IO_WRITE		0x0002

/// 
#define QTP_ERR_HANDLE		((void*)0)
#define QTP_ERR_FD			(-1)
typedef void*		QTP_INS;
typedef int			QTP_FD;

typedef enum {
	EQTP_THREAD_TYPE_UNDEF = 0,
	EQTP_THREAD_TYPE_INS = 0x0001,
	EQTP_THREAD_TYPE_IO_RD = 0x0002,
	EQTP_THREAD_TYPE_IO_WR = 0x0004,
}EQTP_THREAD_TYPE;

typedef enum {
	EQTP_RESET_CODE_UNDEF = 0,
	EQTP_RESET_CODE_LISTEN_CLOSE,
	EQTP_RESET_CODE_BACKLOG_LIMITED,
	EQTP_RESET_CODE_TMO
}EQTP_RESET_CODE;

typedef enum {
	EQTP_ERRCODE_OK = 0,
	EQTP_ERRCODE_UNDEF,
	/// 
	__fd_err_rst_begin__ = 256,
	/// 257: 对端RST
	EQTP_ERRCODE_FD_RESET_UNDEF,
	/// 258: 对端RST, 未监听 
	EQTP_ERRCODE_FD_RESET_NOLISTEN,
	/// 259: 对端RST, 超出对端backlog上限
	EQTP_ERRCODE_FD_RESET_BACKLOG,
	/// 260: 对端RST, 对端超时重置
	EQTP_ERRCODE_FD_RESET_TMO,

	__fd_err_begin__ = __fd_err_rst_begin__ + 24,
	/// 281: qtp内部错误
	EQTP_ERRCODE_FD_SYSTEM,
	/// 282: 无效的fd
	EQTP_ERRCODE_FD_INVALID,
	/// 283: os socket错误, 可能ch被关闭
	EQTP_ERRCODE_FD_OSSOCKET,
	/// 284: 未允许的操作
	EQTP_ERRCODE_FD_NOTALLOW,
	/// 285: 对端主动关闭
	EQTP_ERRCODE_FD_EOF,
	/// 286: 本端主动关闭
	EQTP_ERRCODE_FD_CLOSED,
	/// 287: 内部send出错
	EQTP_ERRCODE_FD_SEND,
	/// 288: 内部recv出错
	EQTP_ERRCODE_FD_RECV,
	/// 289: 内存不足
	EQTP_ERRCODE_FD_NOBUF,
	/// 290: 心跳超时 290
	EQTP_ERRCODE_FD_KEEPALIVE_TMO,
	/// 291: 连接超时
	EQTP_ERRCODE_FD_CONNECT_TMO,
	/// 292: 用户回调导致ch出错
	EQTP_ERRCODE_FD_USERCALLBACK,
}EQTP_ERRCODE;

typedef enum {
	EQTP_CC_MODE_BBR = 0,
	EQTP_CC_MODE_FIXRATE,
	EQTP_CC_MODE_BBR2
}EQTP_CC_MODE;

typedef enum {
	EQTP_RTO_RETANS_MODE_NORMAL = 0,
	EQTP_RTO_RETANS_MODE1,
}EQTP_RTO_RETANS_MODE;

typedef enum {
	EQTP_FAST_RETRANS_MODE_NORMAL = 0,
	EQTP_FAST_RETRANS_MODE1,
	EQTP_FAST_RETRANS_MODE2,
}EQTP_FAST_RETRANS_MODE;

typedef enum {
	EQTP_CH_OPT_NAME_BACKLOG = 1,
	/// int
	EQTP_CH_OPT_NAME_MAX_SND_BUFSIZE,
	EQTP_CH_OPT_NAME_MAX_RCV_BUFSIZE,
	/// int
	EQTP_CH_OPT_NAME_OS_SOCKET,
	/// struct qtp_callback_list_t*
	EQTP_CH_OPT_NAME_CALLBACK_LIST,
	/// void*
	EQTP_CH_OPT_NAME_CB_BEFORE_SND,
	EQTP_CH_OPT_NAME_CB_AFTER_RCV,
	EQTP_CH_OPT_NAME_CB_BEFORE_CLOSE,
	EQTP_CH_OPT_NAME_CB_REFRESH,
	EQTP_CH_OPT_NAME_CB_QUIT,
	/// void*
	EQTP_CH_OPT_NAME_USER_DATA,
	/// 设置MSS, ep初始MSS从ch继承, int
	EQTP_CH_OPT_NAME_MSS,
}EQTP_CH_OPT_NAME;

typedef enum {
	/// 是否分配debug_info数据结构内存, int
	EQTP_EP_OPT_NAME_DEBUG_INFO = 1,
	/// 是否打印调试信息日志, int
	EQTP_EP_OPT_NAME_DEBUG,
	/// void*
	EQTP_EP_OPT_NAME_UDATA,
	/// int
	EQTP_EP_OPT_NAME_STATUS,
	/// struct qtp_opt_ccmode_t*
	EQTP_EP_OPT_NAME_CCMODE,
	/// int
	EQTP_EP_OPT_NAME_MAX_SND_BUFSIZE,
	EQTP_EP_OPT_NAME_MAX_RCV_BUFSIZE,
	/// int 
	EQTP_EP_OPT_NAME_RTO_RETRANS_MODE,
	EQTP_EP_OPT_NAME_FAST_RETRANS_MODE,
	/// int
	EQTP_EP_OPT_NAME_FEC_ENABLE,
	/// int
	EQTP_EP_OPT_NAME_MERGE_ENABLE,
	/// int
	EQTP_EP_OPT_NAME_PRE_HEADER_LEN,
	/// struct qtp_addr_t*
	EQTP_EP_OPT_NAME_REMOTE_ADDR,
	/// int
	EQTP_EP_OPT_NAME_MSS,
	/// int
	EQTP_EP_OPT_NAME_KEEPALIVE_TMO,
	/// 是否开启统计功能, int
	EQTP_EP_OPT_NAME_STAT_INFO,
	/// int
	EQTP_EP_OPT_NAME_SND_RATE,
	EQTP_EP_OPT_NAME_RCV_RATE,
	EQTP_EP_OPT_NAME_ACK_RATE,
	/// uint64
	EQTP_EP_OPT_NAME_ACK_BYTES,
	/// 是否开启限速, int
	EQTP_EP_OPT_NAME_MAX_RATE_LIMIT,
	/// int 获取ep 读缓冲区可读字节数
	EQTP_EP_OPT_NAME_AVAIL_BYTES,
	/// char buf[16]
	EQTP_EP_OPT_NAME_UID,
	/// int 是否需要close_wait状态,仅对主动关闭有效
	///     0：不进入close_wait，发送BYE后即进入final_destroy, 利于qtp快速回收
	///     1: 进入close_wait，发送BYE后等待对端BYE ACK，直到close_wait超时(约15S)
	EQTP_EP_OPT_NAME_CLOSE_WAIT,
	/// int 设置linger_wait超时时间(ms),仅对主动关闭有效
	///     0: 表示无linger_wait状态, 如果缓冲区有待发送数据则丢弃, 因此业务层需确保
	///        调用qtpapi_ep_close()或者qtpapi_ep_shutdown()时，业务逻辑上已经完整完成
	///     >0: 表示超时时间，如果调用qtpapi_ep_close()或者qtpapi_ep_shutdown()时，ep发送
	///        缓冲区还有数据未被对端ACK，则等待或者重传，直到全部全部被ACK或者linger_wait超时
	EQTP_EP_OPT_NAME_LINGER_WAIT_TMO,
	/// 设置重传超时的最大时间(ms)
	EQTP_EP_OPT_NAME_MAX_RTO,
	/// struct qtp_addr_t* 获取ep本地地址
	///     注意: 因udp socket未发送数据前无法确定本机出口IP, 故可能获取IP为0
	EQTP_EP_OPT_NAME_LOCAL_ADDR,
	/// 指定ep握手超时时间(单位毫秒)
	EQTP_EP_OPT_NAME_SHK_TMO,
}EQTP_EP_OPT_NAME;

typedef enum {
	EQTP_CH_TYPE_UDP = 0,
	EQTP_CH_TYPE_QEUDP,
}EQTP_CH_TYPE;

typedef enum {
	EQTP_EVLD_MODEL_SELECT = 0,
	EQTP_EVLD_MODEL_QEVENT,
	EQTP_EVLD_MODEL_IOCP,
	EQTP_EVLD_MODEL_EPOLL,
	EQTP_EVLD_MODEL_BLUETOOTH
}EQTP_EVLD_MODEL;

typedef enum {
	/// ip协议
	EQTP_PROTOCOL_IP = 0,
	/// 蓝牙协议
	EQTP_PROTOCOL_BLUETOOTH = 2,
}EQTP_PROTOCOL;

typedef enum {
	EQTP_XPOLL_FLAG_ONESHOT = 0
}EQTP_XPOLL_FLAG;

typedef struct {
#define QTP_ADDR_LEN 32
	char			buf[QTP_ADDR_LEN];
	int				len;
}qtp_addr_t;

typedef struct {
	qtp_addr_t		*multiaddr;
	qtp_addr_t		*ipv4_interface_addr;
	int				ipv6_interface_idx;
}qtp_mreq_t;

typedef struct {
	/// @cc_mode: enum EQTP_CC_MODE
	EQTP_CC_MODE	mode;
	/// for fixrate(ununsed)
	int				fixrate_snd_inter_us;
	/// for fixrate(bytes/sec)
	int				fixrate_snd_rate;
}qtp_opt_ccmode_t;

/// ep create flag;
typedef enum {
	EQTP_EP_CREATE_FLAG_UNRELIABLE = 1
}EQTP_EP_CREATE_FLAG;

typedef struct {
	qtp_opt_ccmode_t	cc_mode;
	EQTP_EP_CREATE_FLAG	flag;
}qtp_ep_param_t;

typedef struct {
	/// @os_socket: 外部传入的socket, 一般nat穿透或者turn中转时使用
	int				os_socket;
	int				ipv6;
	/// @qe_wrq_highwater: for EQTP_CH_TYPE_QEUDP
	int				qe_wrq_highwater;
	int				qe_rdq_highwater;
}qtp_ch_param_t;

typedef struct {
	/// @level 日志等级 0: 不写日志
	int				level;
	/// @opt: 日志写入方式 0: 不写日志  1: 控制台  2:文件 3: 控制台和文件
	int				opt;
	/// @fn： 日志文件名, 目录必须已存在
	const char		*fn;
	/// @max_file_len: 指定日志文件最大大小(字节), 超出后将清空文件
	int				max_file_len;
}qtp_log_config_t;

typedef struct {
	int x;
}evld_config_t;

typedef struct {
	/// @fd_table_init_size: =0 表示使用默认值
	int				fd_table_init_size;
	/// @fd_table_max_size: <=0 表示无限制
	int				fd_table_max_size;
	/// 可选, 不填写表示不启用log
	qtp_log_config_t log;
	/// @str: 保留
	const char		*str;
	/// @pool: 内存池选项
	struct {
		int			enable;
		int			low_water_MB;
		int			high_water_MB;
	}pool;
	
	/// 设置最大连接数 <=0: 无限制
	int				max_eps_cnt;
	/// 设置qtp的内存上限(单位MB) <=0: 无限制
	int				total_mem_uplimit_MB;
	/// @enable_xmmsg： 1：开启sendmmsg/recvmmsg 0: 关闭
	int				enable_xmmsg;
	/// @xmmsg_snd_size： 设置sendmmsg一次调用的数组size  0：默认(128)
	int				xmmsg_snd_size;
	/// @xmmsg_snd_size： 设置recvmmsg一次调用的数组size  0：默认(128)
	int				xmmsg_rcv_size;
	/// 是否启用FEC
	int				fec_enable;
	/// @ep_pool_size: <0: 复用，无上限, ep曾经创建过多少就复用多少
	///                =0: 不复用 
	///                >0: ep池上限size
	///                对于服务端，建议该值设为最大连接数 或者 最大连接数/2
	int				ep_pool_size;
	void(*thread_start_cb)(int arg);
	void(*thread_exit_cb)(int arg);
}qtp_global_config_t;


typedef struct {
	/// @protocol:  enum EQTP_PROTOCOL_TYPE
	EQTP_PROTOCOL	protocol;
	/// @tq_size: 定时器队列初始化size, =0: 默认
	int				tq_size;
	/// @use_tq_wheel: 启用定时器轮[wheel + minheap]
	int				use_tq_wheel;
	/// @evld_model: enum EQTP_EVLD_MODEL
	EQTP_EVLD_MODEL	evld_model;
	/// cycle
	int				cycle_rd_cnt;
	int				cycle_wr_cnt;
	int				cycle_tq_cnt;
	int				cycle_lockedq_cnt;
	/// @cycle_rd_limited_us: 每个cycle处理读的时间上限
	int				cycle_rd_limited_us;
	/// @cycle_wr_limited_us: 每个cycle处理写的时间上限
	int				cycle_wr_limited_us;
	/// @cycle_tq_limited_us: 每个cycle处理定时器队列的时间上限
	int				cycle_tq_limited_us;
	int				cycle_lockedq_limited_us;
	/// @bind: 是否由global托管; 如果被托管, 则无需调用stop,wait,destroy;
	///        ins在qtpapi_env_uninit()时会由系统自动destroy
	int				bind;
	/// @str: 保留
	const char		*str;
	/// @feature: 保留
	void			*feature;
	/// @not_realtime_wakeup: 非实时唤醒, 适用于大并发/时延不敏感的场合, =0: 默认关闭 =1: 开启
	int				not_realtime_wakeup;
	int				debug;
}qtp_ins_config_t;

typedef struct
{
	QTP_FD			ep_fd;
	int				sig_event;
	void			*udata;
}qtp_xpoll_event_t;

#define QTP_TURN_PREHEADER_LEN	200

typedef struct
{
	/// @addr: 对于handle_before_send_cb_t回调，指要数据发送的目的地址
	///		   对于handle_after_recv_cb_t回调，指所收数据的来源地址
	///        对其他回调函数无意义
	qtp_addr_t		*addr;
	/// 用于释放 handle_after_recv_cb_t()的new_buf
	void(*destroy_user_buf)(void *buf);
}qtp_ch_cb_param_t;

typedef struct
{
	void			*handle_before_send_cb;
	void			*handle_after_recv_cb;
	void			*handle_before_close_cb;
	void			*handle_refresh_cb;
	void			*handle_quit_cb;
}qtp_callback_list_t;


#define QTP_HAS_IOVEC

#ifdef QTP_HAS_IOVEC
	#ifdef WIN32
		#include <crtdefs.h>
		typedef struct
		{
			void			*iov_base;
			size_t			iov_len;
		}qtp_iovec_t;
	#else
		#include <sys/uio.h>
		typedef struct iovec  qtp_iovec_t;
	#endif
#endif /// QTP_HAS_IOVEC

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_COMMEN_DEF_H_20190322__