#include "qtp_pre_build.h"
#include "qtp_channel.h"
#include "qtp_alloc.h"
#include "qtp_log.h"
#include "qtp_endpoint.h"
#include "qtp_evld.h"
#include "qtp_global.h"
#include "qtp_ins.h"
#include "qtp_socket_udp.h"
#include "qtp_global.h"

static void
__handle_turn_refresh_timer_out(nd_tq_node_t *node, nd_uint64_t tm);

static void
__ch_do_once_send(qtp_channel_t *ch, nd_uint64_t curr_tm, int max_cnt);

static void
__ch_destroy_xmmsg(qtp_channel_t *ch)
{
#ifdef __ND_HAS_OS_IO_XMMSG
	if (ch->xmm_snd) {
		if (ch->xmm_snd->mmsg) nd_free(ch->xmm_snd->mmsg);
		if (ch->xmm_snd->iov) nd_free(ch->xmm_snd->iov);
		if (ch->xmm_snd->pkts) nd_free(ch->xmm_snd->pkts);
		if (ch->xmm_snd->cb_ctx) nd_free(ch->xmm_snd->cb_ctx);
		nd_free(ch->xmm_snd);
	}
	if (ch->xmm_rcv) {
		if (ch->xmm_rcv->mmsg) nd_free(ch->xmm_rcv->mmsg);
		if (ch->xmm_rcv->iov) nd_free(ch->xmm_rcv->iov);
		if (ch->xmm_rcv->buf) nd_free(ch->xmm_rcv->buf);
		if (ch->xmm_rcv->pkts) nd_free(ch->xmm_rcv->pkts);
		nd_free(ch->xmm_rcv);
	}
#endif
}

static int 
__ch_init_xmmsg(qtp_channel_t *ch)
{
#ifdef __ND_HAS_OS_IO_XMMSG
	if (g_qtp_global->config.enable_xmmsg) {
		ch->xmm_snd = nd_alloc(sizeof(qtp_xmmsg_send_t));
		if (!ch->xmm_snd) 
			goto err_end;

		ch->xmm_snd->mmsg = nd_alloc(sizeof(struct mmsghdr) * g_qtp_global->config.xmmsg_snd_size);
		ch->xmm_snd->iov = nd_alloc(sizeof(nd_iovec_t) * g_qtp_global->config.xmmsg_snd_size);
		ch->xmm_snd->pkts = nd_alloc(sizeof(qtp_packet_iov_t) * g_qtp_global->config.xmmsg_snd_size);
		ch->xmm_snd->cb_ctx = nd_alloc(sizeof(xmm_snd_cb_ctx_t) * g_qtp_global->config.xmmsg_snd_size);

		if (!ch->xmm_snd->mmsg || !ch->xmm_snd->iov || !ch->xmm_snd->pkts || !ch->xmm_snd->cb_ctx)
			goto err_end;

		ch->xmm_rcv = nd_alloc(sizeof(qtp_xmmsg_recv_t));
		if (!ch->xmm_rcv)
			goto err_end;

		ch->xmm_rcv->mmsg = nd_alloc(sizeof(struct mmsghdr) * g_qtp_global->config.xmmsg_rcv_size);
		ch->xmm_rcv->iov = nd_alloc(sizeof(nd_iovec_t) * g_qtp_global->config.xmmsg_rcv_size);
		ch->xmm_rcv->buf = nd_alloc(QTP_MAX_MSS_SIZE * g_qtp_global->config.xmmsg_rcv_size);
		ch->xmm_rcv->pkts = nd_alloc(sizeof(qtp_packet_iov_t) * g_qtp_global->config.xmmsg_rcv_size);
		if (!ch->xmm_rcv->mmsg || !ch->xmm_rcv->iov || !ch->xmm_rcv->buf || !ch->xmm_snd->pkts)
			goto err_end;
	}

	return 0;
err_end:
	g_qtp_global->config.enable_xmmsg = 0;
	__ch_destroy_xmmsg(ch);
	return -1;
#endif
	return 0;
}

int
qtp_ch_init(qtp_channel_t *ch, struct qtp_evld_s *evld)
{
	ch->base.type = EQTP_FD_OBJ_TYPE_CH;
	fd_obj_init(&ch->base);

	/// 生成描述符, 并插入全局映射表
	ch->base.idx = qtp_fdtable_insert(&g_qtp_global->fdtable, ch);
	if (ch->base.idx == -1) {
		fd_obj_uninit(&ch->base);
		return -1;
	}

	__ch_init_xmmsg(ch);

	/// init rbtree eps
	ch_eps_lock_init(&ch->eps);
	nd_rbtree_init(&ch->eps.rbtree,
		&ch->eps.sentinel,
		qtp_ep_rbtree_insert);

	/// accept queue
	qtp_acq_init(&ch->accept_lst);

	/// eps write queue
	nd_queue_init(&ch->eps_wr_q);

	/// init listen
	nd_spinlock_init(&ch->listen.lock);

	/// init @rbnode_in_evld
	ch->rbnode_in_evld.key = (nd_uint64_t)ch;

	/// bind to evld
	ch->evld = evld;
	if (0 != evld->fp->bind_ch(evld, ch)) {
		goto err_end;
	}

	/// turn refresh timer
	ch->turn_refresh_msec = 1000;
	nd_tq_node_init(&ch->turn_refresh_tm_node);
	ch->turn_refresh_tm_node.handle_timer_out = &__handle_turn_refresh_timer_out;

	ch->max_snd_buf_size = QTP_EP_DEFAULT_SND_BUFSIZE;
	ch->max_rcv_buf_size = QTP_EP_DEFAULT_RCV_BUFSIZE;

	ch->ep_mss = 1016;

	return 0;

err_end:
	if (ch->base.idx != -1) {
		qtp_fdtable_remove(&g_qtp_global->fdtable, ch->base.idx);
		ch->base.idx = -1;
	}
	ch_eps_lock_destroy(&ch->eps);
	nd_spinlock_destroy(&ch->listen.lock);
	qtp_acq_destroy(&ch->accept_lst);
	fd_obj_uninit(&ch->base);
	return -1;
}

