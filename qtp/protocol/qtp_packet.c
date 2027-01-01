#include "qtp_pre_build.h"
#include "qtp_packet.h"
#include "qtp_log.h"
#include "qtp_alloc.h"
#include "qtp_global.h"


qtp_packet_t*
qtp_packet_create(nd_uint_t size)
{
	nd_uint_t __psize__;
	qtp_packet_t *pkt;

	__psize__ = sizeof(qtp_packet_t) + size;

	if (g_qtp_global->segment_mem_uplimit > 0) {
		nd_uint64_t old_size = nd_atom_add(&g_qtp_global->curr_segment_mem, __psize__);
		if (old_size + __psize__ >= g_qtp_global->segment_mem_uplimit) {
			nd_atom_sub(&g_qtp_global->curr_segment_mem, __psize__);
			return NULL;
		}
	}

	pkt = (qtp_packet_t*)qtp_alloc(__psize__);
	if (!pkt) {
		return NULL;
	}

	memset(pkt, 0, sizeof(qtp_packet_t));
	pkt->size = size;
	pkt->rd_pos = pkt->wr_pos = 0;

	pkt->__private_size__ = __psize__;

	nd_atom_init(&pkt->ref, 1);

	return pkt;
}

void
qtp_packet_destroy(qtp_packet_t *pkt)
{
	if (pkt) {
		nd_atom_val_type r;
		r = qtp_packet_dec_ref(pkt);
		if (1 == r) {
			if (g_qtp_global->segment_mem_uplimit > 0) {
				nd_atom_sub(&g_qtp_global->curr_segment_mem, pkt->__private_size__);
			}
			nd_atom_destroy(&pkt->ref);
			qtp_free(pkt);
		}
		else if (r <= 0) {
			nd_assert(0);
		}
	}
}

nd_atom_val_type
qtp_packet_add_ref(qtp_packet_t *pkt)
{
	return nd_atom_inc(&pkt->ref);
}

nd_atom_val_type
qtp_packet_dec_ref(qtp_packet_t *pkt)
{
	return nd_atom_dec(&pkt->ref);
}

int
qtp_packet_parse_segment(nd_uint8_t *body, qtp_segment_t *seg)
{
	seg->len = nd_ntohs(((nd_uint16_t*)body)[0]);
	seg->vir_seq = nd_ntohs(((nd_uint16_t*)body)[1]);
	seg->seq = nd_ntohl(((nd_uint32_t*)body)[1]);
	seg->cnt = body[8];
	seg->idx = body[9];
	seg->flag = body[10];

	if (seg->len > QTP_SEG_DATA_OFFSET)
		seg->data = (char *)(body + QTP_SEG_DATA_OFFSET);
	else
		seg->data = NULL;

	return 0;
}

static int
__parse_fec_oti(qtp_packet_t *pkt)
{
	if (pkt->hdr.exhdr_len != QTP_FEC_OTI_LEN){
		return -1;
	}
	qtp_fec_oti_cdr_read(pkt->hdr.exhd_data, QTP_FEC_OTI_LEN, &pkt->fec_oti);
	if (pkt->fec_oti.valid != 1){
		nd_assert(0);
		return -1;
	}
	if ((pkt->fec_oti.idx < pkt->fec_oti.k && pkt->fec_type != QTP_PACKET_TYPE_FEC_NORMAL) ||
		(pkt->fec_oti.idx >= pkt->fec_oti.k && pkt->fec_type != QTP_PACKET_TYPE_FEC_REDUNDANCY)){
		nd_assert(0);
		return -1;
	}

	return 0;
}

