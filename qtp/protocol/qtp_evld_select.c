#include "qtp_pre_build.h"
#include "qtp_evld_select.h"
#include "qtp_alloc.h"
#include "qtp_log.h"
#include "qtp_channel.h"
#include "qtp_socket_udp.h"
#include "qtp_ins.h"

static qtp_evld_fp_t __evld_select_fp__ = {
	/// schedule_timer
	&qtp_select_schedule_timer,
	/// upate_schedule_timer
	&qtp_select_upate_schedule_timer,
	/// remove_timer
	&qtp_select_remove_timer,
	/// add_ch_wait_event
	&qtp_select_add_ch_wait_event,
	/// del_ch_wait_event
	&qtp_select_del_ch_wait_event,
	/// add_ch_posted_event
	&qtp_select_add_ch_posted_event,
	/// del_ch_posted_event
	&qtp_select_del_ch_posted_event,
	/// bind_ch
	&qtp_select_bind_ch,
	/// unbind_ch
	&qtp_select_unbind_ch,
	/// wait_event
	&qtp_select_wait_event,
	/// process_posted_event
	&qtp_select_process_posted_event,
	/// process_locked_posted_event
	&qtp_select_process_locked_posted_event,	
	/// wakeup
	&qtp_select_wakeup,
	/// shutdown
	&qtp_select_shutdown,
	/// close
	&qtp_select_close,
	/// destroy
	&qtp_select_destroy,
	/// locked_post_event
	&qtp_select_locked_post_event,
	/// locked_post_event2
	&qtp_select_locked_post_event2,
	/// get_name
	&qtp_select_get_name	
};

/// wait : 未就绪. 挂起在OS poll调用, 或者尚未加入OS poll
int
qtp_select_add_ch_wait_event(void *ievld, struct qtp_channel_s *ch, int ev)
{
	return qtp_evld_add_ch_wait_event(ievld, ch, ev);
}

void
qtp_select_del_ch_wait_event(void *ievld, struct qtp_channel_s *ch, int ev)
{
	qtp_evld_del_ch_wait_event(ievld, ch, ev);
}

/// posted : 已就绪. 已轮询到事件结果, 进入posted queue队列, 等待分派

int
qtp_select_add_ch_posted_event(void *ievld, struct qtp_channel_s *ch, int ev)
{
	return qtp_evld_add_ch_posted_event(ievld, ch, ev);
}

void
qtp_select_del_ch_posted_event(void *ievld, struct qtp_channel_s *ch, int ev)
{
	qtp_evld_del_ch_posted_event(ievld, ch, ev);
}

/// locked posted queue : 在其它线程中post事件, 并在evld线程中处理

int
qtp_select_locked_post_event(void *ievld, nd_ulong_t msg, void *param, nd_ulong_t nparam, void(*free)(void *param))
{
	int r, is_empty;

	is_empty = 1;

	r = qtp_evld_locked_post_event(ievld, msg, param, nparam, free, &is_empty);
	if (r == 0) {
		/// select 需要唤醒才能立即处理该event
		/// 对于select，因为我们通过socket pair来唤醒，这种做法是实时可靠的, 
		///    即使ins在进入select wait前，判断 locked queue 为空, 此时线程切换,
		///    api接口线程向locked queue写入数据，并wakeup， 此时线程切换进入
		///    select wait, 因为socket pair上有数据，所以该wakeup不会丢失
		/// 而在event模式， condtion如果没有进入wait，则signal可能是个空操作
		if (is_empty)
			qtp_select_wakeup(ievld);
	}
	return r;
}

int
qtp_select_locked_post_event2(void *ievld, qtp_locked_posted_event_t *lev)
{
	int r, is_empty;

	is_empty = 1;

	r = qtp_evld_locked_post_event2(ievld, lev, &is_empty);
	if (r == 0) {
		/// select 需要唤醒才能立即处理该event
		/// 对于select，因为我们通过socket pair来唤醒，这种做法是实时可靠的, 
		///    即使ins在进入select wait前，判断 locked queue 为空, 此时线程切换,
		///    api接口线程向locked queue写入数据，并wakeup， 此时线程切换进入
		///    select wait, 因为socket pair上有数据，所以该wakeup不会丢失
		/// 而在event模式， condtion如果没有进入wait，则signal可能是个空操作
		if (is_empty)
			qtp_select_wakeup(ievld);
	}
	return r;
}

/// bind ch
int
qtp_select_bind_ch(void *ievld, struct qtp_channel_s *ch)
{
	return qtp_evld_bind_ch(ievld, ch);
}

