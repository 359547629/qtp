/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_packet.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_PACKET_H_20190322__
#define __ND_QTP_PACKET_H_20190322__

#ifdef __cplusplus
extern "C" {
#endif

#include "qtp_pre_build.h"
#include "qtp_common_def.h"
#include "nd_core/nd_core.h"
#include "qtp_epid.h"
#include "qtp_fec_def.h"


#define QTP_VERSION					(2)
#define QTP_HDR_TAG					(0xFEFE)

#define QTP_MAX_MSS_SIZE			(2800)

#define QTP_HEAD_LEN				(36 + 4)

#define QTP_PKT_MAX_MERGE_CNT		(128)

/// packet type and flag

/// 公共标志位ACK, 其他flag不得占用该bit
#define QTP_HDR_FLAG_ACK				0x80
#define QTP_HDR_FLAG_STAGED_ACK			0x40
#define QTP_HDR_FLAG_PUSH				0x20
#define QTP_HDR_FLAG_MERGE				0x10
/// 时间戳回送
#define QTP_HDR_FLAG_TSLOOPBACK			0x08
#define QTP_HDR_FLAG_0RTT				0x04
#define QTP_HDR_FLAG_UNRALIABLE			0x02
#define QTP_HDR_FLAG_DECODE_COUNT		0x01

#define QTP_PKT_TYPE_SHAKEHAND			(1)
#define QTP_PKT_TYPE_BYE				(2)
#define QTP_PKT_TYPE_RESET				(3)
#define QTP_PKT_TYPE_PROBE				(4)
/// QTP_PKT_TYPE_STAGED_ACK 只是一个虚设的类型
#define QTP_PKT_TYPE_STAGED_ACK			(5)

#define QTP_PKT_TYPE_DATA				(6)
#define QTP_PKT_TYPE_FEC_REDUNDANCY		(7)
	

#define QTP_SEG_FLAG_DATA_DUP			0x01
#define QTP_SEG_FLAG_DATA_BLOCK			0x02
#define QTP_SEG_FLAG_DATA_STREAM		0x04


typedef struct qtp_segment_s
{
	nd_uint16_t	len;	/// segment总长度(含QTP_SEG_DATA_OFFSET)
	nd_uint16_t	vir_seq;
	nd_uint32_t	seq;
	nd_uint8_t	cnt;
	nd_uint8_t	idx;
	nd_uint8_t	flag;
	/// 非cdr 字段
#define QTP_SEG_DATA_OFFSET		(11)
	/// @data: 不含cdr字段
	char		*data;
}qtp_segment_t;



/**   通讯协议数据包头定义:
*
*    00 01 02 03 04 05 06 07 08 09 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31
*   +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+
*   |                       tag                     |  version  |    type   |         flag          |
*   +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+
*   |                   exhdr_len                   |				     unused                     |
*   +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+
*   |                                                                                               |
*   |                                                                                               |
*   |                                         epid(16 byte)                                         |
*   |                                                                                               |
*   +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+
*   |                                             ack_seq                                           |
*   +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+
*   |                  ack_vir_seq                  |                      wnd                      |
*   +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+
*   |                                             ts(us)                                            |
*   +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+
*   |                                             token                                             |
*   +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+
*   |                                                                                               |
*   ~                                             ex_hdr                                            ~
*   |                                                                                               |
*   +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+
*/

typedef struct qtp_exhdr_item_s
{
	nd_uint8_t		len;	/// 4字节对齐
	nd_uint8_t		type;
	char			*data;
}qtp_exhdr_item_t;

typedef struct
{
	nd_uint16_t		tag;
	/// @version: 4 bits
	nd_uint8_t		version;
	/// @type: 4 bits
	nd_uint8_t		type;
	nd_uint8_t		flag;
	/// @wnd: 流控窗口
	nd_uint16_t		wnd;

#define QTP_EXHDR_LEN_OFFSET (2)
	nd_uint16_t		exhdr_len;
	nd_uint16_t		unused;
	char			epid[QTP_EPID_LEN];
	/// @ack_seq: 下一个期望序号(即最小确认序号+1)
	nd_uint32_t		ack_seq;
	/// @ack_vir_seq: 当前收到的最大vir_seq, 因为vir_seq重传时也会递增,
	/// 所以不具有逻辑有序性, 这与@ack_seq不同
	nd_uint16_t		ack_vir_seq;
	/// @ts: 时间戳(us)
	nd_uint32_t		ts;
	nd_uint32_t		token;
	char			*exhd_data;
}qtp_header_t;

typedef struct qtp_packet_s
{
	nd_queue_t			queue;
	qtp_header_t		hdr;
	nd_uint_t			size;
	/// @__private_size__ 该值不允许改变
	nd_uint_t			__private_size__;
	nd_uint_t			rd_pos, wr_pos;
	/// @addr: 由 qtp_channel_qeudp 使用
	/// 要发送的目标地址或者收到的来源地址
	qtp_addr_t			addr;
	/// 在loss列表的节点
	nd_rbtree_node_t	node_in_loss;
	/// 实际发送时间
	nd_uint64_t			sent_tm;
	/// 实际接收时间
	nd_uint64_t			recv_tm;
	nd_uint64_t			org_recv_tm;

	qtp_segment_t		seg;
	struct qtp_packet_s	*link;

#define QTP_PACKET_TYPE_NOT_FEC			0
#define QTP_PACKET_TYPE_FEC_NORMAL		1
#define QTP_PACKET_TYPE_FEC_REDUNDANCY	2
#define QTP_PACKET_TYPE_FEC_RECOVERY	3
	nd_int_t			fec_type;
	qtp_fec_oti_t		fec_oti;
	qtp_fec_encode_block_t	*fec_encoder_bk;
	qtp_fec_decode_block_t	*fec_decoder_bk;

	nd_atom_t			ref;

	/// @loss_cnt: 用于快速重传的检测, 表示该分组自发送后,
	///            acked大于该序号的次数
	nd_uint8_t			loss_cnt;
	nd_uint8_t			bad_loss_cnt;
	nd_uint8_t			tmo_retrans_cnt;
	nd_uint8_t			fast_retrans_cnt;
	nd_uint16_t			rx_max_vir_seq;
	nd_uint16_t			first_vir_seq_after_acked;
	/// for qevent：packet被锁定，不允许修改
	volatile nd_uint8_t	wr_locked;
	volatile nd_uint8_t	acked;

	struct {
		volatile nd_uint8_t	in_loss_lst;
		nd_uint8_t			app_limited;
		nd_uint8_t			merge;
		nd_uint8_t			merge_first;
	}bitset;

	nd_uint64_t			delivered;
	nd_uint64_t			delivered_tm;
	

	nd_uint64_t			total_bytes_sent;
	nd_uint64_t			total_bytes_sent_at_last_acked_packet;
	nd_uint64_t			last_acked_packet_send_time;
	/// 必须在尾部
	char				data[1];
}qtp_packet_t;

typedef struct
{
	qtp_packet_t	**lst;
	/// 
	nd_uint16_t		size;
	nd_uint16_t		cnt;
	volatile nd_uint_t	max_size;
}qtp_packet_xlist_t;

typedef struct
{
	qtp_packet_t	*pkt;
	qtp_addr_t		addr;
	int				addr_in_pkt;
	int				addr_len;
}qtp_packet_iov_t;


#ifdef __ND_HAS_OS_IO_XMMSG
typedef struct {
	void *user_buf;
	void(*destroy_user_buf)(void *buf);
}xmm_snd_cb_ctx_t;

typedef struct
{
	struct mmsghdr	*mmsg;
	nd_iovec_t		*iov;
	qtp_packet_iov_t *pkts;
	xmm_snd_cb_ctx_t *cb_ctx;
}qtp_xmmsg_send_t;


typedef struct
{
	char			*buf;
	nd_iovec_t		*iov;
	struct mmsghdr	*mmsg;
	qtp_packet_iov_t *pkts;
}qtp_xmmsg_recv_t;
#endif /// __ND_HAS_OS_IO_XMMSG

static ND_INLINE nd_uint_t qtp_packet_space(qtp_packet_t *b){ return b->size - b->wr_pos; }
static ND_INLINE nd_uint_t qtp_packet_length(qtp_packet_t *b){ return b->wr_pos - b->rd_pos; }
static ND_INLINE char* qtp_packet_rd_ptr(qtp_packet_t *b){ return (char*)(b->data) + b->rd_pos; }
static ND_INLINE char* qtp_packet_wr_ptr(qtp_packet_t *b){ return (char*)(b->data) + b->wr_pos; }
static ND_INLINE void qtp_packet_add_rd_pos(qtp_packet_t *b, nd_uint_t offset){ b->rd_pos += offset; }
static ND_INLINE void qtp_packet_add_wr_pos(qtp_packet_t *b, nd_uint_t offset){ b->wr_pos += offset; }
static ND_INLINE void qtp_packet_dec_rd_pos(qtp_packet_t *b, nd_uint_t offset){ b->rd_pos -= offset; }
static ND_INLINE void qtp_packet_dec_wr_pos(qtp_packet_t *b, nd_uint_t offset){ b->wr_pos -= offset; }
static ND_INLINE void qtp_packet_recycle(qtp_packet_t *b){ b->wr_pos = 0; b->rd_pos = 0; }
static ND_INLINE nd_uint_t qtp_packet_data_length(qtp_packet_t *b){
	if (b->seg.len > QTP_SEG_DATA_OFFSET)
		return b->seg.len - QTP_SEG_DATA_OFFSET;
	return 0;
}

qtp_packet_t* 
qtp_packet_create(nd_uint_t size);

void 
qtp_packet_destroy(qtp_packet_t *pkt);

int
qtp_packet_parse(qtp_packet_t *pkt);

int
qtp_packet_write_hdr(qtp_packet_t *pkt);

int
qtp_packet_write_segment(qtp_packet_t *pkt);

nd_atom_val_type
qtp_packet_add_ref(qtp_packet_t *pkt);

nd_atom_val_type
qtp_packet_dec_ref(qtp_packet_t *pkt);

typedef struct
{
	qtp_packet_t	*lst[QTP_PKT_MAX_MERGE_CNT];
	int				cnt;
	nd_uint32_t		old_next_seq;
	nd_uint16_t		old_next_vir_seq;
}qtp_merge_info_t;

int
qtp_packet_parse_merge(qtp_packet_t *pkt, qtp_merge_info_t *merge_info);

int
qtp_packet_parse_segment(nd_uint8_t *body, qtp_segment_t *seg);

static ND_INLINE nd_bool_t
qtp_packet_unparse_check_is_valid(char *buf, int len) {
	return (len >= QTP_HEAD_LEN && nd_ntohs(((nd_uint16_t*)buf)[0]) == QTP_HDR_TAG && 
		((buf[2] & 0x0F) == QTP_VERSION));
}

static ND_INLINE nd_bool_t
qtp_packet_unparse_check_is_data(char *buf, int len)
{
	nd_uint8_t *data, type;
	if (!qtp_packet_unparse_check_is_valid(buf, len)) 
		return 0;

	data = (nd_uint8_t*)buf;
	type = ((data[2] & 0xF0) >> 4);
	return (type == QTP_PKT_TYPE_DATA);
}

static ND_INLINE nd_bool_t qtp_packet_is_data(qtp_packet_t *pkt)
{
	return (pkt->hdr.type == QTP_PKT_TYPE_DATA);
}

/// 

static ND_INLINE nd_uint32_t nd_seq_inc(nd_uint32_t seq){ return ++seq; }
static ND_INLINE nd_uint32_t nd_seq_dec(nd_uint32_t seq){ return --seq; }
static ND_INLINE nd_int32_t nd_seq_cmp(nd_uint32_t seq1, nd_uint32_t seq2){ return (nd_int32_t)(seq1 - seq2); }
static ND_INLINE nd_int32_t nd_seq_diff(nd_uint32_t seq1, nd_uint32_t seq2){ return (nd_int32_t)(seq1 - seq2); }
static ND_INLINE nd_uint32_t nd_seq_add(nd_uint32_t seq, nd_uint32_t n){ return seq + n; }

/// [begin, begin + range)
static ND_INLINE nd_bool_t nd_seq_in_range(nd_uint32_t seq, nd_uint32_t begin, nd_int32_t range)
{
	if ((nd_int32_t)(seq - begin) < 0) return 0;
	return ((nd_int32_t)(seq - begin)) < range ? 1 : 0;
}

/// [begin, end)
static ND_INLINE nd_bool_t nd_seq_between(nd_uint32_t seq, nd_uint32_t begin, nd_int32_t end)
{
	if (nd_seq_cmp(seq, begin) < 0 ||
		nd_seq_cmp(seq, end) >= 0)
		return 0;
	else
		return 1;
}

/// protocol 

#define QTP_SHK_FLAG_UNRELIABLE		1

typedef struct
{
	/// 初始同步序号
	nd_uint32_t isn;
	nd_uint32_t token;
	nd_uint16_t mss;
	nd_uint8_t	flag;
	nd_uint8_t	cc_mode;
	nd_uint8_t	len;
	char		*data;
}qtp_shakehand_t;

int
qtp_shakehand_cdr_read(char *buf, int len, qtp_shakehand_t *skh);

int
qtp_shakehand_cdr_write(char *buf, int len, qtp_shakehand_t *skh);

typedef struct
{
	nd_uint32_t isn;	/// 初始同步序号
	nd_uint32_t token;
	nd_uint32_t mss;
	nd_uint8_t	flag;
	nd_uint8_t	len;
	char		*data;
}qtp_shakehand_ack_t;

int
qtp_shakehand_ack_cdr_read(char *buf, int len, qtp_shakehand_ack_t *skh);

int
qtp_shakehand_ack_cdr_write(char *buf, int len, qtp_shakehand_ack_t *skh);

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_PACKET_H_20190322__