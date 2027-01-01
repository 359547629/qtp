#include "qtp_pre_build.h"
#include "qtp_queue.h"
#include "qtp_channel.h"
#include "qtp_endpoint.h"
#include "qtp_alloc.h"
#include "qtp_log.h"
#include "qtp_evld.h"
#include "qtp_fec_encoder.h"
#include "qtp_global.h"

/// send queue

nd_int_t
qtp_txq_init(struct qtp_endpoint_s *ep, qtp_txq_t *q)
{
	if (!ep->bitset.recycle)
		nd_spinlock_init(&q->lock);

	q->size = 0;
	q->free_size = 0;
	nd_queue_init(&q->queue);
	return 0;
}

void
qtp_txq_destroy(struct qtp_endpoint_s *ep, qtp_txq_t *q)
{
	qtp_packet_t *pkt;
	nd_queue_t *h;

	nd_spinlock_lock(&q->lock);
	while (!nd_queue_is_empty(&q->queue)) {
		h = nd_queue_head(&q->queue);
		pkt = nd_queue_data(h, qtp_packet_t, queue);
		nd_queue_remove(h);
		qtp_packet_destroy(pkt);
	}
	nd_spinlock_unlock(&q->lock);

	if (!ep->bitset.recycle)
		nd_spinlock_destroy(&q->lock);
}

qtp_packet_t*
qtp_txq_dequeue(struct qtp_endpoint_s *ep, int max_len)
{
	qtp_packet_t *pkt;
	qtp_txq_t *q;

	pkt = NULL;
	q = &ep->tx.que;

	if (!nd_queue_is_empty(&q->queue)) {
		nd_queue_t *h;
		h = nd_queue_head(&q->queue);
		pkt = nd_queue_data(h, qtp_packet_t, queue);
		if (max_len > 0) {
			if ((int)qtp_packet_length(pkt) > max_len) {
				return NULL;
			}
		}

		nd_queue_remove(h);
		q->size--;
	}

	return pkt;
}