int
qtp_packet_parse(qtp_packet_t *pkt)
{
	nd_uint8_t *data, *body;
	nd_uint32_t pkt_len;

	pkt_len = qtp_packet_length(pkt);
	data = (nd_uint8_t*)qtp_packet_rd_ptr(pkt);

	if (pkt_len < QTP_HEAD_LEN)
		return -1;

	pkt->hdr.tag = nd_ntohs(((nd_uint16_t*)data)[0]);
	if (pkt->hdr.tag != QTP_HDR_TAG)
		return -1;

	pkt->hdr.version = (data[2] & 0x0F);
	if (pkt->hdr.version != QTP_VERSION)
		return -1;

	pkt->hdr.type = ((data[2] & 0xF0) >> 4);
	pkt->hdr.flag = data[3];
	pkt->hdr.exhdr_len = nd_ntohs(((nd_uint16_t*)data)[2]);
	pkt->hdr.unused = nd_ntohs(((nd_uint16_t*)data)[3]);
	memcpy(pkt->hdr.epid, data + 8, QTP_EPID_LEN);
	pkt->hdr.ack_seq = nd_ntohl(((nd_uint32_t*)data)[6]);
	pkt->hdr.ack_vir_seq = nd_ntohs(((nd_uint16_t*)data)[14]);
	pkt->hdr.wnd = nd_ntohs(((nd_uint16_t*)data)[15]);
	pkt->hdr.ts = nd_ntohl(((nd_uint32_t*)data)[8]);
	pkt->hdr.token = nd_ntohl(((nd_uint32_t*)data)[9]);

	if (QTP_HEAD_LEN + (nd_uint32_t)pkt->hdr.exhdr_len > pkt_len)
		return -1;

	if (pkt->hdr.exhdr_len > 0)
		pkt->hdr.exhd_data = (char *)(data + QTP_HEAD_LEN);
	else
		pkt->hdr.exhd_data = NULL;

	/// merge 单独处理
	if (pkt->hdr.flag & QTP_HDR_FLAG_MERGE) {
		if (pkt->hdr.type != QTP_PKT_TYPE_DATA)
			return -1;
		return 0;
	}

	/// 无数据
	if (pkt->hdr.type != QTP_PKT_TYPE_DATA){
		if (pkt->hdr.type == QTP_PKT_TYPE_FEC_REDUNDANCY){
			pkt->fec_type = QTP_PACKET_TYPE_FEC_REDUNDANCY;
			return __parse_fec_oti(pkt);
		}
		else{
			pkt->fec_type = QTP_PACKET_TYPE_NOT_FEC;
		}
		return 0;
	}

	if (QTP_HEAD_LEN + (nd_uint32_t)pkt->hdr.exhdr_len + QTP_SEG_DATA_OFFSET > pkt_len)
		return -1;

	/// parse segment
	body = data + QTP_HEAD_LEN + pkt->hdr.exhdr_len;

	qtp_packet_parse_segment(body, &pkt->seg);

	if (QTP_HEAD_LEN + pkt->hdr.exhdr_len + pkt->seg.len != pkt_len)
		return -1;

	if (pkt->seg.flag & QTP_SEG_FLAG_DATA_BLOCK){
		pkt->fec_type = QTP_PACKET_TYPE_FEC_NORMAL;
		return __parse_fec_oti(pkt);
	}
	else{
		pkt->fec_type = QTP_PACKET_TYPE_NOT_FEC;
	}

	return 0; 
}

