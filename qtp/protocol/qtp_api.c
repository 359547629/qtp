#include "qtp_pre_build.h"
#include "qtp_api.h"
#include "qtp_global.h"
#include "qtp_alloc.h"
#include "qtp_log.h"
#include "qtp_endpoint.h"
#include "qtp_channel_udp.h"
#include "qtp_channel_qeudp.h"
#include "qtp_ins_xudp.h"
#include "qtp_epid.h"
#include "qtp_evld.h"
#include "qtp_event.h"
#include "qtp_notify.h"
#include "qtp_tools.h"
#include "qtp_xpoll.h"

#ifdef __ND_WIN32__
#pragma warning(disable:4996)
#endif

/// env

QTPAPI int
qtpapi_env_init(qtp_global_config_t *config, const char *param)
{
	if (!config) {
		return -1;
	}
	return qtp_global_init(config, param);
}

QTPAPI void
qtpapi_env_uninit()
{
	qtp_global_uninit();
}

/// tools
QTPAPI int
qtpapi_make_ipaddr(qtp_addr_t *out, const char *host, int port, int ipv6)
{
	char buf[32];
	sprintf(buf, "%d", port);
	if (ipv6) {
		struct sockaddr_in6 sa;
		memset(&sa, 0, sizeof(sa));
		if (0 != qtp_get_inetaddr_info(host, buf, (struct sockaddr*)&sa, ipv6))
			return -1;

		memcpy(out->buf, &sa, sizeof(sa));
		out->len = sizeof(sa);
		return 0;
	}
	else {
		struct sockaddr_in sa;
		memset(&sa, 0, sizeof(sa));
		if (0 != qtp_get_inetaddr_info(host, buf, (struct sockaddr*)&sa, ipv6))
			return -1;

		memcpy(out->buf, &sa, sizeof(sa));
		out->len = sizeof(sa);
		return 0;
	}
}

QTPAPI int
qtpapi_ipaddr_to_str(char* buf, const qtp_addr_t *addr)
{
	return qtp_addr_to_str(buf, addr);
}

QTPAPI int
qtpapi_make_epid(char *out_epid)
{
	return qtp_epid_gen(out_epid);
}

QTPAPI int
qtpapi_epid_to_str(const char *epid, char *str_buf)
{
	qtp_epid_tostr(epid, str_buf);
	return 0;
}

/// ins

QTPAPI QTP_INS
qtpapi_ins_create(qtp_ins_config_t *cfg)
{
	qtp_ins_t *ins;
	ins = NULL;

	if (!cfg) {
		return NULL;
	}

	if (cfg->protocol == EQTP_PROTOCOL_IP) {
		ins = (qtp_ins_t*)qtp_ins_xudp_create(cfg);
	}
	else {
		qtp_log(ND_LOG_LV_ERROR, "[qtpapi_ins_create()] unsupported protocol: %d",
			cfg->protocol);
	}

	if (!ins)
		return NULL;

	if (cfg->bind) {
		qtp_global_bind_ins((qtp_ins_t*)ins);
	}
	ins->fp->start(ins);
	
	return ins;
}

QTPAPI void
qtpapi_ins_stop(QTP_INS hins)
{
	qtp_ins_t *ins;
	ins = (qtp_ins_t*)hins;

	ins->fp->stop(ins);
}

QTPAPI void
qtpapi_ins_wait(QTP_INS hins)
{
	qtp_ins_t *ins;
	ins = (qtp_ins_t*)hins;

	ins->fp->wait(ins);
}

QTPAPI void
qtpapi_ins_destroy(QTP_INS hins)
{
	qtp_ins_t *ins;
	ins = (qtp_ins_t*)hins;

	ins->fp->destroy(ins);
}

/// udp channel

QTPAPI QTP_FD
qtpapi_ch_create(QTP_INS hins, EQTP_CH_TYPE ch_type, qtp_addr_t *local_addr, qtp_ch_param_t *param)
{
	qtp_channel_t *ch;
	qtp_ins_t *ins;
	int af_inet;
	ins = (qtp_ins_t*)hins;
	ch = NULL;

	if (param)
		af_inet = param->ipv6 ? AF_INET6 : AF_INET;
	else
		af_inet = AF_INET;
	
	if (ch_type == EQTP_CH_TYPE_UDP) {
		if (ins->evld->model == EQTP_EVLD_MODEL_SELECT) {
			ch = (qtp_channel_t*)qtp_ch_udp_create(ins->evld, af_inet, local_addr, param);
		}
		else {
			qtp_log(ND_LOG_LV_ERROR, "[qtpapi_ch_create()] invalid param: ch_type=%d, evld_mode=%d",
				ch_type, ins->evld->model);
			nd_assert(0);
		}
	}
	else if (ch_type == EQTP_CH_TYPE_QEUDP) {
		if (ins->evld->model == EQTP_EVLD_MODEL_QEVENT) {
			ch = (qtp_channel_t*)qtp_ch_qeudp_create(ins->evld, af_inet, local_addr, param);
		}
		else {
			qtp_log(ND_LOG_LV_ERROR, "[qtpapi_ch_create()] invalid param: ch_type=%d, evld_mode=%d",
				ch_type, ins->evld->model);
			nd_assert(0);
		}
	}
	else {
		qtp_log(ND_LOG_LV_ERROR, "[qtpapi_ch_create()] unsupported ch_type: %d",
			ch_type);
		nd_assert(0);
	}
	
	if (!ch)
		return -1;

	ch->bitset.user_hold = 1;
	return ch->base.idx;
}

