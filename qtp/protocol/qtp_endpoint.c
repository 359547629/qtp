#include "qtp_pre_build.h"
#include "qtp_endpoint.h"
#include "qtp_alloc.h"
#include "qtp_log.h"
#include "qtp_channel.h"
#include "qtp_evld.h"
#include "qtp_global.h"
#include "qtp_cc_bbr.h"
#include "qtp_cc_bbr2.h"
#include "qtp_cc_fixrate.h"
#include "qtp_tools.h"
#include "qtp_fec_encoder.h"
#include "qtp_fec_decoder.h"
#include "qtp_xpoll.h"

static nd_uint32_t st_isyn_seq = 1;
static nd_uint32_t st_init_tx_buf_size = QTP_EP_MIN_SND_BUFSIZE;
static nd_uint32_t st_init_rx_buf_size = QTP_EP_MIN_RCV_BUFSIZE;

/// us
static nd_uint32_t st_snd_alarm_us = 5000;

/// us
static int st_skh_vus[] = { 
	0, 100000, 1000000, 2000000, 2000000 
};

static int st_bye_vus[] = {
	0, 1000000, 5000000, 5000000, 5000000
};

static int
__tx_buflist_put(qtp_endpoint_t *ep, qtp_packet_t *pkt);

static int
__tx_buflist_resize(qtp_endpoint_t *ep, int new_size);

static int
__rx_buflist_resize(qtp_endpoint_t *ep, int new_size);

static int
__rx_buflist_put(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_int_t *is_retrans);

static void
__process_shakehand(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm);

static void
__process_bye(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm);

static void
__process_probe(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm);

static void
__process_staged_ack(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm);

static void
__process_ack0(qtp_endpoint_t *ep, qtp_packet_t *pkt, qtp_cc_param_t *ccp, 
	nd_uint64_t curr_tm);

static void
__check_sendlst_acked(qtp_endpoint_t *ep, nd_uint32_t seq, nd_uint8_t *bitmap, nd_int_t num,
	nd_uint32_t range_begin_seq, qtp_cc_param_t *ccp, nd_uint64_t curr_tm);

static void
__process_ack_end(qtp_endpoint_t *ep, qtp_cc_param_t *ccp, qtp_packet_t *pkt);

static void
__do_cc(qtp_endpoint_t *ep, qtp_cc_param_t *ccp);

static void
__update_loss_info(qtp_endpoint_t *ep, qtp_cc_param_t *ccp);

static void
__update_short_loss_rate(qtp_endpoint_t *ep, qtp_cc_param_t *ccp);

static void
__update_long_loss_rate(qtp_endpoint_t *ep, qtp_cc_param_t *ccp);

static void
__check_fast_loss(qtp_endpoint_t *ep, qtp_cc_param_t *ccp);

static void
__check_rto_loss(qtp_endpoint_t *ep, qtp_cc_param_t *ccp, nd_uint64_t tm);

static void
__on_packet_loss(qtp_endpoint_t *ep, qtp_packet_t *pkt);

static void
__check_ack_orderly(qtp_endpoint_t *ep, qtp_packet_t *pkt, qtp_cc_param_t *ccp);

static void
__on_packet_acked(qtp_endpoint_t *ep, qtp_packet_t *pkt, 
	qtp_cc_param_t *ccp, nd_uint64_t curr_tm);

static void
__process_ctrl(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t tm);

static void
__process_data(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t tm);

static void
__on_recv_packet(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t tm);

static void
__handle_next_send_timer_out(nd_tq_node_t *node, nd_uint64_t tm);

static void
__handle_rto_timer_out(nd_tq_node_t *node, nd_uint64_t tm);

static void
__handle_tx_zerownd_timer_out(nd_tq_node_t *node, nd_uint64_t tm);

static void
__handle_keeplive_timer_out(nd_tq_node_t *node, nd_uint64_t tm);

static void
__handle_delayack_timer_out(nd_tq_node_t *node, nd_uint64_t tm);

static void
__do_lingerwait(qtp_endpoint_t *ep, nd_uint64_t tm);

static void
__handle_shakehand_timer_out(nd_tq_node_t *node, nd_uint64_t tm);

static int
__init_when_connected(qtp_endpoint_t *ep, nd_uint64_t curr_tm);

static qtp_packet_t*
__merge_packet(qtp_endpoint_t *ep, nd_uint_t total_segment_len, qtp_merge_info_t *merge_info);

static int
__send(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t tm);

static int
__make_staged_ack(qtp_endpoint_t *ep, qtp_sctrl_t *sctrl, qtp_packet_t *pkt);

static void
__update_stat_info(qtp_endpoint_t *ep);

static int
__over_rate_limit(qtp_endpoint_t *ep);

#define __ep_get_cyc_ptm(ep)  ((ep)->ch->evld->cyc_process_tm.data[0].val)

static ND_INLINE nd_uint_t
__adjust_rto(qtp_endpoint_t *ep)
{
	nd_uint_t rto, mmrto, cyc_tm;
	rto = ep->rto_info.rto_tm ? ep->rto_info.rto_tm : ep->rtt_stat.rto;
	if (ep->bitset.use_min_rto ||
		ep->rto_retans_mode == EQTP_RTO_RETANS_MODE1) {
		nd_uint_t x;
		x = nd_min(ep->rtt_stat.rtt, ep->rtt_stat.rtt_smp);
		x = nd_min(x + x, ep->rtt_stat.rto);
		if (rto > x) rto = x;
	}

	if (ep->rto_retans_mode < EQTP_RTO_RETANS_MODE1)
		rto = (nd_uint_t)(rto * ep->rto_info.gain);

	cyc_tm = (nd_uint_t)__ep_get_cyc_ptm(ep) * 3;
	rto = nd_max(rto, cyc_tm);

	/// 最大RTO不应该超过心跳间隔
	mmrto = 1000 * ep->keeplive_msec;
	mmrto = nd_min(QTP_EP_MAX_MAX_RTO, mmrto);

	if (rto > mmrto) rto = mmrto;

	rto = nd_bound(rto, ep->rto_info.rto_min, ep->rto_info.rto_max);
	return rto;
}

#ifdef __QTP_TEST_TXRX_BUFLST_BUG__
void
__test_bug(qtp_endpoint_t *ep)
{
	int i = 0;
	for (i = 0; i < ep->rx.buf_lst.size; i++) {
		if (ep->rx.buf_lst.lst[i]) {
			nd_assert(ep->rx.buf_lst.lst[i]->seg.seq >= ep->rx.next_seq);
		}
	}
	for (i = 0; i < ep->tx.buf_lst.size; i++) {
		if (ep->tx.buf_lst.lst[i]) {
			nd_assert(ep->tx.buf_lst.lst[i]->seg.seq >= ep->tx.next_ack_seq);
		}
	}
}
#else
#define __test_bug(ep)  
#endif

struct qtp_xpitem_s*
qtp_ep_get_xpitem(qtp_endpoint_t *ep, void *xpoll, int remove){
	struct qtp_xpitem_s* xi;
	nd_queue_t *q;
	xi = NULL;
	nd_spinlock_lock(&ep->xpitem_lst.lock);
	if (!nd_queue_is_empty(&ep->xpitem_lst.queue)) {
		nd_queue_for_each(q, &ep->xpitem_lst.queue) {
			xi = nd_queue_data(q, struct qtp_xpitem_s, qnode_in_ep);
			if (xi->xpoll == xpoll) {
				nd_assert(xi->in_ep);
				if (xi->in_ep && remove) {
					xi->in_ep = 0;
					nd_queue_remove(q);
				}
				nd_spinlock_unlock(&ep->xpitem_lst.lock);
				return xi;
			}
		}
	}
	nd_spinlock_unlock(&ep->xpitem_lst.lock);
	return NULL;
}

void 
qtp_ep_put_xpitem(qtp_endpoint_t *ep, struct qtp_xpitem_s* xi)
{
	nd_spinlock_lock(&ep->xpitem_lst.lock);
	if (!xi->in_ep) {
		xi->in_ep = 1;
		nd_queue_insert_tail(&ep->xpitem_lst.queue, &xi->qnode_in_ep);
	}
	nd_spinlock_unlock(&ep->xpitem_lst.lock);
}

/// 

static ND_INLINE nd_uint64_t
__get_next_send_time(qtp_endpoint_t *ep)
{
	return ep->cc->fp->get_next_send_time(ep);
}

static ND_INLINE nd_int_t
__get_flow_wnd(qtp_endpoint_t *ep)
{
	nd_int_t wnd, size;
	size = (int)ep->rx.buf_lst.max_size;

	wnd = size - (nd_int_t)qtp_rxq_size(&ep->rx.que);
	return wnd > 0 ? wnd : 0;
}

static ND_INLINE void
__check_tx_zerownd(qtp_endpoint_t *ep, nd_uint64_t curr_tm)
{
	nd_uint64_t	tmo;
	if (0 != qtp_ep_get_snd_wnd(ep))
		return;

	if (!ep->bitset.tx_zero_wnd)
		ep->tx_zerownd_backoff = 0;

	ep->bitset.tx_zero_wnd = 1;

	/// 2倍
	ep->tx_zerownd_backoff += ep->tx_zerownd_backoff;

	if (ep->tx_zerownd_backoff == 0) {
		ep->tx_zerownd_backoff = 1;
		tmo = 5000;
	}
	else {
		nd_uint_t max_tmo;
		tmo = nd_max(50000, ep->rtt_stat.rtt) * ep->tx_zerownd_backoff;
		max_tmo = nd_max(500000, ep->rtt_stat.rtt * 4);
		if (tmo > max_tmo)
			tmo = max_tmo;
	}

	ep->ch->evld->fp->schedule_timer(ep->ch->evld,
		&ep->tx_zerownd_tm_node,
		curr_tm + tmo);
}

static ND_INLINE nd_bool_t
qtp_ep_want_to_send_immediately(qtp_endpoint_t *ep, nd_uint64_t curr_tm)
{
	nd_uint64_t next_snd_us;

	if (ep->tx.loss_lst.size > 0 ||
		(ep->tx.curr_pkt && (ep->tx.curr_pkt->seg.flag & QTP_SEG_FLAG_DATA_DUP)))
		return 1;

	next_snd_us = __get_next_send_time(ep);

	if (qtp_ep_cc_can_send(ep) && (next_snd_us == 0 || curr_tm >= next_snd_us)) {
		if (ep->tx.curr_pkt ||
			ep->tx.que.size > 0) {
			return 1;
		}
	}

	return 0;
}

static ND_INLINE nd_bool_t
qtp_ep_want_to_send(qtp_endpoint_t *ep)
{
	if (ep->tx.loss_lst.size > 0 ||
		(ep->tx.curr_pkt && (ep->tx.curr_pkt->seg.flag & QTP_SEG_FLAG_DATA_DUP)))
		return 1;

	if (qtp_ep_cc_can_send(ep)) {
		if (ep->tx.curr_pkt ||
			ep->tx.que.size > 0) {
			return 1;
		}
	}
	return 0;
}

static int
__over_rate_limit(qtp_endpoint_t *ep)
{
	if (ep->cc->max_rate_limit > 0 && ep->stat_info &&
		ep->stat_info->snd_bytes_since_last_tm > ep->cc->max_rate_limit) {
		return 1;
	}
	return 0;
}

static ND_INLINE void
__set_tx_timer(qtp_endpoint_t *ep, nd_uint64_t curr_tm)
{
	nd_uint64_t next_snd_us;

	if (ep->bitset.in_wr_q) {
		/// 已经注册到channel的写队列
		return;
	}

	next_snd_us = __get_next_send_time(ep);
	if (__over_rate_limit(ep)) {
		next_snd_us = nd_max(ep->stat_info->last_tm + 1000000, next_snd_us);
	}

	if (ep->tx.loss_lst.size > 0 ||
		next_snd_us == 0 ||
		curr_tm >= next_snd_us/* + st_snd_alarm_us*/) {
		/// 直接注册到channel的写队列, 不通过定时器
		ep->ch->fp->add_ep_event(ep->ch, ep, QTP_EVENT_WR);
		/// 
		ep->ch->evld->fp->remove_timer(ep->ch->evld, &ep->send_tm_node);
	}
	else {
		ep->ch->evld->fp->schedule_timer(ep->ch->evld,
			&ep->send_tm_node,
			next_snd_us);
	}
}

static ND_INLINE void
__remove_loss_packet(qtp_endpoint_t *ep, qtp_packet_t *pkt)
{
	if (pkt->bitset.in_loss_lst) {
		nd_rbtree_delete(&ep->tx.loss_lst, &pkt->node_in_loss);
		pkt->bitset.in_loss_lst = 0;
	}
}

static ND_INLINE void
__insert_loss_packet(qtp_endpoint_t *ep, qtp_packet_t *pkt)
{
	nd_assert(pkt->sent_tm != 0);
	pkt->node_in_loss.key = pkt->seg.seq;
	if (pkt->bitset.in_loss_lst == 0) {
		nd_rbtree_insert(&ep->tx.loss_lst, &pkt->node_in_loss);
		pkt->bitset.in_loss_lst = 1;
	}
	else {
		qtp_log(ND_LOG_LV_BUG, "[loss list]: __insert_loss_packet");
		nd_assert(0);
	}
}

static ND_INLINE void
__on_packet_loss(qtp_endpoint_t *ep, qtp_packet_t *pkt)
{
	/// do nothing
}

void
qtp_ep_rbtree_insert(nd_rbtree_node_t *temp, 
	nd_rbtree_node_t *node, nd_rbtree_node_t *sentinel)
{
	nd_rbtree_node_t  **p;
	qtp_endpoint_t *ep, *ep_temp;

	for (;;) {
		ep = nd_container_of(node, qtp_endpoint_t, rbnode_in_ch);
		ep_temp = nd_container_of(temp, qtp_endpoint_t, rbnode_in_ch);

		if (node->key != temp->key)
			p = (node->key < temp->key ? &temp->left : &temp->right);
		else {
			nd_assert(qtp_epid_cmp(ep->epid, ep_temp->epid) != 0);
			p = (qtp_epid_cmp(ep->epid, ep_temp->epid) < 0 ? &temp->left : &temp->right);
		}

		if (*p == sentinel)
			break;
		temp = *p;
	}
	*p = node;
	node->parent = temp;
	node->left = sentinel;
	node->right = sentinel;
	nd_rbt_red(node);
}

qtp_endpoint_t*
qtp_ep_rbtree_find(nd_rbtree_t *tree, nd_rbtree_node_t *sentinel, 
	nd_uint_t key, char *epid)
{
	int r;
	qtp_endpoint_t *ep_temp;
	nd_rbtree_node_t *node;
	node = tree->root;

	while (node != sentinel) {
		if (key < node->key) {
			node = node->left;
			continue;
		}
		if (key > node->key) {
			node = node->right;
			continue;
		}

		/// key == node->key
		ep_temp = nd_container_of(node, qtp_endpoint_t, rbnode_in_ch);
		r = qtp_epid_cmp(epid, ep_temp->epid);
		if (r < 0) {
			node = node->left;
			continue;
		}
		if (r > 0) {
			node = node->right;
			continue;
		}

		return nd_container_of(node, qtp_endpoint_t, rbnode_in_ch);
	}
	return NULL;
}

/// tx buf
static int
__tx_buflist_resize(qtp_endpoint_t *ep, int new_size)
{
	nd_int_t old_size;
	qtp_packet_t **new_pkt_lst;

	if (new_size == 0) {
		if (!ep->tx.buf_lst.lst)
			return 0;
		if (ep->tx.buf_lst.cnt != 0) {
			nd_assert(0);
			return 0;
		}
		qtp_free(ep->tx.buf_lst.lst);
		ep->tx.buf_lst.lst = NULL;
		ep->tx.buf_lst.size = 0;
		return 0;
	}

	old_size = ep->tx.buf_lst.size;

	if (new_size == old_size) return 0;
	if (new_size < old_size) {
		/// 逻辑上, 只有当所有数据被ack后, 我们才减小buf_lst.size,
		/// 以减少内存占用
		if (ep->tx.buf_lst.cnt) {
			nd_assert(0);
			return 0;
		}
	}

	new_pkt_lst = qtp_calloc(new_size * sizeof(qtp_packet_t *));
	if (!new_pkt_lst) {
		return -1;
	}

	if (ep->tx.buf_lst.lst) {
		if (ep->tx.buf_lst.cnt > 0) {
			qtp_packet_t *pkt;
			nd_int_t i;
			for (i = 0; i < old_size; i++) {
				pkt = ep->tx.buf_lst.lst[i];
				if (pkt)
					new_pkt_lst[pkt->seg.seq % new_size] = pkt;
			}
		}
		qtp_free(ep->tx.buf_lst.lst);
	}

	ep->tx.buf_lst.lst = new_pkt_lst;
	ep->tx.buf_lst.size = new_size;

	__test_bug(ep);

	return 0;
}

static int
__tx_buflist_put(qtp_endpoint_t *ep, qtp_packet_t *pkt)
{
	int pos;
	nd_uint_t size, len, old_size;

	old_size = ep->tx.buf_lst.size;
	size = nd_seq_diff(pkt->seg.seq, ep->tx.next_ack_seq) + 1;
	len = qtp_packet_length(pkt);

	nd_assert(size > 0);

	if (size > ep->tx.buf_lst.max_size) {
		nd_assert(0);
		return -1;
	}

	if (size > old_size) {
		nd_uint_t x, new_size;
		if (old_size < st_init_tx_buf_size)
			old_size = st_init_tx_buf_size;

		x = size / old_size + ((size % old_size) ? 1 : 0);

		new_size = x * old_size;
		if (new_size > ep->tx.buf_lst.max_size)
			new_size = ep->tx.buf_lst.max_size;

		if (-1 == __tx_buflist_resize(ep, new_size))
			return -1;
	}

	pos = pkt->seg.seq % ep->tx.buf_lst.size;

	if (!ep->tx.buf_lst.lst[pos]) {
		ep->tx.buf_lst.lst[pos] = pkt;
		ep->tx.buf_lst.cnt++;
		ep->cc->inflight += len;
	}
	else {
#ifdef __QTP_TEST_TXRX_BUFLST_BUG__
		/// retrans packet
		if (pkt->seg.len != ep->tx.buf_lst.lst[pos]->seg.len ||
			memcmp(pkt->seg.data, ep->tx.buf_lst.lst[pos]->seg.data, pkt->seg.len - QTP_SEG_DATA_OFFSET) != 0) {
			nd_assert(0);
		}
#endif
	}

	return 0;
}

/// rx buf

