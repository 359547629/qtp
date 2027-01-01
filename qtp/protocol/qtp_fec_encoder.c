#include "qtp_pre_build.h"
#include "qtp_fec_encoder.h"
#include "qtp_endpoint.h"
#include "qtp_log.h"

#ifdef QTP_HAS_FEC
#include "../../openfec/src/lib_common/of_openfec_api.h"
#endif


void __destroy_block(struct qtp_endpoint_s *ep, qtp_fec_encode_block_t *bk)
{
	nd_int_t i;
	qtp_packet_t *pkt;

	if (!bk) return;

	if (bk->pkt_lst) {
		for (i = 0; i < bk->pkt_lst_size; i++) {
			pkt = bk->pkt_lst[i];
			if (pkt) {
				pkt->fec_encoder_bk = NULL;
				qtp_packet_destroy(pkt);
			}
		}

		qtp_free(bk->pkt_lst);
		bk->pkt_lst = NULL;
		bk->pkt_lst_size = 0;
	}

	qtp_free(bk);
}

void
qtp_fec_encoder_destroy_block(struct qtp_endpoint_s *ep, qtp_fec_encode_block_t *bk)
{
	if (!bk) return;

	nd_mutex_lock(&ep->fec->encoder.blk_lst_mutex);
	if (!nd_queue_is_empty(&ep->fec->encoder.blk_lst)) {
		nd_queue_remove(&bk->queue);
		ep->fec->encoder.blk_lst_size--;
	}
	nd_mutex_unlock(&ep->fec->encoder.blk_lst_mutex);

	__destroy_block(ep, bk);
}

void 
qtp_fec_encoder_init(struct qtp_endpoint_s *ep)
{
	nd_queue_init(&ep->fec->encoder.blk_lst);
	nd_mutex_init(&ep->fec->encoder.blk_lst_mutex);

	ep->fec->encoder.max_long_loss_rate.cmp = &nd_minmax_cmp_max;
	ep->fec->encoder.max_long_loss_rate.max_len = 500 * 1000;

	ep->fec->config.encoder_ideal_segment_cnt = 10;
	ep->fec->config.min_long_loss_rate = 0.01f;
	ep->fec->config.min_avg_rtt = 20;
	ep->fec->config.encoder_loss_alpha = 1.2f;
}

void
qtp_fec_encoder_uninit(struct qtp_endpoint_s *ep)
{
	nd_mutex_lock(&ep->fec->encoder.blk_lst_mutex);
	while (!nd_queue_is_empty(&ep->fec->encoder.blk_lst)) {
		nd_queue_t *h;
		qtp_fec_encode_block_t *bk;
		h = nd_queue_head(&ep->fec->encoder.blk_lst);
		bk = nd_queue_data(h, qtp_fec_encode_block_t, queue);
		nd_queue_remove(&bk->queue);
		__destroy_block(ep, bk);
	}
	ep->fec->encoder.blk_lst_size = 0;
	nd_mutex_unlock(&ep->fec->encoder.blk_lst_mutex);

	nd_mutex_destroy(&ep->fec->encoder.blk_lst_mutex);
}