/// channel

QTPAPI void
qtpapi_ch_shutdown(QTP_FD ch_fd)
{
	qtp_channel_t *ch;
	ch = (qtp_channel_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ch_fd);;
	if (!ch)
		return;

	ch->evld->fp->locked_post_event(ch->evld,
		EQTP_LOCKED_MSG_CH_SHUTDOWN, ch, 0, NULL);
}

QTPAPI void
qtpapi_ch_close(QTP_FD ch_fd)
{
	qtp_channel_t *ch;
	ch = (qtp_channel_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ch_fd);;
	if (!ch)
		return;

	ch->evld->fp->locked_post_event(ch->evld,
		EQTP_LOCKED_MSG_CH_CLOSE, ch, 0, NULL);
}

QTPAPI int
qtpapi_ch_setopt(QTP_FD ch_fd, int opt_name, void *opt_val, int opt_len)
{
	qtp_channel_t *ch;
	ch = (qtp_channel_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ch_fd);;
	if (!ch)
		return -1;

	switch (opt_name) 
	{
	case EQTP_CH_OPT_NAME_MSS:
		{
			int val = *((int*)opt_val);
			val = nd_bound(val, 128, QTP_MAX_MSS_SIZE);
			ch->ep_mss = val;
			return 0;
		}
		break;
	case EQTP_CH_OPT_NAME_BACKLOG:
		{
			int val = *((int*)opt_val);
			ch->accept_lst.backlog = val;
			return 0;
		}
		break;
	case EQTP_CH_OPT_NAME_MAX_SND_BUFSIZE:
		{
			int val = *((int*)opt_val);
			val = nd_bound(val, QTP_EP_MIN_SND_BUFSIZE, QTP_EP_MAX_SND_BUFSIZE);
			ch->max_snd_buf_size = val;
			return 0;
		}
		break;
	case EQTP_CH_OPT_NAME_MAX_RCV_BUFSIZE:
		{
			int val = *((int*)opt_val);
			val = nd_bound(val, QTP_EP_MIN_RCV_BUFSIZE, QTP_EP_MAX_RCV_BUFSIZE);
			ch->max_rcv_buf_size = val;
			return 0;
		}
		break;
	case EQTP_CH_OPT_NAME_CALLBACK_LIST:
		{
			if (opt_len == sizeof(qtp_callback_list_t)){
				qtp_callback_list_t *cl = (qtp_callback_list_t*)opt_val;
				if (cl){
					ch->handle_before_send_cb = cl->handle_before_send_cb;
					ch->handle_after_recv_cb = cl->handle_after_recv_cb;
					ch->handle_before_close_cb = cl->handle_before_close_cb;
					ch->handle_refresh_cb = cl->handle_refresh_cb;
					ch->handle_quit_cb = cl->handle_quit_cb;
				}
				else{
					ch->handle_before_send_cb = NULL;
					ch->handle_after_recv_cb = NULL;
					ch->handle_before_close_cb = NULL;
					ch->handle_refresh_cb = NULL;
					ch->handle_quit_cb = NULL;
				}
				ch->evld->fp->locked_post_event(ch->evld,
					EQTP_LOCKED_MSG_CH_SET_REFRESH_TIMER, ch, 0, NULL);

				return 0;
			}
		}
		break;
	case EQTP_CH_OPT_NAME_CB_BEFORE_SND:
		{
			if (opt_len == sizeof(void*)) {
				ch->handle_before_send_cb = opt_val;
				return 0;
			}
		}
		break;
	case EQTP_CH_OPT_NAME_CB_AFTER_RCV:
		{
			if (opt_len == sizeof(void*)) {
				ch->handle_after_recv_cb = opt_val;
				return 0;
			}
		}
		break;
	case EQTP_CH_OPT_NAME_CB_BEFORE_CLOSE:
		{
			if (opt_len == sizeof(void*)) {
				ch->handle_before_close_cb = opt_val;
				return 0;
			}
		}
		break;
	case EQTP_CH_OPT_NAME_CB_REFRESH:
		{
			if (opt_len == sizeof(void*)) {
				ch->handle_refresh_cb = opt_val;
				ch->evld->fp->locked_post_event(ch->evld,
					EQTP_LOCKED_MSG_CH_SET_REFRESH_TIMER, ch, 0, NULL);

				return 0;
			}
		}
		break;
	case EQTP_CH_OPT_NAME_CB_QUIT:
		{
			if (opt_len == sizeof(void*)) {
				ch->handle_quit_cb = opt_val;
				return 0;
			}
		}
		break;
	case EQTP_CH_OPT_NAME_USER_DATA:
		{
			if (opt_len == sizeof(void*)) {
				ch->user_data = opt_val;
				return 0;
			}
		}
		break;
	}

	return -1;
}

QTPAPI int
qtpapi_ch_getopt(QTP_FD ch_fd, int opt_name, void *opt_val, int *opt_len)
{
	qtp_channel_t *ch;
	ch = (qtp_channel_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ch_fd);;
	if (!ch)
		return -1;

	switch (opt_name) {
	case EQTP_CH_OPT_NAME_OS_SOCKET:
		{
			*((int*)opt_val) = (int)ch->s;
			*opt_len = sizeof(int);
			return 0;
		}
		break;
	case EQTP_CH_OPT_NAME_USER_DATA:
		{
			if (*opt_len == sizeof(void*)){
				*((void**)opt_val) = ch->user_data;
				return 0;
			}
		}
		break;
	default:
		return -1;

	}

	return -1;
}

