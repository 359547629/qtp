/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_evld.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_EVLDH_20190322__
#define __ND_QTP_EVLDH_20190322__

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"
#include "qtp_common_def.h"
#include "qtp_event.h"

#ifdef __cplusplus
extern "C" {
#endif

struct qtp_endpoint_s;
struct qtp_channel_s;
struct qtp_global_s;
struct qtp_ins_s;

typedef struct
{
	qtp_opt_ccmode_t		opt_ccm;
	struct qtp_endpoint_s	*ep;
}qtp_ccmode_param_t;

typedef struct
{
	nd_uint64_t			eps;
	nd_uint64_t			chs;
	nd_uint64_t			last_tm;

	/// for qevent
	nd_uint64_t			qe_rdq_size;
	nd_uint64_t			qe_rdq_size2;
	nd_uint64_t			qe_wrq_size;
	nd_uint64_t			qe_io_rcv_drop;

	/// mix
	nd_uint64_t			io_snd;
	nd_uint64_t			io_rcv;
	
	nd_uint64_t			backlog_err;
	/// 定时器队列分派次数
	nd_uint64_t			tq_disp_cnt;

	/// per sec
	nd_uint64_t			snd_bytes_persec;
	nd_uint64_t			rcv_bytes_persec;
	nd_uint64_t			rd_disp_tm_persec;
	nd_uint64_t			rd_disp_cnt_persec;
	nd_uint64_t			wr_disp_tm_persec;
	nd_uint64_t			wr_disp_cnt_persec;
	nd_uint64_t			tq_disp_tm_persec;
	nd_uint64_t			tq_add_tm_persec;
	nd_uint64_t			tq_del_tm_persec;
	nd_uint64_t			lockedq_disp_tm_persec;
	nd_uint64_t			postedq_disp_tm_persec;
	nd_uint64_t			wait_disp_tm_persec;
	nd_uint64_t			wait_disp_tmo_persec;
	nd_uint64_t			wait_disp_queue_noempty_persec;
	nd_uint64_t			sleep_tm_persec;
	nd_uint64_t			findep_tm_persec;
	nd_uint64_t			findep_cnt;
	nd_uint64_t			cycle_cnt;
	nd_uint64_t			tq_add_tm_cnt;
	nd_uint64_t			tq_del_tm_cnt;

	nd_uint64_t			ep_notify_tm_persec;
	nd_uint64_t			ep_notify_cnt;
	nd_uint64_t			ep_rx_commit_tm_persec;
	nd_uint64_t			ep_rx_commit_cnt;

	nd_uint64_t			tx_io_pending_cnt;
	nd_uint64_t			log_persec;

	/// total
	nd_uint64_t			io_snd_ctrl;
	nd_uint64_t			io_rcv_ctrl;

	nd_uint64_t			total_snd;
	nd_uint64_t			total_snd_bytes;
	nd_uint64_t			total_rcv;
	nd_uint64_t			total_rcv_bytes;
	nd_uint64_t			total_loss;
	nd_uint64_t			total_loss_bytes;
	nd_uint64_t			total_retrans;
	nd_uint64_t			total_retrans_bytes;
	nd_uint64_t			total_fast_retrans;
	nd_uint64_t			total_ack;
	nd_uint64_t			total_ack_bytes;
	nd_uint64_t			total_ack_pkt_cnt;
	nd_uint64_t			total_out_of_range;
	nd_uint64_t			total_repeat;

	nd_uint64_t			epid_err_cnt;
}qtp_evld_debug_info_t;

/// qtp_evld_fp_t: evld函数指针集
typedef struct {
	/// 设置定时器, 如果该定时器已存在, 则不做任何处理; 如果不存在, 则安装
	int(*schedule_timer)(void *ievld, nd_tq_node_t *nd, nd_uint64_t new_tm);
	/// 设置并更新定时器, 如果该定时器已存在, 则更新为新的到期时间; 如果不存在, 则安装
	int(*update_schedule_timer)(void *ievld, nd_tq_node_t *nd, nd_uint64_t new_tm);
	/// 移除定时器
	void(*remove_timer)(void *ievld, nd_tq_node_t *nd);
	/// 
	int(*add_ch_wait_event)(void *ievld, struct qtp_channel_s *ch, int ev);
	void(*del_ch_wait_event)(void *ievld, struct qtp_channel_s *ch, int ev);
	int(*add_ch_posted_event)(void *ievld, struct qtp_channel_s *ch, int ev);
	void(*del_ch_posted_event)(void *ievld, struct qtp_channel_s *ch, int ev);
	int(*bind_ch)(void *ievld, struct qtp_channel_s *ch);
	void(*unbind_ch)(void *ievld, struct qtp_channel_s *ch);
	int(*wait_event)(void *ievld, nd_uint64_t us, int flag);
	int(*process_posted_event)(void *ievld);
	int(*process_locked_posted_event)(void *ievld);	
	/// 唤醒evld
	void(*wakeup)(void *ievld);
	void(*shutdown)(void *ievld);
	void(*close)(void *ievld);
	void(*destroy)(void *ievld);
	int(*locked_post_event)(void *ievld, nd_ulong_t msg, void *param, nd_ulong_t nparam, void(*free)(void *param));
	int(*locked_post_event2)(void *ievld, qtp_locked_posted_event_t *lev);
	const char* (*get_name)();
}qtp_evld_fp_t;

typedef struct qtp_evld_s
{
	/// @fp: 函数指针集
	qtp_evld_fp_t			*fp;
	EQTP_EVLD_MODEL			model;
	/// @user_data: 外部数据
	void					*user_data;
	/// @qtp_ins: xudp or bluetooth
	struct qtp_ins_s		*qtp_ins;

	nd_minmax_t				cyc_process_tm;
	/// @timer_que: 定时器队列
	nd_timer_que_t			*timer_que;

	/// @locked_posted_ev_que: 在其它线程中post事件, 并在evld线程中处理.
	///     设置两个队列的目的在于: 优化锁性能
	nd_queue_t				locked_posted_ev_que;
	nd_queue_t				locked_posted_ev_que2;
	nd_spinlock_t			locked_que_lock;

	/// @posted_ev_que: 已就绪. 已轮询到事件结果, 进入posted queue队列, 等待分派.
	///     设置两个队列的目的在于: 避免在分派过程中，被反复添加到队列, 因此通过
	///     双队列进行控制，使得一个select周期只分发一次，保证公平性和控制执行时间
	nd_queue_t				*posted_ev_que;
	nd_queue_t				*posted_ev_que2;

	/// @wait_ev_que: 未就绪. 挂起在OS poll调用, 或者尚未加入OS poll
	nd_queue_t				*wait_ev_que;

	/// @chs: 
	struct {
		nd_rbtree_t			rbtree;
		nd_rbtree_node_t	sentinel;
		nd_spinlock_t		lock;
#define ch_chs_lock_init(chs)		nd_spinlock_init(&((chs)->lock))
#define ch_chs_lock_destroy(chs)	nd_spinlock_destroy(&((chs)->lock))
#define ch_chs_lock(chs)			nd_spinlock_lock(&((chs)->lock))
#define ch_chs_unlock(chs)			nd_spinlock_unlock(&((chs)->lock))
	}chs;

	struct {
		volatile nd_uint8_t	shutdown;
		volatile nd_uint8_t	exit;
		volatile nd_uint8_t	closed;
		volatile nd_uint8_t	debug;
	}bitset;

	/// for qevent
	volatile int			qevent_rdy;
	qtp_evld_debug_info_t	debug_info;
}qtp_evld_t;

int
qtp_evld_init(qtp_evld_t *evld);

void
qtp_evld_uninit(qtp_evld_t *evld);

void
qtp_evld_close(void *ievld);

void
qtp_evld_exit(void *ievld);

void
qtp_evld_close_chs(qtp_evld_t *evld);

void
qtp_evld_shutdwon(void *ievld);

int
qtp_evld_bind_ch(void *ievld, struct qtp_channel_s *ch);

void
qtp_evld_unbind_ch(void *ievld, struct qtp_channel_s *ch);

int
qtp_evld_add_ch_wait_event(void *ievld, struct qtp_channel_s *ch, int ev);

void
qtp_evld_del_ch_wait_event(void *ievld, struct qtp_channel_s *ch, int ev);

int
qtp_evld_add_ch_posted_event(void *ievld, struct qtp_channel_s *ch, int ev);

void
qtp_evld_del_ch_posted_event(void *ievld, struct qtp_channel_s *ch, int ev);

int
qtp_evld_locked_post_event(void *ievld, nd_ulong_t msg, void *param, 
		nd_ulong_t nparam, void(*free)(void *param), int *is_empty);

int
qtp_evld_locked_post_event2(void *ievld, qtp_locked_posted_event_t *lev, int *is_empty);

int
qtp_evld_schedule_timer(void *ievld, nd_tq_node_t *nd, nd_uint64_t new_tm);

int
qtp_evld_upate_schedule_timer(void *ievld, nd_tq_node_t *nd, nd_uint64_t new_tm);

void
qtp_evld_remove_timer(void *ievld, nd_tq_node_t *nd);

int 
qtp_evld_process_posted_event(void *ievld);

int
qtp_evld_process_locked_posted_event(void *ievld);

void
qtp_evld_dump(void *ievld);

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_EVLDH_20190322__