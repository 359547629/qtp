#include "qtp_pre_build.h"
#include "qtp_evld.h"
#include "qtp_alloc.h"
#include "qtp_log.h"
#include "qtp_channel.h"
#include "qtp_ins.h"
#include "qtp_endpoint.h"
#include "qtp_tools.h"
#include "qtp_global.h"

static void
qtp_evld_handle_locked_post_event(qtp_event_context_t *ctx, qtp_locked_posted_event_t *lev);

int
qtp_evld_init(qtp_evld_t *evld)
{
	nd_timer_que_param_t tp;
	memset(&tp, 0, sizeof(nd_timer_que_param_t));
	tp.heap_size = evld->qtp_ins->config.tq_size;
	tp.has_wheel = evld->qtp_ins->config.use_tq_wheel;
	if (tp.has_wheel) {
		/// 1000 us
		tp.wheel_param.grid_width = 1000;
		/// 60 sec
		tp.wheel_param.grid_size = 1000 * 60;
	}
	evld->timer_que = nd_timer_que_create(&tp);

	ch_chs_lock_init(&evld->chs);
	nd_rbtree_init(&evld->chs.rbtree,
		&evld->chs.sentinel,
		nd_rbtree_insert_value);

	evld->wait_ev_que = qtp_calloc(sizeof(nd_queue_t));
	nd_queue_init(evld->wait_ev_que);

	evld->posted_ev_que = qtp_calloc(sizeof(nd_queue_t));
	nd_queue_init(evld->posted_ev_que);
	evld->posted_ev_que2 = qtp_calloc(sizeof(nd_queue_t));
	nd_queue_init(evld->posted_ev_que2);


	nd_queue_init(&evld->locked_posted_ev_que);
	nd_queue_init(&evld->locked_posted_ev_que2);

	nd_spinlock_init(&evld->locked_que_lock);

	evld->cyc_process_tm.cmp = &nd_minmax_cmp_max;
	evld->cyc_process_tm.max_len = 10 * 1000 * 1000;

	return 0;
}

static ND_INLINE void
__close_all_ch(nd_rbtree_node_t *node, nd_rbtree_node_t *sentinel)
{
	/// @lst: 
	nd_rbtree_node_t *lst;
	qtp_channel_t *ch;

	if (node == sentinel)
		return;

	lst = node;
	lst->link = sentinel;

	while (lst != sentinel) {
		node = lst;
		lst = lst->link;

		ch = nd_container_of(node, qtp_channel_t, rbnode_in_evld);

		if (node->right != sentinel) {
			node->right->link = lst;
			lst = node->right;
		}
		if (node->left != sentinel) {
			node->left->link = lst;
			lst = node->left;
		}

		/// 关闭ep
		ch->fp->close(ch);
	}
}

void
qtp_evld_close_chs(qtp_evld_t *evld)
{
	__close_all_ch(evld->chs.rbtree.root, evld->chs.rbtree.sentinel);
}

void
qtp_evld_uninit(qtp_evld_t *evld)
{
	/// locked post queue
	nd_spinlock_lock(&evld->locked_que_lock);

	if (1) {
		nd_queue_t *h;
		qtp_locked_posted_event_t *lev;
		while (!nd_queue_is_empty(&evld->locked_posted_ev_que)) {
			h = nd_queue_head(&evld->locked_posted_ev_que);
			lev = nd_queue_data(h, qtp_locked_posted_event_t, queue);
			nd_queue_remove(h);
			if (lev->free) lev->free(lev->param);
			qtp_free(lev);
		}
	}

	if (1) {
		nd_queue_t *h;
		qtp_locked_posted_event_t *lev;
		while (!nd_queue_is_empty(&evld->locked_posted_ev_que2)) {
			h = nd_queue_head(&evld->locked_posted_ev_que2);
			lev = nd_queue_data(h, qtp_locked_posted_event_t, queue);
			nd_queue_remove(h);
			if (lev->free) lev->free(lev->param);
			qtp_free(lev);
		}
	}

	nd_spinlock_unlock(&evld->locked_que_lock);
	nd_spinlock_destroy(&evld->locked_que_lock);

	/// post queue
	if (evld->posted_ev_que)
		qtp_free(evld->posted_ev_que);

	if (evld->posted_ev_que2)
		qtp_free(evld->posted_ev_que2);

	/// wait queue
	if (evld->wait_ev_que)
		qtp_free(evld->wait_ev_que);

	/// rbtree
	if (evld->chs.rbtree.size){
		nd_rbtree_node_t *node;
		qtp_channel_t *ch;
		nd_assert(0);
		for (;;) {
			if (evld->chs.rbtree.root == &evld->chs.sentinel)
				break;

			node = nd_rbtree_min(evld->chs.rbtree.root, &evld->chs.sentinel);
			ch = nd_container_of(node, qtp_channel_t, rbnode_in_evld);
			nd_rbtree_delete(&evld->chs.rbtree, node);
			ch->fp->destroy(ch);
		}
		nd_rbtree_clear(&evld->chs.rbtree);
	}
	ch_chs_lock_destroy(&evld->chs);

	/// timer queue
	if (evld->timer_que) {
		nd_timer_que_destroy(evld->timer_que);
	}
}