qtp_fec_encode_block_t*
qtp_fec_encoder_create_block(struct qtp_endpoint_s *ep, qtp_packet_t **pkt_lst, int pkt_lst_size)
{
#ifdef QTP_HAS_FEC
	int i, n;
	int segment_len = 0, tail_segment_len = 0;
	qtp_fec_encode_block_t *bk;

	if (pkt_lst_size == 0)
		return NULL;

	bk = qtp_calloc(sizeof(qtp_fec_encode_block_t));
	if (!bk)
		return NULL;

	n = pkt_lst_size + pkt_lst_size;

	bk->pkt_lst = qtp_calloc(n * sizeof(qtp_packet_t*));
	if (!bk->pkt_lst) {
		__destroy_block(ep, bk);
		return NULL;
	}

	segment_len = qtp_fec_adjust_segment_len(pkt_lst[0]->seg.len - QTP_SEG_DATA_OFFSET, 1);
	tail_segment_len = pkt_lst[pkt_lst_size - 1]->seg.len - QTP_SEG_DATA_OFFSET;
	pkt_lst[pkt_lst_size - 1]->seg.len = QTP_SEG_DATA_OFFSET + segment_len;

	for (i = 0; i < pkt_lst_size; i++) {
		pkt_lst[i]->fec_oti.valid = 1;
		pkt_lst[i]->fec_oti.k = pkt_lst_size;
		pkt_lst[i]->fec_oti.n = n;
		if (n <= 255)
			pkt_lst[i]->fec_oti.codec_id = OF_CODEC_REED_SOLOMON_GF_2_M_STABLE;
		else
			pkt_lst[i]->fec_oti.codec_id = OF_CODEC_LDPC_STAIRCASE_STABLE;

		pkt_lst[i]->fec_oti.idx = i;
		pkt_lst[i]->fec_oti.tag = QTP_FEC_OTI_TAG_NB;
		pkt_lst[i]->fec_oti.tail_segment_len = tail_segment_len;
		pkt_lst[i]->fec_oti.segment_len = segment_len;
		pkt_lst[i]->fec_oti.flag = 0;
		pkt_lst[i]->fec_type = QTP_PACKET_TYPE_FEC_NORMAL;
		pkt_lst[i]->fec_encoder_bk = bk;
		qtp_packet_add_ref(pkt_lst[i]);

		bk->pkt_lst[i] = pkt_lst[i];
	}

	bk->pkt_lst_size = pkt_lst_size;
	bk->oti = bk->pkt_lst[0]->fec_oti;

	nd_mutex_lock(&ep->fec->encoder.blk_lst_mutex);
	nd_queue_insert_tail(&ep->fec->encoder.blk_lst, &bk->queue);
	ep->fec->encoder.blk_lst_size++;
	nd_mutex_unlock(&ep->fec->encoder.blk_lst_mutex);

	return bk;
#else
	return NULL;
#endif
}

void
qtp_fec_encoder_on_before_send_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm)
{
	/// do nothing
}

void
qtp_fec_encoder_try_encode(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm)
{
	int ret = 0;
	qtp_fec_encode_block_t *bk = pkt->fec_encoder_bk;

	if (!bk || !pkt->fec_oti.valid) {
		if (bk && !pkt->fec_oti.valid) {
			nd_assert(0);
		}
		return;
	}

	/// 当首个原始包要发送时进行编码，若首包未发送成功被退回发送队列，则在seq变化时需重新编码
	if (pkt->fec_oti.idx == 0 && (!bk->is_encode || bk->oti.obj_begin_seq != pkt->seg.seq)) {
		int i;
		nd_uint32_t seq = pkt->seg.seq;

		bk->is_encode = 1;
		bk->oti.obj_begin_seq = seq;
		for (i = 0; i < pkt->fec_oti.k; i++) {
			/// 设置@obj_begin_seq
			bk->pkt_lst[i]->fec_oti.obj_begin_seq = seq;
			/// 将FEC OTI写入扩展头
			qtp_fec_oti_cdr_write(bk->pkt_lst[i]->hdr.exhd_data, QTP_FEC_OTI_LEN, &bk->pkt_lst[i]->fec_oti);
		}

		ret = qtp_fec_encoder_encode(ep, bk);
		if (ret != 0) {
			qtp_fec_encoder_destroy_block(ep, bk);
		}
	}
}