nd_int_t
qtp_txq_enqueue_stream(struct qtp_endpoint_s *ep, char *buf, int len)
{
	int total_snd, max_payload, max_payload_adjust, hdr_len, exhdr_len;
	int need_post;
	qtp_txq_t *q;
	q = &ep->tx.que;

	total_snd = 0;
	hdr_len = QTP_HEAD_LEN;

	need_post = 1;

#ifdef QTP_HAS_FEC
	if (qtp_ep_has_fec(ep) && ep->fec->config.enable){
		nd_spinlock_lock(&ep->tx.que.lock);
		need_post = q->size ? 0 : 1;
		/// data block
		exhdr_len = QTP_FEC_OTI_LEN;
		max_payload = ep->mss - ep->tx.pre_hdr_len - hdr_len - exhdr_len - QTP_SEG_DATA_OFFSET;
		max_payload = qtp_fec_adjust_segment_len(max_payload, 0);
		while (q->free_size > 0 && total_snd != len) {
			int snd, max_pkt_cnt, pkt_lst_size, i;
			qtp_packet_t **pkt_lst;

			max_pkt_cnt = (len - total_snd + max_payload - 1) / max_payload;
			/// fec编码后的block包含的原始包+冗余包总数不应小于拥塞窗口所能容纳的pkt数量
			max_pkt_cnt = nd_min((int)ep->cc->cwnd / ep->mss / 2, nd_min(max_pkt_cnt, (int)q->free_size));
			max_pkt_cnt = nd_min(ep->fec->config.encoder_ideal_segment_cnt, max_pkt_cnt);

			if (max_pkt_cnt > 1 && len - total_snd < max_payload * max_pkt_cnt) {
				/// 平衡尾包与其他分块的长度，避免尾包长度明显小于分块长度
				max_payload_adjust = (len - total_snd + max_pkt_cnt - 1) / max_pkt_cnt;
				max_payload_adjust = qtp_fec_adjust_segment_len(max_payload_adjust, 1);
				if (max_payload > max_payload_adjust) {
					max_payload = max_payload_adjust;
				}
			}

			pkt_lst = qtp_calloc(max_pkt_cnt * sizeof(qtp_packet_t*));
			pkt_lst_size = 0;

			while (pkt_lst_size < max_pkt_cnt)
			{
				qtp_packet_t *pkt;
				snd = nd_min(len - total_snd, max_payload);
				/// 因为定长编码，每个block中的fec包data长度需要相等，因此统一为max_payload
				pkt = qtp_packet_create(hdr_len + exhdr_len + QTP_SEG_DATA_OFFSET + max_payload);
				if (!pkt) {
					nd_spinlock_unlock(&ep->tx.que.lock);
					qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOBUF);
					ep->bitset.error = 1;
					for (i = 0; i < pkt_lst_size; i++) {
						qtp_packet_destroy(pkt_lst[i]);
					}
					return -1;
				}
				qtp_packet_add_wr_pos(pkt, hdr_len + exhdr_len + QTP_SEG_DATA_OFFSET + max_payload);

				pkt->seg.flag = QTP_SEG_FLAG_DATA_BLOCK;
				/// 尾包的seg_len到create block中再修正为max_payload
				pkt->seg.len = QTP_SEG_DATA_OFFSET + snd;
				pkt->seg.data = pkt->data + hdr_len + exhdr_len + QTP_SEG_DATA_OFFSET;
				memcpy(pkt->seg.data, buf + total_snd, snd);
				pkt->hdr.type = QTP_PKT_TYPE_DATA;
				pkt->hdr.exhdr_len = exhdr_len;
				pkt->hdr.exhd_data = pkt->data + hdr_len;

				total_snd += snd;
				pkt_lst[pkt_lst_size++] = pkt;
			}

			qtp_fec_encoder_create_block(ep, pkt_lst, pkt_lst_size);

			for (i = 0; i < pkt_lst_size;i++)
			{
				nd_queue_insert_tail(&q->queue, &pkt_lst[i]->queue);
				q->free_size--;
				q->size++;
			}
			qtp_free(pkt_lst);
		}
		nd_spinlock_unlock(&ep->tx.que.lock);

		if (need_post && total_snd > 0) {
			qtp_locked_posted_event_t *lev;
			lev = qtp_ep_get_locked_posted_event(ep, EQTP_LOCKED_MSG_EP_S_QUE_HAS_NEW_DATA);
			if (lev) ep->ch->evld->fp->locked_post_event2(ep->ch->evld, lev);
		}
	}
	else{
#endif
		/// data stream
		max_payload = ep->mss - ep->tx.pre_hdr_len - hdr_len - QTP_SEG_DATA_OFFSET;

		while (q->free_size > 0 && total_snd != len) {
			int snd;
			qtp_packet_t *pkt;
			snd = nd_min(len - total_snd, max_payload);
			pkt = qtp_packet_create(hdr_len + QTP_SEG_DATA_OFFSET + snd);
			if (!pkt) {
				qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOBUF);
				ep->bitset.error = 1;
				return -1;
			}
			qtp_packet_add_wr_pos(pkt, hdr_len + QTP_SEG_DATA_OFFSET + snd);

			pkt->seg.flag = QTP_SEG_FLAG_DATA_STREAM;
			pkt->seg.len = QTP_SEG_DATA_OFFSET + snd;
			pkt->seg.data = pkt->data + hdr_len + QTP_SEG_DATA_OFFSET;
			memcpy(pkt->seg.data, buf + total_snd, snd);

			pkt->hdr.type = QTP_PKT_TYPE_DATA;

			nd_spinlock_lock(&ep->tx.que.lock);
			need_post = q->size ? 0 : 1;
			nd_queue_insert_tail(&q->queue, &pkt->queue);
			nd_assert(q->free_size > 0);
			q->free_size--;
			q->size++;

			nd_spinlock_unlock(&ep->tx.que.lock);

			total_snd += snd;

			if (need_post) {
				qtp_locked_posted_event_t *lev;
				lev = qtp_ep_get_locked_posted_event(ep, EQTP_LOCKED_MSG_EP_S_QUE_HAS_NEW_DATA);
				if (lev) ep->ch->evld->fp->locked_post_event2(ep->ch->evld, lev);
			}
		}