static ND_INLINE void
__close_all_ep(nd_rbtree_node_t *node, nd_rbtree_node_t *sentinel)
{
	/// @lst: 
	nd_rbtree_node_t *lst;
	qtp_endpoint_t *ep;

	if (node == sentinel)
		return;

	lst = node;
	lst->link = sentinel;

	while (lst != sentinel) {
		node = lst;
		lst = lst->link;

		ep = nd_container_of(node, qtp_endpoint_t, rbnode_in_ch);

		if (node->right != sentinel) {
			node->right->link = lst;
			lst = node->right;
		}
		if (node->left != sentinel) {
			node->left->link = lst;
			lst = node->left;
		}

		/// 关闭ep
		qtp_ep_close(ep, 0);
	}
}

void
qtp_ch_close_eps(qtp_channel_t *ch)
{
	ch_eps_lock(&ch->eps);
	__close_all_ep(ch->eps.rbtree.root, ch->eps.rbtree.sentinel);
	ch_eps_unlock(&ch->eps);
}

void
qtp_ch_uninit(qtp_channel_t *ch)
{
	if (ch->handle_quit_cb)
		ch->handle_quit_cb(ch->base.idx);

	ch->evld->fp->remove_timer(ch->evld, &ch->turn_refresh_tm_node);

	/// accept queue
	qtp_acq_destroy(&ch->accept_lst);

	/// eps write queue
	/// do nothing

	/// destroy rbtree
	ch_eps_lock(&ch->eps);

	if (ch->eps.rbtree.size){
		nd_rbtree_node_t *node;
		qtp_endpoint_t *ep;
		nd_assert(0);
		for (;;) {
			if (ch->eps.rbtree.root == &ch->eps.sentinel)
				break;

			node = nd_rbtree_min(ch->eps.rbtree.root, &ch->eps.sentinel);
			ep = nd_container_of(node, qtp_endpoint_t, rbnode_in_ch);
			ep->bitset.bind_ch = 0;
			nd_rbtree_delete(&ch->eps.rbtree, node);
			qtp_ep_destroy(ep);
		}
		nd_rbtree_clear(&ch->eps.rbtree);
	}

	ch_eps_unlock(&ch->eps);

	ch_eps_lock_destroy(&ch->eps);

	if (ch->evld) {
		/// delete all event
		ch->evld->fp->del_ch_wait_event(ch->evld, ch,
			QTP_EVENT_RD | QTP_EVENT_WR);
		ch->evld->fp->del_ch_posted_event(ch->evld, ch,
			QTP_EVENT_RD | QTP_EVENT_WR);

		/// unbind
		ch->evld->fp->unbind_ch(ch->evld, ch);
	}

	/// listen
	nd_spinlock_destroy(&ch->listen.lock);

	/// xmmsg
	__ch_destroy_xmmsg(ch);

	/// 回收fd, 从全局映射表移除
	if (ch->base.idx > 0) {
		qtp_fdtable_remove(&g_qtp_global->fdtable, ch->base.idx);
		ch->base.idx = -1;
	}

	fd_obj_uninit(&ch->base);
}

int 
qtp_ch_bind_ep(void *ich, struct qtp_endpoint_s *ep)
{
	qtp_channel_t *ch = (qtp_channel_t*)ich;
	if (!qtp_ch_valid(ch))
		return -1;

	ch_eps_lock(&ch->eps);
	if (!ep->bitset.bind_ch) {
		if (qtp_ep_rbtree_find(&ch->eps.rbtree, &ch->eps.sentinel, (nd_uint_t)ep->rbnode_in_ch.key, ep->epid)) {
			ch_eps_unlock(&ch->eps);
			qtp_log(ND_LOG_LV_ERROR, "epid error: the same epid(%s) exists", ep->epid);
			if (ch->evld->bitset.debug) {
				ch->evld->debug_info.epid_err_cnt++;
			}
			return -1;
		}
		ep->bitset.bind_ch = 1;	
		nd_rbtree_insert(&ch->eps.rbtree, &ep->rbnode_in_ch);
		if (ch->evld->bitset.debug) {
			ch->evld->debug_info.eps++;
		}
	}
	ch_eps_unlock(&ch->eps);
	return 0;
}

void
qtp_ch_unbind_ep(void *ich, struct qtp_endpoint_s *ep)
{
	qtp_channel_t *ch;
	ch = (qtp_channel_t*)ich;

	ch_eps_lock(&ch->eps);
	if (ep->bitset.bind_ch) {
		if (ep->bitset.in_wr_q) {
			/// 若obj->bitset.in_wr_q==1，能确保该操作是在evld线程进行
			qtp_ch_del_ep_event(ich, ep, QTP_EVENT_WR);
		}
		ep->bitset.bind_ch = 0;	
		nd_rbtree_delete(&ch->eps.rbtree, &ep->rbnode_in_ch);
		if (ch->evld->bitset.debug) {
			ch->evld->debug_info.eps--;
		}
	}
	ch_eps_unlock(&ch->eps);
}

