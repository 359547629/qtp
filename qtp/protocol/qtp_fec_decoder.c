#include "qtp_pre_build.h"
#include "qtp_fec_decoder.h"
#include "qtp_endpoint.h"

#ifdef QTP_HAS_FEC
#include "../openfec/src/lib_common/of_openfec_api.h"
#endif

static ND_INLINE qtp_fec_decode_block_t*
__find_block(struct qtp_endpoint_s *ep, qtp_fec_oti_t *oti)
{
	nd_rbtree_node_t *node = nd_rbtree_seq_find(&ep->fec->decoder.blk_lst, &ep->fec->decoder.blk_lst_sentinel, oti->obj_begin_seq);
	return node ? (qtp_fec_decode_block_t*)node : NULL;
}

static ND_INLINE void
__remove_block(struct qtp_endpoint_s *ep, qtp_fec_decode_block_t *bk)
{
	nd_rbtree_node_t *node = nd_rbtree_seq_find(&ep->fec->decoder.blk_lst, &ep->fec->decoder.blk_lst_sentinel, bk->oti.obj_begin_seq);
	if (!node)
		return;

	nd_rbtree_delete(&ep->fec->decoder.blk_lst, node);
	ep->fec->decoder.blk_lst_size--;
}

static ND_INLINE void
__insert_block(struct qtp_endpoint_s *ep, qtp_fec_decode_block_t *bk)
{
	bk->rbnode.key = bk->oti.obj_begin_seq;
	nd_rbtree_insert(&ep->fec->decoder.blk_lst, (nd_rbtree_node_t*)bk);
	ep->fec->decoder.blk_lst_size++;
}

static void
__destroy_block(struct qtp_endpoint_s *ep, qtp_fec_decode_block_t *bk)
{
#ifdef QTP_HAS_FEC
	nd_int_t i;
	qtp_packet_t *pkt;

	if (!bk) return;

	if (bk->pkt_lst) {
		for (i = 0; i < bk->oti.n; i++) {
			pkt = bk->pkt_lst[i];
			if (pkt) {
				pkt->fec_decoder_bk = NULL;
				qtp_packet_destroy(pkt);
			}
		}

		qtp_free(bk->pkt_lst);
		bk->pkt_lst = NULL;
		bk->pkt_lst_size = 0;
	}

	if (bk->ses)
		of_release_codec_instance(bk->ses);
	if (bk->param)
		qtp_free(bk->param);
	if (bk->segment_lst)
		qtp_free(bk->segment_lst);

	qtp_free(bk);
#else
#endif
}

static qtp_fec_decode_block_t*
__create_block(struct qtp_endpoint_s *ep, qtp_fec_oti_t *oti)
{
#ifdef QTP_HAS_FEC
	qtp_fec_decode_block_t *bk = NULL;
	of_parameters_t *param = NULL;

	bk = qtp_calloc(sizeof(qtp_fec_decode_block_t));
	if (!bk)
		return NULL;

	bk->pkt_lst = qtp_calloc(oti->n * sizeof(qtp_packet_t*));
	if (!bk->pkt_lst) {
		__destroy_block(ep, bk);
		return NULL;
	}

	bk->oti = *oti;

	if (bk->oti.codec_id == OF_CODEC_REED_SOLOMON_GF_2_M_STABLE) {
		of_rs_2_m_parameters_t *p;
		p = qtp_calloc(sizeof(of_rs_2_m_parameters_t));
		p->m = 8;
		param = (of_parameters_t *)p;
	}
	else if (bk->oti.codec_id == OF_CODEC_LDPC_STAIRCASE_STABLE){
		of_ldpc_parameters_t *p;
		p = qtp_calloc(sizeof(of_ldpc_parameters_t));
		bk->oti.codec_id = OF_CODEC_LDPC_STAIRCASE_STABLE;
		p->prng_seed = rand();
		p->N1 = 7;
		param = (of_parameters_t *)p;
	}
	else {
		__destroy_block(ep, bk);
		return NULL;
	}

	param->encoding_symbol_length = bk->oti.segment_len;
	param->nb_source_symbols = bk->oti.k;
	param->nb_repair_symbols = bk->oti.n - bk->oti.k;

	bk->param = param;

	/// 初始化FEC
	if (of_create_codec_instance((of_session_t**)&bk->ses, bk->oti.codec_id, OF_DECODER, 0) != OF_STATUS_OK) {
		__destroy_block(ep, bk);
		return NULL;
	}

	if (of_set_fec_parameters(bk->ses, param) != OF_STATUS_OK) {
		__destroy_block(ep, bk);
		return NULL;
	}

	bk->segment_lst = qtp_calloc(bk->oti.n * sizeof(void*));

	return bk;
#else
	return NULL;
#endif
}

void
qtp_fec_decoder_init(struct qtp_endpoint_s *ep)
{
	nd_rbtree_init(&ep->fec->decoder.blk_lst, &ep->fec->decoder.blk_lst_sentinel, nd_rbtree_insert_seq_value);
}