static int
__rx_buflist_resize(qtp_endpoint_t *ep, int new_size)
{
	nd_int_t old_size;
	qtp_packet_t **new_pkt_lst;

	if (new_size == 0) {
		if (!ep->rx.buf_lst.lst)
			return 0;
		if (ep->rx.buf_lst.cnt != 0) {
			nd_assert(0);
			return 0;
		}
		qtp_free(ep->rx.buf_lst.lst);
		ep->rx.buf_lst.lst = NULL;
		ep->rx.buf_lst.size = 0;
		return 0;
	}

	old_size = ep->rx.buf_lst.size;

	if (new_size == old_size) return 0;
	if (new_size < old_size) {
		/// 逻辑上, 只有当所有数据被recv后, 我们才减小buf_lst.size,
		/// 以减少内存占用
		if (ep->rx.buf_lst.cnt) {
			nd_assert(0);
			return 0;
		}
	}

	new_pkt_lst = qtp_calloc(new_size * sizeof(qtp_packet_t *));
	if (!new_pkt_lst) {
		return -1;
	}

	if (ep->rx.buf_lst.lst) {
		if (ep->rx.buf_lst.cnt > 0) {
			qtp_packet_t *pkt;
			nd_int_t i;
			for (i = 0; i < old_size; i++) {
				pkt = ep->rx.buf_lst.lst[i];
				if (pkt) {
					new_pkt_lst[pkt->seg.seq % new_size] = pkt;
					nd_assert(!pkt->acked && pkt->seg.seq > ep->rx.next_seq);
				}
			}
		}
		qtp_free(ep->rx.buf_lst.lst);
	}

	ep->rx.buf_lst.lst = new_pkt_lst;
	ep->rx.buf_lst.size = new_size;

	return 0;
}

static int
__rx_buflist_put(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_int_t *is_retrans)
{
	int pos;
	nd_uint_t size, len, old_size;

	old_size = ep->rx.buf_lst.size;
	size = nd_seq_diff(pkt->seg.seq, ep->rx.next_seq) + 1;
	len = qtp_packet_length(pkt);

	nd_assert(size > 0);

	if (is_retrans)
		*is_retrans = 0;

	if (size > ep->rx.buf_lst.max_size) {
		nd_assert(0);
		return -1;
	}

	if (size > old_size) {
		nd_uint_t x, new_size;
		if (old_size < st_init_rx_buf_size)
			old_size = st_init_rx_buf_size;

		x = size / old_size +
			((size % old_size) ? 1 : 0);

		new_size = x * old_size;
		if (new_size > ep->rx.buf_lst.max_size)
			new_size = ep->rx.buf_lst.max_size;

		if (-1 == __rx_buflist_resize(ep, new_size)) {
			qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOBUF);
			ep->bitset.error = 1;
			return -1;
		}
	}

	pos = pkt->seg.seq % ep->rx.buf_lst.size;

	if (!ep->rx.buf_lst.lst[pos]) {
		ep->rx.buf_lst.lst[pos] = pkt;
		ep->rx.buf_lst.cnt++;
	}
	else {
		/// retrans packet
		if (ep->rx.buf_lst.lst[pos]->seg.seq != pkt->seg.seq) {
			qtp_log(ND_LOG_LV_BUG, "[__rx_buflist_put]: org_seq=%u, retrans_seq=%u",
				ep->rx.buf_lst.lst[pos]->seg.seq, pkt->seg.seq);
			nd_assert(0);
		}
		if (is_retrans)
			*is_retrans = 1;

#ifdef __QTP_TEST_TXRX_BUFLST_BUG__
		if (pkt->seg.len != ep->rx.buf_lst.lst[pos]->seg.len ||
			memcmp(pkt->seg.data, ep->rx.buf_lst.lst[pos]->seg.data, pkt->seg.len - QTP_SEG_DATA_OFFSET) != 0) {
			nd_assert(0);
		}
#endif
	}

	__test_bug(ep);
	return 0;
}

void
qtp_ep_enable_debug_info(qtp_endpoint_t *ep, int b)
{
	if (b) {
		if (!ep->debug_info)
			ep->debug_info = qtp_calloc(sizeof(qtp_ep_debug_info_t));
	}
	else {
		if (ep->debug_info) {
			qtp_free(ep->debug_info);
			ep->debug_info = NULL;
		}
	}
}

void
qtp_ep_enable_stat_info(qtp_endpoint_t *ep, int b)
{
	if (b) {
		ep->bitset.stat = 1;
		if (!ep->stat_info) {
			ep->stat_info = qtp_calloc(sizeof(qtp_ep_stat_info_t));
			ep->stat_info->last_tm = nd_get_ts();
		}
	}
	else {
		ep->bitset.stat = 0;
		if (ep->stat_info) {
			qtp_free(ep->stat_info);
			ep->stat_info = NULL;
		}
	}
}

int 
qtp_ep_change_ccmode(qtp_endpoint_t *ep, qtp_opt_ccmode_t *ccm)
{
	struct qtp_cc_s *new_cc;
	new_cc = NULL;

	if (ep->cc && ccm->mode == ep->cc_mode)
		return 0;

	if (ccm->mode == EQTP_CC_MODE_BBR) {
		qtp_cc_bbr_t *cc = qtp_bbr_create(ep, ccm);
		new_cc = (struct qtp_cc_s*)cc;
	}
	else if (ccm->mode == EQTP_CC_MODE_FIXRATE) {
		qtp_cc_fixrate_t *cc = qtp_fixrate_create(ep, ccm);
		new_cc = (struct qtp_cc_s*)cc;
	}
	else if (ccm->mode == EQTP_CC_MODE_BBR2) {
		qtp_cc_bbr2_t *cc = qtp_bbr2_create(ep, ccm);
		new_cc = (struct qtp_cc_s*)cc;
	}

	if (!new_cc) {
		return -1;
	}

	if (ep->cc) {
		new_cc->inflight = ep->cc->inflight;
		ep->cc->fp->destroy(ep, ep->cc);
		ep->cc = NULL;
	}

	ep->cc_mode = ccm->mode;
	ep->cc = new_cc;
	ep->cc->fp->start(ep);
	return 0;
}

qtp_sys_notify_t* 
qtp_ep_pop_sysnotify(qtp_endpoint_t *ep)
{
	qtp_sys_notify_t *sn;

	nd_spinlock_lock(&ep->sys_notify_pool_lock);
	if (ep->sys_nptify_pool) {
		sn = ep->sys_nptify_pool;
		ep->sys_nptify_pool = ep->sys_nptify_pool->link;
		nd_spinlock_unlock(&ep->sys_notify_pool_lock);
		return sn;
	}
	nd_spinlock_unlock(&ep->sys_notify_pool_lock);
	
	sn = nd_calloc(sizeof(qtp_sys_notify_t));
	if (sn) {
		qtp_sys_notify_init(sn, 0);
	}
	return sn;
}

void
qtp_ep_push_sysnotify(qtp_endpoint_t *ep, qtp_sys_notify_t *sn)
{
	qtp_sys_notify_recycle(sn, 0);

	nd_spinlock_lock(&ep->sys_notify_pool_lock);
	sn->link = ep->sys_nptify_pool;
	ep->sys_nptify_pool = sn;
	nd_spinlock_unlock(&ep->sys_notify_pool_lock);
}

qtp_endpoint_t*
qtp_ep_create(struct qtp_channel_s *ch, char *epid, int hash, qtp_ep_param_t *param)
{
	qtp_endpoint_t *ep;

	ep = qtp_global_pool_get_ep();
	if (ep) {
		qtp_ep_recycle_init(ep);
	}
	else {
		if (g_qtp_global->segment_mem_uplimit > 0) {
			nd_uint64_t old_size;
			old_size = nd_atom_add(&g_qtp_global->curr_segment_mem, __QTP_EP_MEM_SIZE__);
			if (old_size + __QTP_EP_MEM_SIZE__ >= g_qtp_global->segment_mem_uplimit) {
				nd_atom_sub(&g_qtp_global->curr_segment_mem, __QTP_EP_MEM_SIZE__);
				return NULL;
			}
		}

		ep = qtp_calloc(sizeof(qtp_endpoint_t));
		if (!ep) {
			nd_atom_sub(&g_qtp_global->curr_segment_mem, __QTP_EP_MEM_SIZE__);
			return NULL;
		}
		fd_obj_init(&ep->base);
	}

	ep->base.type = EQTP_FD_OBJ_TYPE_EP;
	ep->status = EQTP_EP_STATUS_ZERO;
	
	if (0 != qtp_ep_init(ep, ch, epid, hash, param)) {
		nd_atom_sub(&g_qtp_global->curr_segment_mem, __QTP_EP_MEM_SIZE__);
		fd_obj_uninit(&ep->base);
		qtp_free(ep);
		return NULL;
	}
	return ep;
}

int
qtp_ep_recycle_init(qtp_endpoint_t *ep)
{
	ep->ch = NULL;
	memset(&ep->remote_addr, 0, sizeof(ep->remote_addr));
	memset(&ep->rto_info, 0, sizeof(ep->rto_info));
	memset(&ep->rtt_stat, 0, sizeof(ep->rtt_stat));
	/// tx

	ep->skh_idx = 0;
	ep->skh_begin_msec = 0;

	ep->cc = NULL;
	ep->fec = NULL;
	ep->debug_info = NULL;
	ep->stat_info = NULL;
	ep->sys_nptify_pool = NULL;
	memset(&ep->Xnagle, 0, sizeof(ep->Xnagle));
	memset(&ep->short_loss_info, 0, sizeof(ep->short_loss_info));
	memset(&ep->long_loss_info, 0, sizeof(ep->long_loss_info));

	ep->locked_posted_event_pool.used = 0;

	memset(&ep->bitset, 0, sizeof(ep->bitset));
	ep->bitset.recycle = 1;
	return 0;
}

int
qtp_ep_init(qtp_endpoint_t *ep, struct qtp_channel_s *ch, char *epid, int hash, qtp_ep_param_t *param)
{
	if (param && (param->flag & EQTP_EP_CREATE_FLAG_UNRELIABLE)){
#ifdef QTP_HAS_UNRELIABLE
		ep->bitset.unreliable = 1;
#else
		qtp_log(ND_LOG_LV_ERROR, "donot support unreliable stream mode");
		return -1;
#endif
	}

	/// copy guid
	qtp_epid_cpy(ep->epid, epid);
	ep->rbnode_in_ch.key = hash;

	if (!qtp_ch_valid(ch))
		return -1;

	/// 生成描述符, 并插入全局映射表
	ep->base.idx = qtp_fdtable_insert(&g_qtp_global->fdtable, ep);
	if (ep->base.idx == -1) {
		return -1;
	}

	/// bind to channel
	ep->ch = ch;
	if (0 != ch->fp->bind_ep(ch, ep))
		goto err_end1;

	ep->rto_retans_mode = EQTP_RTO_RETANS_MODE_NORMAL;
	ep->fast_retans_mode = EQTP_FAST_RETRANS_MODE_NORMAL;

	ep->tx.buf_lst.max_size = ch->max_snd_buf_size;
	ep->tx.buf_lst.size = st_init_tx_buf_size;
	ep->tx.buf_lst.lst = qtp_calloc(ep->tx.buf_lst.size * sizeof(qtp_packet_t*));
	if (!ep->tx.buf_lst.lst)
		goto err_end2;
	
	ep->rx.buf_lst.max_size = ch->max_rcv_buf_size;
	if (ep->rx.buf_lst.max_size > (nd_uint_t)ch->max_recv_pkt_size)
		ep->rx.buf_lst.max_size = (nd_uint_t)ch->max_recv_pkt_size;

	ep->rx.buf_lst.size = st_init_rx_buf_size;
	ep->rx.buf_lst.lst = qtp_calloc(ep->rx.buf_lst.size * sizeof(qtp_packet_t*));
	if (!ep->rx.buf_lst.lst)
		goto err_end2;

	/// common
	/// 初始MSS从ch继承
	ep->mss = ch->ep_mss;
	ep->rtt_stat.rtt = 10000;
	ep->rtt_stat.rtt_smp = ep->rtt_stat.rtt;
	ep->rtt_stat.rtt_dev = (ep->rtt_stat.rtt >> 1);
	ep->rtt_stat.rto = ep->rtt_stat.rtt + (ep->rtt_stat.rtt_dev << 2);	

	ep->rto_info.gain = 1;
	ep->rto_info.rto_min = 100000;
	ep->rto_info.rto_max = 10000000;
	if (ep->bitset.use_min_rto) {
		ep->rto_info.rto_min = 50000;
	}

	/// bitset
	if (!ep->bitset.unreliable) {
		ep->bitset.Xnagle_enable = 1;
		ep->bitset.merge = 1;
		ep->bitset.chk_inner_addr = 1;
	}

	/// send timer
	nd_tq_node_init(&ep->send_tm_node);
	ep->send_tm_node.handle_timer_out = &__handle_next_send_timer_out;

	/// rto timer
	nd_tq_node_init(&ep->rto_tm_node);
	ep->rto_tm_node.handle_timer_out = &__handle_rto_timer_out;

	/// tx zero timer
	nd_tq_node_init(&ep->tx_zerownd_tm_node);
	ep->tx_zerownd_tm_node.handle_timer_out = &__handle_tx_zerownd_timer_out;

	/// keeplive timer
	ep->keeplive_msec = 10000;
	nd_tq_node_init(&ep->keeplive_tm_node);
	ep->keeplive_tm_node.handle_timer_out = &__handle_keeplive_timer_out;

	/// delay ack timer
	nd_tq_node_init(&ep->delay_ack_tm_node);
	ep->delay_ack_tm_node.handle_timer_out = &__handle_delayack_timer_out;
	ep->delay_ack_tmo_ms = 10;
	
	/// shakehand or close timer
	nd_tq_node_init(&ep->skh_tm_node);
	ep->skh_tm_node.handle_timer_out = &__handle_shakehand_timer_out;
	/// 默认握手超时，注意: 非@skh_tm_node 定时器超时
	ep->skh_tmo_msec = 30000;
	/// 10 sec
	ep->linger_wait_tmo_msec = 10000;

	/// tx
	ep->tx.pre_hdr_len = 0;
	ep->tx.last_send_us = 0;
	ep->tx.last_probe_us = 0;
	ep->tx.last_push_tm = 0;
	
	ep->tx.isyn_seq = st_isyn_seq;
	ep->tx.next_seq = ep->tx.isyn_seq;
	ep->tx.next_ack_seq = ep->tx.next_seq;
	ep->tx.max_ack_seq = nd_seq_dec(ep->tx.next_seq);
	ep->tx.max_ack_vir_seq = 0;
	
	ep->tx.next_vir_seq = 1;
	ep->tx.first_vir_seq_after_acked = ep->tx.next_vir_seq - 1;

#if 0
	ep->tx.max_seq = ep->tx.next_seq + st_max_tx_buf_size;
#else
	/// 因为接收端会根据实际@ch->max_recv_pkt_size 来限制流控窗口,
	/// 所以@tx.max_seq初始值如此设置更好, 后续会自动根据对端反馈
	/// 的流控窗口来调整大小
	ep->tx.max_seq = ep->tx.next_seq + st_init_tx_buf_size;
#endif

	nd_rbtree_init(&ep->tx.loss_lst,
		&ep->tx.loss_lst_sentinel,
		nd_rbtree_insert_seq_value);

	qtp_txq_init(ep, &ep->tx.que);
	/// 使用@ep->tx.buf_lst.max_size
	ep->tx.que.max_size = adjust_txq_max_size;
	ep->tx.que.free_size = ep->tx.que.max_size;

	/// rx
	/// 默认收到32个分组返回一次staged ack
	ep->rx.max_staged_pkt_cnt = 32;
	ep->rx.staged_pkt_cnt = 0;
	ep->rx.last_snd_staged_ack_us = 0;
	ep->rx.last_snd_staged_ack2_us = 0;
	ep->rx.last_recv_us = 0;
	

	qtp_rxq_init(ep, &ep->rx.que);

	/// rx的相关seq在qtp_ep_init_with_peer()设置

	/// cc
	
	ep->cc_mode = EQTP_CC_MODE_BBR;
	if (1) {
		qtp_opt_ccmode_t ccm;
		if (param){
			ccm = param->cc_mode;
		}
		else{
			memset(&ccm, 0, sizeof(ccm));
			ccm.mode = ep->cc_mode;
		}
		if (0 != qtp_ep_change_ccmode(ep, &ccm)) {
			nd_assert(0);
			goto err_end3;
		}
	}

	/// fec
	if (g_qtp_global->config.fec_enable) {
		ep->fec = nd_calloc(sizeof(qtp_fec_t));
		if (ep->fec) {
			qtp_fec_encoder_init(ep);
			qtp_fec_decoder_init(ep);
		}
	}

	/// xpiem list queue
	if (!ep->bitset.recycle)
		nd_spinlock_init(&ep->xpitem_lst.lock);

	nd_queue_init(&ep->xpitem_lst.queue);

	/// wait notify queue
	if (!ep->bitset.recycle)
		nd_spinlock_init(&ep->wait_notify.lock);

	nd_queue_init(&ep->wait_notify.queue);

	/// status
	if (!ep->bitset.recycle)
		nd_spinlock_init(&ep->status_lock);

	ep->status = EQTP_EP_STATUS_INIT;

	/// notify pool
	if (!ep->bitset.recycle)
		nd_spinlock_init(&ep->sys_notify_pool_lock);

	/// locked_posted_event_pool
	if (!ep->bitset.recycle)
		nd_spinlock_init(&ep->locked_posted_event_pool.lock);

	ep->locked_posted_event_pool.tx_new_data_lev.donot_destroy = 1;
	ep->locked_posted_event_pool.tx_new_data_lev.msg = EQTP_LOCKED_MSG_EP_S_QUE_HAS_NEW_DATA;
	ep->locked_posted_event_pool.tx_new_data_lev.param = ep;

	ep->locked_posted_event_pool.rx_zerownd_change_lev.donot_destroy = 1;
	ep->locked_posted_event_pool.rx_zerownd_change_lev.msg = EQTP_LOCKED_MSG_EP_R_ZERO_WND_CHANGE;
	ep->locked_posted_event_pool.rx_zerownd_change_lev.param = ep;

	ep->locked_posted_event_pool.shutdown_ev.donot_destroy = 1;
	ep->locked_posted_event_pool.shutdown_ev.msg = EQTP_LOCKED_MSG_EP_SHUTDOWN;
	ep->locked_posted_event_pool.shutdown_ev.param = ep;

	ep->locked_posted_event_pool.close_ev.donot_destroy = 1;
	ep->locked_posted_event_pool.close_ev.msg = EQTP_LOCKED_MSG_EP_CLOSE;
	ep->locked_posted_event_pool.close_ev.param = ep;

	ep->locked_posted_event_pool.destroy_ev.donot_destroy = 1;
	ep->locked_posted_event_pool.destroy_ev.msg = EQTP_LOCKED_MSG_EP_DESTROY;
	ep->locked_posted_event_pool.destroy_ev.param = ep;
	return 0;

err_end3:
	ep->bitset.recycle = 0;
	qtp_txq_destroy(ep, &ep->tx.que);
	qtp_rxq_destroy(ep, &ep->rx.que);

err_end2:
	ep->bitset.recycle = 0;
	/// unbind channel
	ep->ch->fp->unbind_ep(ep->ch, ep);

	if (ep->tx.buf_lst.lst)
		qtp_free(ep->tx.buf_lst.lst);
	if (ep->rx.buf_lst.lst)
		qtp_free(ep->rx.buf_lst.lst);

err_end1:
	ep->bitset.recycle = 0;
	if(ep->base.idx > 0) {
		qtp_fdtable_remove(&g_qtp_global->fdtable, ep->base.idx);
		ep->base.idx = -1;
	}
	return -1;
}