/// endpoint

QTPAPI QTP_FD
qtpapi_ep_create(QTP_FD ch_fd, char *epid, qtp_ep_param_t *param)
{
	qtp_channel_t *ch;
	qtp_endpoint_t *ep;
	nd_uint_t hash;
	char ei[QTP_EPID_LEN];

	if (!epid) {
		if (0 != qtp_epid_gen(ei))
			return -1;
		epid = ei;
	}

	ch = (qtp_channel_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ch_fd);;
	if (!qtp_ch_valid(ch))
		return -1;

	hash = qtp_epid_hash(epid);

	ep = qtp_ep_create(ch, epid, hash, param);
	if (!ep)
		return -1;

	ep->bitset.user_hold = 1;
	ep->bitset.notify_close = 1;
	return ep->base.idx;
}

QTPAPI int
qtpapi_ep_listen(QTP_FD ep_fd)
{
	qtp_endpoint_t *ep;

	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return -1;

	if (!qtp_ch_valid(ep->ch) ||
		ep->status > EQTP_EP_STATUS_LISTEN ||
		(ep->ch->listen.ep && ep->ch->listen.ep != ep)) {
		qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOTALLOW);
		return -1;
	}

	if (ep->status == EQTP_EP_STATUS_LISTEN)
		return 0;

	ep->bitset.listen = 1;
	qtp_ep_change_status(ep, EQTP_EP_STATUS_LISTEN);
	ep->ch->bitset.listen_enable = 1;

	nd_spinlock_lock(&ep->ch->listen.lock);
	ep->ch->listen.ep = ep;
	nd_spinlock_unlock(&ep->ch->listen.lock);
	return 0;
}

QTPAPI int
qtpapi_ep_accept(QTP_FD ep_fd, QTP_FD *new_ep_fd, int msec)
{
	qtp_endpoint_t *ep;
	int ep_lst[1];
	int r;

	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return -1;

	if (!qtp_ch_valid(ep->ch) ||
		!ep->ch->bitset.listen_enable ||
		ep->status != EQTP_EP_STATUS_LISTEN) {
		qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOTALLOW);
		return -1;
	}

	r = qtp_acq_dequeue(&ep->ch->accept_lst, ep, ep_lst, 1, msec);
	if (r == 1) {
		*new_ep_fd = ep_lst[0];
		return 0;
	}

	if (ep->status != EQTP_EP_STATUS_LISTEN) {
		qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOTALLOW);
		return -1;
	}

	if (r == -1) return -1;
	return -2;
}

QTPAPI int
qtpapi_ep_connect(QTP_FD ep_fd, qtp_addr_t *addr, int msec)
{
	qtp_endpoint_t *ep;
	int status;

	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return -1;

	if (!qtp_ch_valid(ep->ch) ||
		ep->status > EQTP_EP_STATUS_CONNECTED ||
		ep->bitset.listen)
		return -1;

	if (ep->status == EQTP_EP_STATUS_CONNECTED)
		return 0;

	memcpy(&ep->remote_addr, addr, sizeof(qtp_addr_t));

	if (msec == 0) {
		/// 非阻塞模式
		if (-1 == ep->ch->evld->fp->locked_post_event(ep->ch->evld,
			EQTP_LOCKED_MSG_EP_CONNECT, ep, 0, NULL)) {
			qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_SYSTEM);
			ep->bitset.error = 1;
			return -1;
		}
	}
	else {
		/// 阻塞模式
		int sig_event;
		qtp_sys_notify_t *sn;

		sn = qtp_ep_pop_sysnotify(ep);
		qtp_sys_notify_recycle(sn, QTP_IO_WRITE);	

		/// 先添加notify
		qtp_ep_add_notify(ep, (qtp_notify_t *)sn);

		/// 再判断状态
		if (ep->status > EQTP_EP_STATUS_CONNECTED) {
			qtp_ep_del_notify(ep, (qtp_notify_t *)sn);
			qtp_ep_push_sysnotify(ep, sn);
			return -1;
		}

		/// 再post
		if (-1 == ep->ch->evld->fp->locked_post_event(ep->ch->evld,
			EQTP_LOCKED_MSG_EP_CONNECT, ep, 0, NULL)) {
			qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_SYSTEM);
			ep->bitset.error = 1;
			qtp_ep_del_notify(ep, (qtp_notify_t *)sn);
			qtp_ep_push_sysnotify(ep, sn);
			return -1;
		}
		/// 等待通知
		sig_event = 0;
		qtp_sys_notify_wait(sn, msec, &sig_event);
		qtp_ep_del_notify(ep, (qtp_notify_t *)sn);
		qtp_ep_push_sysnotify(ep, sn);
	}

	status = ep->status;
	
	if (status == EQTP_EP_STATUS_CONNECTED)
		return 0;
	else if (status < EQTP_EP_STATUS_CONNECTED)
		return -2;
	else
		return -1;
}