#ifdef QTP_HAS_FEC
	}
#endif
	
	return total_snd;
}

nd_int_t
qtp_txq_enqueue_streamv(struct qtp_endpoint_s *ep, const nd_iovec_t *iov, int iov_cnt, nd_iovec_pos_t *vpos)
{
	int k, len, iov_buf_pos, iov_buf_idx;
	int total_snd, max_payload, max_payload_adjust, hdr_len, exhdr_len;
	int need_post;
	qtp_txq_t *q;
	q = &ep->tx.que;

	total_snd = 0;
	hdr_len = QTP_HEAD_LEN;
	need_post = 1;
	len = 0;

	iov_buf_idx = vpos->idx;
	iov_buf_pos = vpos->pos;

	if (iov_buf_idx >= iov_cnt) {
		nd_assert(0);
		return 0;
	}

	for (k = iov_buf_idx; k < iov_cnt; k++) {
		if (k == iov_buf_idx) {
			nd_assert((int)iov[k].iov_len >= iov_buf_pos);
			len += (int)iov[k].iov_len - iov_buf_pos;
		}
		else
			len += (int)iov[k].iov_len;
	}

	if (len == 0) return 0;

#ifdef QTP_HAS_FEC
	if (qtp_ep_has_fec(ep) && ep->fec->config.enable){
		nd_spinlock_lock(&ep->tx.que.lock);
		need_post = q->size ? 0 : 1;
		/// data block
		exhdr_len = QTP_FEC_OTI_LEN;
		max_payload = ep->mss - ep->tx.pre_hdr_len - hdr_len - exhdr_len - QTP_SEG_DATA_OFFSET;
		max_payload = qtp_fec_adjust_segment_len(max_payload, 0);

		while (q->free_size > 0 && total_snd != len) {
			int snd, max_pkt_cnt, pkt_lst_size, i;
			qtp_packet_t **pkt_lst;

			max_pkt_cnt = (len - total_snd + max_payload - 1) / max_payload;
			/// fec编码后的block包含的原始包+冗余包总数不应小于拥塞窗口所能容纳的pkt数量
			max_pkt_cnt = nd_min((int)ep->cc->cwnd / ep->mss / 2, nd_min(max_pkt_cnt, (int)q->free_size));
			max_pkt_cnt = nd_min(ep->fec->config.encoder_ideal_segment_cnt, max_pkt_cnt);

			if (max_pkt_cnt > 1 && len - total_snd < max_payload * max_pkt_cnt) {
				/// 平衡尾包与其他分块的长度，避免尾包长度明显小于分块长度
				max_payload_adjust = (len - total_snd + max_pkt_cnt - 1) / max_pkt_cnt;
				max_payload_adjust = qtp_fec_adjust_segment_len(max_payload_adjust, 1);
				if (max_payload > max_payload_adjust) {
					max_payload = max_payload_adjust;
				}
			}

			pkt_lst = qtp_calloc(max_pkt_cnt * sizeof(qtp_packet_t*));
			pkt_lst_size = 0;

			while (pkt_lst_size < max_pkt_cnt)
			{
				int copy_len;
				qtp_packet_t *pkt;
				snd = nd_min(len - total_snd, max_payload);
				/// 因为定长编码，每个block中的fec包data长度需要相等，因此统一为max_payload
				pkt = qtp_packet_create(hdr_len + exhdr_len + QTP_SEG_DATA_OFFSET + max_payload);
				if (!pkt) {
					nd_spinlock_unlock(&ep->tx.que.lock);
					qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOBUF);
					ep->bitset.error = 1;
					for (i = 0; i < pkt_lst_size; i++) {
						qtp_packet_destroy(pkt_lst[i]);
					}
					return -1;
				}
				qtp_packet_add_wr_pos(pkt, hdr_len + exhdr_len + QTP_SEG_DATA_OFFSET + max_payload);

				pkt->seg.flag = QTP_SEG_FLAG_DATA_BLOCK;
				/// 尾包的seg_len到create block中再修正为max_payload
				pkt->seg.len = QTP_SEG_DATA_OFFSET + snd;
				pkt->seg.data = pkt->data + hdr_len + exhdr_len + QTP_SEG_DATA_OFFSET;
				/// 

				copy_len = 0;
				while (copy_len < snd) {
					int curr_cp;
					nd_assert((int)iov[iov_buf_idx].iov_len >= iov_buf_pos);
					curr_cp = nd_min((int)iov[iov_buf_idx].iov_len - iov_buf_pos, snd - copy_len);
					if (curr_cp > 0) {
						memcpy(pkt->seg.data + copy_len, (char*)iov[iov_buf_idx].iov_base + iov_buf_pos, curr_cp);
						iov_buf_pos += curr_cp;
						copy_len += curr_cp;
					}
					if (iov_buf_pos == iov[iov_buf_idx].iov_len) {
						iov_buf_pos = 0;
						iov_buf_idx++;
						continue;
					}
				}

				nd_assert(copy_len == snd);

				/// 
				pkt->hdr.type = QTP_PKT_TYPE_DATA;
				pkt->hdr.exhdr_len = exhdr_len;
				pkt->hdr.exhd_data = pkt->data + hdr_len;

				total_snd += snd;
				pkt_lst[pkt_lst_size++] = pkt;
			}

			qtp_fec_encoder_create_block(ep, pkt_lst, pkt_lst_size);

			for (i = 0; i < pkt_lst_size; i++)
			{
				nd_queue_insert_tail(&q->queue, &pkt_lst[i]->queue);
				q->free_size--;
				q->size++;
			}
			qtp_free(pkt_lst);
		}
		nd_spinlock_unlock(&ep->tx.que.lock);

		if (need_post && total_snd > 0) {
			qtp_locked_posted_event_t *lev;
			lev = qtp_ep_get_locked_posted_event(ep, EQTP_LOCKED_MSG_EP_S_QUE_HAS_NEW_DATA);
			if (lev) ep->ch->evld->fp->locked_post_event2(ep->ch->evld, lev);
		}
	}
	else{
#endif
		/// data stream
		max_payload = ep->mss - ep->tx.pre_hdr_len - hdr_len - QTP_SEG_DATA_OFFSET;

		while (q->free_size > 0 && total_snd != len) {
			int snd, copy_len;
			qtp_packet_t *pkt;
			snd = nd_min(len - total_snd, max_payload);
			pkt = qtp_packet_create(hdr_len + QTP_SEG_DATA_OFFSET + snd);
			if (!pkt) {
				qtp_ep_set_errcode(ep, EQTP_ERRCODE_FD_NOBUF);
				ep->bitset.error = 1;
				return -1;
			}
			qtp_packet_add_wr_pos(pkt, hdr_len + QTP_SEG_DATA_OFFSET + snd);

			pkt->seg.flag = QTP_SEG_FLAG_DATA_STREAM;
			pkt->seg.len = QTP_SEG_DATA_OFFSET + snd;
			pkt->seg.data = pkt->data + hdr_len + QTP_SEG_DATA_OFFSET;

			/// 
			copy_len = 0;
			while (copy_len < snd) {
				int curr_cp;
				nd_assert((int)iov[iov_buf_idx].iov_len >= iov_buf_pos);
				curr_cp = nd_min((int)iov[iov_buf_idx].iov_len - iov_buf_pos, snd - copy_len);
				if (curr_cp > 0) {
					memcpy(pkt->seg.data + copy_len, (char*)iov[iov_buf_idx].iov_base + iov_buf_pos, curr_cp);
					iov_buf_pos += curr_cp;
					copy_len += curr_cp;
				}
				if (iov_buf_pos == iov[iov_buf_idx].iov_len) {
					iov_buf_pos = 0;
					iov_buf_idx++;
					continue;
				}
			}
			/// 

			pkt->hdr.type = QTP_PKT_TYPE_DATA;

			nd_spinlock_lock(&ep->tx.que.lock);
			need_post = q->size ? 0 : 1;
			nd_queue_insert_tail(&q->queue, &pkt->queue);
			q->free_size--;
			q->size++;
			nd_spinlock_unlock(&ep->tx.que.lock);

			total_snd += snd;

			if (need_post) {
				qtp_locked_posted_event_t *lev;
				lev = qtp_ep_get_locked_posted_event(ep, EQTP_LOCKED_MSG_EP_S_QUE_HAS_NEW_DATA);
				if (lev) ep->ch->evld->fp->locked_post_event2(ep->ch->evld, lev);
			}
		}
#ifdef QTP_HAS_FEC
	}
