#include "qtp_pre_build.h"
#include "qtp_channel_qeudp.h"
#include "qtp_endpoint.h"
#include "qtp_alloc.h"
#include "qtp_log.h"
#include "qtp_socket_udp.h"
#include "qtp_evld.h"
#include "qtp_ins.h"
#include "qtp_global.h"
#include "qtp_tools.h"

//#define __QTP_QECH_WRQ_NOSPINLOCK__

static int ND_THREAD_CALL_PRO __snd_thread(void *p);
static int ND_THREAD_CALL_PRO __rcv_thread(void *p);

static qtp_ch_fp_t __st_ch_qeudp_fp__ = {
	/// add_ep_event
	&qtp_ch_qeudp_add_ep_event,
	/// del_ep_event
	&qtp_ch_qeudp_del_ep_event,
	/// bind_ep
	&qtp_ch_qeudp_bind_ep,
	/// unbind_ep
	&qtp_ch_qeudp_unbind_ep,
	/// send
	&qtp_ch_qeudp_send,
	/// recv
	&qtp_ch_qeudp_recv,
	/// close
	&qtp_ch_qeudp_close,
	/// destroy
	&qtp_ch_qeudp_destroy,
	/// qevent模式
	&qtp_ch_qeudp_qevent_ready,
	/// recvv
	&qtp_ch_qeudp_recvv
};

static ND_INLINE int
__set_sk_opt(qtp_channel_qeudp_t *ch)
{
	int opt, opt_len;
#if defined(BSD) || defined(OSX)
	opt = 64000;
	setsockopt(ch->base.s, SOL_SOCKET, SO_RCVBUF, (char*)&opt, sizeof(opt));
	opt = 64000;
	setsockopt(ch->base.s, SOL_SOCKET, SO_SNDBUF, (char*)&opt, sizeof(opt));
#elif defined(__ND_ANDROID) || defined(__ND_IOS)
	opt = 1024 * 1024;
	setsockopt(ch->base.s, SOL_SOCKET, SO_RCVBUF, (char*)&opt, sizeof(opt));
	opt = 1024 * 1024;
	setsockopt(ch->base.s, SOL_SOCKET, SO_SNDBUF, (char*)&opt, sizeof(opt));
#else
	opt = 16 * 1000 * 1000;
	setsockopt(ch->base.s, SOL_SOCKET, SO_RCVBUF, (char*)&opt, sizeof(opt));
	opt = 16 * 1000 * 1000;
	setsockopt(ch->base.s, SOL_SOCKET, SO_SNDBUF, (char*)&opt, sizeof(opt));
#endif

	opt_len = sizeof(opt);
	/// 为避免在UDP底层就丢包(接收端被淹没)，需要限制@ep->rx.buflst.max_size
	getsockopt(ch->base.s, SOL_SOCKET, SO_RCVBUF, (char*)&ch->base.max_recv_pkt_size, &opt_len);
	ch->base.max_recv_pkt_size /= 1024;
	if (ch->base.max_recv_pkt_size < 256)
		ch->base.max_recv_pkt_size = 256;

	/// 设为阻塞模式
	//qtp_socket_udp_set_noblock(ch->base.s, 0);

#ifdef __ND_WIN32__ 
	{
		DWORD ot = 1000; //ms
		setsockopt(ch->base.s, SOL_SOCKET, SO_RCVTIMEO, (char *)&ot, sizeof(DWORD));
		setsockopt(ch->base.s, SOL_SOCKET, SO_SNDTIMEO, (char *)&ot, sizeof(DWORD));
	}
#else
	{
		struct timeval tv;
		tv.tv_sec = 0;
		tv.tv_usec = 900 * 1000;
		setsockopt(ch->base.s, SOL_SOCKET, SO_RCVTIMEO, (char *)&tv, sizeof(struct timeval));
		setsockopt(ch->base.s, SOL_SOCKET, SO_SNDTIMEO, (char *)&tv, sizeof(struct timeval));
	}
#endif
	return 1;
}

static int
__init(void *ich, qtp_evld_t *evld, int af, qtp_addr_t *local_addr, int fd)
{
	qtp_channel_qeudp_t *ch = (qtp_channel_qeudp_t*)ich;

	ch->base.fp = &__st_ch_qeudp_fp__;
	ch->base.protocol = EQTP_PROTOCOL_IP;
	ch->base.af_inet = af;

	if (0 != qtp_ch_init((qtp_channel_t*)ch, evld)) {
		return -1;
	}

	ch->base.rd_ev.ch = &ch->base;
	ch->base.rd_ev.handle_event = &qtp_ch_qeudp_handle_read;
	ch->base.wr_ev.ch = &ch->base;
	ch->base.wr_ev.handle_event = &qtp_ch_qeudp_handle_write;
	ch->base.s = ND_INVALID_SOCKET;

	if (local_addr)
		memcpy(&ch->base.local_addr, local_addr, sizeof(qtp_addr_t));

	if (fd == ND_INVALID_SOCKET) {
		ch->base.s = qtp_socket_udp_create(af,
			(struct sockaddr *)local_addr,
			local_addr ? local_addr->len : 0);

		if (ch->base.s == ND_INVALID_SOCKET) {
			qtp_ch_uninit((qtp_channel_t*)ch);
			return -1;
		}
	}
	else {
		ch->base.s = fd;
	}

	qtp_get_local_addr(ch->base.s, &ch->base.local_addr, af == AF_INET6 ? 1 : 0);

	__set_sk_opt(ch);

	/// rd queue
	nd_queue_init(&ch->rd_q.queue);
	nd_queue_init(&ch->rd_q.queue2);
	nd_spinlock_init(&ch->rd_q.lock);

	/// wr queue
	nd_queue_init(&ch->wr_q.queue);
	nd_spinlock_init(&ch->wr_q.lock);
	nd_mutex_init(&ch->wr_q.cdt_lock);
	nd_cond_init(&ch->wr_q.cdt, &ch->wr_q.cdt_lock);

	/// debug
	if (evld->bitset.debug) {
		ch->snd_debug = nd_calloc(sizeof(qtp_qech_sndthr_debug_t));
		ch->rcv_debug = nd_calloc(sizeof(qtp_qech_rcvthr_debug_t));
	}

	/// send thread
	ch->th_snd.arg = ch;
	ch->th_snd.fun_ptr = &__snd_thread;
	ch->th_snd.cleanup_ptr = NULL;
	nd_thread_init(&ch->th_snd);
	nd_thread_create(&ch->th_snd);

	/// recv thread
	ch->th_rcv.arg = ch;
	ch->th_rcv.fun_ptr = &__rcv_thread;
	ch->th_rcv.cleanup_ptr = NULL;
	nd_thread_init(&ch->th_rcv);
	nd_thread_create(&ch->th_rcv);

	return 0;
}

