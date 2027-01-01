/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_endpoint.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_ENDPOINT_H_20190322__
#define __ND_QTP_ENDPOINT_H_20190322__

#ifdef __cplusplus
extern "C" {
#endif

#include "qtp_pre_build.h"
#include "qtp_common_def.h"
#include "qtp_packet.h"
#include "qtp_queue.h"
#include "qtp_epid.h"
#include "qtp_notify.h"
#include "qtp_fdtable.h"
#include "qtp_cc.h"
#include "qtp_fec_def.h"
#include "qtp_event.h"

typedef enum {
	EQTP_EP_STATUS_ZERO = 0,
	EQTP_EP_STATUS_INIT,
	EQTP_EP_STATUS_LISTEN,
	EQTP_EP_STATUS_SHAKEHAND,
	EQTP_EP_STATUS_CONNECTED,
	EQTP_EP_STATUS_LINGER_WAIT,
	EQTP_EP_STATUS_CLOSE_WAIT,
	EQTP_EP_STATUS_CLOSE_END,
	EQTP_EP_STATUS_FINAL_DESTROY
}EQTP_EP_STATUS;


#define QTP_TX_MAX_INTER_USEC			50000
#define QTP_TX_MIN_INTER_USEC			8

#define QTP_EP_MAX_SND_BUFSIZE			(1024)
#define QTP_EP_MAX_RCV_BUFSIZE			(1024)

#define QTP_EP_DEFAULT_SND_BUFSIZE		(QTP_EP_MAX_SND_BUFSIZE)
#define QTP_EP_DEFAULT_RCV_BUFSIZE		(QTP_EP_MAX_RCV_BUFSIZE)

#define QTP_EP_MIN_SND_BUFSIZE			(8)
#define QTP_EP_MIN_RCV_BUFSIZE			(8)

#define RTT_MIN							1000
#define QTP_RTT_MAX						(15*1000*1000)

#define QTP_EP_MAX_MAX_RTO				(40*1000*1000)

struct qtp_channel_s;
struct qtp_xpitem_s;
typedef struct qtp_endpoint_s qtp_endpoint_t;

typedef struct {
	/// 单位： us
	nd_uint_t			rtt_dev;
	nd_uint_t			rtt_smp;
	nd_uint_t			rtt;
	nd_uint_t			rto;
	nd_uint_t			update_tm;
}rtt_stat_t;


typedef struct {
	nd_uint64_t			total_snd;
	nd_uint64_t			total_snd_bytes;
	nd_uint64_t			total_rcv;
	nd_uint64_t			total_rcv_bytes;
	nd_uint64_t			total_loss;
	nd_uint64_t			total_loss_bytes;
	nd_uint64_t			total_retrans;
	nd_uint64_t			total_retrans_bytes;
	nd_uint64_t			total_fast_retrans;
	nd_uint64_t			total_fec_decode;
	nd_uint64_t			total_ack;
	//nd_uint64_t			total_ack_bytes;
	nd_uint64_t			total_ack_pkt_cnt;
	nd_uint64_t			total_invalid_ack_pkt_cnt;
	nd_uint64_t			total_out_of_range;
	nd_uint64_t			total_repeat;
	nd_uint64_t			total_tail;
	nd_uint64_t			total_snd_large_staged_ack2_cnt;
	nd_uint64_t			total_snd_merge_pkt_cnt;
	nd_uint64_t			total_rcv_merge_pkt_cnt;

	//nd_uint64_t			snd_bytes_persec;
	//nd_uint64_t			rcv_bytes_persec;
}qtp_ep_debug_info_t;

typedef struct {
	nd_uint64_t			last_tm;
	nd_uint64_t			snd_bytes_since_last_tm;
	nd_uint64_t			rcv_bytes_since_last_tm;
	nd_uint64_t			ack_bytes_since_last_tm;
	nd_uint64_t			snd_rate;
	nd_uint64_t			rcv_rate;
	nd_uint64_t			ack_rate;
	nd_uint64_t			total_ack_bytes;
}qtp_ep_stat_info_t;

typedef struct {
	nd_int_t			idx;
	float				loss_rate;
	nd_uint64_t			begin_tm, end_tm;
	struct {
		nd_uint_t		snd, acked, loss;
	}reocord[4];
}qtp_ep_loss_info_t;

struct qtp_endpoint_s {
	/// @base: 公共数据部分, 必须声明为首个成员
	qtp_fd_obj_t			base;
	/// epid
	char					epid[QTP_EPID_LEN];
	nd_uint32_t				peer_token;
	/// @cc_mode: 拥塞控制模型
	EQTP_CC_MODE			cc_mode;
	/// restrans:
	EQTP_RTO_RETANS_MODE	rto_retans_mode;
	EQTP_FAST_RETRANS_MODE	fast_retans_mode;
	/// ch
	struct qtp_channel_s	*ch;
	struct qtp_endpoint_s	*next;
	
	/// @rbnode_in_ch: 在channel->eps的节点
	nd_rbtree_node_t		rbnode_in_ch;

	qtp_addr_t				remote_addr;
	
	nd_int_t				mss;

	/// @rtt_stat: rtt相关信息
	rtt_stat_t				rtt_stat;

	/// 心跳间隔, 超过3个间隔未收到对端数据则断开连接
	nd_uint_t				keeplive_msec;
	/// @keeplive_tm_node: 保活定时器
	nd_tq_node_t			keeplive_tm_node;
	/// @send_tm_node: 发送定时器
	nd_tq_node_t			send_tm_node;
	/// @skh_tm_node: 连接(握手)定时器, 当连接关闭时, 复用为BYE定时器
	nd_tq_node_t			skh_tm_node;
	/// @delay_ack_tm_node: 延迟ack定时器
	nd_tq_node_t			delay_ack_tm_node;
	/// @retrans_tm_node: 重传定时器
	nd_tq_node_t			rto_tm_node;
	/// @tx_zerownd_tm_node: 发送端zero wnd定时器
	nd_tq_node_t			tx_zerownd_tm_node;
	/// @tx_zerownd_backoff: zero wnd定时器回退指数
	nd_uint_t				tx_zerownd_backoff;
	/// @delay_ack_tmo_ms: 延迟多长时间(ms)返回staged ack
	nd_uint_t				delay_ack_tmo_ms;

	/// rto info
	struct {
		/// us
		nd_uint_t			rto_min;
		nd_uint_t			rto_max;
		nd_uint_t			rto_tm;
		nd_uint32_t			last_tmo_seq;
		float				gain;	
	}rto_info;

	/// shakehand
	nd_uint8_t				skh_idx;
	nd_uint_t				skh_begin_msec;
	nd_uint_t				skh_tmo_msec;

	/// linger
	nd_uint_t				linger_wait_tmo_msec;

	/// @tx: 发送
	struct {
		/// @pre_hdr_len: 预留头部空间, 用于包裹外部协议(turn)等
		nd_uint_t			pre_hdr_len;
		/// @loss_lst: loss分组列表(rbtree)
		nd_rbtree_t			loss_lst;
		nd_rbtree_node_t    loss_lst_sentinel;
		/// 初始同步序号
		nd_uint32_t			isyn_seq;
		/// 下一个待发送序号
		nd_uint32_t			next_seq;
		/// 下一个待发送的虚拟序号
		nd_uint16_t			next_vir_seq;
		/// 允许发送的最大序号 + 1
		nd_uint32_t			max_seq;
		/// 下一个累积确认的序号
		nd_uint32_t			next_ack_seq;
		/// 当前收到的最大确认的序号
		nd_uint32_t			max_ack_seq;
		/// 已收到的最大确认的虚拟序号
		nd_uint16_t			max_ack_vir_seq;
		/// 上一次收到ack时, 下一个即将发送的虚拟序号
		nd_uint16_t			first_vir_seq_after_acked;		
		/// 因为某些原因未发出的分组
		qtp_packet_t		*curr_pkt;	
		/// 
		nd_uint64_t			last_send_us;
		/// 
		nd_uint64_t			last_probe_us;
		/// @buf_lst: 已发送但未确认的分组列表
		qtp_packet_xlist_t	buf_lst;
		/// 发送队列
		qtp_txq_t			que;
		/// 上次收到ack的时间(us)
		nd_uint_t			last_push_tm;
	}tx;

	/// @rx: 接收
	struct {
		/// 下一个期望序号
		nd_uint32_t			next_seq;
		/// 最近一次收到的序号
		nd_uint32_t			last_seq;
		/// 最近一次收到的虚拟序号
		nd_uint16_t			last_vir_seq;
		/// 已收到的最大虚拟序号
		nd_uint16_t			last_max_vir_seq;
		/// 当前收到的最大序号
		nd_uint32_t			last_max_seq;	
		/// 上次staged ack到现在,收到的数据包数量
		nd_int16_t			staged_pkt_cnt;
		/// @max_staged_pkt_cnt: 当收到多少个分组时触发一次staged ack
		nd_int16_t			max_staged_pkt_cnt;
		/// 上次发送staged ack的时间
		nd_uint64_t			last_snd_staged_ack_us;
		/// 上次发送staged ack2的时间
		nd_uint64_t			last_snd_staged_ack2_us;
		/// @last_recv_us: 上次收到分组(含ctrl)的时间
		nd_uint64_t			last_recv_us;
		qtp_packet_xlist_t	buf_lst;
		qtp_rxq_t			que;	
		/// 
	}rx;

	/// 拥塞控制数据结构
	struct qtp_cc_s			*cc;
	qtp_fec_t				*fec;

	/// 调试信息
	qtp_ep_debug_info_t		*debug_info;

	/// 统计信息
	qtp_ep_stat_info_t		*stat_info;

	/// @status_lock: 因为api接口connect, accept等等在阻塞模式时,
	///     会设置notify, 如果api接口在判断@status正常之后, 设置
	///     notifyer之前时, status改变了, 则api接口可能等不到通知
	nd_spinlock_t			status_lock;
	/// ep 状态
	volatile nd_uint8_t		status;
	/// write event node in @channel->eps_wr_q
	nd_queue_t				wr_qnode;
	/// node in accept queue
	nd_queue_t				ac_qnode;

	/// xpoll专用xpitem列表
	struct {
		nd_queue_t			queue;
		nd_spinlock_t		lock;
	}xpitem_lst;
	/// 等待事件通知的队列
	struct {
		nd_queue_t			queue;
		nd_spinlock_t		lock;
	}wait_notify;

	qtp_sys_notify_t		*sys_nptify_pool;
	nd_spinlock_t			sys_notify_pool_lock;
	/// @Xnagle: Xnagle算法, 小分组限制
	struct {
		nd_uint32_t	delay_begin_tm, delay_tm;
		nd_uint32_t	inflight_lite_pkt_cnt, max_inflight_lite_pkt_cnt;
	}Xnagle;

	/// 基于丢失事件的loss
	qtp_ep_loss_info_t		short_loss_info;
	/// 基于指定时间窗口or分组数的loss
	qtp_ep_loss_info_t		long_loss_info;

	struct {
		nd_uint8_t				  used;
		nd_spinlock_t			  lock;
		qtp_locked_posted_event_t tx_new_data_lev;
		qtp_locked_posted_event_t rx_zerownd_change_lev;
		qtp_locked_posted_event_t shutdown_ev;
		qtp_locked_posted_event_t close_ev;
		qtp_locked_posted_event_t destroy_ev;
	}locked_posted_event_pool;

	struct {
		/// @in_wr_q: 注册到channel accept队列
		volatile nd_uint8_t	in_ac_q;
		/// @user_hold: 是否被调用者持有
		volatile nd_uint8_t	user_hold;
		volatile nd_uint8_t	notify_close;
		/// @in_wr_q: 注册到channel写队列
		volatile nd_uint8_t	in_wr_q;
		volatile nd_uint8_t	error;
		/// @tx_zero_wnd: 发送窗口为0
		volatile nd_uint8_t	tx_zero_wnd;
		/// @rx_zero_wnd: 接收窗口为0
		volatile nd_uint8_t	rx_zero_wnd;
		/// @reliable: 是否不可靠传输
		volatile nd_uint8_t	unreliable;
		/// @merge: 是否启用小分组合并发送(含重传)
		volatile nd_uint8_t	merge;
		/// @debug: 是否启用调试信息
		volatile nd_uint8_t	debug;
		/// @trace: 是否启用统计功能
		volatile nd_uint8_t	stat;
		volatile nd_uint8_t	bind_ch;
		/// @accept: 是否被动accept的ep
		volatile nd_uint8_t	accept;
		/// @use_min_rto: 低时延模式时启用
		volatile nd_uint8_t	use_min_rto;
		/// @Xnagle_enable: 是否启用Xnagle算法
		volatile nd_uint8_t	Xnagle_enable;
		/// @rtt_get: 是否已测量到首个rtt
		volatile nd_uint8_t	rtt_get;
		/// @listen: 是否是一个监听的ep
		volatile nd_uint8_t	listen;
		volatile nd_uint8_t	chk_inner_addr;
		volatile nd_uint8_t	close_wait;
		volatile nd_uint8_t	recycle;
		volatile nd_uint8_t	shk_0rtt;
		volatile nd_uint8_t	user_closed;
	}bitset;

	nd_uint8_t in_pool;
};

void
qtp_ep_rbtree_insert(nd_rbtree_node_t *temp,
	nd_rbtree_node_t *node, nd_rbtree_node_t *sentinel);

qtp_endpoint_t*
qtp_ep_rbtree_find(nd_rbtree_t *tree, nd_rbtree_node_t *sentinel,
	nd_uint_t key, char *epid);

qtp_sys_notify_t*
qtp_ep_pop_sysnotify(qtp_endpoint_t *ep);

void
qtp_ep_push_sysnotify(qtp_endpoint_t *ep, qtp_sys_notify_t *sn);

#define __QTP_EP_MEM_SIZE__		(sizeof(qtp_endpoint_t) + 2*1024)

int
qtp_ep_recycle_init(qtp_endpoint_t *ep);

void
qtp_ep_recycle_uninit(qtp_endpoint_t *ep);

void
qtp_ep_uninit(qtp_endpoint_t *ep);

qtp_endpoint_t*
qtp_ep_create(struct qtp_channel_s *ch, char *epid, int hash, qtp_ep_param_t *param);

void
qtp_ep_destroy(qtp_endpoint_t *ep);

void
qtp_ep_close(qtp_endpoint_t *ep, int user_call);

int
qtp_ep_change_ccmode(qtp_endpoint_t *ep, qtp_opt_ccmode_t *ccm);

void
qtp_ep_enable_debug_info(qtp_endpoint_t *ep, int b);

void
qtp_ep_enable_stat_info(qtp_endpoint_t *ep, int b);

int
qtp_ep_init(qtp_endpoint_t *ep, struct qtp_channel_s *ch, char *epid, int hash, qtp_ep_param_t *param);

int
qtp_ep_init_with_shakehand(qtp_endpoint_t *ep, void *skh, int ack, nd_uint64_t curr_tm);

/// notify

void
qtp_ep_notify_event(qtp_endpoint_t *ep, int ev);

void
qtp_ep_add_notify(qtp_endpoint_t *ep, qtp_notify_t *en);

void
qtp_ep_del_notify(qtp_endpoint_t *ep, qtp_notify_t *en);

// handle
void
qtp_ep_handle_recv(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t tm);

void
qtp_ep_handle_send(qtp_endpoint_t *ep, nd_uint64_t tm, nd_int_t max_cnt);


qtp_packet_t*
qtp_ep_get_next_send_packet(qtp_endpoint_t *ep, nd_uint64_t tm, qtp_merge_info_t *merge_info);

void
qtp_ep_restore_packet(qtp_endpoint_t *ep, qtp_packet_t *pkt);

nd_bool_t
qtp_ep_cc_can_send(qtp_endpoint_t *ep);

void
qtp_ep_do_send(qtp_endpoint_t *ep, nd_uint64_t tm, nd_int_t max_cnt);

int
qtp_ep_do_unreliable_shakehand(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm);

void
qtp_ep_do_connect(qtp_endpoint_t *ep, nd_uint64_t tm);

/// rto
void
qtp_ep_setup_rto(qtp_endpoint_t *ep, nd_uint64_t curr_tm);

void
qtp_ep_restart_rto(qtp_endpoint_t *ep, nd_uint64_t curr_tm);

void
qtp_ep_close_rto(qtp_endpoint_t *ep);

void
qtp_ep_update_rtt(qtp_endpoint_t *ep, nd_uint_t rtt_smp, nd_uint64_t curr_tm);

void
qtp_ep_add_loss_packet(qtp_endpoint_t *ep, qtp_packet_t *pkt, qtp_cc_param_t *ccp, int fast_retrans);

typedef struct {
	int		type;
	int		flag;
	void	*data;
	int		staged_ack2;
	nd_uint_t	pkt_org_ts;
}qtp_sctrl_t;

void
qtp_ep_send_ctrl(qtp_endpoint_t *ep, int type, int flag, nd_uint64_t curr_tm);

void
qtp_ep_send_ctrlex(qtp_endpoint_t *ep, qtp_sctrl_t *sctrl, nd_uint64_t curr_tm);

void
qtp_ep_send_staged_ack(qtp_endpoint_t *ep, nd_uint64_t tm, nd_uint32_t *pkt_org_tm);

static ND_INLINE nd_bool_t
qtp_ep_has_tx_data(qtp_endpoint_t *ep) {
	return (ep->tx.curr_pkt || ep->tx.loss_lst.size > 0 || ep->tx.que.size > 0 || ep->tx.buf_lst.cnt);
}

static ND_INLINE nd_bool_t
qtp_ep_has_fec(qtp_endpoint_t *ep){
	return ep->fec != NULL;
}

static ND_INLINE void
qtp_ep_change_status(qtp_endpoint_t *ep, int new_status)
{
	if (ep->status >= EQTP_EP_STATUS_FINAL_DESTROY)
		return;

	nd_spinlock_lock(&ep->status_lock);
	ep->status = new_status;
	nd_spinlock_unlock(&ep->status_lock);
}

static ND_INLINE nd_int_t 
qtp_ep_get_rcv_wnd(qtp_endpoint_t *ep)
{
	nd_int_t size, n;

	size = qtp_rxq_size(&ep->rx.que);
	n = (nd_int_t)ep->rx.buf_lst.max_size - size;
	if (n < 1) return 0;

	n -= nd_seq_diff(ep->rx.last_max_seq, ep->rx.next_seq) + 1;
	return n > 0 ? n : 0;
}

static ND_INLINE nd_int_t
qtp_ep_get_snd_wnd(qtp_endpoint_t *ep)
{
	nd_int_t n = nd_seq_diff(ep->tx.max_seq, ep->tx.next_seq);
	return n > 0 ? n : 0;
}

static ND_INLINE nd_bool_t
qtp_chk_dataseq(qtp_endpoint_t *ep, nd_uint32_t seq)
{
	nd_int_t size, wnd;
	size = qtp_rxq_size(&ep->rx.que);
	wnd = (nd_int_t)ep->rx.buf_lst.max_size - size;
	return wnd < 0 ? 0 : nd_seq_in_range(seq, ep->rx.next_seq, wnd);
}

static ND_INLINE void qtp_ep_set_errcode(qtp_endpoint_t *ep, int err_code){
	if (ep->base.err_code == 0) ep->base.err_code = err_code;
}
static ND_INLINE int qtp_ep_get_errcode(qtp_endpoint_t *ep){
	return (int)ep->base.err_code;
}

static ND_INLINE qtp_locked_posted_event_t*
qtp_ep_get_locked_posted_event(qtp_endpoint_t *ep, int msg) {
	qtp_locked_posted_event_t *ev;
	ev = NULL;
	nd_spinlock_lock(&ep->locked_posted_event_pool.lock);
	if (msg == EQTP_LOCKED_MSG_EP_S_QUE_HAS_NEW_DATA) {
		if (!(ep->locked_posted_event_pool.used & 0x01)) {
			ep->locked_posted_event_pool.used |= 0x01;
			ev = &ep->locked_posted_event_pool.tx_new_data_lev;
		}
	}
	else if (msg == EQTP_LOCKED_MSG_EP_R_ZERO_WND_CHANGE) {
		if (!(ep->locked_posted_event_pool.used & 0x02)) {
			ep->locked_posted_event_pool.used |= 0x02;
			ev = &ep->locked_posted_event_pool.rx_zerownd_change_lev;
		}
	}
	else if (msg == EQTP_LOCKED_MSG_EP_SHUTDOWN) {
		if (!(ep->locked_posted_event_pool.used & 0x04)) {
			ep->locked_posted_event_pool.used |= 0x04;
			ev = &ep->locked_posted_event_pool.shutdown_ev;
		}
	}
	else if (msg == EQTP_LOCKED_MSG_EP_CLOSE) {
		if (!(ep->locked_posted_event_pool.used & 0x08)) {
			ep->locked_posted_event_pool.used |= 0x08;
			ev = &ep->locked_posted_event_pool.close_ev;
		}
		else { nd_assert(0); }
	}
	else if (msg == EQTP_LOCKED_MSG_EP_DESTROY) {
		if (!(ep->locked_posted_event_pool.used & 0x10)) {
			ep->locked_posted_event_pool.used |= 0x10;
			ev = &ep->locked_posted_event_pool.destroy_ev;
		}
		else { nd_assert(0); }
	}
	nd_spinlock_unlock(&ep->locked_posted_event_pool.lock);
	return ev;
}

static ND_INLINE void
qtp_ep_put_locked_posted_event(qtp_endpoint_t *ep, qtp_locked_posted_event_t* lev) {
	if (!lev) return;
	nd_spinlock_lock(&ep->locked_posted_event_pool.lock);
	if (lev->msg == EQTP_LOCKED_MSG_EP_S_QUE_HAS_NEW_DATA) {
		if (ep->locked_posted_event_pool.used & 0x01) {
			ep->locked_posted_event_pool.used &= ~0x01;
		}
		else { nd_assert(0); }
	}
	else if (lev->msg == EQTP_LOCKED_MSG_EP_R_ZERO_WND_CHANGE) {
		if (ep->locked_posted_event_pool.used & 0x02) {
			ep->locked_posted_event_pool.used &= ~0x02;
		}
		else { nd_assert(0); }
	}
	else if (lev->msg == EQTP_LOCKED_MSG_EP_SHUTDOWN) {
		/// shurdown 只允许调用一次
	}
	else if (lev->msg == EQTP_LOCKED_MSG_EP_CLOSE) {
		/// close 只允许调用一次
	}
	else if (lev->msg == EQTP_LOCKED_MSG_EP_DESTROY) {
		/// destroy 只允许调用一次
	}
	nd_spinlock_unlock(&ep->locked_posted_event_pool.lock);
}

struct qtp_xpitem_s*
qtp_ep_get_xpitem(qtp_endpoint_t *ep, void *xpoll, int remove);

void
qtp_ep_put_xpitem(qtp_endpoint_t *ep, struct qtp_xpitem_s* xi);

void
qtp_ep_print_info(qtp_endpoint_t *ep);

void 
qtp_ep_dump(qtp_endpoint_t *ep);


/// 1. 当@ep->cwnd 大于 @ep->tx.buf_lst.max_size * 分组大小时，可能会出现 整个tx.buf_lst的分组
///    一次性全部发出去，如果对端一次性ack所有的分组，则发送端的@ep->txq队列因free size为0，应用
///    层无法及时提交更多数据，导致ep无法及时获取更多数据发送，因此无法最大化吞吐量，此时，
///    @ep->tx.buf_lst.max_size的最佳值应该是 @ep->tx.buf_lst.max_size * 2;
/// 2. 当qtp用于大并发场景时， 该值太大占用过多内存
/// 3. 实际上，假设应用层原定设该值为x, 则将x = x + y, 即可达到调整结果, 因此adjust_txq_max_size()
///    不再进一步调整该值

#if 0
	#define adjust_txq_max_size nd_min(ep->tx.buf_lst.max_size * 2, ep->tx.buf_lst.max_size + 32)
#else
	#define adjust_txq_max_size		(ep->tx.buf_lst.max_size + 2)
#endif

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_ENDPOINT_H_20190322__