nd_int_t 
qtp_fec_encoder_encode(struct qtp_endpoint_s *ep, qtp_fec_encode_block_t *bk)
{
#ifdef QTP_HAS_FEC
	of_parameters_t *param = NULL;
	of_session_t *ses = NULL;
	void **segment_lst = NULL;
	int ret, i, segment_len;
	qtp_packet_t *new_pkt = NULL;

	ret = 0;
	segment_len = bk->oti.segment_len;

	if (bk->oti.n <= 255) {
		of_rs_2_m_parameters_t *p;
		bk->oti.codec_id = OF_CODEC_REED_SOLOMON_GF_2_M_STABLE;
		p = qtp_calloc(sizeof(of_rs_2_m_parameters_t));
		p->m = 8;
		param = (of_parameters_t *)p;
	}
	else {
		of_ldpc_parameters_t *p;
		p = qtp_calloc(sizeof(of_ldpc_parameters_t));
		bk->oti.codec_id = OF_CODEC_LDPC_STAIRCASE_STABLE;
		p->prng_seed = rand();
		p->N1 = 7;
		param = (of_parameters_t *)p;
	}

	param->encoding_symbol_length = segment_len;
	param->nb_source_symbols = bk->oti.k;
	param->nb_repair_symbols = bk->oti.n - bk->oti.k;
	
	/// 初始化FEC
	if (of_create_codec_instance(&ses, bk->oti.codec_id, OF_ENCODER, 0) != OF_STATUS_OK) {
		ret = -1;
		goto do_end;
	}
	if (of_set_fec_parameters(ses, param) != OF_STATUS_OK) {
		ret = -1;
		goto do_end;
	}

	/// 创建数组
	segment_lst = (void**)qtp_calloc(bk->oti.n * sizeof(void*));

	/// 设置原始分组
	for (i = 0; i < bk->oti.k; i++) {
		segment_lst[i] = bk->pkt_lst[i]->seg.data;
	}
	/// 生成冗余分组
	for (i = bk->oti.k; i < bk->oti.n; i++) {
		/// 冗余包的data中不包含segment字段
		new_pkt = qtp_packet_create(QTP_HEAD_LEN + QTP_FEC_OTI_LEN + bk->oti.segment_len);
		if (!new_pkt) {
			ret = -1;
			goto do_end;
		}

		new_pkt->fec_oti = bk->oti;
		new_pkt->fec_oti.idx = i;
		new_pkt->fec_type = QTP_PACKET_TYPE_FEC_REDUNDANCY;
		new_pkt->fec_encoder_bk = bk;
		new_pkt->hdr.type = QTP_PKT_TYPE_FEC_REDUNDANCY;
		new_pkt->hdr.exhdr_len = QTP_FEC_OTI_LEN;
		new_pkt->hdr.exhd_data = new_pkt->data + QTP_HEAD_LEN;
		bk->pkt_lst[i] = new_pkt;
		bk->pkt_lst_size++;
		/// 预留FEC头
		segment_lst[i] = new_pkt->data + QTP_HEAD_LEN + QTP_FEC_OTI_LEN;

		if (of_build_repair_symbol(ses, segment_lst, i) != OF_STATUS_OK) {
			ret = -1;
			qtp_packet_destroy(new_pkt);
			goto do_end;
		}

		qtp_fec_oti_cdr_write(new_pkt->hdr.exhd_data, QTP_FEC_OTI_LEN, &new_pkt->fec_oti);
	}

	ep->fec->debug_info.encoder.k = bk->oti.k;
	ep->fec->debug_info.encoder.n = bk->oti.n;
	
do_end:
	if (ses)
		of_release_codec_instance(ses);
	if (param)
		qtp_free(param);
	if (segment_lst)
		qtp_free(segment_lst);

	return ret;
#else
	return -1;
#endif
}

void
qtp_fec_encoder_on_packet_acked(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm, qtp_cc_param_t *ccp)
{
	qtp_fec_encode_block_t *bk = pkt->fec_encoder_bk;
	if (!bk || !pkt->fec_oti.valid) {
		return;
	}

	bk->ack_cnt++;
	if (bk->ack_cnt == bk->oti.k) {
		qtp_fec_encoder_destroy_block(ep, bk);
	}
}