void 
qtp_evld_shutdwon(void *ievld)
{
	qtp_evld_t *evld;
	evld = (qtp_evld_t*)ievld;

	evld->fp->locked_post_event(evld, 
		EQTP_LOCKED_MSG_EVLD_SHUTDOWN, evld, 0, NULL);
}

void
qtp_evld_close(void *ievld)
{
	int exit;
	qtp_evld_t *evld;

	exit = 0;
	evld = (qtp_evld_t*)ievld;

	if (!evld->bitset.closed) {
		evld->bitset.closed = 1;
		qtp_evld_close_chs(evld);

		if (0 == evld->chs.rbtree.size &&
			evld->bitset.shutdown) {
			qtp_evld_exit(evld);
		}
	}
}

void
qtp_evld_exit(void *ievld)
{
	qtp_evld_t *evld;
	evld = (qtp_evld_t*)ievld;

	evld->bitset.exit = 1;
}

int
qtp_evld_bind_ch(void *ievld, struct qtp_channel_s *ch)
{
	qtp_evld_t *evld;
	evld = (qtp_evld_t*)ievld;
	if (evld->bitset.shutdown)
		return -1;

	ch_chs_lock(&evld->chs);
	if (!ch->bitset.bind_evld) {
		ch->bitset.bind_evld = 1;	
		nd_rbtree_insert(&evld->chs.rbtree, &ch->rbnode_in_evld);
		if (evld->bitset.debug)
			evld->debug_info.chs++;
	}
	ch_chs_unlock(&evld->chs);
	return 0;
}

void
qtp_evld_unbind_ch(void *ievld, struct qtp_channel_s *ch)
{
	int exit;
	qtp_evld_t *evld;

	exit = 0;
	evld = (qtp_evld_t*)ievld;

	ch_chs_lock(&evld->chs);
	if (ch->bitset.bind_evld) {
		ch->bitset.bind_evld = 0;
		nd_rbtree_delete(&evld->chs.rbtree, &ch->rbnode_in_evld);
		if (evld->bitset.debug)
			evld->debug_info.chs--;
	}
	if (0 == evld->chs.rbtree.size) {
		exit = 1;
	}
	ch_chs_unlock(&evld->chs);

	if (exit && evld->bitset.shutdown) {
		qtp_evld_exit(evld);
	}
}

/// wait : 未就绪

int
qtp_evld_add_ch_wait_event(void *ievld, struct qtp_channel_s *ch, int ev)
{
	qtp_evld_t *evld = (qtp_evld_t*)ievld;

	if (!qtp_ch_valid(ch)){
		return -1;
	}

	if (ev & QTP_EVENT_RD) {
		if (ch->rd_ev.in_wait_q == 0 &&
			ch->rd_ev.in_posted_q == 0) {
			nd_queue_insert_tail(evld->wait_ev_que, &ch->rd_ev.queue);
			ch->rd_ev.in_wait_q = 1;
		}
	}

	if (ev & QTP_EVENT_WR) {
		if (ch->wr_ev.in_wait_q == 0 &&
			ch->wr_ev.in_posted_q == 0) {
			nd_queue_insert_tail(evld->wait_ev_que, &ch->wr_ev.queue);
			ch->wr_ev.in_wait_q = 1;
		}
	}
	return 0;
}