static void
__uninit(void *ich)
{
	qtp_channel_qeudp_t *ch = (qtp_channel_qeudp_t*)ich;

	nd_thread_shutdown(&ch->th_snd);
	nd_thread_shutdown(&ch->th_rcv);

	nd_thread_wait(&ch->th_snd);
	nd_thread_wait(&ch->th_rcv);

	qtp_socket_udp_close(ch->base.s);

	nd_thread_destroy(&ch->th_snd);
	nd_thread_destroy(&ch->th_rcv);

	/// rd queue
	nd_spinlock_lock(&ch->rd_q.lock);
	while (!nd_queue_is_empty(&ch->rd_q.queue)) {
		qtp_packet_t *pkt;
		nd_queue_t *h;
		h = nd_queue_head(&ch->rd_q.queue);
		pkt = nd_queue_data(h, qtp_packet_t, queue);
		nd_queue_remove(h);
		qtp_packet_destroy(pkt);
	}
	while (!nd_queue_is_empty(&ch->rd_q.queue2)) {
		qtp_packet_t *pkt;
		nd_queue_t *h;
		h = nd_queue_head(&ch->rd_q.queue2);
		pkt = nd_queue_data(h, qtp_packet_t, queue);
		nd_queue_remove(h);
		qtp_packet_destroy(pkt);
	}
	nd_spinlock_unlock(&ch->rd_q.lock);

	nd_spinlock_destroy(&ch->rd_q.lock);

	/// wr queue
#ifdef	__QTP_QECH_WRQ_NOSPINLOCK__
	nd_mutex_lock(&ch->wr_q.cdt_lock);
	while (!nd_queue_is_empty(&ch->wr_q.queue)) {
		qtp_packet_t *pkt;
		nd_queue_t *h;
		h = nd_queue_head(&ch->wr_q.queue);
		pkt = nd_queue_data(h, qtp_packet_t, queue);
		nd_queue_remove(h);
		qtp_packet_destroy(pkt);
	}
	nd_mutex_unlock(&ch->wr_q.cdt_lock);
#else
	nd_spinlock_lock(&ch->wr_q.lock);
	while (!nd_queue_is_empty(&ch->wr_q.queue)) {
		qtp_packet_t *pkt;
		nd_queue_t *h;
		h = nd_queue_head(&ch->wr_q.queue);
		pkt = nd_queue_data(h, qtp_packet_t, queue);
		nd_queue_remove(h);
		qtp_packet_destroy(pkt);
	}
	nd_spinlock_unlock(&ch->wr_q.lock);
#endif

	nd_spinlock_destroy(&ch->wr_q.lock);
	nd_cond_destroy(&ch->wr_q.cdt);
	nd_mutex_destroy(&ch->wr_q.cdt_lock);

	if (ch->snd_debug)
		nd_free(ch->snd_debug);
	if (ch->rcv_debug)
		nd_free(ch->rcv_debug);

	/// base
	qtp_ch_uninit((qtp_channel_t*)ch);
}

qtp_channel_qeudp_t*
qtp_ch_qeudp_create(struct qtp_evld_s *evld, int af, qtp_addr_t *local_addr, qtp_ch_param_t *param)
{
	qtp_channel_qeudp_t *ch;
	ch = qtp_calloc(sizeof(qtp_channel_qeudp_t));
	if (!ch)
		return NULL;

	ch->base.type = EQTP_CH_TYPE_QEUDP;
	if (0 != __init(ch, evld, af, local_addr, param ? param->os_socket : -1)) {
		qtp_free(ch);
		return NULL;
	}

	if (param) {
		if (param->qe_wrq_highwater > 0) ch->wrq_highwater = param->qe_wrq_highwater;
		if (param->qe_rdq_highwater > 0) ch->rdq_highwater = param->qe_rdq_highwater;
	}

	/// 注册read event, 下一cycle注册, 确保线程安全
	//ch->base.evld->fp->add_ch_wait_event(ch->base.evld, &ch->base, QTP_EVENT_RD);
	if (-1 == ch->base.evld->fp->locked_post_event(ch->base.evld,
		EQTP_LOCKED_MSG_CH_CREATE, ch, 0, NULL)) {
		qtp_free(ch);
		return NULL;
	}

	return ch;
}

void
qtp_ch_qeudp_destroy(void *ich)
{
	qtp_channel_qeudp_t *ch = (qtp_channel_qeudp_t*)ich;
	if (ch) {
		__uninit(ch);
		qtp_free(ch);
	}
}


void
qtp_ch_qeudp_close(void *ich)
{
	qtp_channel_qeudp_t *ch = (qtp_channel_qeudp_t*)ich;

	if (!ch->base.bitset.closed) {
		ch->base.bitset.closed = 1;
		if (ch->base.handle_before_close_cb) {
			ch->base.handle_before_close_cb(ch->base.base.idx, (int)ch->base.s);
		}
		/// shutdown threads
		nd_thread_shutdown(&ch->th_snd);
		nd_thread_shutdown(&ch->th_rcv);

		nd_mutex_lock(&ch->wr_q.cdt_lock);
		nd_cond_broadcast(&ch->wr_q.cdt);
		nd_mutex_unlock(&ch->wr_q.cdt_lock);

		/// shutdown socket
		/// todo: 如果shutdown sock不能立即唤醒线程, 则destroy可能阻塞
		qtp_socket_udp_shutdown(ch->base.s);
		/// wakeup accept
		qtp_acq_broadcast(&ch->base.accept_lst);	
		/// close eps, ep可能会延迟关闭
		qtp_ch_close_eps(&ch->base);
	}

	/// 如果用户不持有ch, 且没有ep被托管, 则destroy; 否则
	/// 由qtp_ch_udp_unbind_ep()函数检测
	if (!ch->base.bitset.notify_exit) {
		if (0 == ch->base.eps.rbtree.size &&
			!ch->base.bitset.user_hold) {
			ch->base.bitset.notify_exit = 1;
			ch->base.evld->fp->locked_post_event(ch->base.evld,
				EQTP_LOCKED_MSG_CH_DESTROY, ch, 0, NULL);
		}
	}
}

int
qtp_ch_qeudp_add_ep_event(void *ich, struct qtp_endpoint_s *ep, int ev)
{
	return qtp_ch_add_ep_event(ich, ep, ev);
}

