#include "qtp_pre_build.h"
#include "qtp_evld_qevent.h"
#include "qtp_alloc.h"
#include "qtp_log.h"
#include "qtp_channel.h"
#include "qtp_channel_qeudp.h"
#include "qtp_ins.h"

static qtp_evld_fp_t __evld_qevent_fp__ = {
	/// schedule_timer
	&qtp_qevent_schedule_timer,
	/// upate_schedule_timer
	&qtp_qevent_upate_schedule_timer,
	/// remove_timer
	&qtp_qevent_remove_timer,
	/// add_ch_wait_event
	&qtp_qevent_add_ch_wait_event,
	/// del_ch_wait_event
	&qtp_qevent_del_ch_wait_event,
	/// add_ch_posted_event
	&qtp_qevent_add_ch_posted_event,
	/// del_ch_posted_event
	&qtp_qevent_del_ch_posted_event,
	/// bind_ch
	&qtp_qevent_bind_ch,
	/// unbind_ch
	&qtp_qevent_unbind_ch,
	/// wait_event
	&qtp_qevent_wait_event,
	/// process_posted_event
	&qtp_qevent_process_posted_event,
	/// process_locked_posted_event
	&qtp_qevent_process_locked_posted_event,	
	/// wakeup
	&qtp_qevent_wakeup,
	/// shutdown
	&qtp_qevent_shutdown,
	/// close
	&qtp_qevent_close,
	/// destroy
	&qtp_qevent_destroy,
	/// locked_post_event
	&qtp_qevent_locked_post_event,
	/// locked_post_event2
	&qtp_qevent_locked_post_event2,
	/// get_name
	&qtp_qevent_get_name	
};

/// wait
int
qtp_qevent_add_ch_wait_event(void *ievld, struct qtp_channel_s *ch, int ev)
{
	return qtp_evld_add_ch_wait_event(ievld, ch, ev);
}

void
qtp_qevent_del_ch_wait_event(void *ievld, struct qtp_channel_s *ch, int ev)
{
	qtp_evld_del_ch_wait_event(ievld, ch, ev);
}

/// posted : 已就绪. 已轮询到事件结果, 进入posted queue队列, 等待分派

int
qtp_qevent_add_ch_posted_event(void *ievld, struct qtp_channel_s *ch, int ev)
{
	return qtp_evld_add_ch_posted_event(ievld, ch, ev);
}

void
qtp_qevent_del_ch_posted_event(void *ievld, struct qtp_channel_s *ch, int ev)
{
	qtp_evld_del_ch_posted_event(ievld, ch, ev);
}

/// locked posted queue : 在其它线程中post事件, 并在evld线程中处理

int
qtp_qevent_locked_post_event(void *ievld, nd_ulong_t msg, void *param, nd_ulong_t nparam, void(*free)(void *param))
{
	int r, is_empty;

	is_empty = 1;
	
	r = qtp_evld_locked_post_event(ievld, msg, param, nparam, free, &is_empty);
	if (r == 0) {
		/// 需要唤醒才能立即处理该event
		if (is_empty)
			qtp_qevent_wakeup(ievld);
	}
	return r;
}

int
qtp_qevent_locked_post_event2(void *ievld, qtp_locked_posted_event_t *lev)
{
	int r, is_empty;

	is_empty = 1;

	r = qtp_evld_locked_post_event2(ievld, lev, &is_empty);
	if (r == 0) {
		/// 需要唤醒才能立即处理该event
		if (is_empty)
			qtp_qevent_wakeup(ievld);
	}
	return r;
}

/// bind ch
int
qtp_qevent_bind_ch(void *ievld, struct qtp_channel_s *ch)
{
	return qtp_evld_bind_ch(ievld, ch);
}

void
qtp_qevent_unbind_ch(void *ievld, struct qtp_channel_s *ch)
{
	qtp_qevent_t *evld;
	evld = (qtp_qevent_t*)ievld;

	qtp_evld_unbind_ch(ievld, ch);
}

/// qevent

qtp_qevent_t*
qtp_qevent_create(struct qtp_ins_s *ins)
{
	qtp_qevent_t *evld;

	evld = qtp_calloc(sizeof(qtp_qevent_t));
	if (!evld) {
		return NULL;
	}
	evld->base.model = EQTP_EVLD_MODEL_QEVENT;
	evld->base.fp = &__evld_qevent_fp__;
	evld->base.qtp_ins = ins;

	if (0 != qtp_evld_init((qtp_evld_t*)evld)) {
		qtp_free(evld);
		return NULL;
	}

	nd_mutex_init(&evld->cdt_mutex);
	nd_cond_init(&evld->cdt, &evld->cdt_mutex);

	return evld;
}