void
qtp_evld_del_ch_wait_event(void *ievld, struct qtp_channel_s *ch, int ev)
{
	qtp_evld_t *evld;
	evld = (qtp_evld_t*)ievld;

	if (ev & QTP_EVENT_RD) {
		if (ch->rd_ev.in_wait_q == 1) {
			nd_queue_remove(&ch->rd_ev.queue);
			ch->rd_ev.in_wait_q = 0;
		}
	}

	if (ev & QTP_EVENT_WR) {
		if (ch->wr_ev.in_wait_q == 1) {
			nd_queue_remove(&ch->wr_ev.queue);
			ch->wr_ev.in_wait_q = 0;
		}
	}
}

/// posted : 已就绪. 已轮询到事件结果, 进入posted queue队列, 等待分派

int
qtp_evld_add_ch_posted_event(void *ievld, struct qtp_channel_s *ch, int ev)
{
	qtp_evld_t *evld = (qtp_evld_t*)ievld;

	if (!qtp_ch_valid(ch)){
		return -1;
	}

	if (ev & QTP_EVENT_RD) {
		if (ch->rd_ev.in_posted_q == 0 &&
			ch->rd_ev.in_wait_q == 0) {
			nd_queue_insert_tail(evld->posted_ev_que, &ch->rd_ev.queue);
			ch->rd_ev.in_posted_q = 1;
		}
	}

	if (ev & QTP_EVENT_WR) {
		if (ch->wr_ev.in_posted_q == 0 &&
			ch->wr_ev.in_wait_q == 0) {
			nd_queue_insert_tail(evld->posted_ev_que, &ch->wr_ev.queue);
			ch->wr_ev.in_posted_q = 1;
		}
	}
	return 0;
}

void
qtp_evld_del_ch_posted_event(void *ievld, struct qtp_channel_s *ch, int ev)
{
	qtp_evld_t *evld = (qtp_evld_t*)ievld;

	if (ev & QTP_EVENT_RD) {
		if (ch->rd_ev.in_posted_q == 1) {
			nd_queue_remove(&ch->rd_ev.queue);
			ch->rd_ev.in_posted_q = 0;
		}
	}

	if (ev & QTP_EVENT_WR) {
		if (ch->wr_ev.in_posted_q == 1) {
			nd_queue_remove(&ch->wr_ev.queue);
			ch->wr_ev.in_posted_q = 0;
		}
	}
}


/// locked posted queue : 在其它线程中post事件, 并在evld线程中处理

int
qtp_evld_locked_post_event(void *ievld, nd_ulong_t msg, void *param, nd_ulong_t nparam, void(*free)(void *param), int *is_empty)
{
	qtp_evld_t *evld = (qtp_evld_t*)ievld;
	qtp_locked_posted_event_t *ev;

	if (evld->bitset.shutdown)
		return -1;

	ev = qtp_calloc(sizeof(qtp_locked_posted_event_t));
	if (!ev)
		return -1;

	ev->msg = msg;
	ev->param = param;
	ev->nparam = nparam;
	ev->free = free;
	/// 默认处理
	ev->handle_event = &qtp_evld_handle_locked_post_event;

	nd_spinlock_lock(&evld->locked_que_lock);
	*is_empty = (nd_queue_is_empty(&evld->locked_posted_ev_que) ? 1 : 0);
	// *is_empty = (nd_queue_is_empty(&evld->locked_posted_ev_que) && nd_queue_is_empty(&evld->locked_posted_ev_que2) ? 1 : 0);
	nd_queue_insert_tail(&evld->locked_posted_ev_que, &ev->queue);
	nd_spinlock_unlock(&evld->locked_que_lock);

	return 0;
}