int
qtp_ch_add_ep_event(void *ich, struct qtp_endpoint_s *ep, int ev)
{
	qtp_channel_t *ch = (qtp_channel_t*)ich;
	if (ev & QTP_EVENT_WR) {
		/*if (!ep->bitset.in_wr_q && !ch->wr_ev.in_wait_q && !ch->bitset.wr_pending) {
			qtp_ep_handle_send(ep, nd_get_ts(), -1);
			return 0;
		}*/
		/// 先将@ep加入channel->eps_wr_q
		if (!ep->bitset.in_wr_q) {
			ep->bitset.in_wr_q = 1;
			nd_queue_insert_tail(&ch->eps_wr_q, &ep->wr_qnode);
		}
		/// 再检查是否要为channel向evld注册write事件
		if (!ch->wr_ev.in_posted_q &&
			!ch->wr_ev.in_wait_q) {
			/// 仅当有数据要写时才注册写事件, 并优先使用posted event
			if (ch->bitset.wr_pending) {
				/// 如果channel不可写, 则注册写事件
				ch->evld->fp->add_ch_wait_event(ch->evld, ch, QTP_EVENT_WR);
			}
			else 
				ch->evld->fp->add_ch_posted_event(ch->evld, ch, QTP_EVENT_WR);
		}
	}

	if (ev & QTP_EVENT_RD) {
		/// ep不会注册读事件
		nd_assert(0);
	}
	return 0;
}

void
qtp_ch_del_ep_event(void *ich, struct qtp_endpoint_s *ep, int ev)
{
	qtp_channel_t *ch = (qtp_channel_t*)ich;
	if (ev & QTP_EVENT_WR) {
		if (ep->bitset.in_wr_q) {
			ep->bitset.in_wr_q = 0;
			nd_queue_remove(&ep->wr_qnode);
		}
	}
}

static struct qtp_endpoint_s*
__find_or_create_ep(qtp_channel_t *ch, qtp_packet_t *pkt, qtp_addr_t *from_addr)
{
	struct qtp_endpoint_s *ep;
	nd_uint_t hash;
	nd_uint64_t curr_tm;
	int fast_find;

	ep = NULL;
	curr_tm = pkt->recv_tm;

	fast_find = 0;
	if ((int)pkt->hdr.token > 0) {
		ep = __qtp_fdtable_findep(&g_qtp_global->fdtable, (int)pkt->hdr.token, pkt->hdr.epid, ch);
	}

	hash = qtp_epid_hash(pkt->hdr.epid);

	if (!ep) {
		ch_eps_lock(&ch->eps);
		ep = qtp_ep_rbtree_find(&ch->eps.rbtree, &ch->eps.sentinel, hash, pkt->hdr.epid);
		ch_eps_unlock(&ch->eps);
	}

	if (!ep) {
		if (pkt->hdr.flag & QTP_HDR_FLAG_UNRALIABLE) {
#ifdef QTP_HAS_UNRELIABLE
			qtp_ep_param_t param;
			/// 不可靠传输，首个到达的DATA分组即视为握手
			if (!qtp_packet_is_data(pkt))
				goto do_err;
			
			param.flag = EQTP_EP_CREATE_FLAG_UNRELIABLE;
			param.cc_mode.mode = EQTP_CC_MODE_FIXRATE;
			//param.cc_mode.fixrate_snd_inter_us = 10;
			param.cc_mode.fixrate_snd_inter_us = 1024*1024*100;

			if (!ch->bitset.listen_enable)
				goto do_err;

			/// 创建一个ep
			ep = qtp_ep_create(ch, pkt->hdr.epid, hash, &param);
			if (!ep)
				goto do_err;

			ep->bitset.accept = 1;
			memcpy(&ep->remote_addr, from_addr, sizeof(qtp_addr_t));

			if (-1 == qtp_ep_init_with_shakehand(ep, NULL, 0, curr_tm)) {
				qtp_ep_destroy(ep);
				ep = NULL;
				goto do_err;
			}
			if (-1 == qtp_ep_do_unreliable_shakehand(ep, pkt, curr_tm)) {
				qtp_ep_destroy(ep);
				ep = NULL;
				goto do_err;
			}
#else
			goto do_err;
#endif
		}
		else {
			qtp_shakehand_t skh;
			qtp_ep_param_t param;

			param.flag = 0;
			param.cc_mode.mode = EQTP_CC_MODE_BBR;

			/// 如果ep不存在, 则只处理shakehand的请求
			if (pkt->hdr.type != QTP_PKT_TYPE_SHAKEHAND ||
				(pkt->hdr.flag & QTP_HDR_FLAG_ACK)) {
				goto do_err;
			}

			if (!ch->bitset.listen_enable)
				goto do_err;

			if (-1 == qtp_shakehand_cdr_read(pkt->hdr.exhd_data,
				pkt->hdr.exhdr_len, &skh)) {
				goto do_err;
			}

			param.cc_mode.mode = skh.cc_mode;

			/// 创建一个ep
			ep = qtp_ep_create(ch, pkt->hdr.epid, hash, &param);
			if (!ep)
				goto do_err;

			ep->bitset.accept = 1;
			memcpy(&ep->remote_addr, from_addr, sizeof(qtp_addr_t));

			if (-1 == qtp_ep_init_with_shakehand(ep, &skh, 0, curr_tm)) {
				qtp_ep_destroy(ep);
				ep = NULL;
				goto do_err;
			}

			/// ep的其它初始化操作在 qtp_ep_on_recv()->__process_ctrl()处理
		}
	}
	else {
		/// 总是使用最新的地址
		memcpy(&ep->remote_addr, from_addr, sizeof(qtp_addr_t));
	}

	return ep;

do_err:
	if (pkt->hdr.type == QTP_PKT_TYPE_SHAKEHAND ||
		pkt->hdr.type == QTP_PKT_TYPE_DATA ||
		pkt->hdr.type == QTP_PKT_TYPE_PROBE) {
		qtp_ch_send_reset(ch, pkt->hdr.epid, pkt->hdr.token,
			EQTP_RESET_CODE_UNDEF,
			from_addr);
	}
	return NULL;
}