void
qtp_ch_qeudp_del_ep_event(void *ich, struct qtp_endpoint_s *ep, int ev)
{
	qtp_ch_del_ep_event(ich, ep, ev);
}

int
qtp_ch_qeudp_bind_ep(void *ich, struct qtp_endpoint_s *ep)
{
	return qtp_ch_bind_ep(ich, ep);
}

void
qtp_ch_qeudp_unbind_ep(void *ich, struct qtp_endpoint_s *ep)
{
	qtp_channel_qeudp_t *ch = (qtp_channel_qeudp_t*)ich;
	qtp_ch_unbind_ep(ich, ep);

	/// 如果用户不持有ch, 且没有ep被托管, 则destroy; 否则
	/// 由qtp_ch_udp_unbind_ep()函数检测
	if (!ch->base.bitset.notify_exit) {
		if (0 == ch->base.eps.rbtree.size &&
			!ch->base.bitset.user_hold) {
			ch->base.bitset.notify_exit = 1;
			ch->base.evld->fp->locked_post_event(ch->base.evld,
				EQTP_LOCKED_MSG_CH_DESTROY, ch, 0, NULL);
		}
	}
}

nd_bool_t
qtp_ch_qeudp_qevent_ready(void *ich, int ev)
{
	qtp_channel_qeudp_t *ch = (qtp_channel_qeudp_t*)ich;

	if (ev & QTP_EVENT_WR) {
		/// 总是可写入队列
		if (ch->wrq_highwater <= 0 || 
			ch->wr_q.size <= ch->wrq_highwater)
			return 1;

		return 0;
	}
	if (ev & QTP_EVENT_RD) {
		/// 不加锁判断 @ch->rd_q.size2是安全可靠的, 不会丢失event
		if (!nd_queue_is_empty(&ch->rd_q.queue) || ch->rd_q.size2)
			return 1;
	}
	return 0;
}

static ND_INLINE qtp_packet_t*
__clone_for_send(qtp_packet_t *src)
{
#ifdef QTP_PACKET_HAS_WR_LOCKED
	src->wr_locked = 1;
	qtp_packet_add_ref(src);
	return src;
#else
	qtp_packet_t *dest;
	nd_uint_t len;

	len = qtp_packet_length(src);
	dest = qtp_packet_create(len);
	if (!dest)
		return NULL;
	memcpy(dest->data, qtp_packet_rd_ptr(src), len);
	qtp_packet_add_wr_pos(dest, len);
	return dest;
#endif
}

int
qtp_ch_qeudp_send(void *ich, qtp_packet_t *pkt, qtp_addr_t *addr)
{
	qtp_channel_qeudp_t *ch = (qtp_channel_qeudp_t*)ich;
	qtp_packet_t *dest;
	int need_wakeup;

	if (!qtp_ch_valid(&ch->base))
		return -1;

	pkt->sent_tm = nd_get_ts();
	dest = __clone_for_send(pkt);
	if (!dest) {
		return 0;
	}

	if (addr) {
		memcpy(&dest->addr, addr, sizeof(qtp_addr_t));
	}

	need_wakeup = 1;

#ifdef	__QTP_QECH_WRQ_NOSPINLOCK__
	nd_mutex_lock(&ch->wr_q.cdt_lock);

	if (ch->wrq_highwater > 0 && 
		ch->wr_q.size > ch->wrq_highwater) {
		ch->base.bitset.wr_pending = 1;
		nd_mutex_unlock(&ch->wr_q.cdt_lock);
		return -2;
	}

	nd_queue_insert_tail(&ch->wr_q.queue, &dest->queue);
	ch->wr_q.size++;
	if (ch->base.evld->bitset.debug) {
		ch->base.evld->debug_info.qe_wrq_size++;
	}
	ch->base.bitset.wr_pending = 0;
	ch->base.total_snd++;

	nd_cond_signal(&ch->wr_q.cdt);
	nd_mutex_unlock(&ch->wr_q.cdt_lock);
#else
	nd_mutex_lock(&ch->wr_q.cdt_lock);

	nd_spinlock_lock(&ch->wr_q.lock);
	if (ch->wrq_highwater > 0 && 
		ch->wr_q.size > ch->wrq_highwater) {
		ch->base.bitset.wr_pending = 1;
		nd_spinlock_unlock(&ch->wr_q.lock);
		nd_mutex_unlock(&ch->wr_q.cdt_lock);
		return -2;
	}

	need_wakeup = ch->wr_q.size ? 0 : 1;
	nd_queue_insert_tail(&ch->wr_q.queue, &dest->queue);
	ch->wr_q.size++;
	if (ch->base.evld->bitset.debug) {
		ch->base.evld->debug_info.qe_wrq_size++;
	}
	ch->base.bitset.wr_pending = 0;
	ch->base.total_snd++;
	nd_spinlock_unlock(&ch->wr_q.lock);

	if (need_wakeup) {
		nd_cond_signal(&ch->wr_q.cdt);
	}
	nd_mutex_unlock(&ch->wr_q.cdt_lock);
#endif

	return 0;
}

int
qtp_ch_qeudp_recv(void *ich, qtp_packet_t **out_pkt, qtp_addr_t *addr)
{
	int r = 0;
	qtp_channel_qeudp_t *ch = (qtp_channel_qeudp_t*)ich;

	if (!qtp_ch_valid(&ch->base))
		return -1;

	if (nd_queue_is_empty(&ch->rd_q.queue)) {
		nd_spinlock_lock(&ch->rd_q.lock);
		if (!nd_queue_is_empty(&ch->rd_q.queue2)) {
			nd_queue_copy(&ch->rd_q.queue2, &ch->rd_q.queue);
			ch->rd_q.size = ch->rd_q.size2;
			ch->rd_q.size2 = 0;
			nd_queue_clear(&ch->rd_q.queue2);
		}
		if (ch->base.evld->bitset.debug) {
			ch->base.evld->debug_info.qe_rdq_size2 = 0;
			ch->base.evld->debug_info.qe_rdq_size = ch->rd_q.size;
		}
		nd_spinlock_unlock(&ch->rd_q.lock);
	}

	if (!nd_queue_is_empty(&ch->rd_q.queue)) {
		nd_queue_t *h;
		h = nd_queue_head(&ch->rd_q.queue);
		*out_pkt = nd_queue_data(h, qtp_packet_t, queue);
		nd_queue_remove(h);
		ch->rd_q.size--;
		if (ch->base.evld->bitset.debug) {
			ch->base.evld->debug_info.qe_rdq_size--;
		}
		
		r = 0;
		ch->base.bitset.rd_pending = 0;
		ch->base.total_rcv++;
	}
	else {
		r = -2;
		ch->base.bitset.rd_pending = 1;
	}

	if (r == 0) {
		if (addr && addr != &(*out_pkt)->addr) {
			memcpy(addr, &(*out_pkt)->addr, sizeof(qtp_addr_t));
		}

		/// 这里需重新设置, 如不设置，将对 @qtp_ins->config.cycle_limited_us 选项产生影响
		(*out_pkt)->recv_tm = nd_get_ts();
	}

	return r;
}