int
qtp_ep_init_with_shakehand(qtp_endpoint_t *ep, void *skh, int ack, nd_uint64_t curr_tm)
{
	nd_uint32_t peer_isn;

	if (ep->bitset.unreliable) {
		nd_assert(!skh);
		peer_isn = 1;
		ep->peer_token = 0;
	}
	else {
		nd_assert(skh);
		if (ack) {
			qtp_shakehand_ack_t *s = (qtp_shakehand_ack_t*)skh;
			peer_isn = s->isn;
			ep->peer_token = s->token;
			ep->mss = nd_min(ep->mss, (int)s->mss);
		}
		else {
			qtp_shakehand_t *s = (qtp_shakehand_t*)skh;
			peer_isn = s->isn;
			ep->peer_token = s->token;
			ep->mss = nd_min(ep->mss, (int)s->mss);
		}

		nd_assert(ep->tx.buf_lst.cnt == 0 && ep->rx.buf_lst.cnt == 0);
	}

	ep->rx.next_seq = peer_isn;
	ep->rx.last_max_seq = ep->rx.last_seq = nd_seq_dec(peer_isn);
	ep->rx.last_vir_seq = 0;
	ep->rx.last_snd_staged_ack_us = curr_tm;
	ep->rx.last_snd_staged_ack2_us = ep->rx.last_snd_staged_ack_us;
	/// 如果初始化失败, 这里要设置ep->bitset.error = 1

	return 0;
}

void
qtp_ep_recycle_uninit(qtp_endpoint_t *ep)
{
}

void
qtp_ep_uninit(qtp_endpoint_t *ep)
{
	qtp_packet_t *pkt;
	nd_int_t i, j;
	if (!ep)
		return;

	/// common

	/// tx
	if (ep->tx.buf_lst.lst) {
		for (i = 0, j = 0; i < ep->tx.buf_lst.size && j < ep->tx.buf_lst.cnt; i++) {
			pkt = ep->tx.buf_lst.lst[i];
			if (pkt) {
				j++;
				qtp_packet_destroy(pkt);
				if (pkt == ep->tx.curr_pkt)
					ep->tx.curr_pkt = NULL;
			}
		}
		qtp_free(ep->tx.buf_lst.lst);
		ep->tx.buf_lst.lst = NULL;
		ep->tx.buf_lst.cnt = 0;
		ep->tx.buf_lst.size = 0;
	}
	if (ep->tx.curr_pkt) {
		qtp_packet_destroy(pkt);
		ep->tx.curr_pkt = NULL;
	}

	qtp_txq_destroy(ep, &ep->tx.que);

	/// rx
	if (ep->rx.buf_lst.lst) {
		for (i = 0, j = 0; i < ep->rx.buf_lst.size && j < ep->rx.buf_lst.cnt; i++) {
			pkt = ep->rx.buf_lst.lst[i];
			if (pkt) {
				j++;
				qtp_packet_destroy(pkt);
			}
		}
		qtp_free(ep->rx.buf_lst.lst);
		ep->rx.buf_lst.lst = NULL;
		ep->rx.buf_lst.cnt = 0;
		ep->rx.buf_lst.size = 0;
	}
	qtp_rxq_destroy(ep, &ep->rx.que);

	/// xpiem list queue
	if (!ep->bitset.recycle)
		nd_spinlock_destroy(&ep->xpitem_lst.lock);

	nd_queue_clear(&ep->xpitem_lst.queue);

	/// wait notify queue
	if (!ep->bitset.recycle)
		nd_spinlock_destroy(&ep->wait_notify.lock);

	nd_queue_clear(&ep->wait_notify.queue);

	/// cc
	if (ep->cc) {
		ep->cc->fp->destroy(ep, ep->cc);
		ep->cc = NULL;
	}

	/// fec
	if (ep->fec) {
		qtp_fec_encoder_uninit(ep);
		qtp_fec_decoder_uninit(ep);
		nd_free(ep->fec);
		ep->fec = NULL;
	}

	/// channel
	if (ep->ch) {
		/// remove timer
		ep->ch->evld->fp->remove_timer(ep->ch->evld, &ep->send_tm_node);
		ep->ch->evld->fp->remove_timer(ep->ch->evld, &ep->keeplive_tm_node);
		ep->ch->evld->fp->remove_timer(ep->ch->evld, &ep->delay_ack_tm_node);
		ep->ch->evld->fp->remove_timer(ep->ch->evld, &ep->skh_tm_node);
		ep->ch->evld->fp->remove_timer(ep->ch->evld, &ep->rto_tm_node);
		ep->ch->evld->fp->remove_timer(ep->ch->evld, &ep->tx_zerownd_tm_node);

		/// delete event
		ep->ch->fp->del_ep_event(ep->ch, ep, QTP_EVENT_RD | QTP_EVENT_WR);

		/// unbind channel
		ep->ch->fp->unbind_ep(ep->ch, ep);
	}

	/// 回收fd, 从全局映射表移除
	if (ep->base.idx > 0) {
		qtp_fdtable_remove(&g_qtp_global->fdtable, ep->base.idx);
		ep->base.idx = -1;
	}

	if (ep->debug_info) {
		qtp_free(ep->debug_info);
		ep->debug_info = NULL;
	}

	if (ep->stat_info) {
		qtp_free(ep->stat_info);
		ep->stat_info = NULL;
	}

	if (!ep->bitset.recycle)
		nd_spinlock_destroy(&ep->status_lock);

	if (!ep->bitset.recycle) {
		if (ep->sys_nptify_pool) {
			qtp_sys_notify_t *sn, *next;
			sn = ep->sys_nptify_pool;
			while (sn) {
				next = sn->link;
				qtp_sys_notify_destroy(sn);
				nd_free(sn);
				sn = next;
			}
			ep->sys_nptify_pool = NULL;
		}
		nd_spinlock_destroy(&ep->sys_notify_pool_lock);
	}

	/// locked_posted_event_pool
	if (ep->locked_posted_event_pool.used & (0x01 | 0x02)) {
		qtp_log(ND_LOG_LV_BUG, "ep->locked_posted_event_pool.used");
		nd_assert(0);
	}

	if (!ep->bitset.recycle)
		nd_spinlock_destroy(&ep->locked_posted_event_pool.lock);

	ep->ch = NULL;
}

void
qtp_ep_destroy(qtp_endpoint_t *ep)
{
	nd_atom_val_type r;

	if (!ep) return;

	r = fd_obj_decref(&ep->base);
	if (r == 1) {	
		int ret;
		nd_assert(!ep->bitset.user_hold);
		if (qtp_global_eppool_enable()) {
			ep->bitset.recycle = 1;
			qtp_ep_uninit(ep);
			ret = qtp_global_pool_put_ep(ep);
			if (0 == ret) {
			}
			else {
				/// 置为0, 以便txq, rxq等数据结构在函数qtp_ep_uninit()完全释放
				ep->bitset.recycle = 0;
				/// 再次qtp_ep_uninit
				qtp_ep_uninit(ep);
				fd_obj_uninit(&ep->base);

				if (g_qtp_global->segment_mem_uplimit > 0) {
					nd_atom_sub(&g_qtp_global->curr_segment_mem, __QTP_EP_MEM_SIZE__);
				}
				qtp_free(ep);
			}
		}
		else {
			qtp_ep_uninit(ep);
			fd_obj_uninit(&ep->base);

			if (g_qtp_global->segment_mem_uplimit > 0) {
				nd_atom_sub(&g_qtp_global->curr_segment_mem, __QTP_EP_MEM_SIZE__);
			}
			qtp_free(ep);
		}
	}
	else if ((int)r <= 0) {
		nd_assert(0);
	}
}

void
qtp_ep_close(qtp_endpoint_t *ep, int user_call)
{
	if (user_call) ep->bitset.user_closed = 1;

	if (ep->status >= EQTP_EP_STATUS_FINAL_DESTROY)
		return;

	if (ep->bitset.listen) {
		qtp_ep_change_status(ep, EQTP_EP_STATUS_CLOSE_END);
	}

	if (!qtp_ch_valid(ep->ch)) {
		if (ep->status != EQTP_EP_STATUS_CLOSE_END)
			qtp_ep_change_status(ep, EQTP_EP_STATUS_CLOSE_END);
	}
	else if (ep->status < EQTP_EP_STATUS_CONNECTED) {
		/// 未连接
		qtp_ep_change_status(ep, EQTP_EP_STATUS_CLOSE_END);
	}
	else if (ep->status == EQTP_EP_STATUS_CONNECTED) {
		nd_uint64_t curr_tm;
		curr_tm = nd_get_ts();

		if (user_call && !ep->bitset.error) {
			/// 如果未出错且用户调用了close()
			if (ep->linger_wait_tmo_msec > 0 && qtp_ep_has_tx_data(ep)) {
				/// 如果还有数据未发完, 则进入LINGER_WAIT状态
				qtp_ep_change_status(ep, EQTP_EP_STATUS_LINGER_WAIT);
			}
			else {
				/// 否则进入EQTP_EP_STATUS_CLOSE_WAIT状态
				qtp_ep_change_status(ep, EQTP_EP_STATUS_CLOSE_WAIT);
			}
		}
		else {
			if (ep->bitset.error) {
				qtp_ep_send_ctrl(ep, QTP_PKT_TYPE_BYE, 0, curr_tm);
				qtp_ep_change_status(ep, EQTP_EP_STATUS_CLOSE_END);
			}
			else {
				/// 协议栈主动close, 则进入EQTP_EP_STATUS_CLOSE_WAIT状态
				qtp_ep_change_status(ep, EQTP_EP_STATUS_CLOSE_WAIT);
			}
		}

		if (ep->bitset.unreliable)
			qtp_ep_change_status(ep, EQTP_EP_STATUS_CLOSE_WAIT);

		if (ep->status == EQTP_EP_STATUS_LINGER_WAIT) {
			ep->ch->evld->fp->update_schedule_timer(ep->ch->evld,
				&ep->skh_tm_node,
				curr_tm + ep->linger_wait_tmo_msec * 1000);
		}
		else if (ep->status == EQTP_EP_STATUS_CLOSE_WAIT) {
			qtp_ep_send_ctrl(ep, QTP_PKT_TYPE_BYE, 0, curr_tm);

			if (!ep->bitset.close_wait) {
				qtp_ep_change_status(ep, EQTP_EP_STATUS_CLOSE_END);
			}
			else {
				ep->skh_idx = 1;
				ep->ch->evld->fp->update_schedule_timer(ep->ch->evld,
					&ep->skh_tm_node,
					curr_tm + st_bye_vus[ep->skh_idx]);
			}
		}
	}

	if (ep->bitset.in_ac_q) {
		qtp_acq_remove(&ep->ch->accept_lst, ep);
	}

	if (ep->bitset.notify_close) {
		ep->bitset.notify_close = 0;
		/// closed, 唤醒send, recv调用
		qtp_txq_broadcast(&ep->tx.que);
		qtp_rxq_broadcast(&ep->rx.que);

		/// 唤醒accept调用
		if (ep->bitset.listen) {
			qtp_acq_broadcast(&ep->ch->accept_lst);
			/// todo: 考虑将@ch->accept_lst的ep列表全部close
		}

		qtp_ep_notify_event(ep, QTP_IO_READ | QTP_IO_WRITE);
	}

	/// final check status
	if (ep->status == EQTP_EP_STATUS_CLOSE_END) {
		if (!ep->bitset.user_hold) {
			/// 如果用户不持有ep且处于EQTP_EP_STATUS_CLOSE_END状态
			/// 安全起见, 统一在下一周期destroy
			qtp_locked_posted_event_t *lev;
			qtp_ep_change_status(ep, EQTP_EP_STATUS_FINAL_DESTROY);

			lev = qtp_ep_get_locked_posted_event(ep, EQTP_LOCKED_MSG_EP_DESTROY);
			if (lev) ep->ch->evld->fp->locked_post_event2(ep->ch->evld, lev);

			return;
		}
	}
}

/// notify
void
qtp_ep_notify_event(qtp_endpoint_t *ep, int ev)
{
	nd_queue_t *q;
	qtp_notify_t *en;
	nd_uint64_t tm;

	if (ep->ch->evld->bitset.debug) {
		tm = nd_get_ts();
	}
	nd_spinlock_lock(&ep->wait_notify.lock);
	nd_queue_for_each(q, &ep->wait_notify.queue)
	{
		en = nd_queue_data(q, qtp_notify_t, node);
		if (en->notify)
			en->notify(en, ep, ev);
	}
	nd_spinlock_unlock(&ep->wait_notify.lock);
	if (ep->ch->evld->bitset.debug) {
		ep->ch->evld->debug_info.ep_notify_cnt++;
		ep->ch->evld->debug_info.ep_notify_tm_persec += nd_get_ts() - tm;
	}
}

void
qtp_ep_add_notify(qtp_endpoint_t *ep, qtp_notify_t *en)
{
	nd_spinlock_lock(&ep->wait_notify.lock);
	nd_queue_insert_tail(&ep->wait_notify.queue, &en->node);
	nd_spinlock_unlock(&ep->wait_notify.lock);
}

void
qtp_ep_del_notify(qtp_endpoint_t *ep, qtp_notify_t *en)
{
	nd_queue_t *q;
	qtp_notify_t *the_en;

	nd_spinlock_lock(&ep->wait_notify.lock);
	for (q = ep->wait_notify.queue.next; 
		 q != &ep->wait_notify.queue;) {

		the_en = nd_queue_data(q, qtp_notify_t, node);
		if (the_en == en) {
			nd_queue_remove(q);
			break;
		}
		else
			q = q->next;
	}
	nd_spinlock_unlock(&ep->wait_notify.lock);
}

/// 

static ND_INLINE qtp_packet_t*
__get_next_loss_packet(qtp_endpoint_t *ep, int max_len)
{
	qtp_packet_t *pkt;
	pkt = NULL;

	if (ep->tx.loss_lst.root != &ep->tx.loss_lst_sentinel) {
		nd_rbtree_node_t *rbn;
		nd_uint32_t seq;

		rbn = nd_rbtree_min(ep->tx.loss_lst.root, &ep->tx.loss_lst_sentinel);
		seq = (nd_uint32_t)rbn->key;
		pkt = ep->tx.buf_lst.lst[seq % ep->tx.buf_lst.size];

		if (!pkt || &pkt->node_in_loss != rbn || rbn->key != pkt->seg.seq) {
			if (pkt) {
				qtp_log(ND_LOG_LV_BUG, "[loss_lst], rbn->key=%u, pkt->seg.seq=%u",
					rbn->key, pkt->seg.seq);
			}
			nd_assert(0);
			qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_SYSTEM);
			ep->bitset.error = 1;
			return NULL;
		}
		if (max_len > 0) {
			if ((int)qtp_packet_length(pkt) > max_len)
				return NULL;
		}

		__remove_loss_packet(ep, pkt);
		return pkt;
	}

	return NULL;
}


static qtp_packet_t*
__get_next_send_packet(qtp_endpoint_t *ep, nd_uint64_t tm, int max_len, nd_bool_t stop_in_redundancy)
{
	qtp_packet_t *pkt;
	pkt  = NULL;

	/// 发包优先级：curr_pkt > loss_pkt > 已发送完原始包的block中的冗余包 > 新block的原始包
	if (ep->tx.curr_pkt) {
		pkt = ep->tx.curr_pkt;
		ep->tx.curr_pkt = NULL;
		return pkt;
	}

	pkt = __get_next_loss_packet(ep, max_len);
	if (pkt) {
		/// loss packet: seq不变，vir_seq++
		pkt->seg.vir_seq = ep->tx.next_vir_seq++;
		pkt->rx_max_vir_seq = pkt->seg.vir_seq;
		return pkt;
	}

	if (qtp_ep_has_fec(ep)) {
		pkt = qtp_fec_encoder_get_redundancy_packet(ep);
		if (pkt){
			if (stop_in_redundancy)
				/// fec冗余包不参与merge，若能取到则返回NULL
				return NULL;
			return pkt;
		}
	}

	if (qtp_ep_cc_can_send(ep)) {
		nd_spinlock_lock(&ep->tx.que.lock);
		pkt = qtp_txq_dequeue(ep, max_len);
		nd_spinlock_unlock(&ep->tx.que.lock);
		if (pkt) {
			/// from tx queue
			pkt->seg.seq = ep->tx.next_seq++;
			pkt->seg.vir_seq = ep->tx.next_vir_seq++;
			pkt->rx_max_vir_seq = pkt->seg.vir_seq;
			if (qtp_ep_has_fec(ep) && pkt->fec_type == QTP_PACKET_TYPE_FEC_NORMAL)
				qtp_fec_encoder_try_encode(ep, pkt, tm);
		}
	}

	return pkt;
}

static ND_INLINE void
__tx_set_pkt_hdr(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t tm)
{
	pkt->hdr.ack_seq = ep->rx.next_seq;
	pkt->hdr.ack_vir_seq = ep->rx.last_max_vir_seq;

	pkt->hdr.ts = (nd_uint32_t)tm;
	pkt->hdr.token = ep->peer_token;
	qtp_epid_cpy(pkt->hdr.epid, ep->epid);

	/// 是否需要设置PUSH标志以让对端强制返回ACK
	/// todo:
	if (ep->cc->inflight + ep->mss >= ep->cc->cwnd ||
		qtp_ep_get_snd_wnd(ep) < 2 || /// 尾包
		!qtp_ep_want_to_send(ep) || /// 尾包
		( ep->cc->inflight > ep->cc->cwnd / 2 && (pkt->seg.seq % (1 + ep->cc->cwnd / (16 * ep->mss)) == 0) ) ||
		((nd_uint_t)tm - ep->rtt_stat.update_tm > nd_max(50000, 3*ep->rtt_stat.rtt) && (nd_uint_t)tm - ep->tx.last_push_tm > nd_max(50000, ep->rtt_stat.rtt))
		) {
		pkt->hdr.flag |= QTP_HDR_FLAG_PUSH;
		ep->tx.last_push_tm = (nd_uint_t)tm;
	}

	/// @pkt->hdr.tag  在cdr写入时设置
	/// @pkt->hdr.version  在cdr写入时设置
	/// @pkt->hdr.type 在qtp_txq_enqueue()函数已设置
	/// @pkt->hdr.flag 按需设置
	/// @pkt->hdr.exhdr_len 按需设置

	/// 通告流控窗口
	pkt->hdr.wnd = __get_flow_wnd(ep);
}

nd_bool_t
qtp_ep_cc_can_send(qtp_endpoint_t *ep)
{
	if (ep->bitset.unreliable)
		return 1;
	if (qtp_ep_get_snd_wnd(ep) > 0 && 
		ep->cc->inflight < ep->cc->cwnd)
		return 1;
	else
		return 0;
}