void
qtp_ch_process_packet(void *ich, qtp_packet_t *pkt, qtp_addr_t *from_addr)
{
	qtp_channel_t *ch = (qtp_channel_t*)ich;
	struct qtp_endpoint_s *ep ;
	nd_uint64_t begin_tm, tm;

	tm = pkt->recv_tm;
	if (ch->evld->bitset.debug) {
		begin_tm = nd_get_ts();
	}

	ep = __find_or_create_ep(ch, pkt, from_addr);

	if (ch->evld->bitset.debug) {
		ch->evld->debug_info.rd_disp_cnt_persec++;
		ch->evld->debug_info.findep_cnt++;
		ch->evld->debug_info.findep_tm_persec += nd_get_ts() - begin_tm;
	}

	if (!ep || ep->bitset.listen) {
		qtp_packet_destroy(pkt);
		return;
	}
	if (pkt->org_recv_tm && pkt->org_recv_tm < tm) {
		nd_minmax_update(&ch->evld->cyc_process_tm, tm - pkt->org_recv_tm, tm, NULL);
	}
	qtp_ep_handle_recv(ep, pkt, tm);

	//if (ep->bitset.in_wr_q && !ch->bitset.wr_pending) {
	//	ep->ch->fp->del_ep_event(ep->ch, ep, QTP_EVENT_WR);
	//	qtp_ep_handle_send(ep, tm, -1);
	//}
	//else {
	//	//__ch_do_once_send(ch, tm, 1);
	//}
}

void
qtp_ch_send_reset(void *ich, char *epid, nd_uint32_t token, int err_code, qtp_addr_t *to_addr)
{
	qtp_channel_t *ch = (qtp_channel_t*)ich;
	qtp_packet_t *pkt;
	nd_uint8_t *ptr;

	pkt = qtp_packet_create(QTP_HEAD_LEN + 8);
	if (!pkt) {
		return;
	}

	pkt->hdr.type = QTP_PKT_TYPE_RESET;
	qtp_epid_cpy(pkt->hdr.epid, epid);
	pkt->hdr.exhdr_len = 2;
	pkt->hdr.token = token;

	ptr = (nd_uint8_t*)qtp_packet_wr_ptr(pkt) + QTP_HEAD_LEN;
	*((nd_uint16_t*)ptr) = nd_htons(err_code);

	qtp_packet_write_hdr(pkt);
	qtp_packet_add_wr_pos(pkt, QTP_HEAD_LEN + pkt->hdr.exhdr_len);

	ch->fp->send(ich, pkt, to_addr);
	qtp_packet_destroy(pkt);
}

static void
__ch_do_once_send(qtp_channel_t *ch, nd_uint64_t curr_tm, int max_cnt)
{
	nd_queue_t *q;
	qtp_endpoint_t *ep;

	if (nd_queue_is_empty(&ch->eps_wr_q))
		return;

	q = nd_queue_head(&ch->eps_wr_q);

	ep = nd_queue_data(q, qtp_endpoint_t, wr_qnode);
	/// 清除@ep->bitset.in_wr_q标志
	ep->bitset.in_wr_q = 0;
	/// 移除ep
	nd_queue_remove(q);
	/// process read event
	qtp_ep_handle_send(ep, curr_tm, max_cnt);
}

void
qtp_ch_handle_write(qtp_event_context_t *ctx, qtp_event_t *ev)
{
	nd_queue_t *q, *tail;
	qtp_endpoint_t *ep;
	qtp_channel_t *ch;
	int is_tail;
	nd_uint64_t last_snd;
	nd_int_t cycle_wr_cnt, i;
	nd_uint64_t curr_tm, begin_tm, limited_tm;

	ch = (qtp_channel_t *)nd_queue_data(ev, qtp_channel_t, wr_ev);
	if (!qtp_ch_valid(ch)) {
		return;
	}

	last_snd = ch->total_snd;
	is_tail = 0;
	cycle_wr_cnt = (nd_uint_t)ch->evld->qtp_ins->config.cycle_wr_cnt;
	limited_tm = ch->evld->qtp_ins->config.cycle_wr_limited_us;

	/// 防止在遍历过程中被反复添加到队列, 因此这里先获取尾部元素
	tail = nd_queue_tail(&ch->eps_wr_q);

	curr_tm = nd_get_ts();
	begin_tm = curr_tm;

	for(i = 0;; i++) {
		if (!qtp_ch_valid(ch))
			break;
		if (nd_queue_is_empty(&ch->eps_wr_q))
			break;

		q = nd_queue_head(&ch->eps_wr_q);

		if (q == tail)
			is_tail = 1;

		ep = nd_queue_data(q, qtp_endpoint_t, wr_qnode);
		/// 清除@ep->bitset.in_wr_q标志
		ep->bitset.in_wr_q = 0;
		/// 移除ep
		nd_queue_remove(q);
		/// process read event
		qtp_ep_handle_send(ep, curr_tm,
			cycle_wr_cnt > 0 ? cycle_wr_cnt - (nd_int_t)(ch->total_snd - last_snd) : -1);

		if (ch->evld->bitset.debug) {
			ch->evld->debug_info.wr_disp_cnt_persec++;
		}

		if (i % 4 == 0)
			curr_tm = nd_get_ts();

		if (is_tail ||
			ch->bitset.wr_pending ||
			(i > 3 && limited_tm > 0 && curr_tm - begin_tm > limited_tm) ||
			(cycle_wr_cnt > 0 && ch->total_snd - last_snd > cycle_wr_cnt)) {
			break;
		}
	}

	if (ch->evld->bitset.debug) {
		if (curr_tm && begin_tm)
			ch->evld->debug_info.wr_disp_tm_persec += curr_tm - begin_tm;
	}

	if (!qtp_ch_valid(ch))
		return;

	if (ch->bitset.wr_pending) {
		/// 如果channel不可写, 则注册写事件
		ch->evld->fp->add_ch_wait_event(ch->evld, ch, QTP_EVENT_WR);
		return;
	}

	if (!nd_queue_is_empty(&ch->eps_wr_q)) {
		/// 如果未写完, 则等到next cycle再写, 留出时间片给读以及定时器队列分派
		ch->evld->fp->add_ch_posted_event(ch->evld, ch, QTP_EVENT_WR);
	}
}