int
qtp_evld_locked_post_event2(void *ievld, qtp_locked_posted_event_t *lev, int *is_empty)
{
	qtp_evld_t *evld = (qtp_evld_t*)ievld;

	if (!lev->handle_event)
		lev->handle_event = &qtp_evld_handle_locked_post_event;

	nd_spinlock_lock(&evld->locked_que_lock);
	*is_empty = (nd_queue_is_empty(&evld->locked_posted_ev_que) ? 1 : 0);
	//*is_empty = (nd_queue_is_empty(&evld->locked_posted_ev_que) && nd_queue_is_empty(&evld->locked_posted_ev_que2) ? 1 : 0);
	nd_queue_insert_tail(&evld->locked_posted_ev_que, &lev->queue);
	nd_spinlock_unlock(&evld->locked_que_lock);

	return 0;
}

int
qtp_evld_schedule_timer(void *ievld, nd_tq_node_t *nd, nd_uint64_t new_tm)
{
	qtp_evld_t *evld = (qtp_evld_t*)ievld;
	int r;
	nd_uint64_t begin_tm;

	if (evld->bitset.debug) {
		begin_tm = nd_get_ts();
	}
	r = nd_timer_que_schedule(evld->timer_que, nd, new_tm);
	if (evld->bitset.debug) {
		evld->debug_info.tq_add_tm_persec += nd_get_ts() - begin_tm;
		evld->debug_info.tq_add_tm_cnt++;
	}
	return r;
}

int
qtp_evld_upate_schedule_timer(void *ievld, nd_tq_node_t *nd, nd_uint64_t new_tm)
{
	qtp_evld_t *evld = (qtp_evld_t*)ievld;
	int r;
	nd_uint64_t begin_tm;

	if (evld->bitset.debug) {
		begin_tm = nd_get_ts();
	}
	r = nd_timer_que_update_schedule(evld->timer_que, nd, new_tm);
	if (evld->bitset.debug) {
		evld->debug_info.tq_add_tm_persec += nd_get_ts() - begin_tm;
		evld->debug_info.tq_add_tm_cnt++;
	}
	return r;
}

void
qtp_evld_remove_timer(void *ievld, nd_tq_node_t *nd)
{
	qtp_evld_t *evld = (qtp_evld_t*)ievld;
	nd_uint64_t begin_tm;

	if (evld->bitset.debug) {
		begin_tm = nd_get_ts();
	}
	nd_timer_que_remove(evld->timer_que, nd);
	if (evld->bitset.debug) {
		evld->debug_info.tq_del_tm_persec += nd_get_ts() - begin_tm;
		evld->debug_info.tq_del_tm_cnt++;
	}
}

int 
qtp_evld_process_posted_event(void *ievld)
{
	nd_queue_t	*q, *tail;
	nd_queue_t *post_que;
	qtp_event_t *ev;
	qtp_evld_t *evld;
	qtp_event_context_t ctx;
	int end;

	evld = (qtp_evld_t*)ievld;
	ctx.caller = evld;

	post_que = evld->posted_ev_que;
	tail = nd_queue_tail(post_que);

	/// channel 会限制每次读写次数, 因为这里不能调换队列
	/*evld->posted_ev_que = evld->posted_ev_que2;
	evld->posted_ev_que2 = post_que;*/
	
	end = 0;
	while (!nd_queue_is_empty(post_que)) {
		q = nd_queue_head(post_que);
		if (q == tail)
			end = 1;
		ev = nd_queue_data(q, qtp_event_t, queue);
		nd_queue_remove(q);
		ev->in_posted_q = 0;
		if (ev->handle_event) {
			ev->handle_event(&ctx, ev);
		}
		if (end)
			break;
	}
	return 0;
}