void
qtp_fec_encoder_on_snd_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm)
{
	qtp_fec_encode_block_t *bk = pkt->fec_encoder_bk;

	if (!bk || !pkt->fec_oti.valid) {
		return;
	}

	if (!bk->is_encode) {
		nd_assert(0);
		return;
	}

	ep->fec->debug_info.can_trace = 1;

	if (pkt->fec_type == QTP_PACKET_TYPE_FEC_NORMAL){
		if (pkt->seg.seq != pkt->fec_oti.obj_begin_seq + pkt->fec_oti.idx) {
			nd_assert(0);
		}

		if (pkt->seg.flag & QTP_SEG_FLAG_DATA_DUP)
			return;

		ep->fec->debug_info.encoder.fec_src_pkt_cnt++;

		if (pkt->fec_oti.idx == 0) {
			ep->fec->debug_info.encoder.bk_cnt++;
		}

		if (pkt->fec_oti.idx == pkt->fec_oti.k - 1) {
			/// 仅当所有原始分组发送完毕后才能发送冗余分组
			if (bk->can_snd == 0) {
				bk->can_snd = 1;
				bk->snd_idx = pkt->fec_oti.k;
			}
		}
	}
	else{
		nd_assert(pkt->fec_type == QTP_PACKET_TYPE_FEC_REDUNDANCY);

		bk->snd_idx++;
		ep->fec->debug_info.encoder.fec_redun_pkt_cnt++;

		if (bk->snd_idx >= bk->oti.n) {
			qtp_fec_encoder_destroy_block(ep, bk);
		}
	}
}

void 
qtp_fec_encoder_on_cc_event(struct qtp_endpoint_s *ep, qtp_cc_param_t *ccp)
{
	nd_minmax_update(&ep->fec->encoder.max_long_loss_rate, (nd_minmax_val_t)(ep->long_loss_info.loss_rate * 1000), ccp->tm, NULL);

	if (ccp->ack_info.cnt > 0 && ep->fec->encoder.blk_lst_size > 0) {
		nd_queue_t *h;
		qtp_fec_encode_block_t *bk;

		nd_mutex_lock(&ep->fec->encoder.blk_lst_mutex);
		while (!nd_queue_is_empty(&ep->fec->encoder.blk_lst)) {
			/// 前提条件是: 必须确保@blk_lst按@obj_begin_seq有序(升序)排列
			h = nd_queue_head(&ep->fec->encoder.blk_lst);
			bk = nd_queue_data(h, qtp_fec_encode_block_t, queue);
			if (!bk->is_encode || nd_seq_cmp(bk->oti.obj_begin_seq + bk->oti.k - 1, ep->tx.next_ack_seq) >= 0)
				break;
			nd_queue_remove(&bk->queue);
			ep->fec->encoder.blk_lst_size--;
			__destroy_block(ep, bk);
		}
		nd_mutex_unlock(&ep->fec->encoder.blk_lst_mutex);
	}
}

qtp_packet_t*
__get_redundancy_packet_from_block(struct qtp_endpoint_s *ep, qtp_fec_encode_block_t *bk)
{
	nd_int_t max_snd_cnt = 0, max_snd_idx, snd = 0;
	float max_long_loss_rate = ep->fec->encoder.max_long_loss_rate.data[0].val / 1000.0f;

	if (bk->can_snd == 0) {
		return NULL;
	}

	if (max_long_loss_rate < 0.005f ||
		(max_long_loss_rate < ep->fec->config.min_long_loss_rate && ep->rtt_stat.rtt < ep->fec->config.min_avg_rtt * (nd_uint32_t)1000)) {
		return NULL;
	}

	//max_long_loss_rate *= ep->fec->config.encoder_loss_alpha;

	ep->fec->debug_info.encoder.max_long_loss_rate = max_long_loss_rate;
	if (max_long_loss_rate > 0.5) max_long_loss_rate = 0.5;

	/// 设 需要发送的冗余分组数为x, 则需满足: (k + x) * (1 - loss) >= k
	/// 即: x >= k / (1 - loss) - k
	max_snd_cnt = (nd_int_t)(bk->oti.k / (1.0 - max_long_loss_rate) - bk->oti.k) + 1;
	max_snd_cnt = nd_bound(max_snd_cnt, 1, bk->oti.n - bk->oti.k);

	max_snd_idx = bk->oti.k + max_snd_cnt;
	if (bk->snd_idx >= max_snd_idx)
		return NULL;

	if (nd_seq_cmp(bk->oti.obj_begin_seq + bk->oti.k - 1, ep->tx.next_ack_seq) < 0) {
		nd_assert(0);
		return NULL;
	}

	return bk->pkt_lst[bk->snd_idx];
}

