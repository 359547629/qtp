#include "qtp_pre_build.h"
#include "qtp_xpoll.h"
#include "qtp_endpoint.h"
#include "qtp_channel_udp.h"
#include "qtp_log.h"
#include "qtp_global.h"

static ND_INLINE qtp_xpitem_t*
__alloc_xpitem(qtp_xpoll_t *xpoll)
{
	return qtp_calloc(sizeof(qtp_xpitem_t));
}

static ND_INLINE void
__free_xpitem(qtp_xpoll_t *xpoll, qtp_xpitem_t* xi)
{
	qtp_free(xi);
}

static void
__xpoll_rbtree_close(qtp_xpoll_t *xpoll)
{
	/// @lst: 
	nd_queue_t *q, *next;
	qtp_xpitem_t *xi;
	qtp_endpoint_t *ep;

	for (q = xpoll->reg_eps.lst.next; q != &xpoll->reg_eps.lst;) {
		nd_spinlock_lock(&xpoll->reg_eps.lock);
		xi = nd_queue_data(q, struct qtp_xpitem_s, qnode_in_xpoll);
		nd_assert(xi->in_xpoll);
		next = q->next;
		nd_queue_remove(q);
		q = next;
		nd_spinlock_unlock(&xpoll->reg_eps.lock);

		ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, xi->ep_fd);
		if (ep) {
			qtp_ep_del_notify(ep, &xi->notify);
			qtp_ep_get_xpitem(ep, xpoll, 1);
		}
		__free_xpitem(xpoll, xi);
	}
}

static void
__xpoll_notify(struct qtp_notify_s* nf, struct qtp_endpoint_s *ep, int ev)
{
	qtp_xpoll_t *xpoll;
	qtp_xpitem_t *xi;
	xpoll = (qtp_xpoll_t *)nf->data;

	__XPITEM_EV_LOCK(nf);
	if ((nf->sig_event & ev) == ev ||
		(nf->reg_event & ev) == 0) {
		__XPITEM_EV_UNLOCK(nf);
		return;
	}
	__XPITEM_EV_UNLOCK(nf);


	nd_spinlock_lock(&xpoll->reg_eps.lock);
	xi = nd_queue_data(nf, qtp_xpitem_t, notify);

	if (!xi->in_xpoll || !(xi->notify.reg_event & ev)) {
		nd_spinlock_unlock(&xpoll->reg_eps.lock);
		return;
	}

	__XPITEM_EV_LOCK(nf);
	xi->notify.sig_event |= (xi->notify.reg_event & ev);
	__XPITEM_EV_UNLOCK(nf);

	if (g_qtp_global->log_appcalltm) {
		nd_uint64_t ts;
		ts = nd_get_ts();
		if (xi->notify.sig_event & QTP_IO_READ) xi->last_sig_rd_tm = ts;
		if (xi->notify.sig_event & QTP_IO_WRITE) xi->last_sig_wr_tm = ts;
	}

	nd_mutex_lock(&xpoll->cdt_mutex);

	__XPOLL_RDY_LOCK(xpoll);
	if (xi->notify.sig_event && xi->rdy == 0) {
		nd_queue_insert_tail(&xpoll->rdy_lst, &xi->qnode);
		xi->rdy = 1;
		xpoll->rdy_size++;
	}
	__XPOLL_RDY_UNLOCK(xpoll);

	/// 唤醒wait
	nd_cond_signal(&xpoll->cdt);
	nd_mutex_unlock(&xpoll->cdt_mutex);

	nd_spinlock_unlock(&xpoll->reg_eps.lock);
}

