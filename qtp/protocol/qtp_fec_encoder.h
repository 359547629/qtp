/** Copyright (c) All rights reserved.
 *
 * File:		qtp_fec_encoder.h
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/01/03
 * Note:
 *
*/

#ifndef __ND_QTP_FEC_ENCODER_H_20190103__
#define __ND_QTP_FEC_ENCODER_H_20190103__

#include "qtp_pre_build.h"
#include "qtp_fec_def.h"
#include "qtp_cc.h"


#ifdef __cplusplus
extern "C" {
#endif

struct qtp_endpoint_s;

void 
qtp_fec_encoder_init(struct qtp_endpoint_s *ep);

void
qtp_fec_encoder_uninit(struct qtp_endpoint_s *ep);

qtp_fec_encode_block_t* 
qtp_fec_encoder_create_block(struct qtp_endpoint_s *ep, qtp_packet_t **pkt_lst, int pkt_lst_size);

void 
qtp_fec_encoder_destroy_block(struct qtp_endpoint_s *ep, qtp_fec_encode_block_t *bk);

void
qtp_fec_encoder_on_before_send_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm);

void
qtp_fec_encoder_try_encode(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm);

nd_int_t
qtp_fec_encoder_encode(struct qtp_endpoint_s *ep, qtp_fec_encode_block_t *bk);

void
qtp_fec_encoder_on_snd_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm);

void
qtp_fec_encoder_on_packet_acked(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm, qtp_cc_param_t *ccp);

void 
qtp_fec_encoder_on_cc_event(struct qtp_endpoint_s *ep, qtp_cc_param_t *ccp);

qtp_packet_t*
qtp_fec_encoder_get_redundancy_packet(struct qtp_endpoint_s *ep);

void 
qtp_fec_trace(struct qtp_endpoint_s *ep);

#ifdef __cplusplus
}
#endif

#endif /// __ND_QTP_FEC_ENCODER_H_20190103__