#endif

	vpos->pos = iov_buf_pos;
	vpos->idx = iov_buf_idx;

	return total_snd;
}

/// rxq

nd_int_t
qtp_rxq_init(struct qtp_endpoint_s *ep, qtp_rxq_t *q)
{
	if (!ep->bitset.recycle)
		nd_spinlock_init(&q->lock);

	q->size = 0;
	q->available_bytes = 0;
	nd_queue_init(&q->queue);
	return 0;
}

void
qtp_rxq_destroy(struct qtp_endpoint_s *ep, qtp_rxq_t *q)
{
	qtp_packet_t *pkt;
	nd_queue_t *h;

	nd_spinlock_lock(&q->lock);
	while (!nd_queue_is_empty(&q->queue)) {
		h = nd_queue_head(&q->queue);
		pkt = nd_queue_data(h, qtp_packet_t, queue);
		nd_queue_remove(h);
		qtp_packet_destroy(pkt);
	}
	nd_spinlock_unlock(&q->lock);

	if (!ep->bitset.recycle)
		nd_spinlock_destroy(&q->lock);
}

nd_int_t
qtp_rxq_enqueue_lst(struct qtp_endpoint_s *ep, qtp_packet_t *lst)
{
	qtp_rxq_t *q;
	q = &ep->rx.que;

	while (lst) {
		nd_queue_insert_tail(&q->queue, &lst->queue);
		q->size++;
		q->available_bytes += qtp_packet_data_length(lst);
		lst = lst->link;
	}

	return ND_RET_OK;
}