qtp_xpoll_t*
qtp_xpoll_create(int flag)
{
	qtp_xpoll_t *xpoll;

	if (flag != EQTP_XPOLL_FLAG_ONESHOT) {
		nd_assert(0);
		return NULL;
	}

	xpoll = qtp_calloc(sizeof(qtp_xpoll_t));
	if (!xpoll)
		return NULL;

	nd_spinlock_init(&xpoll->reg_eps.lock);
	nd_queue_init(&xpoll->reg_eps.lst);

	nd_queue_init(&xpoll->rdy_lst);
	__XPOLL_RDY_LOCK_INIT(xpoll);

	nd_mutex_init(&xpoll->cdt_mutex);
	nd_cond_init(&xpoll->cdt, &xpoll->cdt_mutex);

	return xpoll;
}

void 
qtp_xpoll_close(qtp_xpoll_t *xpoll)
{
	__xpoll_rbtree_close(xpoll);
	nd_spinlock_destroy(&xpoll->reg_eps.lock);

	__XPOLL_RDY_LOCK_DESTROY(xpoll);

	nd_cond_destroy(&xpoll->cdt);
	nd_mutex_destroy(&xpoll->cdt_mutex);
	qtp_free(xpoll);
}

int
qtp_xpoll_bind_ep(qtp_xpoll_t *xpoll, struct qtp_endpoint_s *ep)
{
	qtp_xpitem_t *xi;

	nd_spinlock_lock(&xpoll->reg_eps.lock);

	xi = qtp_ep_get_xpitem(ep, xpoll, 0);
	if (xi) 
		goto do_err;
	xi = __alloc_xpitem(xpoll);
	if (!xi)
		goto do_err;
	
	xi->ep_fd = ep->base.idx;
	xi->xpoll = xpoll;

	nd_queue_insert_tail(&xpoll->reg_eps.lst, &xi->qnode_in_xpoll);
	xi->in_xpoll = 1;

	xi->notify.data = xpoll;
	xi->notify.notify = &__xpoll_notify;
	__XPITEM_EV_LOCK_INIT(&xi->notify);
	qtp_ep_put_xpitem(ep, xi);
	qtp_ep_add_notify(ep, &xi->notify);

	nd_spinlock_unlock(&xpoll->reg_eps.lock);
	return 0;

do_err:
	nd_spinlock_unlock(&xpoll->reg_eps.lock);
	return -1;
}

int
qtp_xpoll_unbind_ep(qtp_xpoll_t *xpoll, struct qtp_endpoint_s *ep)
{
	qtp_xpitem_t *xi;
	xi = NULL;

	nd_spinlock_lock(&xpoll->reg_eps.lock);
	ep->base.user_data = NULL;
	xi = qtp_ep_get_xpitem(ep, xpoll, 1);
	if (xi) {
		nd_assert(xi->in_xpoll);
		xi->in_xpoll = 0;
		nd_queue_remove(&xi->qnode_in_xpoll);
		/// 从@rdy_lst移除
		__XPOLL_RDY_LOCK(xpoll);
		if (xi->rdy) {
			nd_queue_remove(&xi->qnode);
			xi->rdy = 0;
			xpoll->rdy_size--;
		}
		__XPOLL_RDY_UNLOCK(xpoll);
	}

	nd_spinlock_unlock(&xpoll->reg_eps.lock);

	if (xi) {
		/// qtp_ep_del_notify()不能在xpoll->reg_eps.mutex锁范围内调用，可能死锁:
		/// 1. qtp_xpoll_unbind_ep() 调用qtp_ep_del_notify()时，尝试获取锁@ep->wait_notify.lock, 
		///    此时@xpoll->reg_eps.mutex已被获取
		/// 2. 同时, ep正在另一线程执行qtp_ep_notify_event()--->__xpoll_notify(), 尝试获取锁xpoll->reg_eps.mutex,
		///    此时@ep->wait_notify.lock已被获取
		/// 3. 以上产生死锁
		qtp_ep_del_notify(ep, &xi->notify);
		__XPITEM_EV_LOCK_DESTROY(&xi->notify);
		__free_xpitem(xpoll, xi);
	}

	return 0;
}