int
qtp_ch_qeudp_recvv(void *ich, qtp_packet_iov_t *iov, int size)
{
	int i;
	qtp_channel_qeudp_t *ch = (qtp_channel_qeudp_t*)ich;
	nd_uint64_t ts;

	if (!qtp_ch_valid(&ch->base))
		return -1;
	if (size == 0)
		return 0;

	if (nd_queue_is_empty(&ch->rd_q.queue)) {
		nd_spinlock_lock(&ch->rd_q.lock);
		if (!nd_queue_is_empty(&ch->rd_q.queue2)) {
			nd_queue_copy(&ch->rd_q.queue2, &ch->rd_q.queue);
			ch->rd_q.size = ch->rd_q.size2;
			ch->rd_q.size2 = 0;
			nd_queue_clear(&ch->rd_q.queue2);
		}
		if (ch->base.evld->bitset.debug) {
			ch->base.evld->debug_info.qe_rdq_size2 = 0;
			ch->base.evld->debug_info.qe_rdq_size = ch->rd_q.size;
		}
		nd_spinlock_unlock(&ch->rd_q.lock);
	}

	i = 0;
	ts = nd_get_ts();

	while (!nd_queue_is_empty(&ch->rd_q.queue)) {
		nd_queue_t *h;
		h = nd_queue_head(&ch->rd_q.queue);
		iov[i].pkt = nd_queue_data(h, qtp_packet_t, queue);
		memcpy(&iov[i].addr, &(iov[i].pkt)->addr, sizeof(qtp_addr_t));
		nd_queue_remove(h);
		ch->rd_q.size--;
		if (ch->base.evld->bitset.debug) {
			ch->base.evld->debug_info.qe_rdq_size--;
		}
		
		/// 这里需重新设置, 如不设置，将对 @qtp_ins->config.cycle_limited_us 选项产生影响
		iov[i].pkt->recv_tm = ts;

		ch->base.bitset.rd_pending = 0;
		ch->base.total_rcv++;

		if (++i >= size)
			break;
	}
	if(i == 0) {
		ch->base.bitset.rd_pending = 1;
	}

	return i;
}

void
qtp_ch_qeudp_handle_read(qtp_event_context_t *ctx, qtp_event_t *ev)
{
	qtp_ch_handle_read(ctx, ev);
}

void
qtp_ch_qeudp_handle_write(qtp_event_context_t *ctx, qtp_event_t *ev)
{
	qtp_ch_handle_write(ctx, ev);
}

static int
__udp_send(void *ich, qtp_packet_t *pkt, qtp_addr_t *addr)
{
	qtp_channel_qeudp_t *ch = (qtp_channel_qeudp_t*)ich;
	int err, pending;

	pending = 0;

	err = qtp_ch_sendmsg(&ch->base, pkt, addr, &pending);

	if (err == ND_RET_OK || err == ND_RET_IGNORE) {
		/// @pkt->sent_tm: 在qtp_ch_qeudp_send()函数内设置
		// if (*out_pkt) (*out_pkt)->sent_tm = nd_get_ts();
		return 0;
	}
	else if (err == ND_RET_AGAIN)
		return -2;
	else {
		return -1;
	}
}

static void 
__sndthr_dump(qtp_channel_qeudp_t *ch)
{
	nd_uint64_t curr;
	qtp_qech_sndthr_debug_t *d;
	char rate[64];
	d = ch->snd_debug;
	if (!d) return;
	if (!qtp_log_enable(ND_LOG_LV_DUMP)) return;

	curr = nd_get_ts();
	if (curr - d->last_tm < 1000 * 1000) return;

	qtp_rate_to_str(d->io_bytes_persec, rate);

	qtp_log(ND_LOG_LV_DUMP, "__sndthr_dump: rate=%s, ch(fd=%d, p=%p, sk=%d, type=%d), evld=%p\r\n"
		"total: io_cnt=%llu, io_ctrl=%llu, io_bytes=%llu\r\n"
		"persec: cyc(0=%llu, 1=%llu), io_cnt=%llu(call=%llu), io_pending=%llu, wait_cnt=%llu, pkt_acked_cnt=%llu\r\n"
		"queue: size=%u(ch), size2=%u\r\n",
		rate, ch->base.base.idx, ch, ch->base.s, ch->base.type, ch->base.evld,
		d->total_io_cnt, d->total_io_ctrl, d->total_io_bytes,
		d->cyc_cnt0, d->cyc_cnt1, d->io_cnt_persec, d->send_call_tm, d->io_pending_cnt, d->wait_cnt, d->pkt_acked_cnt,
		ch->wr_q.size, ch->wr_q.size2
		);

	d->last_tm = curr;
	d->io_bytes_persec = 0;
	d->io_cnt_persec = 0;
	d->io_pending_cnt = 0;
	d->wait_cnt = 0;
	d->cyc_cnt0 = 0;
	d->cyc_cnt1 = 0;
	d->pkt_acked_cnt = 0;
	d->send_call_tm = 0;
}