qtp_packet_t*
qtp_fec_encoder_get_redundancy_packet(struct qtp_endpoint_s *ep)
{
	if (ep->fec->encoder.blk_lst_size > 0) {
		qtp_packet_t *pkt;
		nd_queue_t *q;
		qtp_fec_encode_block_t *bk;

		nd_mutex_lock(&ep->fec->encoder.blk_lst_mutex);
		nd_queue_for_each(q, &ep->fec->encoder.blk_lst){
			bk = nd_queue_data(q, qtp_fec_encode_block_t, queue);
			pkt = __get_redundancy_packet_from_block(ep, bk);
			if (pkt){
				nd_mutex_unlock(&ep->fec->encoder.blk_lst_mutex);
				return pkt;
			}
		}
		nd_mutex_unlock(&ep->fec->encoder.blk_lst_mutex);
	}

	return NULL;
}

void qtp_fec_trace(struct qtp_endpoint_s *ep)
{
	if (!ep->fec->debug_info.can_trace)
		return;

	ep->fec->debug_info.can_trace = 0;

	qtp_log2(ND_LOG_LV_DUMP, 0, 
		"FEC encoder: k=%u, n=%u, curr_loss_rate=%.3f, "
		"bk_cnt=%llu, fec_src_pkt_cnt=%llu, fec_redun_pkt_cnt=%llu, "
		"blk_lst_size=%u, max_long_loss_rate=%.3f\r\n",
		ep->fec->debug_info.encoder.k, ep->fec->debug_info.encoder.n, ep->fec->debug_info.encoder.max_long_loss_rate,
		ep->fec->debug_info.encoder.bk_cnt, ep->fec->debug_info.encoder.fec_src_pkt_cnt, ep->fec->debug_info.encoder.fec_redun_pkt_cnt, 
		ep->fec->encoder.blk_lst_size, ep->fec->encoder.max_long_loss_rate.data[0].val / 1000.0f);

	qtp_log2(ND_LOG_LV_DUMP, 0, 
		"FEC decoder: bk_cnt=%llu, decode_bk_cnt=%llu, "
		"decode_pkt_cnt=%llu, src_pkt_cnt=%llu, "
		"redun_pkt_cnt=%llu, blk_lst_size=%u, "
		"total_src_pkt_cnt=%llu, total_redun_pkt_cnt=%llu, "
		"total_outofrange_redun_pkt_cnt=%llu, try_decode_cnt=%llu\r\n",
		ep->fec->debug_info.decoder.bk_cnt, ep->fec->debug_info.decoder.decode_bk_cnt, 
		ep->fec->debug_info.decoder.decode_pkt_cnt, ep->fec->debug_info.decoder.src_pkt_cnt,
		ep->fec->debug_info.decoder.redun_pkt_cnt, ep->fec->decoder.blk_lst_size,
		ep->fec->debug_info.decoder.total_src_pkt_cnt, ep->fec->debug_info.decoder.total_redun_pkt_cnt, 
		ep->fec->debug_info.decoder.total_outofrange_redun_pkt_cnt, ep->fec->debug_info.decoder.try_decode_cnt);
}