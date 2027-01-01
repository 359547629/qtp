#ifndef __ND_FT_COMMEN_DEF_H_20180525__
#define __ND_FT_COMMEN_DEF_H_20180525__


#ifdef __cplusplus
extern "C" {
#endif

typedef void*	FT_KVLIST;
#define ND_FT_API

#define FT_ERR_SHUTDOWN				-100
#define FT_ERR_FILE					-101
#define FT_ERR_DIR					-102
#define FT_ERR_NET					-103
#define FT_ERR_AUTH_MSG				-104
#define FT_ERR_PARAM				-105
#define FT_ERR_FILE_NOMATCH			-106
#define FT_ERR_TMO					-107
#define FT_ERR_NET_PROTOCOL			-108
#define FT_ERR_FILE_RENAME			-109		/// 重命名失败

#define FT_USER_INET_FIELD_PREFIX				"X_UIFP_"

/// method
#define FT_KEYNAME_METHOD						"method"
#define FT_METHOD_SENDFILE						"sendfile"
#define FT_METHOD_MKDIR							"mkdir"
#define FT_METHOD_TASKQUEUE_COMPLETED			"taskque_end"

/// 
#define FT_KEYNAME_REMOTE_ADDR					"remote_addr"
#define FT_KEYNAME_CONNECT_TMO					"connect_timeout_sec"
#define FT_KEYNAME_AUTH_MSG						"auth_msg"
#define FT_KEYNAME_SEND_PAUSE_CMD				"send_pause_cmd"

#define FT_KEYNAME_TASK_TOKEN					"task_token"

#define FT_KEYNAME_FULL_FILE_NAME				"full_file_name"
#define FT_KEYNAME_FILE_NAME					"file_name"
#define FT_KEYNAME_SHORT_PATH					"short_path"
#define FT_KEYNAME_FILE_SIZE					"file_size"
#define FT_KEYNAME_FILE_MD5						"file_md5"
#define FT_KEYNAME_FILE_UUID					"file_uuid"
#define FT_KEYNAME_FILE_ENABLE_BREAKPOINT		"file_enable_breakpoint"
#define FT_KEYNAME_FILE_BLOCK_SIZE				"file_block_size"

#define FT_KEYNAME_FILE_UPDATE_TIME				"file_update_time_msec"
#define FT_KEYNAME_FILE_SAVE_PATH				"file_save_path"
#define FT_KEYNAME_DIR_PATH						"dir_path"

#define FT_KEYNAME_HAS_NAT						"has_nat"

/// 设置qtp的mss大小(32 - 2800)
#define FT_KEYNAME_QTP_MSS						"qtp_mss"
/// 是否允许qtp协商缓冲区大小
//#define FT_KEYNAME_QTP_NEG_BUF_LIST			"qtp_neg_sbuf_list"
/// qtp 断线检测(单位: 秒)
#define FT_KEYNAME_QTP_MAX_HEARTBEAT_TMO_SEC	"qtp_max_heartbeat_tmo_sec"

/// 设置qtp 拥塞控制模型:  0: BBR1(默认)    2: BBR2
#define FT_KEYNAME_QTP_CC_MODE					"qtp_cc_mode"

/// 设置qtp是否打印debug信息: 0: 关闭(默认)	1: 开启
#define FT_KEYNAME_QTP_DEBUG					"qtp_debug_on"

/// 设置qtp 是否启用fec功能:  0:不启用    1: 启用
#define FT_KEYNAME_QTP_ENABLE_FEC				"qtp_enable_fec"

/* 接收文件时，如果该文件已经存在:  
			=0: 重新接收，并当文件接收成功时，覆盖之
			=1: 不覆盖, 取其它文件名,如xxx(1).xx
			=2: (暂不支持)如果该文件与发送端文件大小相同（目前不支持MD5校验文件，因为计算文件MD5比较耗时）,则通过CRC校验文件是否相同
			    如相同，则不重复接收，直接认为文件接收成功; 否则重新接收并重命名为xxx(1).xx,即与=1时处理相同
*/
#define FT_KEYNAME_WHAT_IF_FILE_EXISTS			"what_if_file_exists"

//#define FT_KEYNAME_QTP_RAW_SOCKET				"qtp_raw_socket"

/// 
#define FT_KEYNAME_LISTEN_PORT					"listen_port"
#define FT_KEYNAME_ACCEPT_TMO					"accept_timeout_sec"

/// out
#define FT_OUT_KEYNAME_FILE_SIZE				"out_file_size"
#define FT_OUT_KEYNAME_FILE_START_POS			"out_file_start_pos"
#define FT_OUT_KEYNAME_OUT_SAVE_FILENAME		"out_save_file_name"

#define FT_OUT_KEYNAME_FILE_CURR_POS			"out_file_curr_pos"
#define FT_OUT_KEYNAME_FILE_RATE				"out_file_rate"

/// @FT_OUT_KEYNAME_FILE_CURR_ACK_POS 对端实际已接收的文件长度
#define FT_OUT_KEYNAME_FILE_CURR_ACK_POS		"out_file_curr_ack_pos"
/// @FT_OUT_KEYNAME_FILE_ACK_RATE	  对端实际接收速率
#define FT_OUT_KEYNAME_FILE_ACK_RATE			"out_file_ack_rate"

/// 临时文件名
#define FT_OUT_KEYNAME_OUT_SAVE_FILENAME_TMP	"out_save_file_name_tmp"	


/// option
#define FT_KEYNAME_OPTION						"option"
#define FT_OPTION_SET_RATE_LIMIT				"set_rate_limit"
//#define FT_OPTION_SET_QTP_FRIENDLY				"set_qtp_friendly"

/// @FT_KEYNAME_MAX_RATE: 设定最大速率(字节/秒), 0: 表示不限速(恢复sdk默认值)
#define FT_KEYNAME_MAX_RATE						"max_rate"
/// @FT_KEYNAME_FRIENDLY: 设置qtp优好因子(1-99)
//#define FT_KEYNAME_FRIENDLY						"friendly"


typedef enum {
	FT_EVENT_TYPE_CMD = 1,
	FT_EVENT_TYPE_STATUS = 2,

	__event_type_pad0 = 10,

	NAT_EVENT_TYPE_STATUS,

	__event_type_pad1 = 20,
}E_EVENT_TYPE;

typedef enum {
	FT_CMD_AUTH = 1,
	FT_CMD_AUTH_ACK,

	__ft_cmd_pad0 = 10,

	FT_CMD_TASK_INIT,
	FT_CMD_TASK_INIT_ACK,
	FT_CMD_TASK_COMPLETED,
	FT_CMD_TASK_PAUSE,
	FT_CMD_TASK_CONTINUE,

	__ft_cmd_pad1 = 30,

	FT_CMD_FILE_DATA,
	FT_CMD_FILE_RESET_START_POS,

	__ft_cmd_pad2 = 40,

	FT_CMD_TASKQUEUE_COMPLETED,
	FT_CMD_TASKQUEUE_COMPLETED_ACK,

	__ft_cmd_pad3 = 50,
	NAT_CMD_PUNCH,
	NAT_CMD_PUNCH_ACK,
	__ft_cmd_pad4 = 70,
}E_FT_CMD;

typedef enum {
	FT_STATUS_INIT = 0,

	FT_STATUS_CONNECT_START,
	FT_STATUS_CONNECT_END,

	FT_STATUS_AUTH_START,
	FT_STATUS_AUTH_END,

	FT_STATUS_TASK_INIT,
	FT_STATUS_TASK_UPDATE,
	FT_STATUS_TASK_COMPLETED,
	FT_STATUS_TASK_PAUSE,
	FT_STATUS_TASK_CONTINUE,

	FT_STATUS_TASKQUEUE_COMPLETED,

	__xxx_banned_FT_STATUS_DESTROY__, /// destroy消息不再使用

	FT_STATUS_QUIT,

	FT_STATUS_ACCEPT,

	__ft_status_pad0 = 50,
	NAT_STATUS_INIT,
	NAT_STATUS_SEND_CMD,			/// nat信令
	NAT_STATUS_COMPLETED,			/// nat穿透完成
	NAT_STATUS_QUIT,
	__ft_status_pad1 = 70,
}E_FT_STATUS;

typedef enum {
	FT_CTRL_PAUSE = 1,
	FT_CTRL_CONTINUE,
}E_FT_CTRL;


/// ------------- nat field ---------------

/* nat穿透包括三个部分:
      1. 内网穿透（nat创建后即开始）
	  2. 公网穿透 （起始时间由 NAT_KEYNAME_STUN_DELAY_TMO 指定）
	  3. 开通turn中转 （起始时间由 NAT_KEYNAME_TURN_DELAY_TMO 指定）

	  选路策略的默认优先级是：内网 > 公网 > turn
*/


/// @NAT_KEYNAME_MAX_TOTAL_TMO: 指定nat穿透总的超时时间，超时后则认为穿透失败（单位：秒，默认20）
#define NAT_KEYNAME_MAX_TOTAL_TMO			"nat_total_max_timeout_sec"

/* @NAT_KEYNAME_MIN_TOTAL_TMO: 指定nat穿透至少需进行多长时间（单位：秒， 默认0），主要用于:
    1. 因为某些原因（链路状况等）有可能在内网穿透成功之前，公网已经穿透成功或者turn已经申请成功了；
	2. 或者 内网，公网穿透成功前，turn已经申请成功了；
	3. 其它类似 低优先级 先穿透成功的情况

    但是实际上选路策略的默认优先级应该是：内网 > 公网 > turn，因此允许通过该参数来指定一个合理的等待时间
*/
#define NAT_KEYNAME_MIN_TOTAL_TMO			"nat_total_min_timeout_sec"

#define NAT_KEYNAME_PEER_AUTH_MSG			"nat_peer_auth_msg"
#define NAT_KEYNAME_MY_AUTH_MSG				"nat_my_auth_msg"
#define NAT_KEYNAME_TIMESTAMP				"nat_timestamp"
/// @NAT_KEYNAME_IS_CHOOSER: server端确定最终选路策略并通知应用层选路地址，对于qtp而言，指需调用qtp_accept的一端
#define NAT_KEYNAME_IS_CHOOSER				"nat_is_chooser"
#define NAT_KEYNAME_PUNCH_FROM_ADDR			"nat_punch_from_addr"
#define NAT_KEYNAME_PUNCH_TO_ADDR			"nat_punch_to_addr"
/// @NAT_KEYNAME_BIND_PORT：不推荐指定该选项
#define NAT_KEYNAME_BIND_PORT				"nat_bind_port"

/// 
#define NAT_KEYNAME_CHOOSE_SRATEGY			"nat_choose_strategy"
/// @NAT_CHOOSE_STARTEGY_DEFAULT: 默认策略选路，一旦选定，不能切换
#define NAT_CHOOSE_STARTEGY_DEFAULT			"ca_default"
/// @NAT_CHOOSE_STARTEGY_FCTS: first connect then switch, 先尽快建立连接，再根据优先级自动切换
#define NAT_CHOOSE_STARTEGY_FCTS			"ca_fcts"

/// stun
#define NAT_KEYNAME_HAS_STUN				"nat_has_stun"
#define NAT_KEYNAME_STUN_DELAY_TMO			"nat_stun_delay_timeout_sec"
#define NAT_KEYNAME_STUN_SERVER_ADDR		"nat_stun_server_addr"
#define NAT_KEYNAME_STUN_RETRY_TMO			"nat_stun_retry_tmo_msec"

/// turn
#define NAT_KEYNAME_HAS_TURN				"nat_has_turn"
#define NAT_KEYNAME_TURN_DELAY_TMO			"nat_turn_delay_timeout_sec"
#define NAT_KEYNAME_TURN_DOMAIN				"nat_turn_domain"
#define NAT_KEYNAME_TURN_SOFTWARE			"nat_turn_software"
#define NAT_KEYNAME_TURN_USERNAME			"nat_turn_username"
#define NAT_KEYNAME_TURN_PASSWORD			"nat_turn_password"
#define NAT_KEYNAME_TURN_SERVER_ADDR		"nat_turn_server_addr"
#define NAT_KEYNAME_TURN_RETRY_TMO			"nat_turn_retry_tmo_msec"

/// 是否由 sdk负责 获取并交换 双方本机地址
#define NAT_KEYNAME_AUTO_EXCHANGE_INNER_ADDR	"nat_auto_exchange_inner_addr"

#define NAT_KEYNAME_CMD						"nat_cmd"
#define NAT_CMD_EXCHANGE_ADDR				"exchange_addr"
#define NAT_CMD_CHOOSE_ADDR					"choose_addr"

/// NAT_KEYNAME_PUNCH_TOKEN: sdk 内部使用
#define NAT_KEYNAME_PUNCH_TOKEN				"nat_punch_token"

/*  @NAT_KEYNAME_3PARTS_ADDR_LIST 格式： ip:port:type|ip:port:type|,
以 | 分隔的多列字段组合，每个字段以 : 分隔，
1. [:type]为可选项; 如: ip:port|ip:port:|ip:port:type|:port:|ip::type|
*/
#define NAT_KEYNAME_3PARTS_ADDR_LIST		"nat_out_3parts_addr_list"
#define NAT_KEYNAME_OUT_RAW_SOCKET			"nat_out_raw_socket"
#define NAT_KEYNAME_OUT_BIND_PORT			"nat_out_bind_port"

typedef enum {
	E_NAT_ADDR_TYPE_UNKNOWN = 0,
	E_NAT_ADDR_TYPE_INNER = 1,
	E_NAT_ADDR_TYPE_PUB = 2,
	E_NAT_ADDR_TYPE_RELAYED = 4,
}E_NAT_ADDR_TYPE;

#ifdef __cplusplus
}
#endif

#endif /// __ND_FT_COMMEN_DEF_H_20180525__