static void
__restore_loss_and_txq_packet(qtp_endpoint_t *ep, qtp_merge_info_t *merge_info)
{
	int i;

	nd_spinlock_lock(&ep->tx.que.lock);
	for (i = merge_info->cnt - 1; i > 0; i--) {
		/// 其他分组还原到loss或者txq（需要倒序插回txq头部）
		if (merge_info->lst[i]->seg.flag & QTP_SEG_FLAG_DATA_DUP) {
			__insert_loss_packet(ep, merge_info->lst[i]);
		}
		else {
			nd_queue_insert_head(&ep->tx.que.queue, &merge_info->lst[i]->queue);
			ep->tx.que.size++;
		}
	}
	nd_spinlock_unlock(&ep->tx.que.lock);
}

qtp_packet_t*
qtp_ep_get_next_send_packet(qtp_endpoint_t *ep, nd_uint64_t tm, qtp_merge_info_t *merge_info)
{
	qtp_packet_t *pkt;
	nd_uint_t pkt_len, merge_len, max_len;

	pkt = NULL;
	merge_len = 0;

	/// 减去头部预留长度(外部协议包裹或者turn等)
	max_len = ep->mss - ep->tx.pre_hdr_len;

	pkt = __get_next_send_packet(ep, tm, -1, ND_FALSE);
	if (!pkt) {
		if (qtp_ep_cc_can_send(ep) && 
			ep->cc->fp->on_app_limited) {
			ep->cc->fp->on_app_limited(ep, tm);
		}
		return NULL;
	}

	/// 设置头部相关字段
	__tx_set_pkt_hdr(ep, pkt, tm);

	/// 冗余包不参与merge
	if (pkt->fec_type == QTP_PACKET_TYPE_FEC_REDUNDANCY){
		qtp_packet_recycle(pkt);
		qtp_packet_write_hdr(pkt);
		/// exhdr的内容已在encode完成时写入
		qtp_packet_add_wr_pos(pkt, QTP_HEAD_LEN + pkt->hdr.exhdr_len + pkt->fec_oti.segment_len);
		return pkt;
	}

	/// 因hdr字段已更新, 故重写头部
	qtp_packet_recycle(pkt);
	qtp_packet_write_hdr(pkt);
	qtp_packet_write_segment(pkt);
	qtp_packet_add_wr_pos(pkt, QTP_HEAD_LEN + pkt->hdr.exhdr_len + pkt->seg.len);

	pkt_len = qtp_packet_length(pkt);

	/// 粗略检查是否有足够的空间进行分组合并
	if (!ep->bitset.merge ||
		pkt_len + QTP_SEG_DATA_OFFSET + 128 >= max_len
		) {
		return pkt;
	}
	
	merge_len = pkt_len;

	/// 获取更多packet以便合并发送
	if (1) {
		qtp_packet_t *new_pkt;
		nd_uint_t space, i;

		merge_info->cnt = 1;
		merge_info->lst[0] = pkt;

		/// 缓存当前next_seq, 以便当packet发送失败时可以还原
		merge_info->old_next_seq = ep->tx.next_seq;
		merge_info->old_next_vir_seq = ep->tx.next_vir_seq;

		/// merge包的格式是：[hdr|exhdr|data]+[exhdr_len|exhdr|data]+...+[exhdr_len|exhdr|data],exhdr_len占2字节
		for (i = 1; i < QTP_PKT_MAX_MERGE_CNT; i++) {
			space = max_len - merge_len;
			if ((int)space <= 0)
				break;
			
			merge_info->lst[i] = __get_next_send_packet(ep, tm, space, ND_TRUE);
			if (!merge_info->lst[i])
				break;

			/// 因hdr字段已更新, 故重写头部
			qtp_packet_recycle(merge_info->lst[i]);
			qtp_packet_write_hdr(merge_info->lst[i]);
			qtp_packet_write_segment(merge_info->lst[i]);
			qtp_packet_add_wr_pos(merge_info->lst[i], QTP_HEAD_LEN + merge_info->lst[i]->hdr.exhdr_len + merge_info->lst[i]->seg.len);

			merge_info->cnt++;
			merge_len += QTP_EXHDR_LEN_OFFSET + merge_info->lst[i]->hdr.exhdr_len + merge_info->lst[i]->seg.len;
		}

		if (i == 1) {
			/// 无需 merge
			merge_info->cnt = 0;
			return pkt;
		}
		
		new_pkt = __merge_packet(ep, merge_len, merge_info);
		if (!new_pkt) {
			/// 还原seq
			ep->tx.next_seq = merge_info->old_next_seq;
			ep->tx.next_vir_seq = merge_info->old_next_vir_seq;

			/// 还原除第一个pkt以外的其他pkt
			__restore_loss_and_txq_packet(ep, merge_info);
			merge_info->cnt = 0;

			return pkt;
		}
		
		/// 设置头部相关字段
		__tx_set_pkt_hdr(ep, new_pkt, tm);

		/// 因hdr字段已更新, 故重写头部
		qtp_packet_recycle(new_pkt);
		qtp_packet_write_hdr(new_pkt);
		qtp_packet_add_wr_pos(new_pkt, merge_len);
		return new_pkt;
	}
	
	return pkt;
}

static qtp_packet_t*
__merge_packet(qtp_endpoint_t *ep, nd_uint_t total_len, qtp_merge_info_t *merge_info)
{
	qtp_packet_t *pkt;
	char *ptr;
	int i;

	pkt = qtp_packet_create(total_len);
	if (!pkt) {
		return NULL;
	}

	pkt->hdr.flag = QTP_HDR_FLAG_MERGE;
	pkt->hdr.type = QTP_PKT_TYPE_DATA;
	pkt->hdr.exhdr_len = merge_info->lst[0]->hdr.exhdr_len;

	ptr = qtp_packet_wr_ptr(pkt) + QTP_HEAD_LEN;
	memcpy(ptr, merge_info->lst[0]->data + QTP_HEAD_LEN, 
		merge_info->lst[0]->hdr.exhdr_len + merge_info->lst[0]->seg.len);
	ptr += merge_info->lst[0]->hdr.exhdr_len + merge_info->lst[0]->seg.len;

	for (i = 1; i < merge_info->cnt; i++) {
		nd_cdr_write_u16((nd_uint8_t *)ptr, nd_htons(merge_info->lst[i]->hdr.exhdr_len));
		ptr += QTP_EXHDR_LEN_OFFSET;
		memcpy(ptr, merge_info->lst[i]->data + QTP_HEAD_LEN,
			merge_info->lst[i]->hdr.exhdr_len + merge_info->lst[i]->seg.len);
		ptr += merge_info->lst[i]->hdr.exhdr_len + merge_info->lst[i]->seg.len;
	}

	return pkt;
}

static void
__restore_packet(qtp_endpoint_t *ep, qtp_packet_t *pkt, qtp_merge_info_t *merge_info)
{
	pkt->hdr.flag &= ~QTP_HDR_FLAG_PUSH;

	if (pkt->fec_type == QTP_PACKET_TYPE_FEC_REDUNDANCY)
		return;

	if (ep->tx.curr_pkt) {
		qtp_log(ND_LOG_LV_BUG, "[curr_pkt]");
		nd_assert(0);
		return;
	}

	/// 1. 不是merge packet
	if (!merge_info || merge_info->cnt == 0) {
		ep->tx.curr_pkt = pkt;
		return;
	}

	/// 2. merge packet, 还原seq
	ep->tx.next_seq = merge_info->old_next_seq;
	ep->tx.next_vir_seq = merge_info->old_next_vir_seq;

	/// 第一个分组仍然缓存到@ep->tx.curr_pkt
	ep->tx.curr_pkt = merge_info->lst[0];

	__restore_loss_and_txq_packet(ep, merge_info);

	/// destroy merge packet
	qtp_packet_destroy(pkt);
}

static ND_INLINE void
__before_send_i(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t tm)
{
	if (ep->cc && ep->cc->fp->on_before_send_packet)
		ep->cc->fp->on_before_send_packet(ep, pkt, tm);

	if (qtp_ep_has_fec(ep) && pkt->fec_type != QTP_PACKET_TYPE_NOT_FEC)
		qtp_fec_encoder_on_before_send_packet(ep, pkt, tm);
}

static void
__before_send(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t tm, qtp_merge_info_t *merge_info)
{
	if (merge_info->cnt == 0) {
		__before_send_i(ep, pkt, tm);
	}
	else {
		int i;
		for (i = 0; i < merge_info->cnt; i++) {
			__before_send_i(ep, merge_info->lst[i], tm);
		}
	}
}

static ND_INLINE int
__after_send_i(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t tm)
{
	nd_uint_t data_len;

	if (pkt->fec_type != QTP_PACKET_TYPE_FEC_REDUNDANCY){
		if (0 != __tx_buflist_put(ep, pkt)) {
			qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOBUF);
			ep->bitset.error = 1;
			return -1;
		}

		data_len = qtp_packet_data_length(pkt);
		if (ep->debug_info) {
			ep->debug_info->total_snd++;
			ep->debug_info->total_snd_bytes += data_len;

			if (pkt->seg.flag & QTP_SEG_FLAG_DATA_DUP) {
				ep->debug_info->total_retrans++;
				ep->debug_info->total_retrans_bytes += data_len;
			}
		}

		if (ep->stat_info) {
			ep->stat_info->snd_bytes_since_last_tm += data_len;
		}

		if (ep->ch->evld->bitset.debug) {
			ep->ch->evld->debug_info.total_snd++;
			ep->ch->evld->debug_info.total_snd_bytes += data_len;
			ep->ch->evld->debug_info.snd_bytes_persec += data_len;

			if (pkt->seg.flag & QTP_SEG_FLAG_DATA_DUP) {
				ep->ch->evld->debug_info.total_retrans++;
				ep->ch->evld->debug_info.total_retrans_bytes += data_len;
			}
		}

		/// 更新loss结构相关字段
		ep->short_loss_info.reocord[ep->short_loss_info.idx].snd++;
		ep->long_loss_info.reocord[ep->long_loss_info.idx].snd++;

		pkt->first_vir_seq_after_acked = ep->tx.first_vir_seq_after_acked;
	}

	if (ep->cc && ep->cc->fp->on_after_send_packet)
		ep->cc->fp->on_after_send_packet(ep, pkt, tm);

	if (qtp_ep_has_fec(ep))
		qtp_fec_encoder_on_snd_packet(ep, pkt, tm);

	return 0;
}

static void
__after_send(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t tm, qtp_merge_info_t *merge_info)
{
	int r;
	r = 0;

	/// data分组都带有ack
	ep->rx.que.rd_size = 0;

	if (merge_info->cnt == 0) {
		r = __after_send_i(ep, pkt, tm);
		if (r != 0)
			__restore_packet(ep, pkt, NULL);
	}
	else {
		int i;
		for (i = 0; i < merge_info->cnt; i++) {
			nd_assert(merge_info->lst[i]->fec_type != QTP_PACKET_TYPE_FEC_REDUNDANCY);

			merge_info->lst[i]->sent_tm = pkt->sent_tm;
			r = __after_send_i(ep, merge_info->lst[i], tm);
			if (r != 0) {
				__restore_packet(ep, pkt, merge_info);
				break;
			}
		}

		/// destroy merge packet
		qtp_packet_destroy(pkt);
	}

	/// 设置RTO定时器(不存在则安装, 已安装则忽略)
	qtp_ep_setup_rto(ep, tm);

	/// DATA分组只能捎带一个ACK序号，不能携带位图,因此仅当所有分组
	/// 都被确认时才移除delay ack定时器
	if (ep->rx.buf_lst.cnt == 0) {
		/// 移除delay ack定时器
		ep->ch->evld->fp->remove_timer(ep->ch->evld, &ep->delay_ack_tm_node);
		/// 重置@rx.staged_pkt_cnt
		ep->rx.staged_pkt_cnt = 0;
		ep->rx.last_snd_staged_ack_us = tm;
	}
}

static int
__send(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t tm)
{
	int r;

	r = ep->ch->fp->send(ep->ch, pkt, &ep->remote_addr);
	if (r == 0) 
		ep->tx.last_send_us = pkt->sent_tm;
	return r;
}

void 
qtp_ep_do_send(qtp_endpoint_t *ep, nd_uint64_t tm, nd_int_t max_cnt)
{
	qtp_packet_t *pkt;
	nd_int_t i, r, delay;
	nd_uint64_t new_tm, next_snd_us;
	qtp_merge_info_t merge_info;

	merge_info.cnt = 0;
	i = 0;  
	r = 0; 
	delay = 0;
	new_tm = tm;

	for (; i < max_cnt || max_cnt < 0; ) {
		if (ep->bitset.error)
			break;

		next_snd_us = __get_next_send_time(ep);
		if (next_snd_us && new_tm + st_snd_alarm_us < next_snd_us) {
			delay = 1;
			if (ep->cc && ep->cc->fp->on_delay_send)
				ep->cc->fp->on_delay_send(ep);

			break;
		}

		if (__over_rate_limit(ep)) {
			delay = 1;
			if (ep->cc && ep->cc->fp->on_delay_send)
				ep->cc->fp->on_delay_send(ep);

			if (qtp_ep_cc_can_send(ep) &&
				ep->cc->fp->on_app_limited) {
				ep->cc->fp->on_app_limited(ep, tm);
			}

			break;
		}

		/// reset @merge_info
		merge_info.cnt = 0;
		pkt = qtp_ep_get_next_send_packet(ep, new_tm, &merge_info);
		if (!pkt) 
			break;

		__before_send(ep, pkt, tm, &merge_info);

#if 0
		{
			// 模拟理想丢包, 即每隔n个包丢1个
			static nd_uint16_t count;
			if (count++ % 5 == 0){
				r = 0;
				pkt->sent_tm = nd_get_ts();
				ep->tx.last_send_us = pkt->sent_tm;
			}
			else{
				r = __send(ep, pkt, tm);
			}
		}
#else
		r = __send(ep, pkt, tm);
#endif

		if (r == 0) {
			i++;
			new_tm = pkt->sent_tm;
			__after_send(ep, pkt, pkt->sent_tm, &merge_info);
		}
		else {
			__restore_packet(ep, pkt, &merge_info);

			if (r != -2) {
				ep->bitset.error = 1;
				if (qtp_ch_valid(ep->ch))
					qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_SEND);
				else
					qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_OSSOCKET);
			}
			break;
		}

		/// 因为有可能merge以及restore失败, @pkt可能被释放
	}

	if (ep->bitset.error) {
		qtp_ep_close(ep, 0);
		return;
	}

	/// 检测tx_zerownd
	if (!ep->bitset.tx_zero_wnd) 
		__check_tx_zerownd(ep, new_tm);

	if (r == -2) {
		ep->ch->fp->add_ep_event(ep->ch, ep, QTP_EVENT_WR);
		return;
	}

	if (qtp_ep_want_to_send(ep)) {
		if (delay)
			__set_tx_timer(ep, new_tm);
		else
			ep->ch->fp->add_ep_event(ep->ch, ep, QTP_EVENT_WR);
	}
}

void
qtp_ep_handle_send(qtp_endpoint_t *ep, nd_uint64_t tm, nd_int_t max_cnt)
{
	if (ep->status > EQTP_EP_STATUS_LINGER_WAIT)
		return;

	qtp_ep_do_send(ep, tm, max_cnt);
}

void
qtp_ep_handle_recv(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t tm)
{
	if (ep->status >= EQTP_EP_STATUS_FINAL_DESTROY) {
		qtp_packet_destroy(pkt);
		return;
	}

	if (ep->bitset.error) {
		qtp_ep_close(ep, 0);
		qtp_packet_destroy(pkt);
		return;
	}

	/// 记录接收时间, 用于keeplive等
	ep->rx.last_recv_us = pkt->recv_tm;

	if (pkt->fec_type != QTP_PACKET_TYPE_NOT_FEC){
		/// 处理fec原始包和冗余包
		qtp_packet_t *curr_pkt, *next_pkt;

		if (ep->status != EQTP_EP_STATUS_CONNECTED) {
			qtp_packet_destroy(pkt);
			return;
		}

		curr_pkt = NULL;
		if (qtp_ep_has_fec(ep))
			qtp_fec_decoder_on_recv_packet(ep, pkt, &curr_pkt);

		if (pkt->fec_type == QTP_PACKET_TYPE_FEC_NORMAL)
			__process_data(ep, pkt, tm);
		else
			qtp_packet_destroy(pkt);

		next_pkt = curr_pkt;
		while (next_pkt){
			curr_pkt = next_pkt;
			next_pkt = curr_pkt->link;
			__process_data(ep, curr_pkt, tm);
		}
	}
	else{
		if (qtp_packet_is_data(pkt)) {
			if (ep->status != EQTP_EP_STATUS_CONNECTED) {
				qtp_packet_destroy(pkt);
				return;
			}
			__process_data(ep, pkt, tm);
		}
		else {
			__process_ctrl(ep, pkt, tm);
			/// ctrl packet 在这里统一释放
			qtp_packet_destroy(pkt);
		}
	}

	if (ep->bitset.error)
		qtp_ep_close(ep, 0);
}

static int
__init_when_connected(qtp_endpoint_t *ep, nd_uint64_t curr_tm)
{
	nd_uint64_t t;

	ep->tx.last_send_us = curr_tm;
	ep->rx.last_recv_us = curr_tm;

	qtp_ep_change_status(ep, EQTP_EP_STATUS_CONNECTED);

	/// setup keeplive timer
	if (ep->debug_info && qtp_log_enable(ND_LOG_LV_DUMP))
		t = curr_tm + 1000000;
	else
		t = curr_tm + ep->keeplive_msec * 1000;
	ep->ch->evld->fp->schedule_timer(ep->ch->evld, &ep->keeplive_tm_node, t);

	if (ep->bitset.accept) {
		/// 由channel负责notify
	}
	else {
		/// notify connect finished
		ep->ch->evld->fp->remove_timer(ep->ch->evld, &ep->skh_tm_node);
		qtp_ep_notify_event(ep, QTP_IO_WRITE);
	}

	if (ep->bitset.chk_inner_addr && ep->ch->protocol == EQTP_PROTOCOL_IP) {
		if (qtp_is_inner_addr((struct sockaddr*)ep->remote_addr.buf, ep->ch->af_inet)) {
			ep->mss = 1440;
			//ep->mss = QTP_MAX_MSS_SIZE;
		}
	}

	return 0;
}

int
qtp_ep_do_unreliable_shakehand(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm)
{
	if (ep->bitset.accept) {
		/// server: 握手请求
		nd_assert(pkt);
		/// 连接已经关闭
		if (ep->status > EQTP_EP_STATUS_CONNECTED) {
			qtp_ch_send_reset(ep->ch, pkt->hdr.epid, pkt->hdr.token,
				EQTP_RESET_CODE_UNDEF,
				&ep->remote_addr);
			return -1;
		}
		if (ep->status < EQTP_EP_STATUS_CONNECTED) {
			/// accept a new endpoint
			__init_when_connected(ep, curr_tm);

			/// insert to accept list
			if (0 != qtp_acq_enqueue(&ep->ch->accept_lst, ep)) {
				/// error
				qtp_ch_send_reset(ep->ch, pkt->hdr.epid, pkt->hdr.token,
					EQTP_RESET_CODE_BACKLOG_LIMITED,
					&ep->remote_addr);
				return -1;
			}

			/// notify 
			nd_spinlock_lock(&ep->ch->listen.lock);
			if (ep->ch->listen.ep) {
				qtp_ep_notify_event(ep->ch->listen.ep, QTP_IO_READ | QTP_IO_WRITE);
			}
			nd_spinlock_unlock(&ep->ch->listen.lock);
			return 0;
		}
	}
	else {
		/// client
		nd_assert(!pkt);
		if (ep->status == EQTP_EP_STATUS_SHAKEHAND) {
			/// connect端必须在SHKEHAND状态
			if (-1 == qtp_ep_init_with_shakehand(ep, NULL, 1, curr_tm)) {
				qtp_ep_close(ep, 0);
				return -1;
			}
			__init_when_connected(ep, curr_tm);
			return 0;
		}
	}

	return -1;
}