void
qtp_fec_decoder_uninit(struct qtp_endpoint_s *ep)
{
	nd_rbtree_node_t *rbn;
	qtp_fec_decode_block_t *bk;
	for (; ep->fec->decoder.blk_lst.root != &ep->fec->decoder.blk_lst_sentinel;) {

		rbn = nd_rbtree_min(ep->fec->decoder.blk_lst.root, &ep->fec->decoder.blk_lst_sentinel);
		nd_rbtree_delete(&ep->fec->decoder.blk_lst, rbn);
		bk = (qtp_fec_decode_block_t *)rbn;
		__destroy_block(ep, bk);
	}
}

void 
qtp_fec_decoder_check_destroy_block(struct qtp_endpoint_s *ep, qtp_packet_t *pkt)
{
	if (pkt) {
		if (pkt->fec_oti.valid &&
			pkt->fec_oti.idx + 1 == pkt->fec_oti.k) {
			qtp_fec_decode_block_t *bk = __find_block(ep, &pkt->fec_oti);
			if (bk) {
				__remove_block(ep, bk);
				__destroy_block(ep, bk);
			}
		}
	}
	else {
		nd_rbtree_node_t *rbn;
		qtp_fec_decode_block_t *bk;
		while (ep->fec->decoder.blk_lst.root != &ep->fec->decoder.blk_lst_sentinel) {

			rbn = nd_rbtree_min(ep->fec->decoder.blk_lst.root, &ep->fec->decoder.blk_lst_sentinel);
			bk = (qtp_fec_decode_block_t *)rbn;

			if (!qtp_chk_dataseq(ep, bk->oti.obj_begin_seq + bk->oti.k - 1)) {
				nd_rbtree_delete(&ep->fec->decoder.blk_lst, rbn);
				ep->fec->decoder.blk_lst_size--;
				__destroy_block(ep, bk);
			}
			else
				break;
		}
	}
}

int
qtp_fec_decoder_decode(struct qtp_endpoint_s *ep, qtp_fec_decode_block_t *bk, qtp_packet_t *pkt, 
	qtp_packet_t **head_of_recovery_lst)
{
#ifdef QTP_HAS_FEC
	int ret = 0, i;
	void **src_symbols_tab = NULL;
	qtp_packet_t *tail = NULL;

	ep->fec->debug_info.decoder.try_decode_cnt++;

	if (of_decode_with_new_symbol(bk->ses, bk->segment_lst[pkt->fec_oti.idx], pkt->fec_oti.idx) == OF_STATUS_ERROR) {
		bk->is_error = 1;
		ret = -1;
		goto do_end;
	}

	if (bk->pkt_lst_size < bk->oti.k || !of_is_decoding_complete(bk->ses)) {
		ret = -2;
		goto do_end;
	}

	bk->is_completed = 1;

	src_symbols_tab = qtp_calloc(bk->oti.k * sizeof(void*));

	if (of_get_source_symbols_tab(bk->ses, src_symbols_tab) != OF_STATUS_OK) {
		ret = -1;
		goto do_end;
	}

	ep->fec->debug_info.decoder.decode_bk_cnt++;
	ep->fec->debug_info.decoder.src_pkt_cnt += bk->k_recv_cnt;
	ep->fec->debug_info.decoder.redun_pkt_cnt += bk->pkt_lst_size - bk->k_recv_cnt;

	for (i = 0; i < bk->oti.k; i++) {
		qtp_packet_t *tmp = NULL;
		nd_uint16_t seg_len;
		nd_uint32_t seq = bk->oti.obj_begin_seq + i;

		/// 解码出来的部分segment已经不在滑动窗口范围
		if (!qtp_chk_dataseq(ep, seq))
			continue;

		/// 已收到原始包
		if (ep->rx.buf_lst.lst[seq % ep->rx.buf_lst.size] || i == pkt->fec_oti.idx) {
			continue;
		}
		if (src_symbols_tab[i] == NULL) {
			nd_assert(0);
			continue;
		}

		seg_len = ((i == bk->oti.k - 1) ? bk->oti.tail_segment_len : bk->oti.segment_len) + QTP_SEG_DATA_OFFSET;
		tmp = qtp_packet_create(QTP_HEAD_LEN + QTP_FEC_OTI_LEN + seg_len);
		if (!tmp) {
			bk->is_error = 1;
			ret = -1;
			break;
		}

		tmp->fec_type = QTP_PACKET_TYPE_FEC_RECOVERY;
		tmp->fec_oti = bk->oti;
		tmp->fec_oti.idx = i;

		tmp->seg.seq = seq;
		/// 还原得到的包不存在vir_seq，因此需要赋一个合理的值以兼容后续的处理
		if (pkt->fec_type == QTP_PACKET_TYPE_FEC_REDUNDANCY)
			tmp->seg.vir_seq = ep->rx.last_max_vir_seq;
		else
			tmp->seg.vir_seq = nd_max(ep->rx.last_max_vir_seq, pkt->seg.vir_seq);
		tmp->seg.len = seg_len;
		tmp->seg.data = tmp->data + QTP_HEAD_LEN + QTP_FEC_OTI_LEN + QTP_SEG_DATA_OFFSET;
		memcpy(tmp->seg.data, src_symbols_tab[i], tmp->seg.len - QTP_SEG_DATA_OFFSET);
		qtp_packet_add_wr_pos(tmp, QTP_HEAD_LEN + QTP_FEC_OTI_LEN + tmp->seg.len);

		if (!(*head_of_recovery_lst)){
			*head_of_recovery_lst = tmp;
			tail = tmp;
		}
		else{
			tail->link = tmp;
			tail = tmp;
		}

		ep->fec->debug_info.decoder.decode_pkt_cnt++;
	}

	for (i = 0; i < bk->oti.k; i++) {
		if (src_symbols_tab[i] && !bk->pkt_lst[i]) {
			/// 该内存由FEC库创建，因此不属于内存池
			free(src_symbols_tab[i]);
		}
	}

do_end:
	if (src_symbols_tab) {
		qtp_free(src_symbols_tab);
	}

	if (ret == -1 || ret == 0) {
		/// 1. 不要在这里释放block, 因为无法确定该block的所有segment是否已经收完,
		///    否则, block会被重新创建
		/// 2. 统一通过qtp_fec_decoder_check_destroy_block()释放
	}

	return ret;
#else
	return -1;
#endif
}