QTPAPI int
qtpapi_ep_send(QTP_FD ep_fd, void *buf, int len, int msec, int flag)
{
	qtp_endpoint_t *ep;
	int total_snd, snd;

	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return -1;

	if ((flag & QTP_SFLAG_SND_OFFLINE) && !ep->ch->bitset.shk_0rtt) {
		qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOTALLOW);
		nd_assert(0);
		return -1;
	}

	if (((flag & QTP_SFLAG_SND_OFFLINE) && ep->status > EQTP_EP_STATUS_CONNECTED) ||
		(!(flag & QTP_SFLAG_SND_OFFLINE) && ep->status != EQTP_EP_STATUS_CONNECTED) ||
		ep->bitset.error ||
		ep->bitset.listen) {
		qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOTALLOW);
		return -1;
	}

	if (len == 0)
		return 0;

	total_snd = 0;
	snd = 0;

	if (msec == 0) {
		total_snd = qtp_txq_enqueue_stream(ep, buf, len);
		if (total_snd < 0) {
			if (total_snd == -3) total_snd = 0;
			else total_snd = -1;
		}
		else if (total_snd == 0)
			total_snd = -2;

		return total_snd;
	}
	else {
		int sig_event;
		qtp_sys_notify_t *sn;
		nd_uint64_t begin_tm;
		int wt_tm, first_wt;
		begin_tm = nd_get_ms();
		wt_tm = msec;
		first_wt = 1;

		/// 添加notify
		sn = qtp_ep_pop_sysnotify(ep);
		qtp_sys_notify_recycle(sn, QTP_IO_WRITE);
		qtp_ep_add_notify(ep, (qtp_notify_t *)sn);

		for (;;) {
			/// 先检查
			snd = qtp_txq_enqueue_stream(ep, (char*)buf + total_snd, len - total_snd);

			if (snd < 0 || ep->status != EQTP_EP_STATUS_CONNECTED || ep->bitset.error) {
				qtp_ep_del_notify(ep, (qtp_notify_t *)sn);
				qtp_ep_push_sysnotify(ep, sn);
				return -1;
			}

			if (snd > 0) {
				total_snd += snd;
				nd_assert(total_snd <= len);
				if (total_snd == len || !(flag & QTP_SFLAG_SND_N)) {
					qtp_ep_del_notify(ep, (qtp_notify_t *)sn);
					qtp_ep_push_sysnotify(ep, sn);
					return total_snd;
				}
			}

			/// 等待通知
			if (msec > 0) {
				if (first_wt) {
					first_wt = 0;
					wt_tm = msec;
				}
				else {
					wt_tm = (int)((nd_uint64_t)msec - (nd_get_ms() - begin_tm));
					if (wt_tm < 0) {
						qtp_ep_del_notify(ep, (qtp_notify_t *)sn);
						qtp_ep_push_sysnotify(ep, sn);
						return total_snd > 0 ? total_snd : -2;
					}
				}
			}
			sig_event = 0;
			qtp_sys_notify_wait(sn, msec, &sig_event);
		}
	}

	return -1;
}

QTPAPI int
qtpapi_ep_recv(QTP_FD ep_fd, void *buf, int len, int msec, int flag)
{
	qtp_endpoint_t *ep;
	int total_rcv, rcv;

	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return -1;

	if (ep->bitset.listen ||
		ep->bitset.user_closed) {
		qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOTALLOW);
		return -1;
	}

	if (len == 0)
		return 0;

	total_rcv = 0;
	rcv = 0;

	if (msec == 0) {
		total_rcv = qtp_rxq_read(ep, buf, len);
		if (total_rcv == 0) {
			if (ep->status != EQTP_EP_STATUS_CONNECTED || ep->bitset.error) {
				qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOTALLOW);
				return -1;
			}
		}
		return total_rcv ? total_rcv : -2;
	}
	else {
		int sig_event;
		qtp_sys_notify_t *sn;
		nd_uint64_t begin_tm;
		int wt_tm, first_wt;
		begin_tm = nd_get_ms();
		wt_tm = msec;
		first_wt = 1;

		/// 添加notify
		sn = qtp_ep_pop_sysnotify(ep);
		qtp_sys_notify_recycle(sn, QTP_IO_READ);
		qtp_ep_add_notify(ep, (qtp_notify_t *)sn);

		for (;;) {
			/// 先检查
			rcv = qtp_rxq_read(ep, (char *)buf + total_rcv, len - total_rcv);

			if (rcv > 0) {
				total_rcv += rcv;
				if (total_rcv == len || !(flag & QTP_RFLAG_RCV_N)) {
					qtp_ep_del_notify(ep, (qtp_notify_t *)sn);
					qtp_ep_push_sysnotify(ep, sn);
					return total_rcv;
				}
			}

			if (rcv < 0 || ep->status != EQTP_EP_STATUS_CONNECTED || ep->bitset.error) {
				qtp_ep_del_notify(ep, (qtp_notify_t *)sn);
				qtp_ep_push_sysnotify(ep, sn);
				return -1;
			}		

			/// 等待通知
			if (msec > 0) {
				if (first_wt) {
					first_wt = 0;
					wt_tm = msec;
				}
				else {
					wt_tm = (int)((nd_uint64_t)msec - (nd_get_ms() - begin_tm));
					if (wt_tm < 0) {
						qtp_ep_del_notify(ep, (qtp_notify_t *)sn);
						qtp_ep_push_sysnotify(ep, sn);
						return total_rcv > 0 ? total_rcv : -2;
					}
				}
			}
			sig_event = 0;
			qtp_sys_notify_wait(sn, msec, &sig_event);
		}
	}

	return -1;
}