static void 
__ch_handle_read(qtp_channel_t *ch, qtp_event_t *ev)
{
	qtp_packet_t *pkt;
	qtp_addr_t addr;
	nd_int_t r, i, cycle_rd_cnt;
	nd_uint64_t curr_tm, begin_tm, limited_tm;

	cycle_rd_cnt = ch->evld->qtp_ins->config.cycle_rd_cnt;
	limited_tm = ch->evld->qtp_ins->config.cycle_rd_limited_us;
	r = 0;
	curr_tm = begin_tm = 0;

	for (i = 0; i < cycle_rd_cnt || cycle_rd_cnt < 1; i++) {
		if (!qtp_ch_valid(ch))
			break;

		if (i > 3 && begin_tm &&
			limited_tm > 0 && curr_tm - begin_tm > limited_tm)
			break;

		pkt = NULL;
		r = ch->fp->recv(ch, &pkt, &addr);
		if (r != 0) {
			break;
		}
		if (!pkt) {
			continue;
		}

		curr_tm = pkt->recv_tm;
		if (begin_tm == 0)
			begin_tm = pkt->recv_tm;

		if (0 != qtp_packet_parse(pkt) ||
			!qtp_epid_is_valid(pkt->hdr.epid)) {
			qtp_packet_destroy(pkt);
			continue;
		}

		if (pkt->hdr.flag & QTP_HDR_FLAG_MERGE) {
			int j;
			qtp_merge_info_t merge_info;
			merge_info.cnt = 0;
			if (0 != qtp_packet_parse_merge(pkt, &merge_info)) {
				qtp_packet_destroy(pkt);
				continue;
			}
			for (j = 0; j < merge_info.cnt; j++) {
				qtp_ch_process_packet(ch, merge_info.lst[j], &addr);
			}
		}
		else {
			qtp_ch_process_packet(ch, pkt, &addr);
		}
	}

	if (ch->evld->bitset.debug) {
		if (curr_tm && begin_tm)
			ch->evld->debug_info.rd_disp_tm_persec += curr_tm - begin_tm;
	}

	if (!qtp_ch_valid(ch)) {
		/// 因为channel总是会注册读事件,所以出错时, 统一在此close eps;
		/// 也许可以考虑由应用层自己决定是否close ep
		qtp_ch_close_eps(ch);
		return;
	}

	if (ch->bitset.rd_pending) {
		ch->evld->fp->add_ch_wait_event(ch->evld, ch, QTP_EVENT_RD);
	}
	else {
		ch->evld->fp->add_ch_posted_event(ch->evld, ch, QTP_EVENT_RD);
	}
}

static void
__ch_handle_readv(qtp_channel_t *ch, qtp_event_t *ev)
{
	qtp_packet_iov_t iov[QTP_CH_IOV_MAXSIZE];
	nd_int_t r, i, j, cycle_rd_cnt;
	nd_uint64_t curr_tm, begin_tm, limited_tm;

	cycle_rd_cnt = ch->evld->qtp_ins->config.cycle_rd_cnt;
	limited_tm = ch->evld->qtp_ins->config.cycle_rd_limited_us;
	r = 0;
	curr_tm = begin_tm = 0;

	for (i = 0; i < cycle_rd_cnt || cycle_rd_cnt < 1; ) {
		if (!qtp_ch_valid(ch))
			break;

		if (i > 0 && begin_tm &&
			limited_tm > 0 && curr_tm - begin_tm > limited_tm)
			break;

		r = ch->fp->recvv(ch, iov, QTP_CH_IOV_MAXSIZE);
		if (r < 0) {
			break;
		}
		if (r == 0) {
			if (ch->bitset.rd_pending) break;
			else continue;
		}

		for (j = 0; j < r; j++) {
			curr_tm = iov[j].pkt->recv_tm;
			if (begin_tm == 0)
				begin_tm = iov[j].pkt->recv_tm;

			if (0 != qtp_packet_parse(iov[j].pkt) ||
				!qtp_epid_is_valid(iov[j].pkt->hdr.epid)) {
				qtp_packet_destroy(iov[j].pkt);
				continue;
			}

			if (iov[j].pkt->hdr.flag & QTP_HDR_FLAG_MERGE) {
				int k;
				qtp_merge_info_t merge_info;
				merge_info.cnt = 0;
				if (0 != qtp_packet_parse_merge(iov[j].pkt, &merge_info)) {
					qtp_packet_destroy(iov[j].pkt);
					continue;
				}
				for (k = 0; k < merge_info.cnt; k++) {
					qtp_ch_process_packet(ch, merge_info.lst[k], &iov[j].addr);
				}
			}
			else {
				qtp_ch_process_packet(ch, iov[j].pkt, &iov[j].addr);
			}
		}

		i += r;
	}

	if (ch->evld->bitset.debug) {
		if (curr_tm && begin_tm)
			ch->evld->debug_info.rd_disp_tm_persec += curr_tm - begin_tm;
	}

	if (!qtp_ch_valid(ch)) {
		/// 因为channel总是会注册读事件,所以出错时, 统一在此close eps;
		/// 也许可以考虑由应用层自己决定是否close ep
		qtp_ch_close_eps(ch);
		return;
	}

	if (ch->bitset.rd_pending) {
		ch->evld->fp->add_ch_wait_event(ch->evld, ch, QTP_EVENT_RD);
	}
	else {
		ch->evld->fp->add_ch_posted_event(ch->evld, ch, QTP_EVENT_RD);
	}
}

void
qtp_ch_handle_read(qtp_event_context_t *ctx, qtp_event_t *ev)
{
	qtp_channel_t *ch;
	ch = (qtp_channel_t *)nd_queue_data(ev, qtp_channel_t, rd_ev);

	if (ch->fp->recvv)
		__ch_handle_readv(ch, ev);
	else
		__ch_handle_read(ch, ev);
}