typedef struct {
	char *ptr;
	int  len;
	qtp_packet_t *pkt;
}rxq_end_pos_t;

static ND_INLINE nd_int_t
__qtp_rxq_get_list(struct qtp_endpoint_s *ep, int len, nd_queue_t *pkt_lst, rxq_end_pos_t *end_pos, int *need_posted)
{
	qtp_rxq_t *q;
	qtp_packet_t *pkt;
	nd_queue_t *h;
	int total_rcv, rcv;

	q = &ep->rx.que;
	total_rcv = 0;
	*need_posted = 0;

	while (!nd_queue_is_empty(&q->queue)) {
		h = nd_queue_head(&q->queue);
		pkt = nd_queue_data(h, qtp_packet_t, queue);
		rcv = (int)pkt->seg.len - QTP_SEG_DATA_OFFSET;
		if (rcv > len - total_rcv) {
			rcv = len - total_rcv;
			end_pos->len = rcv;
			end_pos->ptr = pkt->seg.data;	
			end_pos->pkt = pkt;
			pkt->seg.data += rcv;
			pkt->seg.len -= (nd_uint16_t)rcv;
			q->available_bytes -= rcv;
			total_rcv += rcv;
			/// 添加引用计数，留待下次读取
			qtp_packet_add_ref(pkt);
		}
		else {
			if (rcv > 0) {
				q->available_bytes -= rcv;
				total_rcv += rcv;
			}
			nd_queue_remove(h);
			nd_queue_insert_tail(pkt_lst, &pkt->queue);
			q->size--;
			q->rd_size++;

			if (ep->bitset.rx_zero_wnd) {
				ep->bitset.rx_zero_wnd = 0;
				*need_posted = 1;
				ep->rx.que.rd_size = 0;
			}
		}	

		if (total_rcv == len)
			break;
	}

	return total_rcv;
}