static int
__chk_xpitem_event(qtp_xpoll_t *xpoll, struct qtp_endpoint_s *ep, qtp_xpitem_t *xi)
{
	int ev;
	ev = 0;

	if (xi->notify.reg_event == 0)
		return 0;

	if (ep->status > EQTP_EP_STATUS_CONNECTED) {
		ev = (QTP_IO_READ | QTP_IO_WRITE);
		goto do_end;
	}

	if (ep->bitset.listen) {
		if (ep->ch->accept_lst.size > 0)
			ev |= (QTP_IO_READ | QTP_IO_WRITE);

		goto do_end;
	}

	if (ep->status < EQTP_EP_STATUS_CONNECTED) {
		goto do_end;
	}

	if ((xi->notify.reg_event & QTP_IO_READ)) {
		if (ep->rx.que.size > 0) {
			ev |= QTP_IO_READ;
		}
	}

	if ((xi->notify.reg_event & QTP_IO_WRITE)) {
		if (ep->tx.que.free_size > 0) {
			ev |= QTP_IO_WRITE;
		}
	}

do_end:
	if (g_qtp_global->log_appcalltm) {
		int sig;
		nd_uint64_t ts;
		ts = nd_get_ts();
		sig = xi->notify.reg_event & ev;
		if (sig & QTP_IO_READ) xi->last_sig_rd_tm = ts;
		if (sig & QTP_IO_WRITE) xi->last_sig_wr_tm = ts;
	}
	return (xi->notify.reg_event & ev);
}

int
qtp_xpoll_add_event(qtp_xpoll_t *xpoll, struct qtp_endpoint_s *ep, int event, void *udata)
{
	qtp_xpitem_t *xi;
	int sig_ev;

	nd_spinlock_lock(&xpoll->reg_eps.lock);
	xi = qtp_ep_get_xpitem(ep, xpoll, 0);
	if (!xi || !xi->in_xpoll)
		goto do_err;

	xi->udata = udata;

	__XPITEM_EV_LOCK(&xi->notify);
	xi->notify.reg_event |= event;
	sig_ev = __chk_xpitem_event(xpoll, ep, xi);
	xi->notify.sig_event |= sig_ev;
	__XPITEM_EV_UNLOCK(&xi->notify);

	nd_mutex_lock(&xpoll->cdt_mutex);

	__XPOLL_RDY_LOCK(xpoll);
	if (xi->notify.sig_event && xi->rdy == 0) {
		nd_queue_insert_tail(&xpoll->rdy_lst, &xi->qnode);
		xi->rdy = 1;
		xpoll->rdy_size++;
	}
	__XPOLL_RDY_UNLOCK(xpoll);

	/// 唤醒wait, 也许应用层在另一个线程中wait
	if (xi->rdy) {
		nd_cond_signal(&xpoll->cdt);
	}

	nd_mutex_unlock(&xpoll->cdt_mutex);

	nd_spinlock_unlock(&xpoll->reg_eps.lock);
	return 0;

do_err:
	nd_spinlock_unlock(&xpoll->reg_eps.lock);
	return -1;
}

int
qtp_xpoll_del_event(qtp_xpoll_t *xpoll, struct qtp_endpoint_s *ep, int event)
{
	qtp_xpitem_t *xi;

	nd_spinlock_lock(&xpoll->reg_eps.lock);

	xi = qtp_ep_get_xpitem(ep, xpoll, 0);
	if (!xi || !xi->in_xpoll)
		goto do_err;

	__XPITEM_EV_LOCK(&xi->notify);
	xi->notify.reg_event &= ~event;
	xi->notify.sig_event &= ~event;
	__XPITEM_EV_UNLOCK(&xi->notify);

	__XPOLL_RDY_LOCK(xpoll);
	if (xi->rdy && xi->notify.sig_event == 0) {
		nd_queue_remove(&xi->qnode);
		xi->rdy = 0;
		xpoll->rdy_size--;
	}
	__XPOLL_RDY_UNLOCK(xpoll);

	nd_spinlock_unlock(&xpoll->reg_eps.lock);
	return 0;

do_err:
	nd_spinlock_unlock(&xpoll->reg_eps.lock);
	return -1;
}