int 
qtp_packet_parse_merge(qtp_packet_t *pkt, qtp_merge_info_t *merge_info)
{
	int i;
	nd_uint8_t *data, *body;
	nd_uint_t seg_len, pkt_len, exhdr_len;

	merge_info->cnt = 0;
	pkt_len = qtp_packet_length(pkt);
	data = (nd_uint8_t*)qtp_packet_rd_ptr(pkt);

	/// merge包的格式是：[hdr|exhdr|data]+[exhdr_len|exhdr|data]+...+[exhdr_len|exhdr|data],exhdr_len占2字节
	for (i = 0; i < QTP_PKT_MAX_MERGE_CNT; i++) {
		if (i == 0){
			exhdr_len = pkt->hdr.exhdr_len;
			body = data + QTP_HEAD_LEN;
			pkt_len -= QTP_HEAD_LEN;
		}
		else{
			exhdr_len = nd_ntohs(((nd_uint16_t*)body)[0]);
			body += QTP_EXHDR_LEN_OFFSET;
			pkt_len -= QTP_EXHDR_LEN_OFFSET;
		}

		if (pkt_len < exhdr_len)
			goto do_err;

		pkt_len -= exhdr_len;
		if (pkt_len < QTP_SEG_DATA_OFFSET)
			goto do_err;

		seg_len = nd_ntohs(nd_cdr_read_u16(body + exhdr_len));
		if (seg_len > pkt_len)
			goto do_err;

		merge_info->lst[i] = qtp_packet_create(QTP_HEAD_LEN + exhdr_len + seg_len);
		if (!merge_info->lst[i])
			goto do_err;
		
		/// copy原始包头
		memcpy(merge_info->lst[i]->data, data, QTP_HEAD_LEN);
		/// 去除头部QTP_HDR_FLAG_MERGE标志
		merge_info->lst[i]->data[3] &= ~QTP_HDR_FLAG_MERGE;
		/// 写入正确的exhdr_len
		((nd_uint16_t*)merge_info->lst[i]->data)[2] = nd_htons(exhdr_len);
		memcpy(merge_info->lst[i]->data + QTP_HEAD_LEN, body, exhdr_len + seg_len);
		qtp_packet_add_wr_pos(merge_info->lst[i], QTP_HEAD_LEN + exhdr_len + seg_len);

		merge_info->lst[i]->recv_tm = pkt->recv_tm;
		merge_info->lst[i]->bitset.merge = 1;
		if (i == 0)
			merge_info->lst[i]->bitset.merge_first = 1;

		if (0 != qtp_packet_parse(merge_info->lst[i]))
			goto do_err;

		pkt_len -= seg_len;
		body += exhdr_len + seg_len;
		merge_info->cnt++;

		if (pkt_len == 0)
			break;
	}

	if (merge_info->cnt < 2){
		nd_assert(0);
		goto do_err;
	}

	qtp_packet_destroy(pkt);
	return 0;

do_err:
	for (i = 0; i < merge_info->cnt; i++) {
		qtp_packet_destroy(merge_info->lst[i]);
		merge_info->lst[i] = NULL;
	}
	merge_info->cnt = 0;
	return -1;
}

int
qtp_packet_write_hdr(qtp_packet_t *pkt)
{
	nd_uint8_t *data;

	data = (nd_uint8_t*)qtp_packet_wr_ptr(pkt);

	((nd_uint16_t*)data)[0] = nd_htons(QTP_HDR_TAG);
	data[2] = ((QTP_VERSION & 0x0F) | (pkt->hdr.type << 4));
	data[3] = pkt->hdr.flag;
	((nd_uint16_t*)data)[2] = nd_htons(pkt->hdr.exhdr_len);
	((nd_uint16_t*)data)[3] = nd_htons(pkt->hdr.unused);
	memcpy(data + 8, pkt->hdr.epid, QTP_EPID_LEN);
	((nd_uint32_t*)data)[6] = nd_htonl(pkt->hdr.ack_seq);
	((nd_uint16_t*)data)[14] = nd_htons(pkt->hdr.ack_vir_seq);
	((nd_uint16_t*)data)[15] = nd_htons(pkt->hdr.wnd);
	((nd_uint32_t*)data)[8] = nd_htonl(pkt->hdr.ts);
	((nd_uint32_t*)data)[9] = nd_htonl(pkt->hdr.token);

	return 0;
}