static void
__process_shakehand(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm)
{
	/// 连接已经关闭
	if (ep->status > EQTP_EP_STATUS_CONNECTED) {
		qtp_ch_send_reset(ep->ch, pkt->hdr.epid, pkt->hdr.token,
			EQTP_RESET_CODE_UNDEF,
			&ep->remote_addr);
		return;
	}

	if (!(pkt->hdr.flag & QTP_HDR_FLAG_ACK)) {
		/// 握手请求
		if (!ep->bitset.accept)
			return;

		if (ep->status < EQTP_EP_STATUS_CONNECTED) {
			/// accept a new endpoint
			__init_when_connected(ep, curr_tm);

			/// insert to accept list
			if (0 != qtp_acq_enqueue(&ep->ch->accept_lst, ep)) {
				/// error
				qtp_ch_send_reset(ep->ch, pkt->hdr.epid, pkt->hdr.token,
					EQTP_RESET_CODE_BACKLOG_LIMITED,
					&ep->remote_addr);

				qtp_ep_close(ep, 0);
				return;
			}

			/// notify 
			nd_spinlock_lock(&ep->ch->listen.lock);
			if (ep->ch->listen.ep) {
				qtp_ep_notify_event(ep->ch->listen.ep, QTP_IO_READ | QTP_IO_WRITE);
			}
			nd_spinlock_unlock(&ep->ch->listen.lock);
		}

		qtp_ep_send_ctrl(ep, QTP_PKT_TYPE_SHAKEHAND, QTP_HDR_FLAG_ACK, curr_tm);
	}
	else {
		/// ACK
		qtp_shakehand_ack_t skh;
		if (ep->bitset.accept)
			return;

		if (-1 == qtp_shakehand_ack_cdr_read(pkt->hdr.exhd_data,
			pkt->hdr.exhdr_len, &skh)) {
			return;
		}

		if (ep->status == EQTP_EP_STATUS_SHAKEHAND) {
			/// connect端必须在SHKEHAND状态
			if (-1 == qtp_ep_init_with_shakehand(ep, &skh, 1, curr_tm)) {
				qtp_ch_send_reset(ep->ch, pkt->hdr.epid, pkt->hdr.token,
					EQTP_RESET_CODE_UNDEF,
					&ep->remote_addr);

				qtp_ep_close(ep, 0);
				return;
			}
			__init_when_connected(ep, curr_tm);

			if (ep->ch->bitset.shk_0rtt) {
				if (qtp_ep_want_to_send(ep)) {
					ep->ch->fp->add_ep_event(ep->ch, ep, QTP_EVENT_WR);
				}
			}
		}
	}
}

static void
__process_bye(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm)
{
	/// 对端close了, 如果对端是正常close，说明从事务逻辑上该连接已可关闭,
	/// 则本端也直接close, 跳过 EQTP_EP_STATUS_LING_WAIT 状态
	qtp_ep_change_status(ep, EQTP_EP_STATUS_CLOSE_END);

	if (!(pkt->hdr.flag & QTP_HDR_FLAG_ACK)) {
		/// 收到bye请求
		qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_EOF);
		qtp_ep_send_ctrl(ep, QTP_PKT_TYPE_BYE, QTP_HDR_FLAG_ACK, curr_tm);
	}
	else {
		/// 收到bye应答
	}

	qtp_ep_close(ep, 0);
}

static void
__process_probe(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm)
{
	if (pkt->hdr.flag & QTP_HDR_FLAG_ACK) {
		/// 应答
		nd_int32_t ts;
		ts = (nd_int32_t)((nd_uint32_t)curr_tm - pkt->hdr.ts);
		if (ts > 0) {
			//qtp_ep_update_rtt(ep, ts, curr_tm);
		}
	}
	else {		
		/// 请求
		qtp_sctrl_t ctrl;
		memset(&ctrl, 0, sizeof(qtp_sctrl_t));
		ctrl.type = QTP_PKT_TYPE_PROBE;
		ctrl.flag = QTP_HDR_FLAG_ACK | QTP_HDR_FLAG_STAGED_ACK;
		ctrl.pkt_org_ts = pkt->hdr.ts;
		qtp_ep_send_ctrlex(ep, &ctrl, curr_tm);
	}
}

static void 
__check_ack_orderly(qtp_endpoint_t *ep, qtp_packet_t *pkt, qtp_cc_param_t *ccp)
{
	nd_uint64_t curr_tm,  snd_us;

	curr_tm = ccp->tm;
	snd_us = curr_tm - pkt->sent_tm;
	if (snd_us < 50) snd_us = 50;

	/// 默认为有序状态
	ccp->ack_orderly = 1;

	// TODO:注释掉的代码实测无效
	/*if ((nd_int16_t)(ep->tx.max_ack_vir_seq - pkt->first_vir_seq_after_acked) < 0) {
		/// 本次测量的分组批次之前的ack
		ccp->ack_orderly = 0;
	}*/

	if ((pkt->seg.flag & QTP_SEG_FLAG_DATA_DUP) &&
		(nd_int16_t)(ep->tx.max_ack_vir_seq - pkt->seg.vir_seq) < 0) {
		/// 如果该重传包刚发出，此时对原始包的ack到达，将导致测量误差极大
		ccp->ack_orderly = -1;
	}

	if (ccp->ack_orderly != -1) {
		/// 因为一次ack应答内含有对多个分组的确认, 因此我们总是取其中的最小值,
		/// 这样才能更接近真实值
		if (ccp->min_rtt && ccp->min_rtt > snd_us)
			ccp->min_rtt = snd_us;
	}

	if (ccp->ack_orderly != 1)
		return;

	/// 用于rtt更新，仅取有序ack
	if (ccp->min_rtt == 0)
		ccp->min_rtt = snd_us;
}

static void
__on_packet_acked(qtp_endpoint_t *ep, qtp_packet_t *pkt, qtp_cc_param_t *ccp, nd_uint64_t curr_tm)
{
	nd_uint_t pkt_len, data_len;
	if (!pkt) return;

	pkt->acked = 1;
	pkt_len = qtp_packet_length(pkt);

	if (ep->cc->inflight >= pkt_len)
		ep->cc->inflight -= pkt_len;
	else
		ep->cc->inflight = 0;

	ccp->ack_info.bytes += pkt_len;
	ccp->ack_info.cnt++;

	data_len = qtp_packet_data_length(pkt);
	if (ep->debug_info) {
		ep->debug_info->total_ack++;
	}
	if (ep->stat_info) {
		ep->stat_info->total_ack_bytes += data_len;
		ep->stat_info->ack_bytes_since_last_tm += data_len;
	}
	if (ep->ch->evld->bitset.debug) {
		ep->ch->evld->debug_info.total_ack++;
		ep->ch->evld->debug_info.total_ack_bytes += data_len;
	}

	/// 如果存在packet因为rto超时被确认，则记录下该分组的vir_seq
	if (pkt->tmo_retrans_cnt > 0 && 
		(nd_int16_t)(ep->tx.max_ack_vir_seq - pkt->seg.vir_seq) >= 0) {
		if (ccp->ack_info.last_ack_tmo_pkt_vir_seq_is_valid == 0) {
			ccp->ack_info.last_ack_tmo_pkt_vir_seq_is_valid = 1;
			ccp->ack_info.tmo_retrans_cnt = pkt->tmo_retrans_cnt;
			ccp->ack_info.last_ack_tmo_pkt_vir_seq = pkt->seg.vir_seq;
		}
		else if ((nd_int16_t)(ccp->ack_info.last_ack_tmo_pkt_vir_seq - pkt->seg.vir_seq) < 0)
			ccp->ack_info.last_ack_tmo_pkt_vir_seq = pkt->seg.vir_seq;
	}
	if ((pkt->seg.flag & QTP_SEG_FLAG_DATA_DUP) &&
		pkt != ep->tx.curr_pkt &&
		!pkt->bitset.in_loss_lst &&
		(nd_int16_t)(ep->tx.max_ack_vir_seq - pkt->seg.vir_seq) >= 0) {
		ccp->ack_info.have_retrans_acked = 1;
	}

	__check_ack_orderly(ep, pkt, ccp);

	if (ep->cc->fp->on_packet_acked)
		ep->cc->fp->on_packet_acked(ep, pkt, ccp);

	if (qtp_ep_has_fec(ep) && pkt->fec_type == QTP_PACKET_TYPE_FEC_NORMAL)
		qtp_fec_encoder_on_packet_acked(ep, pkt, curr_tm, ccp);
}

static void
__process_ack0(qtp_endpoint_t *ep, qtp_packet_t *pkt, qtp_cc_param_t *ccp, nd_uint64_t curr_tm)
{
	nd_uint32_t s, pos;
	qtp_packet_t *p;
	nd_int16_t vir_diff;

	ep->tx.next_ack_seq = pkt->hdr.ack_seq;

	/// 更新最大虚拟序号
	vir_diff = (nd_int16_t)(pkt->hdr.ack_vir_seq - ep->tx.max_ack_vir_seq);
	if (vir_diff > 0) {
		ep->tx.max_ack_vir_seq = pkt->hdr.ack_vir_seq;
	}

	s = ccp->old_next_ack_seq;
	for (; nd_seq_cmp(s, pkt->hdr.ack_seq) < 0; s = nd_seq_inc(s)) {
		pos = s % ep->tx.buf_lst.size;
		p = ep->tx.buf_lst.lst[pos];
		if (p) {
			__on_packet_acked(ep, p, ccp, curr_tm);

			if (p->bitset.in_loss_lst) {
				/// 从loss列表移除
				__remove_loss_packet(ep, p);
			}
			/// 是当前正待发送的包(可能是loss列表取出的)
			if (p == ep->tx.curr_pkt) {
				ep->tx.curr_pkt = NULL;
			}
			ep->tx.buf_lst.cnt--;
			ep->tx.buf_lst.lst[pos] = NULL;
			qtp_packet_destroy(p);
		}
	}

	/// 更新最大已确认序号
	if (nd_seq_cmp(pkt->hdr.ack_seq, ep->tx.max_ack_seq) > 0)
		ep->tx.max_ack_seq = nd_seq_dec(pkt->hdr.ack_seq);

	__test_bug(ep);
}

static void
__check_sendlst_acked(qtp_endpoint_t *ep, nd_uint32_t seq, nd_uint8_t *bitmap, nd_int_t num,
	nd_uint32_t range_begin_seq, qtp_cc_param_t *ccp, nd_uint64_t curr_tm)
{
	nd_int_t i, j, k, n, pos, cnt;
	nd_uint8_t *p;
	qtp_packet_t *pkt;

	/// 检查seq是否在发送端有效数据区间, 这里比__process_staged_ack()函数
	/// 内的检测范围 -1, 是因为@range_begin_seq必须是已经发送过的seq
	if (!nd_seq_between(seq, range_begin_seq, ep->tx.next_seq) ||
		!nd_seq_in_range(seq, range_begin_seq, ep->tx.buf_lst.size)) {
		return;
	}

	/// 确保 [seq, seq + cnt] 在发送端有效区间: 
	/// [range_begin_seq, range_begin_seq + ep->tx.buf_lst.size)
	n = nd_seq_diff(seq, range_begin_seq);
	if (n + num > ep->tx.buf_lst.size) {
		/// 有可能是延迟到达的ack
		num = ep->tx.buf_lst.size - n;
	}
	cnt = num;

	p = bitmap;
	pos = (seq % ep->tx.buf_lst.size);

	for (i = 0; cnt; i++) {
		k = (cnt > 8 ? 8 : cnt);
		/*if (p[i])*/ {
			for (j = 0; j < k; j++) {
				/// 取余防止回绕溢出
				pkt = ep->tx.buf_lst.lst[(pos + j) % ep->tx.buf_lst.size];
				if (p[i] & (0x01 << j)) {	/// bit == 1		
					if (pkt) {
						__on_packet_acked(ep, pkt, ccp, curr_tm);
						if (pkt->seg.seq == ep->tx.next_ack_seq) {
							/// 被确认的seq 等于 发送端累积确认seq, 则 ++ep->tx.next_ack_seq;
							/// 但是,这个分支应该不会走到
							ep->tx.next_ack_seq++;
							qtp_log(ND_LOG_LV_BUG, "__check_sendlst_acked bug");
							nd_assert(0);
						}
						/// 更新最大已确认序号
						if (nd_seq_cmp(pkt->seg.seq, ep->tx.max_ack_seq) > 0)
							ep->tx.max_ack_seq = pkt->seg.seq;

						/// 数据包已被接收端确认, 移除之
						if (pkt->bitset.in_loss_lst)
							__remove_loss_packet(ep, pkt);

						if (pkt == ep->tx.curr_pkt)
							ep->tx.curr_pkt = NULL;

						qtp_packet_destroy(pkt);
						ep->tx.buf_lst.lst[(pos + j) % ep->tx.buf_lst.size] = NULL;
						ep->tx.buf_lst.cnt--;
					}
				}
			}
		}
		pos += k;
		cnt -= k;
	}

	__test_bug(ep);
}

static void
__process_ack_end(qtp_endpoint_t *ep, qtp_cc_param_t *ccp, qtp_packet_t *pkt)
{
	int upate_rtt;
	upate_rtt = 1;

	__test_bug(ep);

	if (pkt->hdr.flag & QTP_HDR_FLAG_TSLOOPBACK) {
		nd_uint32_t rtt;
		rtt = (nd_uint32_t)ccp->tm - pkt->hdr.ts;
		if ((nd_int32_t)rtt > 0) {
			qtp_ep_update_rtt(ep, rtt, ccp->tm);
			upate_rtt = 0;
		}
	}

	if (ep->tx.buf_lst.cnt == 0) {
		/// 所有分组都被确认, 移除RTO定时器
		qtp_ep_close_rto(ep);
	}
	else if (ccp->ack_info.cnt > 0) {
		/// todo: 如果重启后的rto定时器比原有的时间更早，可能效果更差
		if (ep->rto_retans_mode == EQTP_RTO_RETANS_MODE1) {
			/// 如果低时延模式, 仅最小序号分组被确认才重启定时器
			/*if (ccp->old_next_ack_seq != ep->tx.next_ack_seq) */{
				qtp_ep_restart_rto(ep, ccp->tm);
			}
		}
		else {
			/// 否则, 如果有分组被确认, 则重启RTO定时器; 这说明后续的ack很
			/// 可能就会到达, 避免无效重传
			qtp_ep_restart_rto(ep, ccp->tm);
		}
	}

	if (ccp->ack_info.cnt == 0) {
		return;
	}
	
	/// 更新@tx.first_vir_seq_after_acked
	/// todo: @first_vir_seq_after_acked更新时机与旧版本不同, 需再确认
	if (ep->tx.curr_pkt)
		ep->tx.first_vir_seq_after_acked = ep->tx.curr_pkt->seg.vir_seq;
	else
		ep->tx.first_vir_seq_after_acked = ep->tx.next_vir_seq;

	/// 更新rtt
	if (ccp->min_rtt > 0 && upate_rtt)
		qtp_ep_update_rtt(ep, (nd_uint_t)ccp->min_rtt, ccp->tm);
}

static void
__do_cc(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	if (ccp->ack_info.cnt || ccp->loss_info.cnt)
		__update_loss_info(ep, ccp);

	if (ep->cc && ep->cc->fp->on_cc_event)
		ep->cc->fp->on_cc_event(ep, ccp);

	if (qtp_ep_has_fec(ep))
		qtp_fec_encoder_on_cc_event(ep, ccp);
}