static ND_INLINE
int __copy_event(qtp_xpoll_t *xpoll, qtp_xpoll_event_t *evlst, int size)
{
	nd_queue_t *q;
	qtp_xpitem_t *xi;
	nd_uint64_t ts;
	int i;
	i = 0;

	if (size == 0)
		return 0;

	if (g_qtp_global->log_appcalltm)
		ts = nd_get_ts();

	nd_spinlock_lock(&xpoll->reg_eps.lock);
	__XPOLL_RDY_LOCK(xpoll);

	while (!nd_queue_is_empty(&xpoll->rdy_lst)) {
		
		q = nd_queue_head(&xpoll->rdy_lst);
		xi = nd_queue_data(q, qtp_xpitem_t, qnode);
		nd_queue_remove(q);

		__XPITEM_EV_LOCK(&xi->notify);
		evlst[i].ep_fd = xi->ep_fd;
		evlst[i].sig_event = xi->notify.sig_event;
		evlst[i].udata = xi->udata;

		/// xpoll使用oneshot模式, 因此, 清除@xi->reg_event
		/// 仅清除signal event
		/// warning: _xpoll_notify()会修改@xi->sig_event的值, 故__copy_event需
		///          要加锁@xpoll->reg_eps.mutex, 否则可能丢失事件
		xi->notify.reg_event &= ~xi->notify.sig_event;
		xi->notify.sig_event = 0;
		__XPITEM_EV_UNLOCK(&xi->notify);

		xi->rdy = 0;
		xpoll->rdy_size--;
		nd_assert(xpoll->rdy_size >= 0);

		if (g_qtp_global->log_appcalltm) {
			int sig;
			sig = xi->notify.sig_event;
			if (sig & QTP_IO_READ) xi->last_poll_rd_tm = ts;
			if (sig & QTP_IO_WRITE) xi->last_poll_wr_tm = ts;
		}

		if (++i >= size)
			break;
	}

	__XPOLL_RDY_UNLOCK(xpoll);
	nd_spinlock_unlock(&xpoll->reg_eps.lock);
	return i;
}

int
qtp_xpoll_wait(qtp_xpoll_t *xpoll, qtp_xpoll_event_t *evlst, int size, int msec)
{
	int r;
	r = 0;

	if (size == 0)
		return 0;
	
	nd_mutex_lock(&xpoll->cdt_mutex);
	if (msec == 0) {
		/// do nothing
	}
	else if (msec < 0) {
		while (nd_queue_is_empty(&xpoll->rdy_lst)) {
			if (xpoll->wakeup) {
				xpoll->wakeup = 0;
				break;
			}
			r = nd_cond_time_wait(&xpoll->cdt, msec);
			if (r != 0) {
				break;
			}	
		}
	}
	else {
		nd_uint64_t begin_tm, curr_tm;
		int wt_tm;
		begin_tm = nd_get_ms();
		wt_tm = msec;
		while (nd_queue_is_empty(&xpoll->rdy_lst)) {
			if (xpoll->wakeup) {
				xpoll->wakeup = 0;
				break;
			}

			r = nd_cond_time_wait(&xpoll->cdt, wt_tm);
			if (r != 0) {
				break;
			}
			curr_tm = nd_get_ms();
			if (curr_tm - begin_tm >= (nd_uint64_t)msec) {
				break;
			}
			wt_tm = (int)((nd_uint64_t)msec - (curr_tm - begin_tm));
		}
	}

	nd_mutex_unlock(&xpoll->cdt_mutex);
	if (r == -1)
		return -1;

	r = __copy_event(xpoll, evlst, size);

	return r ? r : -2;
}

void
qtp_xpoll_wakeup(qtp_xpoll_t *xpoll)
{
	nd_mutex_lock(&xpoll->cdt_mutex);
	xpoll->wakeup = 1;
	nd_cond_signal(&xpoll->cdt);
	nd_mutex_unlock(&xpoll->cdt_mutex);
}