int
qtp_evld_process_locked_posted_event(void *ievld)
{
	nd_queue_t	*q;
	qtp_evld_t *evld;
	qtp_event_context_t ctx;
	qtp_locked_posted_event_t *lev;
	nd_uint64_t begin_tm;
	nd_uint_t cnt;

	cnt = 0;
	evld = (qtp_evld_t*)ievld;
	ctx.caller = evld;

	if (evld->qtp_ins->config.cycle_lockedq_limited_us > 0) {
		begin_tm = nd_get_ts();
	}
	if (nd_queue_is_empty(&evld->locked_posted_ev_que2)) {
		nd_spinlock_lock(&evld->locked_que_lock);
		if (!nd_queue_is_empty(&evld->locked_posted_ev_que)) {
			nd_queue_copy(&evld->locked_posted_ev_que, &evld->locked_posted_ev_que2);
			nd_queue_clear(&evld->locked_posted_ev_que);
		}
		nd_spinlock_unlock(&evld->locked_que_lock);
	}

	while (!nd_queue_is_empty(&evld->locked_posted_ev_que2)) {
		q = nd_queue_head(&evld->locked_posted_ev_que2);
		lev = nd_queue_data(q, qtp_locked_posted_event_t, queue);
		nd_queue_remove(q);
		if (lev->msg == EQTP_LOCKED_MSG_EP_DESTROY) {
			lev->handle_event(&ctx, lev);
		}
		else {
			lev->handle_event(&ctx, lev);
			if (lev->free) lev->free(lev->param);
			/// @lev 需要释放
			if (!lev->donot_destroy)
				qtp_free(lev);
		}
		cnt++;
		if (evld->qtp_ins->config.cycle_lockedq_cnt > 0 && 
			(nd_int_t)cnt >= evld->qtp_ins->config.cycle_lockedq_cnt)
			return 0;

		if (evld->qtp_ins->config.cycle_lockedq_limited_us > 0 && 
			(cnt % 16 == 0)) {
			nd_uint64_t curr;
			curr = nd_get_ts();
			if (curr - begin_tm >= evld->qtp_ins->config.cycle_lockedq_limited_us)
				return 0;
		}
	}

	return 0;
}