void
qtp_select_unbind_ch(void *ievld, struct qtp_channel_s *ch)
{
	qtp_select_t *evld;
	evld = (qtp_select_t*)ievld;

	qtp_evld_unbind_ch(ievld, ch);
}

/// select

static int
__create_wakeup_socketpair(qtp_select_t *evld, int af_inet)
{
	struct sockaddr *addr[2] = { 
		(struct sockaddr *)&evld->wakeup.addr[0].buf, 
		(struct sockaddr *)&evld->wakeup.addr[1].buf 
	};

	int *addr_len[2] = { 
		&evld->wakeup.addr[0].len, 
		&evld->wakeup.addr[1].len 
	};

	if (af_inet == AF_INET)
		evld->wakeup.addr[0].len = evld->wakeup.addr[1].len = sizeof(struct sockaddr_in);
	else
		evld->wakeup.addr[0].len = evld->wakeup.addr[1].len = sizeof(struct sockaddr_in6);

	if (0 != qtp_socket_udp_create_pair(af_inet, evld->wakeup.fd, addr, addr_len)) {
		evld->wakeup.error = 1;
		qtp_log(ND_LOG_LV_WARN, "[qtp_socket_udp_create_pair()] failed");
		return -1;
	}

	qtp_socket_udp_set_noblock(evld->wakeup.fd[0], 1);
	qtp_socket_udp_set_noblock(evld->wakeup.fd[1], 1);

	return 0;
}

qtp_select_t*
qtp_select_create(struct qtp_ins_s *ins)
{
	qtp_select_t *evld;

	evld = qtp_calloc(sizeof(qtp_select_t));
	if (!evld) {
		return NULL;
	}

	evld->base.model = EQTP_EVLD_MODEL_SELECT;
	evld->base.fp = &__evld_select_fp__;
	evld->base.qtp_ins = ins;

	if (0 != qtp_evld_init((qtp_evld_t*)evld)) {
		qtp_free(evld);
		return NULL;
	}

	evld->wakeup.fd[0] = evld->wakeup.fd[1] = ND_INVALID_SOCKET;
	if (1/*evld->base.qtp_ins->config.realtime_wakeup*/) {
		__create_wakeup_socketpair(evld, AF_INET);
	}

	return evld;
}

static void
__uninit(qtp_select_t *evld)
{
	qtp_socket_udp_close2(&evld->wakeup.fd[0]);
	qtp_socket_udp_close2(&evld->wakeup.fd[1]);

	qtp_evld_uninit((qtp_evld_t*)evld);
}

void
qtp_select_shutdown(void *ievld)
{
	qtp_evld_shutdwon(ievld);
}

void
qtp_select_close(void *ievld)
{
	qtp_evld_close(ievld);
}

void 
qtp_select_destroy(void *ievld)
{
	qtp_select_t *evld;
	evld = (qtp_select_t*)ievld;

	__uninit(evld);

	qtp_free(evld);
}

void
qtp_select_wakeup(void *ievld)
{
	qtp_select_t *evld;
	evld = (qtp_select_t *)ievld;
	if (evld->wakeup.fd[0] == ND_INVALID_SOCKET ||
		evld->wakeup.error)
		return;
	else {
		char buf[4];
		/// fd[1] ---> fd[0]
		/// todo: 可能会导致udp接收端堆积大量分组, 需要多次recv, 影响性能, 用TCP会更好
		qtp_socket_udp_send(evld->wakeup.fd[1], buf, 1,
			(struct sockaddr*)evld->wakeup.addr[0].buf, evld->wakeup.addr[0].len);
	}
}

static int
__handle_wakeup(qtp_select_t *evld)
{
	char buf[256];
	int r;

	do {
		r = qtp_socket_udp_recv(evld->wakeup.fd[0], buf, sizeof(buf), NULL, NULL);
	} while (r > 0);

	return r == -1 ? -1 : 0;
}
/// event loop