void
qtp_fec_decoder_on_recv_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, qtp_packet_t **head_of_recovery_lst)
{
#ifdef QTP_HAS_FEC
	qtp_fec_decode_block_t *bk;
	if (!pkt->fec_oti.valid)
		return;

	ep->fec->debug_info.can_trace = 1;

	if (pkt->fec_type == QTP_PACKET_TYPE_FEC_REDUNDANCY) {
		ep->fec->debug_info.decoder.total_redun_pkt_cnt++;
		if (!qtp_chk_dataseq(ep, pkt->fec_oti.obj_begin_seq + pkt->fec_oti.k - 1)) {
			ep->fec->debug_info.decoder.total_outofrange_redun_pkt_cnt++;
			return;
		}
	}
	else {
		ep->fec->debug_info.decoder.total_src_pkt_cnt++;
		if (!qtp_chk_dataseq(ep, pkt->fec_oti.obj_begin_seq + pkt->fec_oti.k - 1)) {
			return;
		}
	}

	bk = __find_block(ep, &pkt->fec_oti);
	if (!bk) {
		bk = __create_block(ep, &pkt->fec_oti);
		if (!bk)
			return;

		__insert_block(ep, bk);
		ep->fec->debug_info.decoder.bk_cnt++;
	}

	if (pkt->fec_oti.idx >= bk->oti.n ||
		pkt->fec_oti.n != bk->oti.n ||
		pkt->fec_oti.k != bk->oti.k ||
		(pkt->fec_oti.idx <= pkt->fec_oti.k - 1 && pkt->seg.len - QTP_SEG_DATA_OFFSET != bk->oti.segment_len)) {
		nd_assert(0);
		return;
	}

	/// 已解码完成或收到所有原始包
	if (bk->is_completed || bk->k_recv_cnt == pkt->fec_oti.k)
		return;
	if (bk->is_error)
		return;
	/// 接收到重传的包
	if (bk->pkt_lst[pkt->fec_oti.idx])
		return;

	if (pkt->fec_oti.idx == pkt->fec_oti.k - 1) {
		/// 最后一个原始分组，修正其实际长度，截掉多余的无效数据
		pkt->seg.len = pkt->fec_oti.tail_segment_len + QTP_SEG_DATA_OFFSET;
		qtp_packet_recycle(pkt);
		qtp_packet_add_wr_pos(pkt, QTP_HEAD_LEN + QTP_FEC_OTI_LEN + pkt->seg.len);
	}

	if (pkt->fec_oti.idx < pkt->fec_oti.k) {
		bk->k_recv_cnt++;
		if (bk->k_recv_cnt == pkt->fec_oti.k) {
			/// 收到了所有原始分组
			return;
		}
	}

	bk->pkt_lst[pkt->fec_oti.idx] = pkt;
	bk->pkt_lst_size++;
	pkt->fec_decoder_bk = bk;
	qtp_packet_add_ref(pkt);

	if (pkt->fec_type == QTP_PACKET_TYPE_FEC_NORMAL){
		bk->segment_lst[pkt->fec_oti.idx] = pkt->data + QTP_HEAD_LEN + QTP_FEC_OTI_LEN + QTP_SEG_DATA_OFFSET;
	}
	else{
		bk->segment_lst[pkt->fec_oti.idx] = pkt->data + QTP_HEAD_LEN + QTP_FEC_OTI_LEN;
	}

	qtp_fec_decoder_decode(ep, bk, pkt, head_of_recovery_lst);
#else
#endif
}