#ifdef QTP_HAS_IOVEC

QTPAPI int
qtpapi_ep_sendv(QTP_FD ep_fd, const qtp_iovec_t *iov, int iov_cnt, int msec, int flag)
{
	qtp_endpoint_t *ep;
	nd_iovec_pos_t iov_pos;
	int len, total_snd, snd;
	int k;

	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return -1;

	if (ep->status != EQTP_EP_STATUS_CONNECTED ||
		ep->bitset.error ||
		ep->bitset.listen) {
		qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOTALLOW);
		return -1;
	}

	len = 0;
	total_snd = 0;
	snd = 0;
	iov_pos.idx = 0; iov_pos.pos = 0;

	for (k = 0; k < iov_cnt; k++) {
		len += (int)iov[k].iov_len;
	}

	if (len == 0) return 0;

	if (msec == 0) {
		total_snd = qtp_txq_enqueue_streamv(ep, (const nd_iovec_t*)iov, iov_cnt, &iov_pos);
		if (total_snd == 0)
			total_snd = -2;
		return total_snd;
	}
	else {
		int sig_event;
		qtp_sys_notify_t *sn;
		nd_uint64_t begin_tm;
		int wt_tm, first_wt;
		begin_tm = nd_get_ms();
		wt_tm = msec;
		first_wt = 1;

		/// 添加notify
		sn = qtp_ep_pop_sysnotify(ep);
		qtp_sys_notify_recycle(sn, QTP_IO_WRITE);
		qtp_ep_add_notify(ep, (qtp_notify_t *)sn);

		for (;;) {
			/// 先检查
			snd = qtp_txq_enqueue_streamv(ep, (const nd_iovec_t*)iov, iov_cnt, &iov_pos);

			if (snd < 0 || ep->status != EQTP_EP_STATUS_CONNECTED) {
				qtp_ep_del_notify(ep, (qtp_notify_t *)sn);
				qtp_ep_push_sysnotify(ep, sn);
				return -1;
			}

			if (snd > 0) {
				total_snd += snd;

				if (total_snd == len || !(flag & QTP_SFLAG_SND_N)) {
					qtp_ep_del_notify(ep, (qtp_notify_t *)sn);
					qtp_ep_push_sysnotify(ep, sn);
					return total_snd;
				}
			}

			/// 等待通知
			if (msec > 0) {
				if (first_wt) {
					first_wt = 0;
					wt_tm = msec;
				}
				else {
					wt_tm = (int)((nd_uint64_t)msec - (nd_get_ms() - begin_tm));
					if (wt_tm < 0) {
						qtp_ep_del_notify(ep, (qtp_notify_t *)sn);
						qtp_ep_push_sysnotify(ep, sn);
						return total_snd > 0 ? total_snd : -2;
					}
				}
			}
			sig_event = 0;
			qtp_sys_notify_wait(sn, msec, &sig_event);
		}
	}

	return -1;
}

QTPAPI int
qtpapi_ep_recvv(QTP_FD ep_fd, const qtp_iovec_t *iov, int iov_cnt, int msec, int flag)
{
	qtp_endpoint_t *ep;
	nd_iovec_pos_t iov_pos;
	int len, k;
	int total_rcv, rcv;

	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return -1;

	if (ep->bitset.user_closed || ep->bitset.listen) {
		qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOTALLOW);
		return -1;
	}

	len = 0;
	total_rcv = 0;
	rcv = 0;

	iov_pos.idx = 0; iov_pos.pos = 0;

	for (k = 0; k < iov_cnt; k++) {
		len += (int)iov[k].iov_len;
	}

	if (len == 0) return 0;

	if (msec == 0) {
		total_rcv = qtp_rxq_readv(ep, (const nd_iovec_t*)iov, iov_cnt, &iov_pos);
		if (total_rcv == 0) {
			if (ep->status != EQTP_EP_STATUS_CONNECTED || ep->bitset.error) {
				qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOTALLOW);
				return -1;
			}
		}
		return total_rcv ? total_rcv : -2;
	}
	else {
		int sig_event;
		qtp_sys_notify_t *sn;
		nd_uint64_t begin_tm;
		int wt_tm, first_wt;
		begin_tm = nd_get_ms();
		wt_tm = msec;
		first_wt = 1;

		/// 添加notify
		sn = qtp_ep_pop_sysnotify(ep);
		qtp_sys_notify_recycle(sn, QTP_IO_READ);
		qtp_ep_add_notify(ep, (qtp_notify_t *)sn);

		for (;;) {
			/// 先检查
			rcv = qtp_rxq_readv(ep, (const nd_iovec_t*)iov, iov_cnt, &iov_pos);

			if (rcv > 0) {
				total_rcv += rcv;
				if (total_rcv == len || !(flag & QTP_RFLAG_RCV_N)) {
					qtp_ep_del_notify(ep, (qtp_notify_t *)sn);
					qtp_ep_push_sysnotify(ep, sn);
					return total_rcv;
				}
			}

			if (rcv < 0 || ep->status != EQTP_EP_STATUS_CONNECTED || ep->bitset.error) {
				qtp_ep_del_notify(ep, (qtp_notify_t *)sn);
				qtp_ep_push_sysnotify(ep, sn);
				return -1;
			}

			/// 等待通知
			if (msec > 0) {
				if (first_wt) {
					first_wt = 0;
					wt_tm = msec;
				}
				else {
					wt_tm = (int)((nd_uint64_t)msec - (nd_get_ms() - begin_tm));
					if (wt_tm < 0) {
						qtp_ep_del_notify(ep, (qtp_notify_t *)sn);
						qtp_ep_push_sysnotify(ep, sn);
						return total_rcv > 0 ? total_rcv : -2;
					}
				}
			}
			sig_event = 0;
			qtp_sys_notify_wait(sn, msec, &sig_event);
		}
	}

	return -1;
}

