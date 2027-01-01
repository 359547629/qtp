/** Copyright (c) All rights reserved.
 *
 * File:		qtp_fec_def.h
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/01/03
 * Note:
 *
*/

#ifndef __ND_QTP_FEC_DEF_H_20190103__
#define __ND_QTP_FEC_DEF_H_20190103__

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"
#include "nd_core/nd_minmax.h"

#ifdef __cplusplus
extern "C" {
#endif

	
#define QTP_FEC_MAX_SEGMENT_CNT		(256)

#define QTP_FEC_OTI_LEN		18
#define QTP_FEC_OTI_TAG_NB	0xFEC1
typedef struct
{
	/// @valid not cdr field
	nd_uint8_t			valid;

	nd_uint8_t			codec_id;
	nd_uint8_t			flag;
	nd_uint16_t			tag;
	nd_uint16_t			segment_len;
	nd_uint16_t			k;				/// 原始分组数
	nd_uint16_t			n;				/// 总数: 原始分组数 + 冗余分组数
	nd_uint16_t			idx;
	nd_uint16_t			tail_segment_len;
	nd_uint32_t			obj_begin_seq;
}qtp_fec_oti_t;

static ND_INLINE nd_uint32_t qtp_fec_oti_cdr_read(char *buf, nd_uint32_t len, qtp_fec_oti_t *fo)
{
	if (len < QTP_FEC_OTI_LEN) return 0;
	fo->tag = ntohs(((nd_uint16_t*)buf)[0]);
	fo->segment_len = ntohs(((nd_uint16_t*)buf)[1]);
	fo->k = ntohs(((nd_uint16_t*)buf)[2]);
	fo->n = ntohs(((nd_uint16_t*)buf)[3]);
	fo->idx = ntohs(((nd_uint16_t*)buf)[4]);
	fo->codec_id = buf[10];
	fo->flag = buf[11];
	fo->obj_begin_seq = ntohl(((nd_uint32_t*)buf)[3]);
	fo->tail_segment_len = ntohs(((nd_uint16_t*)buf)[8]);

	if (fo->tag == QTP_FEC_OTI_TAG_NB && fo->k > 0 && fo->n >= fo->k && fo->idx < fo->n)
		fo->valid = 1;
	return QTP_FEC_OTI_LEN;
}

static ND_INLINE nd_uint32_t qtp_fec_oti_cdr_write(char *buf, nd_uint32_t len, qtp_fec_oti_t *fo)
{
	if (!fo->valid || len < QTP_FEC_OTI_LEN) return 0;
	((nd_uint16_t*)buf)[0] = htons(fo->tag);
	((nd_uint16_t*)buf)[1] = htons(fo->segment_len);
	((nd_uint16_t*)buf)[2] = htons(fo->k);
	((nd_uint16_t*)buf)[3] = htons(fo->n);
	((nd_uint16_t*)buf)[4] = htons(fo->idx);
	buf[10] = fo->codec_id;
	buf[11] = fo->flag;
	((nd_uint32_t*)buf)[3] = htonl(fo->obj_begin_seq);
	((nd_uint16_t*)buf)[8] = htons(fo->tail_segment_len);
	return QTP_FEC_OTI_LEN;
}

struct qtp_packet_s;

typedef struct
{
	nd_queue_t				queue;
	qtp_fec_oti_t			oti;
	struct qtp_packet_s		**pkt_lst;
	nd_int_t				pkt_lst_size;
	nd_int8_t				is_encode, can_snd;
	nd_int_t				ack_cnt;
	nd_int_t				snd_idx;
}qtp_fec_encode_block_t;


typedef struct
{
	nd_rbtree_node_t		rbnode;
	qtp_fec_oti_t			oti;
	struct qtp_packet_s		**pkt_lst;
	nd_int_t				pkt_lst_size;
	nd_int_t				k_recv_cnt;
	nd_uint8_t				is_completed;
	nd_uint8_t				is_error;

	/// FEC param
	void					*param;
	void					*ses;
	void					**segment_lst;
}qtp_fec_decode_block_t;

typedef struct
{
	nd_uint16_t		last_fec_decode_cnt;

	struct {
		int			enable, peer_surpport_fec;
		nd_int_t	encoder_ideal_segment_cnt;
		float		min_long_loss_rate;
		float		encoder_loss_alpha;
		nd_uint16_t min_avg_rtt;
	}config;

	struct {
		nd_mutex_t				blk_lst_mutex;
		/// @blk_lst按@obj_begin_seq有序(升序)排列
		nd_queue_t				blk_lst;
		nd_int_t				blk_lst_size;
		nd_minmax_t				max_long_loss_rate; /// 放大1000倍
	}encoder;

	struct {
		nd_rbtree_t				blk_lst;
		nd_rbtree_node_t		blk_lst_sentinel;
		nd_int_t				blk_lst_size;
	}decoder;

	struct {
		struct {
			nd_uint64_t			bk_cnt;
			nd_uint64_t			fec_redun_pkt_cnt;
			nd_uint64_t			fec_src_pkt_cnt;
			nd_uint_t			k, n;
			float				max_long_loss_rate;
		}encoder;
		struct {
			nd_uint64_t			bk_cnt;
			nd_uint64_t			decode_bk_cnt;
			nd_uint64_t			decode_pkt_cnt;
			nd_uint64_t			src_pkt_cnt;
			nd_uint64_t			redun_pkt_cnt;
			nd_uint64_t			total_src_pkt_cnt;
			nd_uint64_t			total_redun_pkt_cnt;
			nd_uint64_t			total_outofrange_redun_pkt_cnt;
			nd_uint64_t			try_decode_cnt;
		}decoder;
		nd_uint64_t				can_trace;
	}debug_info;

}qtp_fec_t;

static ND_INLINE int
qtp_fec_adjust_segment_len(int segment_len, int up_or_down)
{
	if (up_or_down) {
		if (segment_len % 8 > 0)
			segment_len = segment_len - (segment_len % 8) + 8;
	}
	else {
		if (segment_len % 8 > 0)
			segment_len = segment_len - (segment_len % 8);
	}
	
	return segment_len;
}

#ifdef __cplusplus
}
#endif

#endif /// __ND_QTP_FEC_DEF_H_20190103__