static void
qtp_evld_handle_locked_post_event(qtp_event_context_t *ctx, qtp_locked_posted_event_t *lev)
{
	qtp_evld_t *evld;
	evld = (qtp_evld_t*)ctx->caller;

	switch (lev->msg)
	{
	/// ep
	case EQTP_LOCKED_MSG_EP_CONNECT:
		{
			qtp_endpoint_t *ep;
			ep = (qtp_endpoint_t *)lev->param;
			if (!ep) return;
			qtp_ep_do_connect(ep, nd_get_ts());
		}
		break;
	case EQTP_LOCKED_MSG_EP_S_QUE_HAS_NEW_DATA:
		{
			qtp_endpoint_t *ep;
			ep = (qtp_endpoint_t *)lev->param;
			if (!ep || ep->bitset.error || ep->status != EQTP_EP_STATUS_CONNECTED) return;
			ep->ch->fp->add_ep_event(ep->ch, ep, QTP_EVENT_WR);
			qtp_ep_put_locked_posted_event(ep, lev);
		}
		break;
	case EQTP_LOCKED_MSG_EP_R_ZERO_WND_CHANGE:
		{
			qtp_endpoint_t *ep;
			ep = (qtp_endpoint_t *)lev->param;
			if (!ep || ep->bitset.error || ep->status != EQTP_EP_STATUS_CONNECTED) return;
			/// 当窗口由0变为非0时, 通告流控窗口变化
			/// 需先于send释放lev
			qtp_ep_put_locked_posted_event(ep, lev); 
			qtp_ep_send_staged_ack(ep, nd_get_ts(), NULL);
		}
		break;
	case EQTP_LOCKED_MSG_EP_SHUTDOWN:
		{
			qtp_endpoint_t *ep;
			ep = (qtp_endpoint_t *)lev->param;
			qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_CLOSED);
			qtp_ep_close(ep, 1);
			qtp_ep_put_locked_posted_event(ep, lev);
		}
		break;
	case EQTP_LOCKED_MSG_EP_CLOSE:
		{
			qtp_endpoint_t *ep;
			ep = (qtp_endpoint_t *)lev->param;
			ep->bitset.user_hold = 0;
			qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_CLOSED);
			qtp_ep_close(ep, 1);
			qtp_ep_put_locked_posted_event(ep, lev);
		}
		break;
	case EQTP_LOCKED_MSG_EP_DESTROY:
		{
			qtp_endpoint_t *ep;
			ep = (qtp_endpoint_t *)lev->param;
			qtp_ep_put_locked_posted_event(ep, lev);
			qtp_ep_destroy(ep);
		}
		break;
	case EQTP_LOCKED_MSG_EP_DEBUG_INFO:
		{
			qtp_endpoint_t *ep;
			ep = (qtp_endpoint_t *)lev->param;
			qtp_ep_enable_debug_info(ep, (int)lev->nparam);
			qtp_ep_enable_stat_info(ep, (int)lev->nparam);
		}
		break;
	case EQTP_LOCKED_MSG_EP_CHANGE_CCMODE:
		{
			qtp_ccmode_param_t *ccp;
			ccp = (qtp_ccmode_param_t *)lev->param;
			qtp_ep_change_ccmode(ccp->ep, &ccp->opt_ccm);
		}
		break;
	case EQTP_LOCKED_MSG_EP_STAT_INFO:
		{
			qtp_endpoint_t *ep;
			ep = (qtp_endpoint_t *)lev->param;
			qtp_ep_enable_stat_info(ep, (int)lev->nparam);
		}
		break;
	case EQTP_LOCKED_MSG_EP_SET_MAX_RATE_LIMIT:
		{
			qtp_endpoint_t *ep;
			ep = (qtp_endpoint_t *)lev->param;
			ep->cc->max_rate_limit = (nd_uint_t)lev->nparam;
		}
		break;
	/// channel
	case EQTP_LOCKED_MSG_CH_CREATE:
		{
			qtp_channel_t *ch;
			ch = (qtp_channel_t *)lev->param;
			ch->evld->fp->add_ch_wait_event(ch->evld, ch, QTP_EVENT_RD);
		}
		break;
	case EQTP_LOCKED_MSG_CH_SHUTDOWN:
		{
			qtp_channel_t *ch;
			ch = (qtp_channel_t *)lev->param;
			ch->fp->close(ch);
		}
		break;
	case EQTP_LOCKED_MSG_CH_CLOSE:
		{
			qtp_channel_t *ch;
			ch = (qtp_channel_t *)lev->param;
			ch->bitset.user_hold = 0;
			ch->fp->close(ch);
		}
		break;
	case EQTP_LOCKED_MSG_CH_DESTROY:
		{
			qtp_channel_t *ch;
			ch = (qtp_channel_t *)lev->param;
			ch->fp->destroy(ch);
		}
		break;
	case EQTP_LOCKED_MSG_CH_SET_REFRESH_TIMER:
		{
			qtp_channel_t *ch;
			ch = (qtp_channel_t *)lev->param;
			ch->evld->fp->update_schedule_timer(ch->evld, 
				&ch->turn_refresh_tm_node, nd_get_ts() + ch->turn_refresh_msec * 1000);
		}
		break;
	/// evld
	case EQTP_LOCKED_MSG_EVLD_SHUTDOWN:
		{
			qtp_evld_t *evld;
			evld = (qtp_evld_t *)lev->param;
			evld->bitset.shutdown = 1;
			evld->fp->close(evld);
		}
		break;
	default:
		{
			nd_assert(0);
		}
		break;
	}
}