int
qtp_packet_write_segment(qtp_packet_t *pkt)
{
	nd_uint8_t *data;

	data = (nd_uint8_t*)qtp_packet_wr_ptr(pkt) + QTP_HEAD_LEN + pkt->hdr.exhdr_len;

	((nd_uint16_t*)data)[0] = nd_htons(pkt->seg.len);
	((nd_uint16_t*)data)[1] = nd_htons(pkt->seg.vir_seq);
	((nd_uint32_t*)data)[1] = nd_htonl(pkt->seg.seq);
	data[8] = pkt->seg.cnt;
	data[9] = pkt->seg.idx;
	data[10] = pkt->seg.flag;

	return 0;
}

/// protocol 

int
qtp_shakehand_cdr_read(char *buf, int len, qtp_shakehand_t *skh)
{
	int pos = 0;
	if (len != -1 && len < 13) {
		nd_assert(0);
		return -1;
	}
	skh->isn = nd_ntohl(*(nd_uint32_t*)buf);
	pos += 4;
	skh->token = nd_ntohl(*(nd_uint32_t*)(buf + pos));
	pos += 4;
	skh->mss = nd_ntohs(*(nd_uint16_t*)(buf + pos));
	pos += 2;
	skh->flag = buf[pos];
	pos++;	
	skh->cc_mode = buf[pos];
	pos++;
	skh->len = buf[pos];
	pos++;

	if (len < pos + skh->len)
		return -1;
	if (skh->len == 0)
		skh->data = NULL;
	else {
		skh->data = buf + pos;
		pos += skh->len;
	}
	return pos;
}

int
qtp_shakehand_cdr_write(char *buf, int len, qtp_shakehand_t *skh)
{
	int pos = 0;
	if (len != -1 && len < 13 + skh->len) {
		nd_assert(0);
		return -1;
	}
	*(nd_uint32_t*)buf = nd_htonl(skh->isn);
	pos += 4;
	*(nd_uint32_t*)(buf + pos) = nd_htonl(skh->token);
	pos += 4;
	*(nd_uint16_t*)(buf + pos) = nd_htons(skh->mss);
	pos += 2;
	buf[pos] = skh->flag;
	pos++;
	buf[pos] = skh->cc_mode;
	pos++;
	buf[pos] = skh->len;
	pos++;
	if (skh->len > 0 && skh->data) {
		memcpy(buf + pos, skh->data, skh->len);
		pos += skh->len;
	}
	return pos;
}

int
qtp_shakehand_ack_cdr_read(char *buf, int len, qtp_shakehand_ack_t *skh)
{
	int pos = 0;
	if (len != -1 && len < 12) {
		nd_assert(0);
		return -1;
	}
	skh->isn = nd_ntohl(*(nd_uint32_t*)buf);
	pos += 4;
	skh->token = nd_ntohl(*(nd_uint32_t*)(buf + pos));
	pos += 4;
	skh->mss = nd_ntohs(*(nd_uint16_t*)(buf + pos));
	pos += 2;
	skh->flag = buf[pos];
	pos++;
	skh->len = buf[pos];
	pos++;

	if (len < pos + skh->len)
		return -1;
	if (skh->len == 0)
		skh->data = NULL;
	else {
		skh->data = buf + pos;
		pos += skh->len;
	}
	return pos;
}

int
qtp_shakehand_ack_cdr_write(char *buf, int len, qtp_shakehand_ack_t *skh)
{
	int pos = 0;
	if (len != -1 && len < 12 + skh->len) {
		nd_assert(0);
		return -1;
	}
	*(nd_uint32_t*)buf = nd_htonl(skh->isn);
	pos += 4;
	*(nd_uint32_t*)(buf + pos) = nd_htonl(skh->token);
	pos += 4;
	*(nd_uint16_t*)(buf + pos) = nd_htons(skh->mss);
	pos += 2;
	buf[pos] = skh->flag;
	pos++;
	buf[pos] = skh->len;
	pos++;
	if (skh->len > 0 && skh->data) {
		memcpy(buf + pos, skh->data, skh->len);
		pos += skh->len;
	}
	return pos;
}