static int __do_snd(qtp_channel_qeudp_t *ch)
{
	int err;
	nd_queue_t q;
	nd_uint64_t send_call_tm_begin;

	if (ch->snd_debug) ch->snd_debug->last_tm = nd_get_ts();

	nd_queue_init(&q);

	while (!ch->th_snd.shut_down) {
		qtp_packet_t *pkt;
		nd_queue_t *h;

		if (ch->snd_debug) ch->snd_debug->cyc_cnt0++;
		if (ch->snd_debug) __sndthr_dump(ch);

		while (!nd_queue_is_empty(&q)) {
			if (ch->th_snd.shut_down)
				goto end;

			if (ch->snd_debug) __sndthr_dump(ch);

			nd_assert(ch->wr_q.size2 > 0);
			if (ch->snd_debug) ch->snd_debug->cyc_cnt1++;

			h = nd_queue_head(&q);
			pkt = nd_queue_data(h, qtp_packet_t, queue);
			nd_queue_remove(h);

			ch->wr_q.size2--;

			if (pkt->acked) {
				pkt->wr_locked = 0;
				qtp_packet_destroy(pkt);
				if (ch->snd_debug) ch->snd_debug->pkt_acked_cnt++;
				continue;
			}

			if (ch->snd_debug) send_call_tm_begin = nd_get_ts();
			err = __udp_send(ch, pkt, &pkt->addr);
			if (ch->snd_debug) ch->snd_debug->send_call_tm += nd_get_ts() - send_call_tm_begin;
			if (err == -1) {
				pkt->wr_locked = 0;
				qtp_packet_destroy(pkt);
				qtp_log(ND_LOG_LV_ERROR, "__udp_send error: ch(fd=%d, p=%p, sk=%d, type=%d), evld=%p",
					ch->base.base.idx, ch, ch->base.s, ch->base.type, ch->base.evld);
				goto end;
			}
			if (err == -2) {
				if (ch->snd_debug) ch->snd_debug->io_pending_cnt++;
				ch->wr_q.size2++;
				nd_queue_insert_head(&q, h);
				continue;
			}

			if (ch->snd_debug) {
				ch->snd_debug->total_io_cnt++;
				ch->snd_debug->io_cnt_persec++;
				ch->snd_debug->total_io_bytes += qtp_packet_length(pkt);
				ch->snd_debug->io_bytes_persec += qtp_packet_length(pkt);
				if (!qtp_packet_is_data(pkt))
					ch->snd_debug->total_io_ctrl++;
			}

			pkt->wr_locked = 0;
			qtp_packet_destroy(pkt);
		}
#ifdef	__QTP_QECH_WRQ_NOSPINLOCK__
		nd_mutex_lock(&ch->wr_q.cdt_lock);
		while (nd_queue_is_empty(&ch->wr_q.queue) &&
			!ch->th_snd.shut_down) {
			if (ch->snd_debug) ch->snd_debug->wait_cnt++;
			nd_cond_time_wait(&ch->wr_q.cdt, 10);
		}
		if (!nd_queue_is_empty(&ch->wr_q.queue)) {
			nd_queue_copy(&ch->wr_q.queue, &q);
			ch->wr_q.size2 = ch->wr_q.size;
			ch->wr_q.size = 0;
			if (ch->base.evld->bitset.debug) {
				ch->base.evld->debug_info.qe_wrq_size = 0;
			}
			nd_queue_clear(&ch->wr_q.queue);
		}
		nd_mutex_unlock(&ch->wr_q.cdt_lock);
#else
		if (ch->wr_q.size == 0) {
			nd_mutex_lock(&ch->wr_q.cdt_lock);
			while (ch->wr_q.size == 0 &&
				!ch->th_snd.shut_down) {
				if (ch->snd_debug) ch->snd_debug->wait_cnt++;
				nd_cond_time_wait(&ch->wr_q.cdt, 10);
			}
			nd_mutex_unlock(&ch->wr_q.cdt_lock);
		}

		nd_spinlock_lock(&ch->wr_q.lock);
		if (!nd_queue_is_empty(&ch->wr_q.queue)) {
			nd_assert(ch->wr_q.size > 0);
			nd_queue_copy(&ch->wr_q.queue, &q);
			ch->wr_q.size2 = ch->wr_q.size;
			ch->wr_q.size = 0;	
			if (ch->base.evld->bitset.debug) {
				ch->base.evld->debug_info.qe_wrq_size = 0;
			}
			nd_queue_clear(&ch->wr_q.queue);
		}
		nd_spinlock_unlock(&ch->wr_q.lock);
#endif
		//if (ch->base.bitset.wr_pending)
			ch->base.evld->fp->wakeup(ch->base.evld);
	}

end:
	while (!nd_queue_is_empty(&q)) {
		qtp_packet_t *pkt;
		nd_queue_t *h;
		h = nd_queue_head(&q);
		pkt = nd_queue_data(h, qtp_packet_t, queue);
		nd_queue_remove(h);
		pkt->wr_locked = 0;
		qtp_packet_destroy(pkt);
	}

	return 0;
}

#ifdef __ND_HAS_OS_IO_XMMSG

static int
__udp_send_xmmsg(nd_queue_t *q, qtp_channel_qeudp_t *ch, qtp_packet_iov_t *iov_pkt, int *iov_pkt_cnt, int flag)
{
	int err, pending, iov_cnt;
	nd_queue_t *h;
	qtp_packet_t *pkt;

	pending = 0;
	iov_cnt = *iov_pkt_cnt;

	while (!nd_queue_is_empty(q) && iov_cnt < g_qtp_global->config.xmmsg_snd_size) {
		h = nd_queue_head(q);
		pkt = nd_queue_data(h, qtp_packet_t, queue);
		nd_queue_remove(h);
		nd_assert(ch->wr_q.size2 > 0);
		ch->wr_q.size2--;
		if (pkt->acked) {
			qtp_packet_destroy(pkt);
			if (ch->snd_debug) ch->snd_debug->pkt_acked_cnt++;
			continue;
		}

		ch->base.xmm_snd->pkts[iov_cnt].pkt = pkt;
		iov_cnt++;
	}

	*iov_pkt_cnt = iov_cnt;

	if (iov_cnt == 0)
		return -5;

	if (ch->snd_debug) ch->snd_debug->cyc_cnt1++;

	err = qtp_ch_sendmmsg((qtp_channel_t *)ch, ch->base.xmm_snd->pkts, iov_cnt, 0, &pending);

	if (err > 0) {
		qtp_packet_t *tmp_pkt;
		int k, i;
		for (k = 0; k < err; k++) {
			tmp_pkt = ch->base.xmm_snd->pkts[k].pkt;
			if (ch->snd_debug) {
				ch->snd_debug->total_io_cnt++;
				ch->snd_debug->io_cnt_persec++;
				ch->snd_debug->total_io_bytes += qtp_packet_length(tmp_pkt);
				ch->snd_debug->io_bytes_persec += qtp_packet_length(tmp_pkt);
				if (!qtp_packet_is_data(tmp_pkt))
					ch->snd_debug->total_io_ctrl++;
			}
			if (ch->base.evld->bitset.debug) {
				ch->base.evld->debug_info.io_snd++;
				if (!qtp_packet_is_data(tmp_pkt))
					ch->base.evld->debug_info.io_snd_ctrl++;
			}
			tmp_pkt->wr_locked = 0;
			qtp_packet_destroy(tmp_pkt);
		}
		for (i = 0, k = err; k < iov_cnt; k++, i++) {
			ch->base.xmm_snd->pkts[i].pkt = ch->base.xmm_snd->pkts[k].pkt;
		}

		*iov_pkt_cnt = iov_cnt - err;
	}
	else if (err != -1) {
		if (ch->snd_debug) ch->snd_debug->io_pending_cnt++;
	}
	
	return err;
}