static void
__process_staged_ack(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm)
{
	/* exhdr:
		b0: cnt1, b1: unused, b2-b3: cnt2
		b0-b3: bitmap, ep->r_next_seq ---> ep->r_next_seq + cnt1
		b0-b3: ep->r_next_staged_ack_seq
		b0-bn: bitmap, ep->r_next_staged_ack_seq ---> ep->r_next_staged_ack_seq + cnt2
	*/

	nd_uint32_t max_seq;
	qtp_cc_param_t ccp;

	if (!qtp_packet_is_data(pkt)) {
		if (ep->debug_info)
			ep->debug_info->total_ack_pkt_cnt++;
		if (ep->ch->evld->bitset.debug)
			ep->ch->evld->debug_info.total_ack_pkt_cnt++;
	}

	if (ep->bitset.unreliable) {
		/// 不可靠传输，除了RESET，不出处理任何ctrl
		return;
	}

	memset(&ccp, 0, sizeof(ccp));
	ccp.tm = curr_tm;
	ccp.old_next_ack_seq = ep->tx.next_ack_seq;

	if (!nd_seq_in_range(pkt->hdr.ack_seq, ep->tx.next_ack_seq, ep->tx.buf_lst.size + 1) ||
		!nd_seq_between(pkt->hdr.ack_seq, ep->tx.next_ack_seq, nd_seq_inc(ep->tx.next_seq))
		) {
		/// @ep->tx.buf_lst.size + 1: 因为pkt->hdr.ack_seq表示下一个期望序号, 所以可以
		///                           比实际发送最大序号大1
		/// @ep->tx.buf_lst.size 虽然可动态调整大小, 但有效ack seq
		/// 必须落在该范围内
		if (!qtp_packet_is_data(pkt) && ep->debug_info) {
			ep->debug_info->total_invalid_ack_pkt_cnt++;
		}
		return;
	}

	/// process ack0
	__process_ack0(ep, pkt, &ccp, curr_tm);

	/// 根据wnd计算发送端允许发送的最大序号
	max_seq = pkt->hdr.ack_seq + pkt->hdr.wnd;
	if (nd_seq_cmp(max_seq, ep->tx.max_seq) > 0) {
		nd_uint32_t local_max;
		local_max = ep->tx.next_ack_seq + ep->tx.buf_lst.max_size;
		if (nd_seq_cmp(local_max, max_seq) < 0) {
			max_seq = local_max;
		}
		if (nd_seq_cmp(max_seq, ep->tx.max_seq) > 0) {
			ep->tx.max_seq = max_seq;
		}
	}

	/// 如果有staged ack1 or ack2, 最小size == 4
	if (pkt->hdr.exhdr_len < 4 ||
		!pkt->hdr.exhd_data ||
		qtp_packet_is_data(pkt))
		goto end;
	
	/// process ack1
	ccp.staged_ack_cnt1 = pkt->hdr.exhd_data[0];
	if (ccp.staged_ack_cnt1 == 0)
		goto end;

	/// invalid protocol
	if (ccp.staged_ack_cnt1 > 32) {
		nd_assert(0);
		goto err_end;
	}

	__check_sendlst_acked(ep, pkt->hdr.ack_seq, (nd_uint8_t *)(pkt->hdr.exhd_data + 4), 
		ccp.staged_ack_cnt1, ccp.old_next_ack_seq, &ccp, curr_tm);

	/// process ack2
	ccp.staged_ack_cnt2 = ntohs(*(nd_uint16_t*)(pkt->hdr.exhd_data + 2));
	if (ccp.staged_ack_cnt2 == 0)
		goto end;

	if (ccp.staged_ack_cnt2 > ep->tx.buf_lst.size) {
		nd_assert(0);
		goto err_end;
	}

	if (pkt->hdr.exhdr_len < (12 + (ccp.staged_ack_cnt2 >> 3) + ((ccp.staged_ack_cnt2 & 0x00000007) ? 1 : 0))) {
		nd_assert(0);
		goto err_end;
	}

	if (ccp.staged_ack_cnt2 > 0) {
		nd_uint32_t staged_ack;
		staged_ack = ntohl(*(nd_uint32_t*)(pkt->hdr.exhd_data + 8));
		__check_sendlst_acked(ep, staged_ack, (nd_uint8_t *)(pkt->hdr.exhd_data + 12), 
			ccp.staged_ack_cnt2, ccp.old_next_ack_seq, &ccp, curr_tm);
	}

end:
	__process_ack_end(ep, &ccp, pkt);
#ifdef ND_DEBUG
	if (ep->tx.buf_lst.cnt) {
		nd_assert(ep->tx.buf_lst.lst[ep->tx.next_ack_seq % ep->tx.buf_lst.size]);
	}
#endif
	/// 检测loss
	__check_fast_loss(ep, &ccp);

	if (qtp_ep_has_fec(ep) && (pkt->hdr.flag & QTP_HDR_FLAG_DECODE_COUNT) && ep->fec->last_fec_decode_cnt != pkt->hdr.unused) {
		ccp.loss_info.fec_decode_cnt += pkt->hdr.unused - ep->fec->last_fec_decode_cnt;
		ccp.loss_info.cnt += ccp.loss_info.fec_decode_cnt;
		ep->fec->last_fec_decode_cnt = pkt->hdr.unused;
		ep->debug_info->total_loss += ccp.loss_info.fec_decode_cnt;
		ep->debug_info->total_fec_decode += ccp.loss_info.fec_decode_cnt;
		// 需要扣除因为fec解码而被ack的数量
		ccp.ack_info.cnt = nd_max(0, ccp.ack_info.cnt - ccp.loss_info.fec_decode_cnt);
	}

	/// 当有ack返回或者检测到loss时, 触发拥塞控制事件
	__do_cc(ep, &ccp);

	/// 如果没有设置发送定时器, 则设置. 
	/// 注意: 不一定非要有新的数据被确认才能触发send, 有可能inflight减小了
	///       或者 有新的loss产生等等, 这些都可以触发send
	/// todo: 这里也许可以优化
	if (qtp_ep_want_to_send(ep)) {
		__set_tx_timer(ep, curr_tm);
	}

	/// 如果有新的数据被ack
	if (ccp.old_next_ack_seq != ep->tx.next_ack_seq) {
		nd_int32_t n;
		n = nd_seq_diff(ep->tx.next_ack_seq, ccp.old_next_ack_seq);

		/// 更新@ep->tx.que.free_size
		nd_spinlock_lock(&ep->tx.que.lock);
		ep->tx.que.free_size += n;
		if (ep->tx.que.free_size > ep->tx.que.max_size) {
			ep->tx.que.free_size = ep->tx.que.max_size;
		}
		nd_spinlock_unlock(&ep->tx.que.lock);

		/// 唤醒外部调用
		qtp_ep_notify_event(ep, QTP_IO_WRITE);
	}

	/// 检测流控窗口变化
	if (ep->bitset.tx_zero_wnd && qtp_ep_get_snd_wnd(ep) > 0) {
		ep->bitset.tx_zero_wnd = 0;
		ep->tx_zerownd_backoff = 0;
		ep->ch->evld->fp->remove_timer(ep->ch->evld, &ep->tx_zerownd_tm_node);
	}

	if (ep->status == EQTP_EP_STATUS_LINGER_WAIT && !qtp_ep_has_tx_data(ep)) {
		/// 
		ep->ch->evld->fp->remove_timer(ep->ch->evld, &ep->skh_tm_node);
		__do_lingerwait(ep, curr_tm);
	}

	return;

err_end:
	return;
}

static void
__process_ctrl(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm)
{
	if (ep->bitset.unreliable) {
		/// 不可靠传输只处理RESET信令
		if (pkt->hdr.type != QTP_PKT_TYPE_RESET)
			return;
	}

	switch (pkt->hdr.type) {
	case QTP_PKT_TYPE_SHAKEHAND:
		__process_shakehand(ep, pkt, curr_tm);
		return;
	case QTP_PKT_TYPE_RESET:
		if (pkt->hdr.exhdr_len >= 2 && pkt->hdr.exhd_data) {
			nd_uint16_t rst_code = nd_ntohs(*((nd_uint16_t*)pkt->hdr.exhd_data));
			int err_code;
			switch (rst_code) {
			case EQTP_RESET_CODE_LISTEN_CLOSE:
				err_code = EQTP_ERRCODE_FD_RESET_NOLISTEN;
				break;
			case EQTP_RESET_CODE_BACKLOG_LIMITED:
				err_code = EQTP_ERRCODE_FD_RESET_BACKLOG;
				break;
			case EQTP_RESET_CODE_TMO:
				err_code = EQTP_ERRCODE_FD_RESET_TMO;
				break;
			default:
				err_code = EQTP_ERRCODE_FD_RESET_UNDEF;
				break;
			}

			qtp_ep_set_errcode(ep, err_code);
		}
		
		qtp_ep_change_status(ep, EQTP_EP_STATUS_CLOSE_END);
		qtp_ep_close(ep, 0);
		return;
	case QTP_PKT_TYPE_BYE:
		__process_bye(ep, pkt, curr_tm);
		return;
	case QTP_PKT_TYPE_PROBE:
		if (ep->status != EQTP_EP_STATUS_CONNECTED)
			return;
		__process_probe(ep, pkt, curr_tm);
		break;
	case QTP_PKT_TYPE_STAGED_ACK:
		/// QTP_PKT_TYPE_STAGED_ACK is dummy type, 通过检测flag来处理
		{
			/*if (pkt->hdr.flag & QTP_HDR_FLAG_TSLOOPBACK) {
				nd_uint32_t rtt;
				rtt = (nd_uint32_t)curr_tm - pkt->hdr.ts;
				qtp_ep_update_rtt(ep, rtt, curr_tm);
				}*/
		}
		break;
	default:
		break;
	}

	if (ep->status != EQTP_EP_STATUS_CONNECTED &&
		/// linger wait状态要处理ack
		ep->status != EQTP_EP_STATUS_LINGER_WAIT)
		return;

	if (pkt->hdr.flag & QTP_HDR_FLAG_STAGED_ACK)
		__process_staged_ack(ep, pkt, curr_tm);
}

static void
__on_recv_packet(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t tm)
{
	/// 注意: 因为此时尚未commit, 所以@ep->rx.next_seq还未更新
	nd_uint_t ndata;
	ndata = qtp_packet_data_length(pkt);

	if (ep->debug_info) {
		ep->debug_info->total_rcv++;
		ep->debug_info->total_rcv_bytes += ndata;
		if (pkt->bitset.merge)
			ep->debug_info->total_rcv_merge_pkt_cnt++;
	}

	if (ep->stat_info) {
		ep->stat_info->rcv_bytes_since_last_tm += ndata;
	}

	if (ep->ch->evld->bitset.debug) {
		ep->ch->evld->debug_info.total_rcv++;
		ep->ch->evld->debug_info.total_rcv_bytes += ndata;
		ep->ch->evld->debug_info.rcv_bytes_persec += ndata;
	}
}

static int
__check_commit_rxq(qtp_endpoint_t *ep)
{
	qtp_packet_t *lst, **p, *tmp_pkt;
	nd_uint_t i, size, pos;

	size = 0;
	pos = (ep->rx.next_seq % ep->rx.buf_lst.size);
	lst = NULL;
	p = &lst;
	tmp_pkt = ep->rx.buf_lst.lst[pos];

	i = 0;
	/// 检查是否有数据可以提交给上层, 为减小锁粒度, 这里先缓存到lst
	while (i < ep->rx.buf_lst.size && tmp_pkt) {

		if (ep->status != EQTP_EP_STATUS_CONNECTED) {
			qtp_packet_destroy(tmp_pkt);
		}
		else {
			*p = tmp_pkt;
			p = &((*p)->link);
			size++;
		}

		ep->rx.buf_lst.lst[pos % ep->rx.buf_lst.size] = NULL;
		ep->rx.buf_lst.cnt--;

		pos++;
		i++;

		tmp_pkt = ep->rx.buf_lst.lst[pos % ep->rx.buf_lst.size];
		/// 递增 下一个期望序号
		ep->rx.next_seq = nd_seq_inc(ep->rx.next_seq);
	}

	if (qtp_ep_has_fec(ep))
		qtp_fec_decoder_check_destroy_block(ep, NULL);

	*p = NULL;

	if (lst) {
		nd_uint64_t tm;
		if (ep->ch->evld->bitset.debug) {
			tm = nd_get_ts();
		}
		nd_spinlock_lock(&ep->rx.que.lock);
		qtp_rxq_enqueue_lst(ep, lst);

		/// 检测接收窗口是否为0, 注意: 我们在endpoint内部仅设置@rx_zero_wnd = 1,
		/// 而不做 rx_zero_wnd = 0的检测及设置; 完全由API recv()接口来检测, 并据此发
		/// 送flow wnd改变的通知	
		if (0 == qtp_ep_get_rcv_wnd(ep))
			ep->bitset.rx_zero_wnd = 1;

		nd_spinlock_unlock(&ep->rx.que.lock);

		if (ep->ch->evld->bitset.debug) {
			ep->ch->evld->debug_info.ep_rx_commit_cnt++;
			ep->ch->evld->debug_info.ep_rx_commit_tm_persec += nd_get_ts() - tm;
		}

		/// 唤醒外部调用
		qtp_ep_notify_event(ep, QTP_IO_READ);
	}

	return size;
}

static void
__process_data(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t tm)
{
	nd_int_t is_retrans, commit_cnt, need_ack;
	nd_uint32_t pkt_ts;

	need_ack = 0;
	/// 先检查序号是否在有效区间
	if (!qtp_chk_dataseq(ep, pkt->seg.seq)) {
		/// out of rang
		if (ep->debug_info) {
			ep->debug_info->total_out_of_range++;
		}
		if (ep->ch->evld->bitset.debug) {
			ep->ch->evld->debug_info.total_out_of_range++;
		}
		  
		/// 如果当前没有数据可发送，则需返回ACK, 否则对端可能持续重传
		/// 考虑到大并发时, 处理recv可能需要很长时间，所以暂且立即返回ACK
		//if (0 == qtp_ep_want_to_send_immediately(ep, tm))
			qtp_ep_send_staged_ack(ep, tm, NULL);
		
		qtp_packet_destroy(pkt);
		return;
	}

	__test_bug(ep);

	/// 更新当前已收到的最大vir_seq
	if ((nd_int16_t)(pkt->seg.vir_seq - ep->rx.last_max_vir_seq) > 0) {
		ep->rx.last_max_vir_seq = pkt->seg.vir_seq;
	}

	/// data分组也捎带了ack
	if (pkt->fec_type == QTP_PACKET_TYPE_NOT_FEC)
		__process_staged_ack(ep, pkt, tm);

	/// 缓存收到的分组
	is_retrans = 0;
	if (0 != __rx_buflist_put(ep, pkt, &is_retrans)) {
		qtp_packet_destroy(pkt);
		return;
	}

	/// 是否是重传的分组
	if (is_retrans) {
		if (ep->debug_info) {
			ep->debug_info->total_repeat++;
		}
		if (ep->ch->evld->bitset.debug) {
			ep->ch->evld->debug_info.total_repeat++;
		}
		qtp_packet_destroy(pkt);

		/// 如果当前没有数据可发送，则需返回ACK, 否则对端可能持续重传
		/// 考虑到大并发时, 处理recv可能需要很长时间，所以暂且立即返回ACK
		//if (0 == qtp_ep_want_to_send_immediately(ep, tm))
			qtp_ep_send_staged_ack(ep, tm, NULL);
		return;
	}

	/// 更新@rx.staged_pkt_cnt
	ep->rx.staged_pkt_cnt++;

	/// 更新最近收到的序号
	ep->rx.last_seq = pkt->seg.seq;
	ep->rx.last_vir_seq = pkt->seg.vir_seq;

	/// 更新最近收到的最大序号
	if (nd_seq_cmp(ep->rx.last_max_seq, pkt->seg.seq) < 0) {
		ep->rx.last_max_seq = pkt->seg.seq;
	}

	/// 注意: 因为 此时尚未commit, 所以@ep->rx.next_seq还未来得及更新;
	///       可以考虑将__on_recv_packet()调用时机放入__check_commit_rxq()
	///       函数内
	__on_recv_packet(ep, pkt, tm);

	/// @pkt可能在__check_commit_rxq()后释放
	pkt_ts = pkt->hdr.ts;

	/// 确认是否返回staged ack
	if (
		/// 收到指定数量的分组
		ep->rx.staged_pkt_cnt >= ep->rx.max_staged_pkt_cnt ||
		/// push标志表示需要强制ack
		(pkt->hdr.flag & QTP_HDR_FLAG_PUSH) ||
		/// 重传分组立即ack
		(pkt->seg.flag & QTP_SEG_FLAG_DATA_DUP) ||
		/// 延迟到达的分组
		(nd_int16_t)(ep->rx.last_max_vir_seq - pkt->seg.vir_seq) > 0
		) {
		/// 返回staged ack
		need_ack = 1;
		if (pkt->hdr.flag & QTP_HDR_FLAG_PUSH) {
			/// merge分组实际上只有一个分组, 但在接收端会被拆解成多个分组, 
			/// 且每个拆分的packet 头部都相同, 我们只有必要返回一个ACK即可
			if (pkt->bitset.merge && !pkt->bitset.merge_first)
				need_ack = 0;
		}
	}

	/// 确认是否有数据可以提交给应用层, 并更新@ep->rx.next_seq
	commit_cnt = __check_commit_rxq(ep);

	/// 空洞被填补
	if (commit_cnt > 1)
		need_ack = 1;

	/// 确认是否返回staged ack，如果@tx有数据待发送，则捎带ACK，无需单独返回ack分节
	/// DATA分组只能捎带一个ACK序号，不能携带位图
	if (pkt->fec_type != QTP_PACKET_TYPE_FEC_RECOVERY && need_ack /*&& !qtp_ep_want_to_send(ep)*/) {
		qtp_ep_send_staged_ack(ep, tm, &pkt_ts);
	}
	else {
		/// 如果不能立即返回staged ack, 则启动@delay_ack_tm_node定时器
		/// schedule_timer(): 不存在则安装, 已存在则忽略
		ep->ch->evld->fp->schedule_timer(ep->ch->evld,
			&ep->delay_ack_tm_node,
			tm + nd_min(ep->rtt_stat.rtt, ep->delay_ack_tmo_ms * 1000));
	}

	__test_bug(ep);
}

void
qtp_ep_do_connect(qtp_endpoint_t *ep, nd_uint64_t tm)
{
	if (ep->status >= EQTP_EP_STATUS_CONNECTED)
		return;

	if (ep->bitset.unreliable) {
#ifdef QTP_HAS_UNRELIABLE
		/// 不可靠传输时, 先改变为SHAKEHAND状态
		qtp_ep_change_status(ep, EQTP_EP_STATUS_SHAKEHAND);
		if (-1 == qtp_ep_do_unreliable_shakehand(ep, NULL, tm))
			qtp_ep_close(ep, 0);

		return;
#else
		nd_assert(0);
		return;
#endif
	}

	if (ep->skh_idx == 0) {
		/// 首次
		ep->skh_begin_msec = ((nd_uint_t)tm) / 1000;
		qtp_ep_change_status(ep, EQTP_EP_STATUS_SHAKEHAND);
	}

	qtp_ep_send_ctrl(ep, QTP_PKT_TYPE_SHAKEHAND, 0, tm);

	if (ep->skh_idx < nd_vsizeof(st_skh_vus) - 1)
		ep->skh_idx++;

	/// 重新设置定时器
	ep->ch->evld->fp->update_schedule_timer(ep->ch->evld, 
		&ep->skh_tm_node, 
		tm + st_skh_vus[ep->skh_idx] + __ep_get_cyc_ptm(ep));
}

static ND_INLINE int
__make_shakehand_packet(qtp_endpoint_t *ep, qtp_sctrl_t *sctrl, qtp_packet_t *pkt)
{
	nd_uint8_t *ptr;
	int n;

	ptr = (nd_uint8_t *)pkt->hdr.exhd_data;

	if (!(sctrl->flag & QTP_HDR_FLAG_ACK)) {
		qtp_shakehand_t skh;
		memset(&skh, 0, sizeof(skh));
		if (ep->bitset.unreliable)
			skh.flag = QTP_SHK_FLAG_UNRELIABLE;
		skh.isn = ep->tx.isyn_seq;
		skh.token = ep->base.idx;
		skh.mss = ep->mss;
		n = qtp_shakehand_cdr_write((char *)ptr, -1, &skh);
	}
	else {
		qtp_shakehand_ack_t ack;
		qtp_shakehand_t *skh;
		skh = (qtp_shakehand_t *)sctrl->data;
		memset(&ack, 0, sizeof(ack));
		ack.isn = ep->tx.isyn_seq;
		ack.token = ep->base.idx;
		ack.mss = ep->mss;
		n = qtp_shakehand_ack_cdr_write((char *)ptr, -1, &ack);
	}
	if (n == -1) {
		qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_SYSTEM);
		ep->bitset.error = 1;
		nd_assert(0);
		return -1;
	}
	pkt->hdr.exhdr_len += n;
	return 0;
}

void
qtp_ep_send_staged_ack(qtp_endpoint_t *ep, nd_uint64_t tm, nd_uint32_t *pkt_org_tm)
{
	qtp_sctrl_t ctrl;
	memset(&ctrl, 0, sizeof(qtp_sctrl_t));
	ctrl.type = QTP_PKT_TYPE_STAGED_ACK;
	ctrl.flag = QTP_HDR_FLAG_STAGED_ACK;

	if (pkt_org_tm) {
		ctrl.flag |= QTP_HDR_FLAG_TSLOOPBACK;
		ctrl.pkt_org_ts = *pkt_org_tm;
	}

	/// todo: 考虑优化staged_ack2返回时机
	if (//ep->rx.last_snd_staged_ack2_us + nd_max(ep->rtt_stat.rtt, 10000) < tm &&
		nd_seq_diff(ep->rx.last_max_seq, ep->rx.next_seq) - ep->rx.buf_lst.cnt > 0 &&
		ep->rx.buf_lst.cnt > 0) {
		/// rx buf 存在大量空洞

		/// 减第一段的长度
		ctrl.staged_ack2 = ep->rx.buf_lst.max_size - 32;
		if (ctrl.staged_ack2 > 1024)
			ctrl.staged_ack2 = 1024;
	}
	
	qtp_ep_send_ctrlex(ep, &ctrl, tm);
}