nd_int_t
qtp_rxq_read(struct qtp_endpoint_s *ep, char *buf, int len)
{
	qtp_packet_t *pkt;
	nd_queue_t *h;
	nd_queue_t lst;
	rxq_end_pos_t end_pos;
	int total_rcv, rcv, need_post;

	need_post = 0;
	total_rcv = 0;
	end_pos.pkt = NULL;
	nd_queue_init(&lst);

	nd_spinlock_lock(&ep->rx.que.lock);
	__qtp_rxq_get_list(ep, len, &lst, &end_pos, &need_post);
	nd_spinlock_unlock(&ep->rx.que.lock);

	while (!nd_queue_is_empty(&lst)) {
		h = nd_queue_head(&lst);
		pkt = nd_queue_data(h, qtp_packet_t, queue);
		rcv = (int)pkt->seg.len - QTP_SEG_DATA_OFFSET;
		if (rcv > len - total_rcv)
			rcv = len - total_rcv;
		if (rcv > 0) {
			memcpy((char*)buf + total_rcv, pkt->seg.data, rcv);
			total_rcv += rcv;
		}
		nd_queue_remove(h);
		qtp_packet_destroy(pkt);
		if (total_rcv == len)
			break;
	}

	if (end_pos.pkt && end_pos.len > 0) {
		memcpy((char*)buf + total_rcv, end_pos.ptr, end_pos.len);
		total_rcv += end_pos.len;
		qtp_packet_destroy(end_pos.pkt);
	}

	if (need_post) {
		qtp_locked_posted_event_t *lev;
		lev = qtp_ep_get_locked_posted_event(ep, EQTP_LOCKED_MSG_EP_R_ZERO_WND_CHANGE);
		if (lev) ep->ch->evld->fp->locked_post_event2(ep->ch->evld, lev);
	}

	return total_rcv;
}