static void
__uninit(qtp_qevent_t *evld)
{
	qtp_evld_uninit((qtp_evld_t*)evld);

	nd_cond_destroy(&evld->cdt);
	nd_mutex_destroy(&evld->cdt_mutex);
}

void
qtp_qevent_shutdown(void *ievld)
{
	qtp_evld_shutdwon(ievld);
}

void
qtp_qevent_close(void *ievld)
{
	qtp_evld_close(ievld);
}

void 
qtp_qevent_destroy(void *ievld)
{
	qtp_qevent_t *evld;
	evld = (qtp_qevent_t*)ievld;

	__uninit(evld);

	qtp_free(evld);
}

void
qtp_qevent_wakeup(void *ievld)
{
	qtp_qevent_t *evld;
	evld = (qtp_qevent_t *)ievld;

	nd_mutex_lock(&evld->cdt_mutex);
	if (!evld->base.qevent_rdy) {
		evld->base.qevent_rdy = 1;
		nd_cond_signal(&evld->cdt);
	}
	nd_mutex_unlock(&evld->cdt_mutex);
}

/// event loop

int
qtp_qevent_wait_event(void *ievld, nd_uint64_t us, int flag)
{
	qtp_event_t *ev;
	qtp_qevent_t *evld;
	nd_queue_t *q, *next;

	evld = (qtp_qevent_t *)ievld;

	/// @msec 若为0, 说明posted或者locked posted队列已有事件，对于qevent模型来说, 无需wait
	if (us != 0) {
		nd_mutex_lock(&evld->cdt_mutex);
		if (!evld->base.qevent_rdy) {
			nd_cond_time_wait_us(&evld->cdt, us);
		}
		evld->base.qevent_rdy = 0;
		nd_mutex_unlock(&evld->cdt_mutex);
	}

	/// todo: 考虑优化
	/// qevent模式下, 目前仅通过@evld->qevent_rdy来唤醒线程, 但并不知道具体是哪个channel上
	/// 发生了那种event(rd or wr), 这里实际是通过轮询的方式来处理, 当channel比较多时, 会有
	/// 性能问题
	for (q = evld->base.wait_ev_que->next; q != evld->base.wait_ev_que;) {
		ev = nd_queue_data(q, qtp_event_t, queue);
		next = q->next;
		if (ev == &ev->ch->rd_ev) {
			if (ev->ch->fp->qevent_ready(ev->ch, QTP_EVENT_RD)) {
				ev->ch->bitset.rd_pending = 0;
				ev->in_wait_q = 0;
				nd_queue_remove(q);
				qtp_qevent_add_ch_posted_event(evld, ev->ch, QTP_EVENT_RD);
			}
			else {
				if (!ev->in_wait_q) ev->in_wait_q = 1;
			}
		}
		else if (ev == &ev->ch->wr_ev) {
			if (ev->ch->fp->qevent_ready(ev->ch, QTP_EVENT_WR)) {
				ev->ch->bitset.wr_pending = 0;
				ev->in_wait_q = 0;
				nd_queue_remove(q);
				qtp_qevent_add_ch_posted_event(evld, ev->ch, QTP_EVENT_WR);
			}
			else {
				if (!ev->in_wait_q) ev->in_wait_q = 1;
			}
		}
		q = next;
	}

	return 0;
}

int
qtp_qevent_process_posted_event(void *ievld)
{
	return qtp_evld_process_posted_event(ievld);
}

int
qtp_qevent_process_locked_posted_event(void *ievld)
{
	return qtp_evld_process_locked_posted_event(ievld);
}

int 
qtp_qevent_schedule_timer(void *ievld, nd_tq_node_t *nd, nd_uint64_t new_tm)
{
	return qtp_evld_schedule_timer(ievld, nd, new_tm);
}

int
qtp_qevent_upate_schedule_timer(void *ievld, nd_tq_node_t *nd, nd_uint64_t new_tm)
{
	return qtp_evld_upate_schedule_timer(ievld, nd, new_tm);
}

void
qtp_qevent_remove_timer(void *ievld, nd_tq_node_t *nd)
{
	qtp_evld_remove_timer(ievld, nd);
}

const char*
qtp_qevent_get_name()
{
	return "qevent";
}