void
qtp_ep_send_ctrl(qtp_endpoint_t *ep, int type, int flag, nd_uint64_t curr_tm)
{
	qtp_sctrl_t ctrl;
	memset(&ctrl, 0, sizeof(qtp_sctrl_t));
	ctrl.type = type;
	ctrl.flag = flag;
	qtp_ep_send_ctrlex(ep, &ctrl, curr_tm);
}

void
qtp_ep_send_ctrlex(qtp_endpoint_t *ep, qtp_sctrl_t *sctrl, nd_uint64_t curr_tm)
{
	qtp_packet_t *pkt;
	int len;

	if (ep->bitset.unreliable) {
		/// 不可靠传输，除了RESET，不发送任何信令
		return;
	}

	if (!qtp_ch_valid(ep->ch))
		return;

	len = QTP_HEAD_LEN + 128;
	if (sctrl->flag & QTP_HDR_FLAG_STAGED_ACK) {
		len += 16;
		if (sctrl->staged_ack2 > 0)
			len += sctrl->staged_ack2 / 8 + 4;
	}

	pkt = qtp_packet_create(len);
	if (!pkt) {
		ep->bitset.error = 1;
		qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOBUF);
		/// qtp_ep_close 函数内会调用qtp_ep_send_ctrlex()发送BYE，因此本函数内
		///   不允许再调用qtp_ep_close, 否则会无限递归
		//qtp_ep_close(ep, 0);
		return;
	}

	/// 通告流控窗口
	pkt->hdr.wnd = __get_flow_wnd(ep);

	pkt->hdr.ack_seq = ep->rx.next_seq;
	pkt->hdr.ack_vir_seq = ep->rx.last_max_vir_seq;
	pkt->hdr.flag = sctrl->flag;
	pkt->hdr.type = sctrl->type;
	qtp_epid_cpy(pkt->hdr.epid, ep->epid);
	pkt->hdr.token = ep->peer_token;
	pkt->hdr.ts = (nd_uint32_t)curr_tm;
	pkt->hdr.exhdr_len = 0;
	pkt->hdr.exhd_data = qtp_packet_wr_ptr(pkt) + QTP_HEAD_LEN;

	if (sctrl->type == QTP_PKT_TYPE_SHAKEHAND) {
		if (0 != __make_shakehand_packet(ep, sctrl, pkt))
			goto do_err;
		/// SHAKEHAND 除了ACK, 没有其他组合标志位
		goto do_build;
	}

	if (sctrl->type == QTP_PKT_TYPE_PROBE) {
		if (sctrl->flag & QTP_HDR_FLAG_ACK) {
			/// todo: 可返回@pkt->hdr.ts除去计算协议栈的处理(停留)时间,
			/// 使得RTT更准确
			pkt->hdr.ts = sctrl->pkt_org_ts;
		}
		else {
		}
		/// PROBE 可能与 QTP_HDR_FLAG_STAGED_ACK组合
	}

	if (sctrl->type == QTP_PKT_TYPE_STAGED_ACK) {
		if (sctrl->flag & QTP_HDR_FLAG_TSLOOPBACK)
			pkt->hdr.ts = sctrl->pkt_org_ts;
	}

	/// 最后, 检测是否设置了QTP_HDR_FLAG_STAGED_ACK标志
	if (sctrl->flag & QTP_HDR_FLAG_STAGED_ACK) {
		if (0 != __make_staged_ack(ep, sctrl, pkt))
			goto do_err;
	}

	if (qtp_ep_has_fec(ep)) {
		pkt->hdr.unused = (nd_uint16_t)ep->fec->debug_info.decoder.decode_pkt_cnt;
		pkt->hdr.flag |= QTP_HDR_FLAG_DECODE_COUNT;
	}

do_build:
	if (0 != qtp_packet_write_hdr(pkt)) {
		qtp_packet_destroy(pkt);
		return;
	}
	qtp_packet_add_wr_pos(pkt, QTP_HEAD_LEN + pkt->hdr.exhdr_len);

	if (0 == __send(ep, pkt, curr_tm)) {
		/// send ok
		if ((sctrl->type == QTP_PKT_TYPE_PROBE) &&
			!(sctrl->flag & QTP_HDR_FLAG_ACK)) {
			/// 更新探测时间
			ep->tx.last_probe_us = curr_tm;
		}

		/// ctrl分组都带有累积ack
		ep->rx.que.rd_size = 0;

		/// 如果成功发送了staged ack
		if (sctrl->flag & QTP_HDR_FLAG_STAGED_ACK) {
			/// 移除delay ack定时器
			ep->ch->evld->fp->remove_timer(ep->ch->evld, &ep->delay_ack_tm_node);
			/// 重置@rx.staged_pkt_cnt
			ep->rx.staged_pkt_cnt = 0;

			ep->rx.last_snd_staged_ack_us = pkt->sent_tm;
			if (sctrl->staged_ack2 > 0)
				ep->rx.last_snd_staged_ack2_us = ep->rx.last_snd_staged_ack_us;
		}
	}

	qtp_packet_destroy(pkt);
	return;

do_err:
	qtp_packet_destroy(pkt);
}

static int
__make_staged_ack(qtp_endpoint_t *ep, qtp_sctrl_t *sctrl, qtp_packet_t *pkt)
{
	nd_int_t cnt1, cnt2, pos, n, i;
	nd_uint8_t *cnt_ptr, *ptr;

	/* exhdr 字段格式:
		b0: cnt1, b1: unused, b2-b3: cnt2
		b0-b3: bitmap, ep->r_next_seq ---> ep->r_next_seq + cnt1
		b0-b3: ep->r_next_staged_ack_seq
		b0-bn: bitmap, ep->r_next_staged_ack_seq ---> ep->r_next_staged_ack_seq + cnt2
	*/
	cnt_ptr = (nd_uint8_t *)pkt->hdr.exhd_data + pkt->hdr.exhdr_len;
	ptr = cnt_ptr + 4;

	if (ep->rx.next_seq == ep->rx.last_max_seq) {
		qtp_log(ND_LOG_LV_BUG, "[__make_staged_ack]");
		nd_assert(0);
	}

	if (ep->rx.buf_lst.cnt == 0) {
		return 0;
	}

	n = nd_seq_diff(ep->rx.last_max_seq, ep->rx.next_seq) + 1;
	cnt1 = 0;

	if (n > 1) {
		if (n > 32) n = 32;

		pos = ep->rx.next_seq % ep->rx.buf_lst.size;
		nd_assert(ep->rx.buf_lst.lst[pos] == NULL);
		/// 实际上, bitmap的第一个bit总为0, 即ep->rx.next_seq 总是未收到
		for (cnt1 = 0; cnt1 < n;) {
			*ptr = 0;
			for (i = 0; i < 8 && cnt1 < n; i++) {
				if (ep->rx.buf_lst.lst[(pos++) % ep->rx.buf_lst.size]) {
					(*ptr) |= (0x01 << i);
				}
				cnt1++;
			}
			ptr++;
		}
	}

	*cnt_ptr = cnt1;

	/// ep->r_next_staged_ack_seq ---> ep->r_next_staged_ack_seq + n
	cnt2 = 0;
	if (sctrl && sctrl->staged_ack2) {
		nd_uint32_t next_staged_seq;
		next_staged_seq = nd_seq_add(ep->rx.next_seq, cnt1);
		n = nd_seq_diff(ep->rx.last_max_seq, next_staged_seq) + 1;

		if (n > 0) {
			if (n > sctrl->staged_ack2)
				n = sctrl->staged_ack2;

			/// 8: staged_ack1(4 bytes) + staged_ack2_seq(4 bytes)
			ptr = cnt_ptr + 8;
			*(nd_uint32_t*)ptr = htonl(next_staged_seq);
			ptr += 4;

			pos = next_staged_seq % ep->rx.buf_lst.size;
			for (; cnt2 < n;) {
				*ptr = 0;
				for (i = 0; i < 8 && cnt2 < n; i++) {
					if (ep->rx.buf_lst.lst[(pos++) % ep->rx.buf_lst.size]) {
						(*ptr) |= (0x01 << i);
					}
					cnt2++;
				}
				ptr++;
			}
		}
	}

	*(nd_uint16_t*)(cnt_ptr + 2) = htons(cnt2);

	if (cnt1 == 0) {
		pkt->hdr.exhdr_len += 4;
	}
	else{
		if (cnt2)
			pkt->hdr.exhdr_len += 12 + (cnt2 >> 3) + ((cnt2 & 0x00000007) ? 1 : 0);
		else
			pkt->hdr.exhdr_len += 8;
	}

	return 0;
}

static void
__handle_next_send_timer_out(nd_tq_node_t *node, nd_uint64_t tm)
{
	qtp_endpoint_t *ep;
	ep = nd_container_of(node, qtp_endpoint_t, send_tm_node);

#if 0
	qtp_ep_do_send(ep, tm, -1);
#else
	/*if (ep->ch->type == EQTP_CH_TYPE_QEUDP && 
		ep->ch->evld->model == EQTP_EVLD_MODEL_QEVENT) {
		/// qevent模式, send直接放入ch的缓冲队列
		qtp_ep_do_send(ep, tm, -1);
		return;
	}*/
	/// 因为一个channel上可能有大量endpoint, 所以one cycle收发次数必须
	/// 由channel统一调度, 这样会对性能造成一些损失, 但有足够的时间片留
	/// 给read, 以保持整体性能
	ep->ch->fp->add_ep_event(ep->ch, ep, QTP_EVENT_WR);
#endif

	/// send timer也处理zero_wnd轮询
}

static void
__handle_keeplive_timer_out(nd_tq_node_t *node, nd_uint64_t tm)
{
	nd_uint64_t	t;
	qtp_endpoint_t *ep;
	ep = nd_container_of(node, qtp_endpoint_t, keeplive_tm_node);

	if (ep->rx.last_recv_us + 3.5 * 1000 * (nd_uint64_t)ep->keeplive_msec < tm) {
		/// time out
		ep->bitset.error = 1;
		qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_KEEPALIVE_TMO);
		qtp_ep_change_status(ep, EQTP_EP_STATUS_CLOSE_END);
		/// send reset
		qtp_ch_send_reset(ep->ch, ep->epid, ep->peer_token,
			EQTP_RESET_CODE_TMO,
			&ep->remote_addr);
	}
	else if (ep->tx.last_send_us + 1000 * (nd_uint64_t)ep->keeplive_msec < tm &&
		ep->tx.buf_lst.cnt == 0 &&
		!ep->tx.curr_pkt &&
		ep->tx.que.size == 0) {
		/// send probe 保持心跳
		qtp_ep_send_ctrl(ep, QTP_PKT_TYPE_PROBE, QTP_HDR_FLAG_STAGED_ACK, tm);
	}

	if (ep->bitset.error || !qtp_ch_valid(ep->ch)) {
		if (!ep->bitset.error) {
			qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_OSSOCKET);
		}
		qtp_ep_close(ep, 0);
		return;
	}

	/// resetup keeplive timer
	if (ep->bitset.stat || ep->bitset.debug)
		t = tm + 1000000;
	else
		t = tm + ep->keeplive_msec * 1000;

	/// 回收tx, rx buf_lst内存
	/// 注意: 尽量不要完全释放buf_list, 否则在代码各个地方都要做有效性检查,
	///       包括buf_list->cnt==0时，对端返回了ack时的各种情况
	if (ep->tx.buf_lst.cnt == 0 &&
		!ep->tx.curr_pkt &&
		ep->tx.que.size == 0) {
		__tx_buflist_resize(ep, st_init_tx_buf_size);
	}
	if (ep->rx.buf_lst.cnt == 0 &&
		ep->rx.que.size == 0) {
		__rx_buflist_resize(ep, st_init_rx_buf_size);
	}

	ep->ch->evld->fp->update_schedule_timer(ep->ch->evld, 
		&ep->keeplive_tm_node, 
		t);

	if (ep->bitset.stat)
		__update_stat_info(ep);

	if (ep->bitset.debug && qtp_log_enable(ND_LOG_LV_DUMP))
		qtp_ep_dump(ep);
}

static void
__handle_delayack_timer_out(nd_tq_node_t *node, nd_uint64_t tm)
{
	qtp_endpoint_t *ep;
	ep = nd_container_of(node, qtp_endpoint_t, delay_ack_tm_node);

	qtp_ep_send_staged_ack(ep, tm, NULL);
}

static void
__do_lingerwait(qtp_endpoint_t *ep, nd_uint64_t tm)
{
	if (ep->status == EQTP_EP_STATUS_LINGER_WAIT) {

		qtp_ep_send_ctrl(ep, QTP_PKT_TYPE_BYE, 0, tm);

		if (!ep->bitset.close_wait) {
			qtp_ep_change_status(ep, EQTP_EP_STATUS_CLOSE_END);
			qtp_ep_close(ep, 0);
			return;
		}
		qtp_ep_change_status(ep, EQTP_EP_STATUS_CLOSE_WAIT);
		ep->skh_idx = 1;
		ep->ch->evld->fp->update_schedule_timer(ep->ch->evld,
			&ep->skh_tm_node,
			tm + st_bye_vus[ep->skh_idx]);
	}
}

static void
__handle_shakehand_timer_out(nd_tq_node_t *node, nd_uint64_t tm)
{
	qtp_endpoint_t *ep;
	ep = nd_container_of(node, qtp_endpoint_t, skh_tm_node);

	if (ep->status < EQTP_EP_STATUS_CONNECTED) {
		/// 作为握手定时器使用
		if (ep->skh_begin_msec + ep->skh_tmo_msec <= ((nd_uint_t)tm) / 1000) {
			/// connect time out
			qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_CONNECT_TMO);
			ep->bitset.error = 1;
		}

		if (!ep->bitset.error && ep->status == EQTP_EP_STATUS_SHAKEHAND)
			qtp_ep_do_connect(ep, tm);

		if (ep->bitset.error) {
			qtp_ep_change_status(ep, EQTP_EP_STATUS_CLOSE_END);
			qtp_ep_close(ep, 0);
		}
		return;
	}
	else {
		/// 作为BYE定时器使用
		if (ep->status == EQTP_EP_STATUS_LINGER_WAIT) {
			__do_lingerwait(ep, tm);
		}
		else if (ep->status == EQTP_EP_STATUS_CLOSE_WAIT) {
			if (++ep->skh_idx > 3) {
				qtp_ep_change_status(ep, EQTP_EP_STATUS_CLOSE_END);
				qtp_ep_close(ep, 0);
				return;
			}
			qtp_ep_send_ctrl(ep, QTP_PKT_TYPE_BYE, 0, tm);
			ep->ch->evld->fp->update_schedule_timer(ep->ch->evld,
				&ep->skh_tm_node,
				tm + st_bye_vus[ep->skh_idx]);
		}
	}
}

static void
__handle_rto_timer_out(nd_tq_node_t *node, nd_uint64_t tm)
{
	qtp_endpoint_t *ep;
	qtp_cc_param_t ccp;

	ep = nd_container_of(node, qtp_endpoint_t, rto_tm_node);

	memset(&ccp, 0, sizeof(ccp));
	ccp.tm = tm;
	ccp.call_flag = CCP_CALL_TMO;

	if (ep->tx.buf_lst.cnt == 0) {
		nd_assert(0);
		ep->rto_info.rto_tm = 0;
		ep->rto_info.gain = 1;
		return;
	}

	__check_rto_loss(ep, &ccp, tm);

	/// 触发拥塞事件
	__do_cc(ep, &ccp);

	/// 有分组loss, 设置发送定时器
	if (qtp_ep_want_to_send(ep)) {
		__set_tx_timer(ep, tm);
	}
}

static void
__handle_tx_zerownd_timer_out(nd_tq_node_t *node, nd_uint64_t tm)
{
	qtp_endpoint_t *ep;
	ep = nd_container_of(node, qtp_endpoint_t, tx_zerownd_tm_node);

	qtp_ep_send_ctrl(ep, QTP_PKT_TYPE_PROBE, QTP_HDR_FLAG_STAGED_ACK, tm);

	/// 是否需继续轮询
	__check_tx_zerownd(ep, tm);
}

void
qtp_ep_setup_rto(qtp_endpoint_t *ep, nd_uint64_t curr_tm)
{
	nd_uint64_t rto, timer;
	if (ep->rto_info.rto_tm == 0) {
		ep->rto_info.gain = 1;
		ep->rto_info.rto_tm = ep->rtt_stat.rto;
	}

	rto = __adjust_rto(ep);
	timer = curr_tm + rto;
	
	/// 不存在则安装, 已安装则忽略
	ep->ch->evld->fp->schedule_timer(ep->ch->evld,
		&ep->rto_tm_node,
		timer);
}

void
qtp_ep_restart_rto(qtp_endpoint_t *ep, nd_uint64_t curr_tm)
{
	nd_uint64_t rto, timer;

	ep->rto_info.gain = 1;
	ep->rto_info.rto_tm = ep->rtt_stat.rto;

	rto = __adjust_rto(ep);
	timer = curr_tm + rto;

	/// 不存在则安装, 已安装则更新
	ep->ch->evld->fp->update_schedule_timer(ep->ch->evld,
		&ep->rto_tm_node,
		timer);
}

void
qtp_ep_close_rto(qtp_endpoint_t *ep)
{
	ep->rto_info.rto_tm = 0;
	ep->rto_info.gain = 1;
	ep->ch->evld->fp->remove_timer(ep->ch->evld, &ep->rto_tm_node);
}

void
qtp_ep_add_loss_packet(qtp_endpoint_t *ep, qtp_packet_t *pkt, qtp_cc_param_t *ccp, int fast_retrans)
{
	nd_uint32_t data_len;
	data_len  = qtp_packet_data_length(pkt);

	/// 清除 收到的大于该序号的ack次数
	pkt->loss_cnt = 0;
	/// 设置DUP标志
	pkt->seg.flag |= QTP_SEG_FLAG_DATA_DUP;
	/// 清除PUSH标志
	pkt->seg.flag &= ~QTP_HDR_FLAG_PUSH;

	if (ep->debug_info) {
		ep->debug_info->total_loss++;
		ep->debug_info->total_loss_bytes += data_len;
		if (fast_retrans) {
			ep->debug_info->total_fast_retrans++;
		}
	}
	if (ep->ch->evld->bitset.debug) {
		ep->ch->evld->debug_info.total_loss++;
		ep->ch->evld->debug_info.total_loss_bytes += data_len;
		if (fast_retrans) {
			ep->ch->evld->debug_info.total_fast_retrans++;
		}
	}

	/// 快速重传 or RTO超时重传
	if (fast_retrans) {
		pkt->fast_retrans_cnt++;
	}
	else {
		pkt->tmo_retrans_cnt++;
		ccp->loss_info.tmo_cnt++;
	}

	ccp->loss_info.cnt++;
	ccp->loss_info.bytes += qtp_packet_length(pkt);

	/// 插入loss列表
	__insert_loss_packet(ep, pkt);

	__on_packet_loss(ep, pkt);
}