static void
__handle_turn_refresh_timer_out(nd_tq_node_t *node, nd_uint64_t tm)
{
	qtp_channel_t *ch;
	ch = nd_container_of(node, qtp_channel_t, turn_refresh_tm_node);

	if (ch->handle_refresh_cb){
		ch->handle_refresh_cb(ch->base.idx, (int)ch->s);
		ch->evld->fp->update_schedule_timer(ch->evld, 
			&ch->turn_refresh_tm_node, tm + ch->turn_refresh_msec * 1000);
	}
}

/// 返回值:  0: 成功  -1: 失败  other: 
int
qtp_ch_sendmsg(qtp_channel_t *ch, qtp_packet_t *pkt, qtp_addr_t *addr, int *io_pending)
{
	int err, buf_len;
	char *buf;
	void *user_buf;
	qtp_ch_cb_param_t cp;

	*io_pending = 0;
	user_buf = NULL;

	if (!qtp_ch_valid(ch))
		return ND_RET_ERROR;

	if (ch->handle_before_send_cb){
		int r;	
		
		buf = NULL;
		buf_len = 0;
		memset(&cp, 0, sizeof(qtp_ch_cb_param_t));
		cp.addr = addr;

		r = ch->handle_before_send_cb(ch->base.idx, qtp_packet_rd_ptr(pkt), qtp_packet_length(pkt), &buf, &buf_len, &cp);
		if (r == 0){
			if (!buf || buf_len == 0){
				return ND_RET_IGNORE;
			}
			user_buf = buf;
		}
		else if (r == -2){
			/// 该packet由外部处理
			return ND_RET_IGNORE;
		}
		else if (r == -1) {
			ch->bitset.error = 1;
			qtp_ch_set_errcode(ch, EQTP_ERRCODE_FD_USERCALLBACK);
			return ND_RET_ERROR;
		}
		else {
			/// 该packet由qtp继续处理
			buf = qtp_packet_rd_ptr(pkt);
			buf_len = qtp_packet_length(pkt);
		}
	}
	else{
		buf = qtp_packet_rd_ptr(pkt);
		buf_len = qtp_packet_length(pkt);
	}

	err = qtp_socket_udp_send(ch->s,
		buf,
		buf_len,
		(struct sockaddr *)addr->buf,
		addr->len);

	if (ch->handle_before_send_cb && user_buf) {
		if (cp.destroy_user_buf) {
			cp.destroy_user_buf(user_buf);
		}
	}

	if (err == -2) {
		if (ch->evld->bitset.debug) {
			ch->evld->debug_info.tx_io_pending_cnt++;
		}
		*io_pending = 1;
		return ND_RET_AGAIN;
	}
	if (err == -3) {
		return ND_RET_IGNORE;
	}
	if (err == -1) {
		ch->bitset.error = 1;
		qtp_ch_set_errcode(ch, EQTP_ERRCODE_FD_OSSOCKET);
		qtp_log(ND_LOG_LV_ERROR, "sendto error: errno=%d, ch(fd=%d, p=%p, sk=%d, type=%d), evld=%p", 
			nd_get_socket_err_no(), ch->base.idx, ch, ch->s, ch->type, ch->evld);
		return ND_RET_ERROR;
	}

	if (err != buf_len) {
		nd_assert(0);
		return ND_RET_ERROR;
	}

	if (ch->evld->bitset.debug) {
		ch->evld->debug_info.io_snd++;
		if (!qtp_packet_is_data(pkt))
			ch->evld->debug_info.io_snd_ctrl++;
	}

	return ND_RET_OK;
}

static int 
__ch_preprocess_rcvmsg(qtp_channel_t *ch, qtp_packet_t **out_pkt, char *buf, int buf_len, qtp_addr_t *addr)
{
	qtp_packet_t *pkt;
	pkt = NULL;

	if (ch->evld->bitset.debug) {
		ch->evld->debug_info.io_rcv++;
	}

	if (ch->handle_after_recv_cb){
		char *new_buf;
		qtp_ch_cb_param_t cp;
		int r, new_buf_len;

		new_buf = NULL; new_buf_len = 0;
		memset(&cp, 0, sizeof(qtp_ch_cb_param_t));
		cp.addr = addr;

		r = ch->handle_after_recv_cb(ch->base.idx, buf, buf_len, &new_buf, &new_buf_len, &cp);
		if (r == 0) {
			if (!new_buf || new_buf_len == 0) {
				return ND_RET_IGNORE;
			}

			if (!qtp_packet_unparse_check_is_valid(new_buf, new_buf_len)) {
				return ND_RET_IGNORE;
			}

			pkt = qtp_packet_create(new_buf_len);
			if (!pkt) {
				return ND_RET_IGNORE;
			}

			memcpy(qtp_packet_wr_ptr(pkt), new_buf, new_buf_len);
			qtp_packet_add_wr_pos(pkt, new_buf_len);
			if (cp.destroy_user_buf) {
				cp.destroy_user_buf(new_buf);
			}
		}
		else if (r == -2) {
			/// 该packet由外部处理
			return ND_RET_IGNORE;
		}
		else if (r == -1) {
			ch->bitset.error = 1;
			qtp_ch_set_errcode(ch, EQTP_ERRCODE_FD_USERCALLBACK);
			qtp_log(ND_LOG_LV_ERROR, "__ch_preprocess_rcvmsg error: err=EQTP_ERRCODE_FD_USERCALLBACK, ch(fd=%d, p=%p, sk=%d, type=%d), evld=%p",
				ch->base.idx, ch, ch->s, ch->type, ch->evld);
			return ND_RET_ERROR;
		}
		else {
			/// 该packet由qtp继续处理
			if (!qtp_packet_unparse_check_is_valid(buf, buf_len)) {
				return ND_RET_IGNORE;
			}
			pkt = qtp_packet_create(buf_len);
			if (!pkt) {
				return ND_RET_IGNORE;
			}
			memcpy(pkt->data, buf, buf_len);
			qtp_packet_add_wr_pos(pkt, buf_len);
		}
	}
	else{
		if (!qtp_packet_unparse_check_is_valid(buf, buf_len))
			return ND_RET_IGNORE;

		pkt = qtp_packet_create(buf_len);
		if (!pkt) {
			return ND_RET_IGNORE;
		}
		memcpy(pkt->data, buf, buf_len);
		qtp_packet_add_wr_pos(pkt, buf_len);
	}

	nd_assert(pkt);

	if (ch->evld->bitset.debug) {
		if (!qtp_packet_unparse_check_is_data(pkt->data, qtp_packet_length(pkt)))
			ch->evld->debug_info.io_rcv_ctrl++;
	}

	*out_pkt = pkt;
	return ND_RET_OK;
}

