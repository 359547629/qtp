/** Copyright (c) All rights reserved.
 *
 * File:		qtp_fec_decoder.h
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/01/03
 * Note:
 *
*/

#ifndef __ND_QTP_FEC_DECODER_H_20190103__
#define __ND_QTP_FEC_DECODER_H_20190103__

#include "qtp_pre_build.h"
#include "qtp_fec_def.h"
#include "qtp_packet.h"

#ifdef __cplusplus
extern "C" {
#endif

struct qtp_endpoint_s;

void
qtp_fec_decoder_init(struct qtp_endpoint_s *ep);

void
qtp_fec_decoder_uninit(struct qtp_endpoint_s *ep);

int
qtp_fec_decoder_decode(struct qtp_endpoint_s *ep, qtp_fec_decode_block_t *bk, qtp_packet_t *pkt, qtp_packet_t **head_of_recovery_lst);

void
qtp_fec_decoder_on_recv_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, qtp_packet_t **head_of_recovery_lst);

void 
qtp_fec_decoder_check_destroy_block(struct qtp_endpoint_s *ep, qtp_packet_t *pkt);

#ifdef __cplusplus
}
#endif

#endif /// __ND_QTP_FEC_DECODER_H_20190103__