QTPAPI int
qtpapi_ep_acceptv(QTP_FD ep_fd, QTP_FD *new_fd_lst, int new_fd_lst_size, int msec)
{
	qtp_endpoint_t *ep;
	int r;

	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return -1;

	if (!qtp_ch_valid(ep->ch) ||
		!ep->ch->bitset.listen_enable ||
		ep->status != EQTP_EP_STATUS_LISTEN) {
		qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOTALLOW);
		return -1;
	}

	r = qtp_acq_dequeue(&ep->ch->accept_lst, ep, new_fd_lst, new_fd_lst_size, msec);
	if (r > 0) {
		return r;
	}

	if (ep->status != EQTP_EP_STATUS_LISTEN)
		return -1;

	if (r == -1) return -1;
	return -2;
}

#endif /// #ifdef QTP_HAS_IOVEC

QTPAPI void
qtpapi_ep_shutdown(QTP_FD ep_fd, int flag)
{
	qtp_endpoint_t *ep;

	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return;

	if (ep->bitset.listen) {
		ep->ch->bitset.listen_enable = 0;
		nd_spinlock_lock(&ep->ch->listen.lock);
		ep->ch->listen.ep = NULL;
		nd_spinlock_unlock(&ep->ch->listen.lock);
	}

	if (1) {
		qtp_locked_posted_event_t *lev;
		lev = qtp_ep_get_locked_posted_event(ep, EQTP_LOCKED_MSG_EP_SHUTDOWN);
		if (lev) ep->ch->evld->fp->locked_post_event2(ep->ch->evld, lev);
	}
}

QTPAPI void
qtpapi_ep_close(QTP_FD ep_fd)
{
	qtp_endpoint_t *ep;

	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return;

	nd_assert(ep->base.ref_count.val > 0);

	if (ep->bitset.listen) {
		ep->ch->bitset.listen_enable = 0;
		nd_spinlock_lock(&ep->ch->listen.lock);
		ep->ch->listen.ep = NULL;
		nd_spinlock_unlock(&ep->ch->listen.lock);
	}

	if (1) {
		qtp_locked_posted_event_t *lev;
		lev = qtp_ep_get_locked_posted_event(ep, EQTP_LOCKED_MSG_EP_CLOSE);
		if (lev) ep->ch->evld->fp->locked_post_event2(ep->ch->evld, lev);
	}
}

QTPAPI int
qtpapi_ep_geterr(QTP_FD ep_fd)
{
	qtp_endpoint_t *ep;

	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return EQTP_ERRCODE_FD_INVALID;

	return qtp_ep_get_errcode(ep);
}

QTPAPI void
qtpapi_ep_print_info(QTP_FD ep_fd)
{
	qtp_endpoint_t *ep;

	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return;

	qtp_ep_print_info(ep);
}

void __opt_free_ccmode_param(void *param)
{
	qtp_free(param);
}