nd_int_t
qtp_rxq_readv(struct qtp_endpoint_s *ep, const nd_iovec_t *iov, int iov_cnt, nd_iovec_pos_t *vpos)
{
	qtp_rxq_t *q;
	qtp_packet_t *pkt;
	nd_queue_t *h;
	nd_queue_t lst;
	rxq_end_pos_t end_pos;
	int total_rcv, rcv, len, k, need_post;
	int iov_buf_idx, iov_buf_pos;

	q = &ep->rx.que;
	total_rcv = 0;
	need_post = 0;
	end_pos.pkt = NULL;
	nd_queue_init(&lst);

	len = 0;
	iov_buf_idx = vpos->idx;
	iov_buf_pos = vpos->pos;

	if (iov_buf_idx >= iov_cnt) {
		nd_assert(0);
		return 0;
	}

	for (k = iov_buf_idx; k < iov_cnt; k++) {
		if (k == iov_buf_idx) {
			nd_assert((int)iov[k].iov_len > iov_buf_pos);
			len += (int)iov[k].iov_len - iov_buf_pos;
		}
		else
			len += (int)iov[k].iov_len;
	}

	if (len == 0) return 0;

	nd_spinlock_lock(&ep->rx.que.lock);
	__qtp_rxq_get_list(ep, len, &lst, &end_pos, &need_post);
	nd_spinlock_unlock(&ep->rx.que.lock);

	while (!nd_queue_is_empty(&lst)) {
		h = nd_queue_head(&lst);
		pkt = nd_queue_data(h, qtp_packet_t, queue);
		rcv = (int)pkt->seg.len - QTP_SEG_DATA_OFFSET;
		if (rcv > len - total_rcv)
			rcv = len - total_rcv;
		if (rcv > 0) {
			/// 
			int copy_len;
			copy_len = 0;
			while (copy_len < rcv) {
				int curr_cp;
				nd_assert((int)iov[iov_buf_idx].iov_len >= iov_buf_pos);
				curr_cp = nd_min((int)iov[iov_buf_idx].iov_len - iov_buf_pos, rcv - copy_len);
				if (curr_cp > 0) {
					memcpy((char*)iov[iov_buf_idx].iov_base + iov_buf_pos, pkt->seg.data + copy_len, curr_cp);
					iov_buf_pos += curr_cp;
					copy_len += curr_cp;
				}
				if (iov_buf_pos == iov[iov_buf_idx].iov_len) {
					iov_buf_pos = 0;
					iov_buf_idx++;
					continue;
				}
			}

			nd_assert(copy_len == rcv);
			/// 
			total_rcv += rcv;
		}
		nd_queue_remove(h);
		qtp_packet_destroy(pkt);
		if (total_rcv == len)
			break;
	}

	if (end_pos.pkt && end_pos.len > 0) {
		int copy_len;
		copy_len = 0;
		nd_assert(total_rcv != len);
		rcv = end_pos.len;
		while (copy_len < rcv) {
			int curr_cp;
			nd_assert((int)iov[iov_buf_idx].iov_len >= iov_buf_pos);
			curr_cp = nd_min((int)iov[iov_buf_idx].iov_len - iov_buf_pos, rcv - copy_len);
			if (curr_cp > 0) {
				memcpy((char*)iov[iov_buf_idx].iov_base + iov_buf_pos, end_pos.ptr + copy_len, curr_cp);
				iov_buf_pos += curr_cp;
				copy_len += curr_cp;
			}
			if (iov_buf_pos == iov[iov_buf_idx].iov_len) {
				iov_buf_pos = 0;
				iov_buf_idx++;
				continue;
			}
		}

		nd_assert(copy_len == rcv);
		/// 
		total_rcv += rcv;
		qtp_packet_destroy(end_pos.pkt);
	}

	vpos->pos = iov_buf_pos;
	vpos->idx = iov_buf_idx;

	if (need_post) {
		qtp_locked_posted_event_t *lev;
		lev = qtp_ep_get_locked_posted_event(ep, EQTP_LOCKED_MSG_EP_R_ZERO_WND_CHANGE);
		if (lev) ep->ch->evld->fp->locked_post_event2(ep->ch->evld, lev);
	}

	return total_rcv;
}


/// accept queue

void
qtp_acq_init(qtp_acq_t *q)
{
	q->backlog = 500;
	nd_queue_init(&q->queue);

	nd_spinlock_init(&q->mutex);
}

void
qtp_acq_destroy(qtp_acq_t *q)
{
	nd_spinlock_lock(&q->mutex);
	/// ep 不要释放, 因为这里只是一个副本
	nd_queue_clear(&q->queue);
	q->size = 0;
	nd_spinlock_unlock(&q->mutex);

	nd_spinlock_destroy(&q->mutex);
}

int
qtp_acq_remove(qtp_acq_t *q, struct qtp_endpoint_s *ep)
{
	int b = -1;
	nd_spinlock_lock(&q->mutex);
	if (!nd_queue_is_empty(&q->queue) && ep->bitset.in_ac_q) {
		if (q->size <= 0) {
			qtp_log(ND_LOG_LV_BUG, "qtp_acq_remove: q->size=%u, empty=%d, ep(fd=%d, status=%d, errcode=%d)", 
				q->size, nd_queue_is_empty(&q->queue) ? 1 : 0, ep->base.idx, (int)ep->status, ep->base.err_code);
		}
		ep->bitset.in_ac_q = 0;
		ep->bitset.user_hold = 0;
		ep->bitset.notify_close = 0;
		nd_queue_remove(&ep->ac_qnode);
		q->size--;
		b = 0;
	}
	nd_spinlock_unlock(&q->mutex);
	return b;
}