#if 0
#include "qtp_api.h"
static int
__test_udp_send_xmmsg(qtp_channel_qeudp_t *ch)
{
	int err, pending, iov_cnt, i;
	nd_queue_t *h;
	qtp_packet_t *pkt;
	qtp_addr_t addr;
	nd_uint64_t cnt, begin_ts, ts;
	int user_xxmsg;

	user_xxmsg = 1;
	pending = 0;
	cnt = 0;
	iov_cnt = g_qtp_global->config.xmmsg_snd_size;

	printf("enter %s, user_xxmsg=%d, xmmsg_snd_size=%d\n", 
		user_xxmsg ? "sendmmsg" : "sendto", 
		user_xxmsg, iov_cnt);

	qtpapi_make_ipaddr(&addr, "127.0.0.1", 5000, 0);

	for (i = 0; i < iov_cnt; i++) {
		ch->base.xmm_snd->pkts[i].pkt = qtp_packet_create(300);
		qtp_packet_add_wr_pos(ch->base.xmm_snd->pkts[i].pkt, 300);
		
		memcpy(&ch->base.xmm_snd->pkts[i].pkt->addr, &addr, sizeof(addr));
	}

	begin_ts = nd_get_ts();

	while(1) {
		if (user_xxmsg) {
			err = qtp_ch_sendmmsg((qtp_channel_t *)ch, ch->base.xmm_snd->pkts, iov_cnt, 0, &pending);
			if (err > 0) {
				ch->base.evld->debug_info.io_snd += err;
				cnt += err;
			}
		}
		else {
			err = qtp_socket_udp_send(ch->base.s, 
				ch->base.xmm_snd->pkts[0].pkt->data, 
				qtp_packet_length(ch->base.xmm_snd->pkts[0].pkt),
				(struct sockaddr*)&addr,
				addr.len);
			if (err > 0) {
				ch->base.evld->debug_info.io_snd += 1;
				cnt += 1;
			}
		}
		
		if (cnt >= 500*10000) {
			ts = nd_get_ts();
			printf("%s: rate=%llu pps, cnt = %llu, msec=%llu\n", 
				user_xxmsg ? "sendmmsg" : "sendto",
				(cnt * 1000*1000) / (ts - begin_ts),
				cnt, (ts - begin_ts) / 1000);

			nd_sleep(50);
			cnt = 0;
			begin_ts = nd_get_ts();
		}
	}

	return err;
}
#endif

static int __do_snd_xmmsg(qtp_channel_qeudp_t *ch)
{
	int err, io_pending, iov_cnt, i;
	nd_uint64_t send_call_tm_begin;
	nd_queue_t q;

	iov_cnt = 0;
	nd_queue_init(&q);

	if (ch->snd_debug) ch->snd_debug->last_tm = nd_get_ts();

	/// qevent模式, 发送地址总在@pkt->addr
	ch->base.xmm_snd->pkts->addr_in_pkt = 1;

	while (!ch->th_snd.shut_down) {
		qtp_packet_t *pkt;
		nd_queue_t *h;

		if (ch->snd_debug) ch->snd_debug->cyc_cnt0++;
		if (ch->snd_debug) __sndthr_dump(ch);

		if (ch->snd_debug) send_call_tm_begin = nd_get_ts();
		err = __udp_send_xmmsg(&q, ch, ch->base.xmm_snd->pkts, &iov_cnt, 0);
		if (ch->snd_debug) ch->snd_debug->send_call_tm += nd_get_ts() - send_call_tm_begin;

		if (err == -1) {
			qtp_log(ND_LOG_LV_ERROR, "__udp_send_xmmsg error: ch(fd=%d, p=%p, sk=%d, type=%d), evld=%p",
				ch->base.base.idx, ch, ch->base.s, ch->base.type, ch->base.evld);
			goto end;
		}
		if (err != -5) continue;

#ifdef	__QTP_QECH_WRQ_NOSPINLOCK__
		nd_mutex_lock(&ch->wr_q.cdt_lock);
		while (nd_queue_is_empty(&ch->wr_q.queue) &&
			!ch->th_snd.shut_down) {
			if (ch->snd_debug) ch->snd_debug->wait_cnt++;
			nd_cond_time_wait(&ch->wr_q.cdt, 10);
		}
		if (!nd_queue_is_empty(&ch->wr_q.queue)) {
			nd_queue_copy(&ch->wr_q.queue, &q);
			ch->wr_q.size2 = ch->wr_q.size;
			ch->wr_q.size = 0;
			if (ch->base.evld->bitset.debug) {
				ch->base.evld->debug_info.qe_wrq_size = 0;
			}
			nd_queue_clear(&ch->wr_q.queue);
		}
		nd_mutex_unlock(&ch->wr_q.cdt_lock);
#else
		if (ch->wr_q.size == 0) {
			nd_mutex_lock(&ch->wr_q.cdt_lock);
			while (ch->wr_q.size == 0 &&
				!ch->th_snd.shut_down) {
				if (ch->snd_debug) ch->snd_debug->wait_cnt++;
				nd_cond_time_wait(&ch->wr_q.cdt, 10);
			}
			nd_mutex_unlock(&ch->wr_q.cdt_lock);
		}

		nd_spinlock_lock(&ch->wr_q.lock);
		if (!nd_queue_is_empty(&ch->wr_q.queue)) {
			nd_queue_copy(&ch->wr_q.queue, &q);
			ch->wr_q.size2 = ch->wr_q.size;
			ch->wr_q.size = 0;
			if (ch->base.evld->bitset.debug) {
				ch->base.evld->debug_info.qe_wrq_size = 0;
			}
			nd_queue_clear(&ch->wr_q.queue);
		}
		nd_spinlock_unlock(&ch->wr_q.lock);
#endif
		//if (ch->base.bitset.wr_pending)
			ch->base.evld->fp->wakeup(ch->base.evld);
	}

end:
	while (!nd_queue_is_empty(&q)) {
		qtp_packet_t *pkt;
		nd_queue_t *h;
		h = nd_queue_head(&q);
		pkt = nd_queue_data(h, qtp_packet_t, queue);
		nd_queue_remove(h);
		pkt->wr_locked = 0;
		qtp_packet_destroy(pkt);
	}

	for (i = 0; i < iov_cnt; i++) {
		ch->base.xmm_snd->pkts[i].pkt->wr_locked = 0;
		qtp_packet_destroy(ch->base.xmm_snd->pkts[i].pkt);
	}

	return 0;
}