int
qtp_select_wait_event(void *ievld, nd_uint64_t us, int flag)
{
	fd_set rd_set, wr_set;
	qtp_event_t *ev;
	struct timeval tv, *tp;
	int ready, valid, m, width;
	nd_queue_t *q;
	qtp_select_t *evld;
	evld = (qtp_select_t *)ievld;

	m = -1;
	memset(&rd_set, 0, sizeof(rd_set));
	memset(&wr_set, 0, sizeof(wr_set));

	if (us == (nd_uint64_t)-1) {
		tp = NULL;
	}
	else {
		tv.tv_sec = (long)(us / (1000 * 1000));
		tv.tv_usec = (long)(us % (1000 * 1000));
		tp = &tv;
	}

	valid = 0;

	if (!evld->wakeup.error &&
		evld->wakeup.fd[0] != ND_INVALID_SOCKET) {
		FD_SET(evld->wakeup.fd[0], &rd_set);
		valid = 1;
#ifndef __ND_WIN32__
		if (evld->wakeup.fd[0] > m) m = evld->wakeup.fd[0];
#endif
	}

	nd_queue_for_each(q, evld->base.wait_ev_que) {
		ev = nd_queue_data(q, qtp_event_t, queue);
		if (ev->ch->s == ND_INVALID_SOCKET) {
			continue;
		}

		if (ev == &ev->ch->rd_ev) {
			FD_SET(ev->ch->s, &rd_set);
			valid = 1;
#ifndef __ND_WIN32__
			if (ev->ch->s > m) m = ev->ch->s;
#endif
		}
		else if (ev == &ev->ch->wr_ev){
			FD_SET(ev->ch->s, &wr_set);
			valid = 1;
#ifndef __ND_WIN32__
			if (ev->ch->s > m) m = ev->ch->s;
#endif
		}
	}

	if (!valid) {
		return -3;
	}

#ifdef __ND_WIN32__
	width = 0;
#else
	width = m + 1;
#endif

	ready = select(width, &rd_set, &wr_set, NULL, tp);

	if (ready == -1) {
		qtp_log(ND_LOG_LV_WARN, "[__select_wait()] -1");
		return -1;
	}
	else if (ready == 0) {
		return -2;
	}
	else {
		nd_queue_t *next;

		if (!evld->wakeup.error &&
			evld->wakeup.fd[0] != ND_INVALID_SOCKET) {
			if (FD_ISSET(evld->wakeup.fd[0], &rd_set)) {
				__handle_wakeup(evld);		
			}
		}

		for (q = evld->base.wait_ev_que->next; q != evld->base.wait_ev_que;) {
			ev = nd_queue_data(q, qtp_event_t, queue);
			next = q->next;
			if (ev->ch->s == ND_INVALID_SOCKET) {
				q = next;
				continue;
			}

			if (ev == &ev->ch->rd_ev) {
				if (FD_ISSET(ev->ch->s, &rd_set)) {
					nd_assert(ev->in_wait_q);
					ev->ch->bitset.rd_pending = 0;
					ev->in_wait_q = 0;
					nd_queue_remove(q);
					qtp_select_add_ch_posted_event(evld, ev->ch, QTP_EVENT_RD);
				}
				else {
					//if (!ev->in_wait_q) ev->in_wait_q = 1;
					if (ev->ch->s != ND_INVALID_SOCKET) {
						nd_assert(ev->in_wait_q);
					}
				}
			}
			else if (ev == &ev->ch->wr_ev) {
				if (FD_ISSET(ev->ch->s, &wr_set)) {
					nd_assert(ev->in_wait_q);
					ev->ch->bitset.wr_pending = 0;
					ev->in_wait_q = 0;
					nd_queue_remove(q);
					qtp_select_add_ch_posted_event(evld, ev->ch, QTP_EVENT_WR);
				}
				else {
					//if (!ev->in_wait_q) ev->in_wait_q = 1;
					if (ev->ch->s != ND_INVALID_SOCKET) {
						nd_assert(ev->in_wait_q);
					}
				}
			}
			q = next;
		}
	}

	return 0;
}

int
qtp_select_process_posted_event(void *ievld)
{
	return qtp_evld_process_posted_event(ievld);
}

int
qtp_select_process_locked_posted_event(void *ievld)
{
	return qtp_evld_process_locked_posted_event(ievld);
}

int 
qtp_select_schedule_timer(void *ievld, nd_tq_node_t *nd, nd_uint64_t new_tm)
{
	return qtp_evld_schedule_timer(ievld, nd, new_tm);
}

int
qtp_select_upate_schedule_timer(void *ievld, nd_tq_node_t *nd, nd_uint64_t new_tm)
{
	return qtp_evld_upate_schedule_timer(ievld, nd, new_tm);
}

void
qtp_select_remove_timer(void *ievld, nd_tq_node_t *nd)
{
	qtp_evld_remove_timer(ievld, nd);
}

const char*
qtp_select_get_name()
{
	return "select";
}