nd_int_t
qtp_acq_enqueue(qtp_acq_t *q, struct qtp_endpoint_s *ep)
{
	if (ep->ch->bitset.closed ||
		!ep->ch->bitset.listen_enable)
		return -1;

	nd_spinlock_lock(&q->mutex);
	if (q->size >= q->backlog) {
		nd_spinlock_unlock(&q->mutex);
		if (ep->ch->evld->bitset.debug) {
			ep->ch->evld->debug_info.backlog_err++;
		}
		return -1;
	}
	else {
		ep->bitset.in_ac_q = 1;
		/// 加入acq就设置user_hold
		ep->bitset.user_hold = 1;
		ep->bitset.notify_close = 1;
		nd_queue_insert_tail(&q->queue, &ep->ac_qnode);
		q->size++;
	}
	nd_spinlock_unlock(&q->mutex);
	return 0;
}

static ND_INLINE 
int __acq_copy(qtp_acq_t *q, struct qtp_endpoint_s *listen_ep, int *ep_lst, int ep_lst_cnt)
{
	struct qtp_endpoint_s *ep;
	nd_queue_t *h;
	int cnt;

	cnt = 0;
	while (!nd_queue_is_empty(&q->queue) && cnt < ep_lst_cnt){
		h = nd_queue_head(&q->queue);
		ep = nd_queue_data(h, struct qtp_endpoint_s, ac_qnode);
		nd_queue_remove(h);
		nd_assert(q->size > 0);
		q->size--;
		ep->bitset.in_ac_q = 0;
		ep_lst[cnt++] = ep->base.idx;
	}
	return cnt;
}

int
qtp_acq_dequeue(qtp_acq_t *q, struct qtp_endpoint_s *listen_ep, int *ep_lst, int ep_lst_cnt, nd_milli_sec_t msec)
{
	int cnt;

	cnt = 0;

	if (listen_ep->ch->bitset.closed ||
		!listen_ep->ch->bitset.listen_enable ||
		!qtp_ch_valid(listen_ep->ch))
		return -1;

	if (ep_lst_cnt < 1) return 0;

	if (msec == 0) {
		nd_spinlock_lock(&q->mutex);
		cnt = __acq_copy(q, listen_ep, ep_lst, ep_lst_cnt);
		nd_spinlock_unlock(&q->mutex);
	}
	else {
		qtp_sys_notify_t *sn;
		int sig_event;
		/// 添加notify
		sn = qtp_ep_pop_sysnotify(listen_ep);
		qtp_sys_notify_recycle(sn, QTP_IO_READ | QTP_IO_WRITE);
		qtp_ep_add_notify(listen_ep, (qtp_notify_t *)sn);

		/// 先检查
		nd_spinlock_lock(&q->mutex);
		cnt = __acq_copy(q, listen_ep, ep_lst, ep_lst_cnt);
		nd_spinlock_unlock(&q->mutex);

		if (cnt > 0) {
			qtp_ep_del_notify(listen_ep, (qtp_notify_t *)sn);
			qtp_ep_push_sysnotify(listen_ep, sn);
			return cnt;
		}

		/// 等待通知
		sig_event = 0;
		qtp_sys_notify_wait(sn, msec, &sig_event);
		qtp_ep_del_notify(listen_ep, (qtp_notify_t *)sn);
		qtp_ep_push_sysnotify(listen_ep, sn);

		nd_spinlock_lock(&q->mutex);
		cnt = __acq_copy(q, listen_ep, ep_lst, ep_lst_cnt);
		nd_spinlock_unlock(&q->mutex);
	}

	if (cnt > 0) return cnt;

	if (listen_ep->ch->bitset.closed ||
		!listen_ep->ch->bitset.listen_enable ||
		!qtp_ch_valid(listen_ep->ch))
		return -1;

	return -2;
}