#endif /// __ND_HAS_OS_IO_XMMSG

static int ND_THREAD_CALL_PRO __snd_thread(void *p)
{
	qtp_channel_qeudp_t *ch = (qtp_channel_qeudp_t *)p;

	qtp_log(ND_LOG_LV_TRACE, "enter __snd_thread: ch(fd=%d, p=%p, sk=%d, type=%d), evld=%p", 
		ch->base.base.idx, ch, ch->base.s, ch->base.type, ch->base.evld);
	if (g_qtp_global->config.thread_start_cb)
		g_qtp_global->config.thread_start_cb(0);

#ifdef __ND_HAS_OS_IO_XMMSG
	if (g_qtp_global->config.enable_xmmsg)
		__do_snd_xmmsg(ch);
	else
		__do_snd(ch);
#else
	__do_snd(ch);
#endif

	qtp_log(ND_LOG_LV_TRACE, "leave __snd_thread: ch(fd=%d, p=%p, sk=%d, type=%d), evld=%p", 
		ch->base.base.idx, ch, ch->base.s, ch->base.type, ch->base.evld);

	if (g_qtp_global->config.thread_exit_cb)
		g_qtp_global->config.thread_exit_cb(0);

	return 0;
}

static int
__udp_recv(void *ich, qtp_packet_t **out_pkt, qtp_addr_t *addr)
{
	qtp_channel_qeudp_t *ch = (qtp_channel_qeudp_t*)ich;
	int err, pending;

	*out_pkt = NULL;
	pending = 0;
	err = qtp_ch_recvmsg((qtp_channel_t *)ch, out_pkt, addr, &pending);

	if (pending) {
		if (ch->rcv_debug) ch->rcv_debug->io_pending_cnt++;
	}

	if (err == ND_RET_OK || err == ND_RET_IGNORE) {
		/// @pkt->recv_tm: qtp_ch_qeudp_recv()函数内设置
		// if (*out_pkt) (*out_pkt)->recv_tm = nd_get_ts();
		return 0;
	}
	else if (err == ND_RET_AGAIN)
		return -2;
	else
		return -1;
}

static void
__rcvthr_dump(qtp_channel_qeudp_t *ch)
{
	nd_uint64_t curr;
	qtp_qech_rcvthr_debug_t *d;
	char rate[64];
	d = ch->rcv_debug;
	if (!d) return;
	if (!qtp_log_enable(ND_LOG_LV_DUMP)) return;

	curr = nd_get_ts();
	if (curr - d->last_tm < 1000 * 1000) return;

	qtp_rate_to_str(d->io_bytes_persec, rate);

	qtp_log(ND_LOG_LV_DUMP, "__rcvthr_dump: rate=%s, ch(fd=%d, p=%p, sk=%d, type=%d), evld=%p, acq(size=%u, listen=%d, close=%d)\r\n"
		"total: io_cnt=%llu, io_ctrl=%llu, io_bytes=%llu\r\n"
		"persec: cyc(0=%llu, 1=%llu), io_cnt=%llu, io_pending=%llu, wait_cnt=%llu\r\n"
		"queue: size=%u(ch), size2=%u\r\n",
		rate, ch->base.base.idx, ch, ch->base.s, ch->base.type, ch->base.evld, ch->base.accept_lst.size, ch->base.bitset.listen_enable ? 1 : 0, ch->base.bitset.closed ? 1 : 0,
		d->total_io_cnt, d->total_io_ctrl, d->total_io_bytes,
		d->cyc_cnt0, d->cyc_cnt1, d->io_cnt_persec, d->io_pending_cnt, d->wait_cnt,
		ch->rd_q.size, ch->rd_q.size2
		);

	d->last_tm = curr;
	d->io_bytes_persec = 0;
	d->io_cnt_persec = 0;
	d->io_pending_cnt = 0;
	d->wait_cnt = 0;
	d->cyc_cnt0 = 0;
	d->cyc_cnt1 = 0;
}

static int __do_rcv_msg(qtp_channel_qeudp_t *ch)
{
	int err, need_wakeup;
	qtp_addr_t addr;
	nd_queue_t *q;

	while (!ch->th_rcv.shut_down) {
		qtp_packet_t *pkt = NULL;

		if (ch->rcv_debug) ch->rcv_debug->cyc_cnt0++;
		if (ch->rcv_debug) __rcvthr_dump(ch);

		err = __udp_recv(ch, &pkt, &addr);
		if (err == -1) {
			qtp_log(ND_LOG_LV_ERROR, "__udp_recv error: ch(fd=%d, p=%p, sk=%d, type=%d), evld=%p",
				ch->base.base.idx, ch, ch->base.s, ch->base.type, ch->base.evld);
			goto end;
		}
		if (err == -2 || !pkt) {
			continue;
		}

		if (ch->rcv_debug) {
			ch->rcv_debug->total_io_cnt++;
			ch->rcv_debug->io_cnt_persec++;
			ch->rcv_debug->total_io_bytes += qtp_packet_length(pkt);
			ch->rcv_debug->io_bytes_persec += qtp_packet_length(pkt);
			if (!qtp_packet_unparse_check_is_data(pkt->data, qtp_packet_length(pkt)))
				ch->rcv_debug->total_io_ctrl++;
		}

		if (ch->rdq_highwater > 0 && ch->rd_q.size2 > ch->rdq_highwater) {
			if (ch->base.evld->bitset.debug) {
				ch->base.evld->debug_info.qe_io_rcv_drop++;
			}
			qtp_packet_destroy(pkt);
			continue;
		}
		memcpy(&pkt->addr, &addr, sizeof(qtp_addr_t));
		pkt->org_recv_tm = nd_get_ts();
		need_wakeup = 1;

		nd_spinlock_lock(&ch->rd_q.lock);
		q = &ch->rd_q.queue2;
		if (!nd_queue_is_empty(q))
			need_wakeup = 0;

		nd_queue_insert_tail(q, &pkt->queue);
		ch->rd_q.size2++;
		if (ch->base.evld->bitset.debug) {
			ch->base.evld->debug_info.qe_rdq_size2++;
		}
		nd_spinlock_unlock(&ch->rd_q.lock);

		//if (need_wakeup || ch->base.bitset.rd_pending)
			ch->base.evld->fp->wakeup(ch->base.evld);
	}

end:
	return 0;
}

