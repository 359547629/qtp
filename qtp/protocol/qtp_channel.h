/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_channel.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_CHANNEL_H_20190322__
#define __ND_QTP_CHANNEL_H_20190322__

#include "qtp_pre_build.h"
#include "qtp_common_def.h"
#include "nd_core/nd_core.h"
#include "qtp_queue.h"
#include "qtp_packet.h"
#include "qtp_event.h"
#include "qtp_fdtable.h"
#include "qtp_notify.h"

#ifdef __cplusplus
extern "C" {
#endif

struct qtp_endpoint_s;
struct qtp_channel_s;
struct qtp_evld_s;

#define QTP_CH_IOV_MAXSIZE	(64*4)

/// qtp_ch_fp_t: channel函数指针集
typedef struct {
	/// 添加endpoint事件
	int(*add_ep_event)(void *ich, struct qtp_endpoint_s *ep, int ev);
	/// 删除endpoint事件
	void(*del_ep_event)(void *ich, struct qtp_endpoint_s *ep, int ev);
	/// 将@ep绑定到指定channel
	int(*bind_ep)(void *ich, struct qtp_endpoint_s *ep);
	/// 解绑@ep
	void(*unbind_ep)(void *ich, struct qtp_endpoint_s *ep);
	/// 通过channel发送数据 0: ok
	int(*send)(void *ich, qtp_packet_t *pkt, qtp_addr_t *addr);
	/// 通过channel接收数据 0: ok
	int(*recv)(void *ich, qtp_packet_t **out_pkt, qtp_addr_t *addr);
	/// 关闭通道
	void(*close)(void *ich);
	/// 销毁channel
	void(*destroy)(void *ich);
	/// qevent模式: 仅qtp_evld_qevent和qtp_channel_qeudp使用
	nd_bool_t(*qevent_ready)(void *ich, int ev);
	/// 
	int(*recvv)(void *ich, qtp_packet_iov_t *iov, int size);
}qtp_ch_fp_t;


/// handle_after_recv_cb_t： qtp的channel收到数据后的回调
///      返回值:   0: 表示告知qtp，使用@new_buf的新数据来进行后续处理（一般用于包裹外部协议), @new_buf_len： 新数据长度
///					  但应注意: @new_buf_len新数据的长度不应该超出ep->mss大小，可以通过ep_setopt()的EQTP_EP_OPT_NAME_PRE_HEADER_LEN
///					  选项来预留新增加的长度
///				   -1: 出错， 返回该值则qtp的channel将会关闭
///				   -2: 表示外部自己处理该数据，qtp将会不处理，直接丢弃
///				   -3: 表示外部不做任何处理，由qtp继续处理该数据
typedef int (ND_CALL_PRO *handle_after_recv_cb_t)(QTP_FD ch_fd, char *buf, int buf_len, char **new_buf, int *new_buf_len, qtp_ch_cb_param_t *param);

/// handle_before_send_cb_t： qtp的channel发送数据前的回调
///      返回值:   0: 表示告知qtp，使用@new_buf的新数据来进行后续处理（一般用于包裹外部协议), @new_buf_len： 新数据长度
///					  但应注意: @new_buf_len新数据的长度不应该超出ep->mss大小，可以通过ep_setopt()的EQTP_EP_OPT_NAME_PRE_HEADER_LEN
///					  选项来预留新增加的长度
///				   -1: 出错， 返回该值则qtp的channel将会关闭
///				   -2: 表示外部自己处理该数据，qtp将会不处理，直接丢弃
///				   -3: 表示外部不做任何处理，由qtp继续处理该数据
typedef int (ND_CALL_PRO *handle_before_send_cb_t)(QTP_FD ch_fd, char *buf, int buf_len, char **new_buf, int *new_buf_len, qtp_ch_cb_param_t *param);

typedef void (ND_CALL_PRO *handle_before_close_cb_t)(QTP_FD ch_fd, int s);
typedef void (ND_CALL_PRO *handle_refresh_cb_t)(QTP_FD ch_fd, int s);
typedef void (ND_CALL_PRO *handle_quit_cb_t)(QTP_FD ch_fd);

typedef struct qtp_channel_s
{
	/// @base: 公共数据部分, 必须声明为首个成员
	qtp_fd_obj_t			base;
	EQTP_CH_TYPE			type;
	/// @fp: 函数指针集
	qtp_ch_fp_t				*fp;
	/// @evld: 事件驱动(event loop driver)
	struct qtp_evld_s		*evld;
	/// @local_addr: 本地地址
	qtp_addr_t				local_addr;
	/// @protocol:
	EQTP_PROTOCOL			protocol;
	/// 当protocol == EQTP_PROTOCOL_IP时, af_inet 为AF_INET or AF_INET6
	int						af_inet;

	/// @wr_ev: 注册到evld的写事件节点
	qtp_event_t				wr_ev;
	/// @rd_ev: 注册到evld的读事件节点
	qtp_event_t				rd_ev;
	/// @s: OS socket
	ND_SOCKET				s;
	/// @accept_lst: 等待accept的endpoint列表
	qtp_acq_t				accept_lst;

	/// @turn_refresh_tm_node: 该定时器用于定时执行turn刷新的回调函数
	nd_tq_node_t			turn_refresh_tm_node;
	nd_uint_t				turn_refresh_msec;

	/// @rbnode_in_evld: 在evld->chs的节点
	nd_rbtree_node_t		rbnode_in_evld;

	/// @wr_q: 注册WRITE事件的endpoint列表
	nd_queue_t				eps_wr_q;

	/// 
	nd_uint64_t				total_snd;
	nd_uint64_t				total_rcv;

#ifdef __ND_HAS_OS_IO_XMMSG
	/// for xmmsg
	qtp_xmmsg_send_t		*xmm_snd;
	qtp_xmmsg_recv_t		*xmm_rcv;
#endif

	/// only for udp channel
	int						max_recv_pkt_size;
	nd_uint_t				max_snd_buf_size;
	nd_uint_t				max_rcv_buf_size;
	int						ep_mss;

	handle_before_send_cb_t handle_before_send_cb;
	handle_after_recv_cb_t	handle_after_recv_cb;
	handle_before_close_cb_t	handle_before_close_cb;
	handle_refresh_cb_t		handle_refresh_cb;
	handle_quit_cb_t		handle_quit_cb;
	void					*user_data;

	/// @eps: [eps->epid, endpoint*]
	struct {
		nd_rbtree_t				rbtree;
		nd_rbtree_node_t		sentinel;
		nd_spinlock_t			lock;
#define ch_eps_lock_init(eps)		nd_spinlock_init(&((eps)->lock))
#define ch_eps_lock_destroy(eps)	nd_spinlock_destroy(&((eps)->lock))
#define ch_eps_lock(eps)			nd_spinlock_lock(&((eps)->lock))
#define ch_eps_unlock(eps)			nd_spinlock_unlock(&((eps)->lock))
	}eps;

	/// 
	struct {
		struct qtp_endpoint_s	*ep;
		nd_spinlock_t			lock;
	}listen;

	struct {
		volatile nd_uint8_t	error;
		volatile nd_uint8_t	listen_enable;
		volatile nd_uint8_t	wr_pending;
		volatile nd_uint8_t	rd_pending;
		volatile nd_uint8_t	bind_evld;
		volatile nd_uint8_t	user_hold;
		volatile nd_uint8_t	notify_exit;
		volatile nd_uint8_t	closed;
		volatile nd_uint8_t shk_0rtt;
	}bitset;
}qtp_channel_t;

static ND_INLINE nd_bool_t
qtp_ch_valid(qtp_channel_t *ch) {
	return (ch && 
		ch->s != ND_INVALID_SOCKET &&
		!ch->bitset.closed &&
		!ch->bitset.error);
}

static ND_INLINE void qtp_ch_set_errcode(qtp_channel_t *ch, int err_code){
	if (ch->base.err_code == 0) ch->base.err_code = err_code;
}
static ND_INLINE int qtp_ch_get_errcode(qtp_channel_t *ch){
	return (int)ch->base.err_code;
}

int
qtp_ch_init(qtp_channel_t *ch, struct qtp_evld_s *evld);

void
qtp_ch_uninit(qtp_channel_t *ch);

void
qtp_ch_close_eps(qtp_channel_t *ch);

int
qtp_ch_bind_ep(void *ich, struct qtp_endpoint_s *ep);

void
qtp_ch_unbind_ep(void *ich, struct qtp_endpoint_s *ep);

int
qtp_ch_add_ep_event(void *ich, struct qtp_endpoint_s *ep, int ev);

void
qtp_ch_del_ep_event(void *ich, struct qtp_endpoint_s *ep, int ev);

void
qtp_ch_process_packet(void *ich, qtp_packet_t *pkt, qtp_addr_t *from_addr);

void
qtp_ch_send_reset(void *ich, char *epid, nd_uint32_t token, int err_code, qtp_addr_t *to_addr);

/// handle
void
qtp_ch_handle_write(qtp_event_context_t *ctx, qtp_event_t *ev);

void
qtp_ch_handle_read(qtp_event_context_t *ctx, qtp_event_t *ev);

int
qtp_ch_sendmsg(qtp_channel_t *ch, qtp_packet_t *pkt, qtp_addr_t *addr, int *io_pending);

int
qtp_ch_recvmsg(qtp_channel_t *ch, qtp_packet_t **out_pkt, qtp_addr_t *addr, int *io_pending);

#ifdef __ND_HAS_OS_IO_XMMSG

int
qtp_ch_sendmmsg(qtp_channel_t *ch, qtp_packet_iov_t *iov_pkt, int iov_pkt_cnt, int flag, int *io_pending);

int
qtp_ch_recvmmsg(qtp_channel_t *ch, qtp_packet_iov_t *iov_pkt, int iov_cnt, int msec, int flag, int *io_pending);

#endif /// __ND_HAS_OS_IO_XMMSG

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_CHANNEL_H_20190322__