QTPAPI int
qtpapi_ep_setopt(QTP_FD ep_fd, int opt_name, void *opt_val, int opt_len)
{
	qtp_endpoint_t *ep;

	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return -1;

	switch (opt_name) {
	case EQTP_EP_OPT_NAME_MAX_RTO:
		{
			int val = *((int*)opt_val);
			ep->rto_info.rto_max = (nd_uint_t)val * 1000;
			ep->rto_info.rto_max = nd_bound(ep->rto_info.rto_max, 30000, QTP_EP_MAX_MAX_RTO);
			return 0;
		}
		break;
	case EQTP_EP_OPT_NAME_CLOSE_WAIT:
		{
			int val = *((int*)opt_val);
			ep->bitset.close_wait = val ? 1 : 0;
			return 0;
		}
		break;
	case EQTP_EP_OPT_NAME_LINGER_WAIT_TMO:
		{
			int val = *((int*)opt_val);
			ep->linger_wait_tmo_msec = nd_bound(val, 0, 30000);
			return 0;
		}
		break;
	case EQTP_EP_OPT_NAME_DEBUG_INFO:
		{
			int val = *((int*)opt_val);
			ep->ch->evld->fp->locked_post_event(ep->ch->evld,
				EQTP_LOCKED_MSG_EP_DEBUG_INFO, ep, val, NULL);
			return 0;
		}
		break;
	case EQTP_EP_OPT_NAME_DEBUG:
		{
			int val = *((int*)opt_val);
			ep->bitset.debug = (val ? 1 : 0);
			return 0;
		}
		break;
	case EQTP_EP_OPT_NAME_STAT_INFO:
		{
			int val = *((int*)opt_val);
			ep->ch->evld->fp->locked_post_event(ep->ch->evld,
				EQTP_LOCKED_MSG_EP_STAT_INFO, ep, val, NULL);
			return 0;
		}
		break;
	case EQTP_EP_OPT_NAME_UDATA:
		{
			if (opt_len == sizeof(void*)) {
				ep->base.user_data = opt_val;
				return 0;
			}
		}
		break;
	case EQTP_EP_OPT_NAME_RTO_RETRANS_MODE:
		{
			int val = *((int*)opt_val);
			ep->rto_retans_mode = val;
			if (val > EQTP_RTO_RETANS_MODE_NORMAL)
				ep->bitset.use_min_rto = 1;
			return 0;
		}
		break;
	case EQTP_EP_OPT_NAME_FAST_RETRANS_MODE:
		{
			int val = *((int*)opt_val);
			ep->fast_retans_mode = val;
			return 0;
		}
		break;
	case EQTP_EP_OPT_NAME_CCMODE:
		{
			if (opt_len == sizeof(qtp_opt_ccmode_t)) {
				qtp_ccmode_param_t *cc = qtp_alloc(sizeof(qtp_ccmode_param_t));
				memcpy(&cc->opt_ccm, opt_val, sizeof(qtp_opt_ccmode_t));
				cc->ep = ep;
				ep->ch->evld->fp->locked_post_event(ep->ch->evld,
					EQTP_LOCKED_MSG_EP_CHANGE_CCMODE, cc, 0, &__opt_free_ccmode_param);
				return 0;
			}
		}
		break;
	case EQTP_EP_OPT_NAME_MAX_SND_BUFSIZE:
		{
			/// send buf可以在未发送数据之前任意设置
			/// 推荐通过设置channel的MAX_SND_BUFSIZE 来 进行设置
			int val = *((int*)opt_val);
			val = nd_bound(val, QTP_EP_MIN_SND_BUFSIZE, QTP_EP_MAX_SND_BUFSIZE);
			if (ep->status == EQTP_EP_STATUS_INIT ||
				(ep->bitset.accept && ep->tx.que.size == 0 && ep->tx.buf_lst.cnt == 0)) {
				ep->tx.buf_lst.max_size = val;
				ep->tx.que.max_size = adjust_txq_max_size;
				ep->tx.que.free_size = ep->tx.que.max_size;
				return 0;
			}
		}
		break;
	case EQTP_EP_OPT_NAME_MAX_RCV_BUFSIZE:
		{
			int val = *((int*)opt_val);
			val = nd_bound(val, QTP_EP_MIN_RCV_BUFSIZE, QTP_EP_MAX_RCV_BUFSIZE);
			/// 如果小于该值, 可能不是线程安全的
			if (ep->status == EQTP_EP_STATUS_INIT) {
				/// 初始状态可以任意设置
				ep->rx.buf_lst.max_size = val;
				return 0;
			}
			else {
				/// 非初始状态，ep上可能已收到数据, 此时只允许增大，否则该操作可能不是线程安全的
				if (val <= (int)ep->rx.buf_lst.max_size)
					return -1;
				ep->rx.buf_lst.max_size = val;
				return 0;
			}
		}
		break;
	case EQTP_EP_OPT_NAME_FEC_ENABLE:
		if (g_qtp_global->config.fec_enable){
#ifdef QTP_HAS_FEC
			int val = *((int*)opt_val);
			ep->fec->config.enable = (val ? 1 : 0);
			return 0;
#endif
		}
		break;
	case EQTP_EP_OPT_NAME_MERGE_ENABLE:
		{
			int val = *((int*)opt_val);
			ep->bitset.merge = (val ? 1 : 0);
			return 0;
		}
		break;
	case EQTP_EP_OPT_NAME_PRE_HEADER_LEN:
		{
			int val = *((int*)opt_val);
			if (val < 0)
				return -1;
			ep->tx.pre_hdr_len = (nd_uint_t)val;
			return 0;
		}
		break;
	case EQTP_EP_OPT_NAME_MSS:
		{
			int val = *((int*)opt_val);
			if (val < 32 || val > QTP_MAX_MSS_SIZE)
				return -1;

			ep->mss = val;
			return 0;
		}
		break;
	case EQTP_EP_OPT_NAME_KEEPALIVE_TMO:
		{
			int val = *((int*)opt_val);
			if (val < 1)
				return -1;

			ep->keeplive_msec = (nd_uint_t)(val * 1000);
			return 0;
		}
		break;
	case EQTP_EP_OPT_NAME_MAX_RATE_LIMIT:
		{
			int val = *((int*)opt_val);
			if (val < 0)
				val = 0;

			ep->ch->evld->fp->locked_post_event(ep->ch->evld,
				EQTP_LOCKED_MSG_EP_SET_MAX_RATE_LIMIT, ep, val, NULL);

			/// 开启限速会用到统计数据，需要确保统计功能开启
			if (val > 0)
				ep->ch->evld->fp->locked_post_event(ep->ch->evld,
					EQTP_LOCKED_MSG_EP_STAT_INFO, ep, 1, NULL);
			return 0;
		}
		break;
	case EQTP_EP_OPT_NAME_SHK_TMO:
		{
			int val = *((int*)opt_val);
			if (val < 1)
				return -1;

			ep->skh_tmo_msec = (nd_uint_t)(val * 1000);
			return 0;
		}
		break;
	default:
		return -1;
		
	}

	return -1;
}