/// 返回值:  0: 成功  -1: 失败  other: 
int
qtp_ch_recvmsg(qtp_channel_t *ch, qtp_packet_t **out_pkt, qtp_addr_t *addr, int *io_pending)
{
	char buf[QTP_MAX_MSS_SIZE + 2];
	int err;

	*io_pending = 0;

	if (!qtp_ch_valid(ch))
		return ND_RET_ERROR;

	addr->len = (ch->af_inet == AF_INET) ? sizeof(struct sockaddr_in) : sizeof(struct sockaddr_in6);
	err = qtp_socket_udp_recv(ch->s,
		buf,
		sizeof(buf),
		addr ? (struct sockaddr *)addr->buf : NULL,
		addr ? &addr->len : NULL);

	if (err <= 0) {
		if (err == -3) {
			return ND_RET_IGNORE;
		}
		if (err == -2) {
			*io_pending = 1;
			return ND_RET_AGAIN;
		}
		ch->bitset.error = 1;
		qtp_ch_set_errcode(ch, EQTP_ERRCODE_FD_OSSOCKET);
		qtp_log(ND_LOG_LV_ERROR, "recvfrom error: errno=%d, ch(fd=%d, p=%p, sk=%d, type=%d), evld=%p",
			nd_get_socket_err_no(), ch->base.idx, ch, ch->s, ch->type, ch->evld);
		return ND_RET_ERROR;
	}
	else {
		ch->total_rcv++;
	}

	return __ch_preprocess_rcvmsg(ch, out_pkt, buf, err, addr);
}

#ifdef __ND_HAS_OS_IO_XMMSG

static void
__destroy_xmm_snd_userbuf(xmm_snd_cb_ctx_t * ctx, int cnt)
{
	int i;
	for (i = 0; i < cnt; i++) {
		if (ctx[i].destroy_user_buf && ctx[i].user_buf) {
			ctx[i].destroy_user_buf(ctx[i].user_buf);
		}
	}
}

int
qtp_ch_sendmmsg(qtp_channel_t *ch, qtp_packet_iov_t *iov_pkt, int iov_pkt_cnt, int flag, int *io_pending)
{
	int err, i, j, k, buf_len;
	char *buf;
	qtp_xmmsg_send_t *xmm;

	xmm = ch->xmm_snd;
	*io_pending = 0;

	if (iov_pkt_cnt > ND_XMMSG_MAX_SIZE)
		iov_pkt_cnt = ND_XMMSG_MAX_SIZE;

	for (k = 0, i = 0, j = 0; i < iov_pkt_cnt; i++) {

		if (ch->handle_before_send_cb){
			int r;
			qtp_ch_cb_param_t cp;
			buf = NULL;
			buf_len = 0;

			memset(&cp, 0, sizeof(qtp_ch_cb_param_t));
			if (iov_pkt->addr_in_pkt)
				cp.addr = &iov_pkt[i].pkt->addr;
			else
				cp.addr = &iov_pkt[i].addr;

			r = ch->handle_before_send_cb(ch->base.idx, qtp_packet_rd_ptr(iov_pkt[i].pkt), qtp_packet_length(iov_pkt[i].pkt), &buf, &buf_len, &cp);
			if (r == 0){
				if (!buf || buf_len == 0){
#if 0
					continue;
#else
					/// 目前暂不允许出现 i != j， 否则qtp_ch_sendmmsg()函数无法给出哪些数据包被发送或者丢弃
					ch->bitset.error = 1;
					qtp_ch_set_errcode(ch, EQTP_ERRCODE_FD_USERCALLBACK);
					__destroy_xmm_snd_userbuf(xmm->cb_ctx, k);
					return ND_RET_ERROR;
#endif
				}
				if (cp.destroy_user_buf) {
					xmm->cb_ctx[k].user_buf = buf;
					xmm->cb_ctx[k].destroy_user_buf = cp.destroy_user_buf;
					k++;
				}
			}
#if 0
			/// 目前暂不允许出现 i != j， 否则qtp_ch_sendmmsg()函数无法给出哪些数据包被发送或者丢弃
			else if (r == -2){
				/// 该packet由外部处理
				continue;
			}
#endif
			else if (r == -1) {
				ch->bitset.error = 1;
				qtp_ch_set_errcode(ch, EQTP_ERRCODE_FD_USERCALLBACK);
				__destroy_xmm_snd_userbuf(xmm->cb_ctx, k);
				qtp_log(ND_LOG_LV_ERROR, "qtp_ch_sendmmsg error: err=EQTP_ERRCODE_FD_USERCALLBACK, ch(fd=%d, p=%p, sk=%d, type=%d), evld=%p",
					ch->base.idx, ch, ch->s, ch->type, ch->evld);
				return ND_RET_ERROR;
			}
			else {
				/// 该packet由qtp继续处理
				buf = qtp_packet_rd_ptr(iov_pkt[i].pkt);
				buf_len = qtp_packet_length(iov_pkt[i].pkt);
			}
		}
		else{
			buf = qtp_packet_rd_ptr(iov_pkt[i].pkt);
			buf_len = qtp_packet_length(iov_pkt[i].pkt);
		}

		xmm->iov[j].iov_base = buf;
		xmm->iov[j].iov_len = buf_len;

		memset(&xmm->mmsg[j], 0, sizeof(struct mmsghdr));
		xmm->mmsg[j].msg_hdr.msg_iov = &xmm->iov[j];
		xmm->mmsg[j].msg_hdr.msg_iovlen = 1;

		if (iov_pkt->addr_in_pkt) {
			xmm->mmsg[j].msg_hdr.msg_name = iov_pkt[i].pkt->addr.buf;
			xmm->mmsg[j].msg_hdr.msg_namelen = iov_pkt[i].pkt->addr.len;
		}
		else {
			xmm->mmsg[j].msg_hdr.msg_name = iov_pkt[i].addr.buf;
			xmm->mmsg[j].msg_hdr.msg_namelen = iov_pkt[i].addr.len;
		}

		nd_assert(xmm->mmsg[j].msg_hdr.msg_namelen > 0);

		j++;
	}

#if 1
	/// 目前暂不允许出现 i != j， 否则qtp_ch_sendmmsg()函数无法给出哪些数据包被发送或者丢弃
	nd_assert(i == j);
#endif

	if (j == 0) return 0;

	err = sendmmsg(ch->s, xmm->mmsg, j, flag);

	if (k > 0) __destroy_xmm_snd_userbuf(xmm->cb_ctx, k);

	if (err == -1) {
		if (errno == EWOULDBLOCK ||
			errno == EAGAIN ||
			errno == ETIMEDOUT) {
			*io_pending = 1;
			if (ch->evld->bitset.debug) {
				ch->evld->debug_info.tx_io_pending_cnt++;
			}
			return ND_RET_AGAIN;
		}
		/*if (errno == ENETUNREACH ||
			errno == EINTR)
			return ND_RET_IGNORE;*/

		qtp_log(ND_LOG_LV_ERROR, "sendmmsg error: errno=%d, ch(fd=%d, p=%p, sk=%d, type=%d), evld=%p",
			nd_get_socket_err_no(), ch->base.idx, ch, ch->s, ch->type, ch->evld);

		return ND_RET_IGNORE;

		nd_assert(0);
		return ND_RET_ERROR;
	}

	nd_assert(err > 0);

	if (err < 1)
		return ND_RET_IGNORE;

	return err;
}