static void
__check_rto_loss(qtp_endpoint_t *ep, qtp_cc_param_t *ccp, nd_uint64_t tm)
{
	qtp_packet_t *pkt;
	nd_uint32_t seq;
	nd_uint64_t rto;

	/// 将第一个分组(tx.next_ack_seq)设为loss
	pkt = ep->tx.buf_lst.lst[ep->tx.next_ack_seq % ep->tx.buf_lst.size];
	if (pkt && pkt->wr_locked) {
		/// qevent模式下发送队列锁定, 该packet实际还未被发出去
		/// 如果是RTO定时器回调函数调用，则应重启RTO定时器，否则该定时器将无法再次激活
#if 0
		qtp_ep_restart_rto(ep, tm);
#else
		qtp_ep_setup_rto(ep, tm);
#endif
		return;
	}
	if (!pkt || pkt->bitset.in_loss_lst || pkt == ep->tx.curr_pkt) {
		return;
	}

	/// 添加到loss列表
	qtp_ep_add_loss_packet(ep, pkt, ccp, 0);

	/// 当拥塞窗口已满或者没有新数据要发，且有多个包发出时间超出rto时, 将seq最大的超时包也设为loss, 以便触发快速重传
	if (!qtp_ep_cc_can_send(ep) || ep->tx.que.size == 0) {
		rto = __adjust_rto(ep);
		for (seq = ep->tx.next_seq - 1; seq > ep->tx.next_ack_seq + 2; --seq)
		{
			pkt = ep->tx.buf_lst.lst[seq % ep->tx.buf_lst.size];
			if (pkt && tm - pkt->sent_tm > rto) {
				if (!pkt->bitset.in_loss_lst && pkt != ep->tx.curr_pkt && !pkt->wr_locked)
				{
					qtp_ep_add_loss_packet(ep, pkt, ccp, 0);
					break;
				}
			}
		}
	}

	/// 更新增益系数
	if (ep->bitset.use_min_rto)
		ep->rto_info.gain *= 1.5;
	else
		ep->rto_info.gain += ep->rto_info.gain;
}

static void
__check_fast_loss(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	nd_int_t fast_retrans, i, n, loss_cnt;
	nd_uint32_t seq;
	nd_int16_t vir_diff;
	qtp_packet_t *pkt;
#define MAX_BAD_RETRANS_CNT		(9)
	i = 0; 
	loss_cnt = 0;
	
	n = ccp->staged_ack_cnt1 + ccp->staged_ack_cnt2;

#if 0
	/// 注意: 接收端如果没有全量返回ack 位图，则可能出现ep->tx.max_ack_vir_seq已被更新为
	///       最新值，但超出区间ccp->staged_ack_cnt1 + ccp->staged_ack_cnt2的分组状态却
	///       滞后的情况
	if (ccp->ack_info.have_retrans_acked) {
		nd_int32_t seq_diff;
		seq_diff = nd_seq_diff(ep->tx.next_seq, ep->tx.next_ack_seq);
		if (seq_diff > 0)
			n = nd_max(n, seq_diff);
	}
#endif

	seq = ep->tx.next_ack_seq;

	for (; i < n && nd_seq_cmp(seq, ep->tx.next_seq) < 0;
		seq = nd_seq_inc(seq), i++) {

		fast_retrans = 0;
		pkt = ep->tx.buf_lst.lst[seq % ep->tx.buf_lst.size];
		if (!pkt || pkt->bitset.in_loss_lst || pkt == ep->tx.curr_pkt ||
			/// qevent模式下发送队列锁定, 该packet实际还未被发出去
			pkt->wr_locked)
			continue;

		vir_diff = (nd_int16_t)(ep->tx.max_ack_vir_seq - pkt->rx_max_vir_seq);
		if (vir_diff < 0) {
			if (pkt->bad_loss_cnt < MAX_BAD_RETRANS_CNT &&
				ep->fast_retans_mode > EQTP_FAST_RETRANS_MODE1) {
				pkt->loss_cnt++;
				pkt->bad_loss_cnt++;
			}
		}
		if (vir_diff == 0) {
			if (pkt->bad_loss_cnt < MAX_BAD_RETRANS_CNT &&
				ep->fast_retans_mode > EQTP_FAST_RETRANS_MODE_NORMAL) {
				pkt->loss_cnt++;
				pkt->bad_loss_cnt++;
			}
		}
		if (vir_diff > 0) {
			if (ep->fast_retans_mode > EQTP_FAST_RETRANS_MODE_NORMAL) {
				fast_retrans = 1;
				pkt->rx_max_vir_seq = ep->tx.max_ack_vir_seq;
			}

			if (pkt->loss_cnt == 0) {
				pkt->loss_cnt++;
				pkt->rx_max_vir_seq = ep->tx.max_ack_vir_seq;
			}
			else {
				pkt->loss_cnt += vir_diff;
				pkt->rx_max_vir_seq = ep->tx.max_ack_vir_seq;
			}
			
			if (!qtp_ep_want_to_send(ep) && loss_cnt < 2) {
				/// 若不能发送数据
				fast_retrans = 1;
			}
		}

		if (pkt->loss_cnt > 2) {
			fast_retrans = 1;
		}
		else if (ccp->ack_info.last_ack_tmo_pkt_vir_seq_is_valid && 
			(nd_int16_t)(ccp->ack_info.last_ack_tmo_pkt_vir_seq - pkt->seg.vir_seq) >= 0) {
			/// 如果某个分组因为rto超时重传被确认, 那么所有早于该分组发送的分组都被判定为loss
			/// todo: 是否太激进???
			if (nd_seq_diff(pkt->seg.seq, ep->tx.next_ack_seq) < 4) {
				fast_retrans = 1;
			}
			else if (pkt->bad_loss_cnt < MAX_BAD_RETRANS_CNT &&
				ep->fast_retans_mode > EQTP_FAST_RETRANS_MODE_NORMAL) {
				fast_retrans = 1;
				pkt->bad_loss_cnt += 2;
			}
		}

		if (fast_retrans) {
			qtp_ep_add_loss_packet(ep, pkt, ccp, 1);
			loss_cnt++;
		}
	}
}

static void
__update_loss_info(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	__update_short_loss_rate(ep, ccp);
	__update_long_loss_rate(ep, ccp);
}

static void
__update_short_loss_rate(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	nd_uint64_t i, snd, ack, loss;
	qtp_ep_loss_info_t *li;

	li = (qtp_ep_loss_info_t *)&ep->short_loss_info;
	i = 0, snd = 0, ack = 0, loss = 0;

	for (i = 0; i < sizeof(li->reocord) / sizeof(li->reocord[0]); i++) {
		snd += li->reocord[i].snd;
		ack += li->reocord[i].acked;
		loss += li->reocord[i].loss;
	}

	if (ccp->loss_info.cnt > 0 ||
		li->reocord[li->idx].acked > 64) {
		li->idx++;
		if (li->idx == sizeof(li->reocord) / sizeof(li->reocord[0]))
			li->idx = 0;

		li->reocord[li->idx].snd = 0;
		li->reocord[li->idx].acked = 0;
		li->reocord[li->idx].loss = 0;
	}

	li->reocord[li->idx].acked += ccp->ack_info.cnt;
	li->reocord[li->idx].loss += ccp->loss_info.cnt;

	if (1) {
		nd_uint64_t total_snd = 0, total_ack = 0, total_loss = 0;

		for (i = 0; i < sizeof(li->reocord) / sizeof(li->reocord[0]); i++) {
			total_snd += li->reocord[i].snd;
			total_ack += li->reocord[i].acked;
			total_loss += li->reocord[i].loss;
		}
		if (total_snd < total_loss) total_snd = total_loss;

		li->loss_rate = 1.0f * total_loss / nd_max(1, (total_loss + total_ack));
	}
}

static void
__update_long_loss_rate(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	qtp_ep_loss_info_t *li;
	nd_uint64_t i, snd, ack, loss, curr_tm;

	li = (qtp_ep_loss_info_t *)&ep->long_loss_info;
	curr_tm = ccp->tm;
	i = 0, snd = 0, ack = 0, loss = 0;

	for (i = 0; i < sizeof(li->reocord) / sizeof(li->reocord[0]); i++) {
		snd += li->reocord[i].snd;
		ack += li->reocord[i].acked;
		loss += li->reocord[i].loss;
	}

	if (li->reocord[li->idx].acked > 84 &&
		curr_tm > li->end_tm) {

		li->end_tm = curr_tm + nd_max(10000, ep->rtt_stat.rtt);
		li->idx++;
		if (li->idx == sizeof(li->reocord) / sizeof(li->reocord[0]))
			li->idx = 0;

		li->reocord[li->idx].snd = 0;
		li->reocord[li->idx].acked = 0;
		li->reocord[li->idx].loss = 0;
	}

	li->reocord[li->idx].acked += ccp->ack_info.cnt;
	li->reocord[li->idx].loss += ccp->loss_info.cnt;

	if (1) {
		nd_uint64_t total_snd = 0, total_ack = 0, total_loss = 0;

		for (i = 0; i < sizeof(li->reocord) / sizeof(li->reocord[0]); i++) {
			total_snd += li->reocord[i].snd;
			total_ack += li->reocord[i].acked;
			total_loss += li->reocord[i].loss;
		}
		if (total_snd < total_loss) total_snd = total_loss;

		li->loss_rate = 1.0f * total_loss / nd_max(1, (total_loss + total_ack));
	}
}

void
qtp_ep_update_rtt(qtp_endpoint_t *ep, nd_uint_t rtt_smp, nd_uint64_t curr_tm)
{
	nd_int_t t;

	t = nd_bound((nd_int_t)rtt_smp, RTT_MIN, QTP_RTT_MAX);

	ep->rtt_stat.rtt_smp = t;

	if (!ep->bitset.rtt_get) {
		ep->bitset.rtt_get = 1;
		ep->rtt_stat.rtt = t;
		ep->rtt_stat.rtt_dev = t;
	}

	ep->rtt_stat.rtt_dev = ((ep->rtt_stat.rtt_dev * 3 + (int)abs((int)(t - ep->rtt_stat.rtt))) >> 2);

	ep->rtt_stat.rtt = ((ep->rtt_stat.rtt * 7 + t) >> 3);
	ep->rtt_stat.rtt = nd_bound(ep->rtt_stat.rtt, RTT_MIN, QTP_RTT_MAX);

	ep->rtt_stat.rto = ep->rtt_stat.rtt + (ep->rtt_stat.rtt_dev << 2);
	ep->rtt_stat.rto = nd_bound(ep->rtt_stat.rto, ep->rto_info.rto_min, ep->rto_info.rto_max);

	ep->rtt_stat.update_tm = (nd_uint_t)curr_tm;

	if (ep->cc->fp->on_update_rtt)
		ep->cc->fp->on_update_rtt(ep, ep->rtt_stat.rtt_smp, curr_tm);
}

#ifdef __ND_WIN32__
#pragma warning(disable:4996)
#endif

static void
__update_stat_info(qtp_endpoint_t *ep)
{
	if (ep->stat_info){
		nd_uint64_t curr_tm = nd_get_ts();
		if (curr_tm <= ep->stat_info->last_tm)
			return;
		ep->stat_info->snd_rate = (nd_uint64_t)((double)ep->stat_info->snd_bytes_since_last_tm / ((double)(curr_tm - ep->stat_info->last_tm)) * 1000000.0);
		ep->stat_info->rcv_rate = (nd_uint64_t)((double)ep->stat_info->rcv_bytes_since_last_tm / ((double)(curr_tm - ep->stat_info->last_tm)) * 1000000.0);
		ep->stat_info->ack_rate = (nd_uint64_t)((double)ep->stat_info->ack_bytes_since_last_tm / ((double)(curr_tm - ep->stat_info->last_tm)) * 1000000.0);

		ep->stat_info->snd_bytes_since_last_tm = 0;
		ep->stat_info->rcv_bytes_since_last_tm = 0;
		ep->stat_info->ack_bytes_since_last_tm = 0;
		ep->stat_info->last_tm = curr_tm;
	}
}

void
qtp_ep_print_info(qtp_endpoint_t *ep)
{
	char epid_str[33];
	if (!qtp_log_enable(ND_LOG_LV_PRINT))
		return;

	qtp_epid_tostr(ep->epid, epid_str);
	epid_str[32] = 0;

	qtp_log(ND_LOG_LV_PRINT,
		"ep: id=%s, fd=%d, p=%p\r\n"
		"mix: rtt=%u, rtt_smp=%u, rto_tm=%u(gain=%.2f), inflight=%u, cwnd=%u, mss=%u, cc_mode=%d, rto_retans_mode=%d, fast_retans_mode=%d \r\n\r\n"
		"tx:  next_seq=%u, next_vir_seq=%u, max_seq=%u, next_ack_seq=%u, max_ack_seq=%u, max_ack_vir_seq=%u, que[size=%u, free=%u], buflst[cnt=%u, size=%u]\r\n\r\n"
		"rx:  next_seq=%u, last_seq=%u, last_vir_seq=%u, last_max_vir_seq=%u, last_max_seq=%u, que[size=%u], buflst[cnt=%u, size=%u]\r\n",
		epid_str, ep->base.idx, ep,
		ep->rtt_stat.rtt, ep->rtt_stat.rtt_smp, ep->rto_info.rto_tm, ep->rto_info.gain, ep->cc->inflight, ep->cc->cwnd, ep->mss, ep->cc_mode, ep->rto_retans_mode, ep->fast_retans_mode,
		ep->tx.next_seq, ep->tx.next_vir_seq, ep->tx.max_seq, ep->tx.next_ack_seq, ep->tx.max_ack_seq, ep->tx.max_ack_vir_seq, ep->tx.que.size, ep->tx.que.free_size, ep->tx.buf_lst.cnt, ep->tx.buf_lst.size,
		ep->rx.next_seq, ep->rx.last_seq, ep->rx.last_vir_seq, ep->rx.last_max_vir_seq, ep->rx.last_max_seq, ep->rx.que.size, ep->rx.buf_lst.cnt, ep->rx.buf_lst.size);

	if (ep->tx.buf_lst.cnt) {
		qtp_packet_t *pkt = ep->tx.buf_lst.lst[ep->tx.next_ack_seq % ep->tx.buf_lst.size];
		if (pkt) {
			qtp_log2(ND_LOG_LV_PRINT, 0, "next_ack_pkt: seq=%u, fast_retrans_cnt=%u, tmo_retrans_cnt=%u\r\n",
				pkt->seg.seq, pkt->fast_retrans_cnt, pkt->tmo_retrans_cnt);
		}
	}
}

void 
qtp_ep_dump(qtp_endpoint_t *ep)
{
	if (!qtp_log_enable(ND_LOG_LV_DUMP))
		return;
	
	if (ep->debug_info && ep->stat_info) {
		char srate[64]; char rrate[64]; char epid_str[33];
		qtp_rate_to_str(ep->stat_info->snd_rate, srate);
		qtp_rate_to_str(ep->stat_info->rcv_rate, rrate);
		qtp_epid_tostr(ep->epid, epid_str);
		epid_str[32] = 0;

		qtp_log(ND_LOG_LV_DUMP, 
			"dump info: --------------\r\n\r\n"
			"ep: id=%s, p=%p\r\n\r\n"
			"per_sec: snd_rate=%s, rcv_rate=%s\r\n\r\n"
			"total: snd=%llu, rcv=%llu, loss=%llu, "
			"retrans=%llu, fast_retrans=%llu, fec_decode=%llu, ack=%llu, ack_pkt_cnt=%llu, invalid_ack_pkt_cnt=%llu, "
			"out_of_range=%llu, repeat=%llu, rcv_merge_pkt_cnt=%llu \r\n",
			epid_str, ep,
			srate, rrate,
			ep->debug_info->total_snd, ep->debug_info->total_rcv, ep->debug_info->total_loss,
			ep->debug_info->total_retrans, ep->debug_info->total_fast_retrans, ep->debug_info->total_fec_decode, ep->debug_info->total_ack, ep->debug_info->total_ack_pkt_cnt, ep->debug_info->total_invalid_ack_pkt_cnt,
			ep->debug_info->total_out_of_range, ep->debug_info->total_repeat, ep->debug_info->total_rcv_merge_pkt_cnt);
	}

	qtp_log2(ND_LOG_LV_DUMP, ep->debug_info ? 0 : 1,
		"%s"
		"mix: rtt=%u, rtt_smp=%u, rto_tm=%u(gain=%.2f), inflight=%u, cwnd=%u, mss=%u, cc_mode=%d, rto_retans_mode=%d, fast_retans_mode=%d \r\n\r\n"
		"tx:  next_seq=%u, next_vir_seq=%u, max_seq=%u, next_ack_seq=%u, max_ack_seq=%u, max_ack_vir_seq=%u, que[size=%u, free=%u], buflst[cnt=%u, size=%u]\r\n\r\n"
		"rx:  next_seq=%u, last_seq=%u, last_vir_seq=%u, last_max_vir_seq=%u, last_max_seq=%u, que[size=%u], buflst[cnt=%u, size=%u], long_loss_rate=%.3f\r\n",
		ep->debug_info ? "" : "dump info: --------------\r\n\r\n",
		ep->rtt_stat.rtt, ep->rtt_stat.rtt_smp, ep->rto_info.rto_tm, ep->rto_info.gain, ep->cc->inflight, ep->cc->cwnd, ep->mss, ep->cc_mode, ep->rto_retans_mode, ep->fast_retans_mode,
		ep->tx.next_seq, ep->tx.next_vir_seq, ep->tx.max_seq, ep->tx.next_ack_seq, ep->tx.max_ack_seq, ep->tx.max_ack_vir_seq, ep->tx.que.size, ep->tx.que.free_size, ep->tx.buf_lst.cnt, ep->tx.buf_lst.size,
		ep->rx.next_seq, ep->rx.last_seq, ep->rx.last_vir_seq, ep->rx.last_max_vir_seq, ep->rx.last_max_seq, ep->rx.que.size, ep->rx.buf_lst.cnt, ep->rx.buf_lst.size, ep->long_loss_info.loss_rate);

	if (ep->tx.buf_lst.cnt) {
		qtp_packet_t *pkt = ep->tx.buf_lst.lst[ep->tx.next_ack_seq % ep->tx.buf_lst.size];
		if (pkt) {
			qtp_log2(ND_LOG_LV_DUMP, 0, "next_ack_pkt: seq=%u, fast_retrans_cnt=%u, tmo_retrans_cnt=%u\r\n",
				pkt->seg.seq, pkt->fast_retrans_cnt, pkt->tmo_retrans_cnt);
		}
	}

	if (ep->cc && ep->cc->fp->dump)
		ep->cc->fp->dump(ep);

	if (qtp_ep_has_fec(ep))
		qtp_fec_trace(ep);
}

#ifdef __ND_WIN32__
#pragma warning(default:4996)
#endif