void
qtp_evld_dump(void *ievld)
{
	qtp_evld_t *evld = (qtp_evld_t*)ievld;
	qtp_evld_debug_info_t *d = &evld->debug_info;
	char srate[64]; char rrate[64];
	nd_uint64_t mem;

	mem = g_qtp_global->curr_segment_mem.val;
	mem /= (1024 * 1024);

	qtp_rate_to_str(d->snd_bytes_persec, srate);
	qtp_rate_to_str(d->rcv_bytes_persec, rrate);

	d->snd_bytes_persec = 0;
	d->rcv_bytes_persec = 0;

	qtp_log(ND_LOG_LV_DUMP,
		"evld(%p): snd_rate=%s, rcv_rate=%s, eps=%llu, chs=%llu, used_mem=%lluMB\r\n"
		"qevent: rdq_size=%llu, rdq_size2=%llu, wrq_size=%llu, io_rcv_drop=%llu\r\n"
		"dispatch time(us): rd=%llu(cnt=%llu), wr=%llu(cnt=%llu), tq=%llu(add=%llu, del=%llu, add_cnt=%llu, del_cnt=%llu), lockq=%llu, postq=%llu, wait=%llu(tmo=%llu, q_noempty=%llu), sleep=%llu, findep=%llu(cnt=%llu), "
		"ep_notify(tm=%llu, cnt=%llu), ep_rx_commit(tm=%llu, cnt=%llu), tx_io_pending_cnt=%llu\r\n"
		"mix: cycle=%llu, tq_disp_cnt=%llu, tq_cnt(heap=%u, wheel=%u), backlog_err=%llu, epid_err_cnt=%llu, "
		"io_snd=%llu, io_rcv=%llu, snd_ctrl=%llu, rcv_ctrl=%llu, "
		"snd=%llu, rcv=%llu, loss=%llu, retrans=%llu, fast_retrans=%llu, "
		"out_of_range=%llu, repeat=%llu, acked=%llu, ack_pkt_cnt=%llu, cyc_process_tm=%llu \r\n",
		evld, srate, rrate, d->eps, d->chs, mem,
		d->qe_rdq_size, d->qe_rdq_size2, d->qe_wrq_size, d->qe_io_rcv_drop,
		d->rd_disp_tm_persec, d->rd_disp_cnt_persec, d->wr_disp_tm_persec, d->wr_disp_cnt_persec, d->tq_disp_tm_persec, d->tq_add_tm_persec, d->tq_del_tm_persec, d->tq_add_tm_cnt, d->tq_del_tm_cnt, d->lockedq_disp_tm_persec, d->postedq_disp_tm_persec, d->wait_disp_tm_persec, d->wait_disp_tmo_persec, d->wait_disp_queue_noempty_persec, d->sleep_tm_persec, d->findep_tm_persec, d->findep_cnt,
		d->ep_notify_tm_persec, d->ep_notify_cnt, d->ep_rx_commit_tm_persec, d->ep_rx_commit_cnt, d->tx_io_pending_cnt,
		d->cycle_cnt, d->tq_disp_cnt, evld->timer_que->heap->cur_size, evld->timer_que->wheel ? evld->timer_que->wheel->total_cnt : 0, d->backlog_err, d->epid_err_cnt,
		d->io_snd, d->io_rcv, d->io_snd_ctrl, d->io_rcv_ctrl,
		d->total_snd, d->total_rcv, d->total_loss, d->total_retrans, d->total_fast_retrans, 
		d->total_out_of_range, d->total_repeat, d->total_ack, d->total_ack_pkt_cnt, evld->cyc_process_tm.data[0].val);

	d->log_persec = nd_get_ts() - d->last_tm;
	qtp_log(ND_LOG_LV_DUMP, "evld(%p): log_persec=%llu\r\n", evld, d->log_persec);

	d->rd_disp_tm_persec = 0;
	d->rd_disp_cnt_persec = 0;
	d->wr_disp_tm_persec = 0;
	d->wr_disp_cnt_persec = 0;
	d->tq_disp_tm_persec = 0;
	d->lockedq_disp_tm_persec = 0;
	d->postedq_disp_tm_persec = 0;
	d->wait_disp_tm_persec = 0;
	d->wait_disp_tmo_persec = 0;
	d->wait_disp_queue_noempty_persec = 0;
	d->sleep_tm_persec = 0;
	d->cycle_cnt = 0;
	d->tq_add_tm_persec = 0;
	d->tq_del_tm_persec = 0;
	d->findep_tm_persec = 0;
	d->findep_cnt = 0;
	d->tq_add_tm_cnt = 0;
	d->tq_del_tm_cnt = 0;
	d->ep_notify_tm_persec = 0;
	d->ep_notify_cnt = 0;
	d->ep_rx_commit_tm_persec = 0;
	d->ep_rx_commit_cnt = 0;
	d->tx_io_pending_cnt = 0;
}