#ifdef __ND_HAS_OS_IO_XMMSG

#if 0
static void __test_rcv_xmmsg(qtp_channel_qeudp_t *ch)
{
	int err, pending, i, user_xxmsg;

	user_xxmsg = 1;
	ch->base.xmm_rcv->pkts->addr_in_pkt = 1;

	printf("enter %s, user_xxmsg=%d, xmmsg_rcv_size=%d\n", 
		user_xxmsg ? "recvmmsg" : "recvfrom", user_xxmsg,
		g_qtp_global->config.xmmsg_rcv_size);

	if (user_xxmsg) {
		nd_uint64_t begin_ts, ts, cnt;
		cnt = 0;
		begin_ts = nd_get_ts();

		while (1) {
			err = qtp_ch_recvmmsg((qtp_channel_t *)ch, ch->base.xmm_rcv->pkts, g_qtp_global->config.xmmsg_rcv_size, 1000, MSG_WAITFORONE, &pending);

			if (err > 0) {
				cnt += err;
			}

			if (cnt >= 500*10000) {
				ts = nd_get_ts();
				printf("recvmmsg: rate=%llu pps, cnt = %llu, msec=%llu\n", 
					(cnt * 1000*1000) / (ts - begin_ts),
					cnt, (ts - begin_ts) / 1000);

				cnt = 0;
				begin_ts = nd_get_ts();
			}
		}
	}
	else {
		nd_uint64_t begin_ts, ts, cnt;
		char buf[2048];
		qtp_addr_t addr;

		cnt = 0;
		addr.len = sizeof(struct sockaddr_in);
		begin_ts = nd_get_ts();

		while(1) {
			err = qtp_socket_udp_recv(ch->base.s, buf, 2048, (struct sockaddr*)&addr, &addr.len);

			if (err > 0) {
				ch->base.evld->debug_info.io_rcv += 1;
				cnt += 1;
			}

			if (cnt >= 500*10000) {
				ts = nd_get_ts();
				printf("recvfrom: rate=%llu pps, cnt = %llu, msec=%llu\n", 
					(cnt * 1000*1000) / (ts - begin_ts),
					cnt, (ts - begin_ts) / 1000);

				cnt = 0;
				begin_ts = nd_get_ts();
			}
		}
	}
}
#endif

static int __do_rcv_xmmsg(qtp_channel_qeudp_t *ch)
{
	int err, need_wakeup, pending, i, drop;
	qtp_addr_t addr;
	nd_queue_t *q;

	/// qevent模式, 接收地址总是保存在@pkt->addr
	ch->base.xmm_rcv->pkts->addr_in_pkt = 1;

	while (!ch->th_rcv.shut_down) {
		if (ch->rcv_debug) ch->rcv_debug->cyc_cnt0++;
		if (ch->rcv_debug) __rcvthr_dump(ch);

		pending = 0;
		err = qtp_ch_recvmmsg((qtp_channel_t *)ch, ch->base.xmm_rcv->pkts, g_qtp_global->config.xmmsg_rcv_size, 1000, MSG_WAITFORONE, &pending);
		if (pending) {
			if (ch->rcv_debug) ch->rcv_debug->io_pending_cnt++;
		}
		if (err == -1) goto end;
		if (err < 0) continue;

		if (ch->rdq_highwater > 0 && ch->rd_q.size2 > ch->rdq_highwater)
			drop = 1;
		else
			drop = 0;

		if (drop) {
			for (i = 0; i < err; i++) {
				if (ch->base.evld->bitset.debug) {
					ch->base.evld->debug_info.qe_io_rcv_drop++;
				}
				qtp_packet_destroy(ch->base.xmm_rcv->pkts[i].pkt);
			}
		}
		else {
			nd_uint64_t curr_ts;
			need_wakeup = 1;
			curr_ts = nd_get_ts();

			nd_spinlock_lock(&ch->rd_q.lock);
			q = &ch->rd_q.queue2;
			if (!nd_queue_is_empty(q))
				need_wakeup = 0;

			for (i = 0; i < err; i++) {
				ch->base.xmm_rcv->pkts[i].pkt->org_recv_tm = curr_ts;
				nd_queue_insert_tail(q, &ch->base.xmm_rcv->pkts[i].pkt->queue);
				ch->rd_q.size2++;
				if (ch->base.evld->bitset.debug) {
					ch->base.evld->debug_info.qe_rdq_size2++;
				}
				if (ch->rcv_debug) {
					ch->rcv_debug->total_io_cnt++;
					ch->rcv_debug->io_cnt_persec++;
					ch->rcv_debug->total_io_bytes += qtp_packet_length(ch->base.xmm_rcv->pkts[i].pkt);
					ch->rcv_debug->io_bytes_persec += qtp_packet_length(ch->base.xmm_rcv->pkts[i].pkt);
					if (!qtp_packet_unparse_check_is_data(ch->base.xmm_rcv->pkts[i].pkt->data, qtp_packet_length(ch->base.xmm_rcv->pkts[i].pkt)))
						ch->rcv_debug->total_io_ctrl++;
				}
			}
			nd_spinlock_unlock(&ch->rd_q.lock);

			//if (need_wakeup || ch->base.bitset.rd_pending)
				ch->base.evld->fp->wakeup(ch->base.evld);
		}	
	}

end:
	return 0;
}
#endif /// __ND_HAS_OS_IO_XMMSG

static int ND_THREAD_CALL_PRO __rcv_thread(void *p)
{
	qtp_channel_qeudp_t *ch = (qtp_channel_qeudp_t *)p;

	qtp_log(ND_LOG_LV_TRACE, "enter __rcv_thread: ch(fd=%d, p=%p, sk=%d, type=%d), evld=%p",
		ch->base.base.idx, ch, ch->base.s, ch->base.type, ch->base.evld);

	if (g_qtp_global->config.thread_start_cb)
		g_qtp_global->config.thread_start_cb(0);

#ifdef __ND_HAS_OS_IO_XMMSG
	if (g_qtp_global->config.enable_xmmsg)
		__do_rcv_xmmsg(ch);
	else
		__do_rcv_msg(ch);
#else
	__do_rcv_msg(ch);
#endif

	qtp_log(ND_LOG_LV_TRACE, "leave __rcv_thread: ch(fd=%d, p=%p, sk=%d, type=%d), evld=%p",
		ch->base.base.idx, ch, ch->base.s, ch->base.type, ch->base.evld);

	if (g_qtp_global->config.thread_exit_cb)
		g_qtp_global->config.thread_exit_cb(0);

	return 0;
}