int
qtp_ch_recvmmsg(qtp_channel_t *ch, qtp_packet_iov_t *iov_pkt, int iov_cnt, int msec, int flag, int *io_pending)
{
	int err, err2, i, j, k;
	struct timespec timeout;
	qtp_packet_t *pkt;
	qtp_xmmsg_recv_t *xmm;

	xmm = ch->xmm_rcv;
	*io_pending = 0;

	iov_pkt->addr_len = (ch->af_inet == AF_INET) ? sizeof(struct sockaddr_in) : sizeof(struct sockaddr_in6);

	if (iov_cnt > ND_XMMSG_MAX_SIZE)
		iov_cnt = ND_XMMSG_MAX_SIZE;

	if (msec > 0) {
		timeout.tv_sec = msec / 1000;
		timeout.tv_nsec = ((nd_uint64_t)msec % 1000) * 1000 * 1000;
	}

	for (i = 0; i < iov_cnt; i++) {
		xmm->iov[i].iov_base = xmm->buf + i * QTP_MAX_MSS_SIZE;
		xmm->iov[i].iov_len = QTP_MAX_MSS_SIZE;

		memset(&xmm->mmsg[i], 0, sizeof(struct mmsghdr));
		xmm->mmsg[i].msg_hdr.msg_iov = &xmm->iov[i];
		xmm->mmsg[i].msg_hdr.msg_iovlen = 1;

		xmm->mmsg[i].msg_hdr.msg_name = iov_pkt[i].addr.buf;
		xmm->mmsg[i].msg_hdr.msg_namelen = iov_pkt->addr_len;
		iov_pkt[i].addr.len = iov_pkt->addr_len;
	}

	err = recvmmsg(ch->s, xmm->mmsg, i, flag, msec > 0 ? &timeout : NULL);

	if (err == -1) {
		if (errno == EWOULDBLOCK ||
			errno == EAGAIN ||
			errno == ETIMEDOUT) {
			*io_pending = 1;
			return ND_RET_AGAIN;
		}
		if (errno == EINTR)
			return ND_RET_IGNORE;

		qtp_log(ND_LOG_LV_ERROR, "recvmmsg error: errno=%d, ch(fd=%d, p=%p, sk=%d, type=%d), evld=%p",
			nd_get_socket_err_no(), ch->base.idx, ch, ch->s, ch->type, ch->evld);

		nd_assert(0);
		return ND_RET_ERROR;
	}

	if (err < 1)
		return ND_RET_IGNORE;

	j = 0;
	err2 = 0;
	for (i = 0; i < err; i++) {
		if (xmm->mmsg[i].msg_len == 0) {
			nd_assert(0);
			continue;
		}

		pkt = NULL;
		err2 = __ch_preprocess_rcvmsg(ch, &pkt, xmm->buf + i * QTP_MAX_MSS_SIZE, xmm->mmsg[i].msg_len, &iov_pkt[i].addr);
		if (err2 == -1)
			goto err_end;
		if (err2 != 0)
			continue;

		iov_pkt[j].pkt = pkt;

		if (iov_pkt->addr_in_pkt) {
			memcpy(pkt->addr.buf, iov_pkt[i].addr.buf, iov_pkt->addr_len);
			pkt->addr.len = iov_pkt->addr_len;
		}
		else if(i != j) {
			memcpy(iov_pkt[j].addr.buf, iov_pkt[i].addr.buf, iov_pkt->addr_len);
			iov_pkt[j].addr.len = iov_pkt->addr_len;
		}
		
		j++;
	}

	return j ? j : ND_RET_IGNORE;

err_end:
	for (k = 0; k < j; k ++) {
		qtp_packet_destroy(iov_pkt[k].pkt);
	}
	return ND_RET_ERROR;
}
#endif