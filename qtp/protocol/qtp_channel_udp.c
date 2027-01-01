#include "qtp_pre_build.h"
#include "qtp_channel_udp.h"
#include "qtp_endpoint.h"
#include "qtp_alloc.h"
#include "qtp_log.h"
#include "qtp_socket_udp.h"
#include "qtp_evld.h"
#include "qtp_ins.h"
#include "qtp_tools.h"

static qtp_ch_fp_t __st_udp_ch_fp__ = {
	/// add_ep_event
	&qtp_ch_udp_add_ep_event,
	/// del_ep_event
	&qtp_ch_udp_del_ep_event,
	/// bind_ep
	&qtp_ch_udp_bind_ep,
	/// unbind_ep
	&qtp_ch_udp_unbind_ep,
	/// send
	&qtp_ch_udp_send,
	/// recv
	&qtp_ch_udp_recv,
	/// close
	&qtp_ch_udp_close,
	/// destroy
	&qtp_ch_udp_destroy,
	/// qevent模式
	&qtp_ch_udp_qevent_ready,
	/// recvv
	NULL
};

static ND_INLINE int
__set_sk_opt(qtp_channel_udp_t *ch)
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

	/// 设为非阻塞模式
	qtp_socket_udp_set_noblock(ch->base.s, 1);
	return 1;
}

static int
__init(void *ich, qtp_evld_t *evld, int af, qtp_addr_t *local_addr, int fd)
{
	qtp_channel_udp_t *ch = (qtp_channel_udp_t*)ich;

	ch->base.fp = &__st_udp_ch_fp__;
	ch->base.protocol = EQTP_PROTOCOL_IP;
	ch->base.af_inet = af;

	if (0 != qtp_ch_init((qtp_channel_t*)ch, evld)) {
		return -1;
	}

	ch->base.rd_ev.ch = &ch->base;
	ch->base.rd_ev.handle_event = &qtp_ch_udp_handle_read;
	ch->base.wr_ev.ch = &ch->base;
	ch->base.wr_ev.handle_event = &qtp_ch_udp_handle_write;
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

	return 0;
}

static void
__uninit(void *ich)
{
	qtp_channel_udp_t *ch = (qtp_channel_udp_t*)ich;
	qtp_socket_udp_close2(&ch->base.s);
	
	qtp_ch_uninit((qtp_channel_t*)ch);
}

qtp_channel_udp_t*
qtp_ch_udp_create(struct qtp_evld_s *evld, int af, qtp_addr_t *local_addr, qtp_ch_param_t *param)
{
	qtp_channel_udp_t *ch;
	ch = qtp_calloc(sizeof(qtp_channel_udp_t));
	if (!ch)
		return NULL;

	ch->base.type = EQTP_CH_TYPE_UDP;
	if (0 != __init(ch, evld, af, local_addr, param ? param->os_socket : -1)) {
		qtp_free(ch);
		return NULL;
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
qtp_ch_udp_destroy(void *ich)
{
	qtp_channel_udp_t *ch = (qtp_channel_udp_t*)ich;
	if (ch) {
		__uninit(ch);
		qtp_free(ch);
	}
}

void
qtp_ch_udp_close(void *ich)
{
	qtp_channel_udp_t *ch = (qtp_channel_udp_t*)ich;

	if (!ch->base.bitset.closed) {
		ch->base.bitset.closed = 1;
		if (ch->base.handle_before_close_cb) {
			ch->base.handle_before_close_cb(ch->base.base.idx, (int)ch->base.s);
		}
		/// wakeup accept
		qtp_acq_broadcast(&ch->base.accept_lst);
		/// close socket
		qtp_socket_udp_close2(&ch->base.s);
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
qtp_ch_udp_add_ep_event(void *ich, struct qtp_endpoint_s *ep, int ev)
{
	return qtp_ch_add_ep_event(ich, ep, ev);
}

void
qtp_ch_udp_del_ep_event(void *ich, struct qtp_endpoint_s *ep, int ev)
{
	qtp_ch_del_ep_event(ich, ep, ev);
}

int
qtp_ch_udp_bind_ep(void *ich, struct qtp_endpoint_s *ep)
{
	return qtp_ch_bind_ep(ich, ep);
}

void
qtp_ch_udp_unbind_ep(void *ich, struct qtp_endpoint_s *ep)
{
	qtp_channel_udp_t *ch = (qtp_channel_udp_t*)ich;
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

int
qtp_ch_udp_send(void *ich, qtp_packet_t *pkt, qtp_addr_t *addr)
{
	qtp_channel_udp_t *ch = (qtp_channel_udp_t*)ich;
	int err, pending;

	pending = 0;
	err = qtp_ch_sendmsg((qtp_channel_t *)ch, pkt, addr, &pending);

	ch->base.bitset.wr_pending = pending ? 1 : 0;

	if (err == ND_RET_OK || err == ND_RET_IGNORE) {
		ch->base.total_snd++;
		pkt->sent_tm = nd_get_ts();
		return 0;
	}
	else if (err == ND_RET_AGAIN)
		return -2;
	else
		return -1;
}

int
qtp_ch_udp_recv(void *ich, qtp_packet_t **out_pkt, qtp_addr_t *addr)
{
	qtp_channel_udp_t *ch = (qtp_channel_udp_t*)ich;
	int err, pending;

	*out_pkt = NULL;
	pending = 0;
	err = qtp_ch_recvmsg((qtp_channel_t *)ch, out_pkt, addr, &pending);

	ch->base.bitset.rd_pending = pending ? 1 : 0;

	if (err == ND_RET_OK || err == ND_RET_IGNORE) {
		ch->base.total_rcv++;
		if (*out_pkt) (*out_pkt)->recv_tm = nd_get_ts();
		return 0;
	}
	else if (err == ND_RET_AGAIN)
		return -2;
	else
		return -1;
}

void
qtp_ch_udp_handle_read(qtp_event_context_t *ctx, qtp_event_t *ev)
{
	qtp_ch_handle_read(ctx, ev);	
}

void
qtp_ch_udp_handle_write(qtp_event_context_t *ctx, qtp_event_t *ev)
{
	qtp_ch_handle_write(ctx, ev);
}

nd_bool_t
qtp_ch_udp_qevent_ready(void *ich, int ev)
{
	return 0;
}