QTPAPI int
qtpapi_ep_getopt(QTP_FD ep_fd, int opt_name, void *opt_val, int *opt_len)
{
	qtp_endpoint_t *ep;

	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return -1;

	switch (opt_name) {
	case EQTP_EP_OPT_NAME_UID:
		{
			if (*opt_len < QTP_EPID_LEN)
				return -1;
			memcpy(opt_val, ep->epid, QTP_EPID_LEN);
			*opt_len = QTP_EPID_LEN;
			return 0;
		}
		break;
	case EQTP_EP_OPT_NAME_STATUS:
		{
			*((int*)opt_val) = ep->status;
			*opt_len = sizeof(int);
			return 0;
		}
		break;
	case EQTP_EP_OPT_NAME_UDATA:
		{
			if (*opt_len == sizeof(void*)) {
				*((void**)opt_val) = ep->base.user_data;
				return 0;
			}
		}
		break;
	case EQTP_EP_OPT_NAME_LOCAL_ADDR:
		{
			if (*opt_len == sizeof(qtp_addr_t)){
				memcpy((qtp_addr_t*)opt_val, &ep->ch->local_addr, sizeof(qtp_addr_t));
				return 0;
			}
		}
		break;
	case EQTP_EP_OPT_NAME_REMOTE_ADDR:
		{
			if (*opt_len == sizeof(qtp_addr_t)){
				memcpy((qtp_addr_t*)opt_val, &ep->remote_addr, sizeof(qtp_addr_t));
				return 0;
			}
		}
		break;
	case EQTP_EP_OPT_NAME_SND_RATE:
		{
			if (ep->bitset.stat && ep->stat_info){
				*((int*)opt_val) = (int)ep->stat_info->snd_rate;
				*opt_len = sizeof(int);
				return 0;
			}
		}
		break;
	case EQTP_EP_OPT_NAME_RCV_RATE:
		{
			if (ep->bitset.stat && ep->stat_info){
				*((int*)opt_val) = (int)ep->stat_info->rcv_rate;
				*opt_len = sizeof(int);
				return 0;
			}
		}
		break;
	case EQTP_EP_OPT_NAME_ACK_RATE:
		{
			if (ep->bitset.stat && ep->stat_info){
				*((int*)opt_val) = (int)ep->stat_info->ack_rate;
				*opt_len = sizeof(int);
				return 0;
			}
		}
		break;
	case EQTP_EP_OPT_NAME_ACK_BYTES:
		{
			if (ep->bitset.stat && ep->stat_info){
				*((nd_uint64_t*)opt_val) = (int)ep->stat_info->total_ack_bytes;
				*opt_len = sizeof(nd_uint64_t);
				return 0;
			}
		}
		break;
	case EQTP_EP_OPT_NAME_AVAIL_BYTES:
		{
			if (*opt_len == sizeof(int)) {
				nd_spinlock_lock(&ep->rx.que.lock);
				*((int*)opt_val) = ep->rx.que.available_bytes;
				nd_spinlock_unlock(&ep->rx.que.lock);
				return 0;
			}
		}
		break;
	default:
		return -1;
	}

	return -1;
}


/// xpoll

QTPAPI QTP_XPOLL
qtpapi_xpoll_create(int flag)
{
	return qtp_xpoll_create(flag);
}

QTPAPI void
qtpapi_xpoll_close(QTP_XPOLL xpoll)
{
	qtp_xpoll_t *x;
	x = (qtp_xpoll_t *)xpoll;
	qtp_xpoll_close(x);
}

QTPAPI int
qtpapi_xpoll_bind_ep(QTP_XPOLL xpoll, QTP_FD ep_fd)
{
	qtp_xpoll_t *x;
	qtp_endpoint_t *ep;

	x = (qtp_xpoll_t *)xpoll;
	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return -1;

	return qtp_xpoll_bind_ep(x, ep);
}

QTPAPI void
qtpapi_xpoll_unbind_ep(QTP_XPOLL xpoll, QTP_FD ep_fd)
{
	qtp_xpoll_t *x;
	qtp_endpoint_t *ep;

	x = (qtp_xpoll_t *)xpoll;
	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return;

	qtp_xpoll_unbind_ep(x, ep);
}

QTPAPI int
qtpapi_xpoll_add_event(QTP_XPOLL xpoll, QTP_FD ep_fd, int event, void *udata)
{
	qtp_xpoll_t *x;
	qtp_endpoint_t *ep;

	x = (qtp_xpoll_t *)xpoll;
	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return -1;

	return qtp_xpoll_add_event(x, ep, event, udata);
}

QTPAPI void
qtpapi_xpoll_del_event(QTP_XPOLL xpoll, QTP_FD ep_fd, int event)
{
	qtp_xpoll_t *x;
	qtp_endpoint_t *ep;

	x = (qtp_xpoll_t *)xpoll;
	ep = (qtp_endpoint_t *)qtp_fdtable_find(&g_qtp_global->fdtable, ep_fd);
	if (!ep)
		return;

	qtp_xpoll_del_event(x, ep, event);
}

QTPAPI int
qtpapi_xpoll_wait(QTP_XPOLL xpoll, qtp_xpoll_event_t *evlst, int size, int msec)
{
	qtp_xpoll_t *x;

	x = (qtp_xpoll_t *)xpoll;
	return qtp_xpoll_wait(x, evlst, size, msec);
}

QTPAPI void
qtpapi_xpoll_wakeup(QTP_XPOLL xpoll)
{
	qtp_xpoll_t *x;

	x = (qtp_xpoll_t *)xpoll;
	qtp_xpoll_wakeup(x);
}



#ifdef __ND_WIN32__
#pragma warning(default:4996)
#endif