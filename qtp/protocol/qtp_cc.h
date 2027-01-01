/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_cc.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_CC_H_20190322__
#define __ND_QTP_CC_H_20190322__

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"
#include "qtp_common_def.h"
#include "qtp_packet.h"

#ifdef __cplusplus
extern "C" {
#endif

struct qtp_endpoint_s;
struct qtp_cc_s;

#define QTP_CC_MIN_CWND		(4 * 1452)
#define QTP_CC_MAX_CWND		(2000 * 1452)

typedef struct
{
	nd_uint16_t			fec_decode_cnt;
	nd_int_t			cnt;
	nd_int_t			tmo_cnt;
	nd_uint64_t			bytes;
	nd_uint16_t			last_ack_tmo_pkt_vir_seq;
	nd_int8_t			last_ack_tmo_pkt_vir_seq_is_valid;
	nd_int8_t			tmo_retrans_cnt;
	nd_int8_t			have_retrans_acked;
}qtp_ep_ack_or_loss_info_t;

typedef struct
{
	qtp_ep_ack_or_loss_info_t	ack_info;
	qtp_ep_ack_or_loss_info_t	loss_info;
	int					new_round;
	int					min_rtt_expired;
	nd_uint64_t			tm;
	nd_uint64_t			min_rtt;
	nd_uint32_t			old_next_ack_seq;
#define CCP_CALL_TMO	1
	int					call_flag;
	int					staged_ack_cnt1;
	int					staged_ack_cnt2;
	int					ack_orderly;
	nd_uint64_t			last_acked_bandwidth_sample;
	nd_uint64_t			last_acked_inflight_sample;
}qtp_cc_param_t;

typedef struct {
	int(*start)(struct qtp_endpoint_s *ep);
	void(*on_cc_event)(struct qtp_endpoint_s *ep, qtp_cc_param_t *ccp);
	void(*on_before_send_packet)(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t tm);
	void(*on_after_send_packet)(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t tm);
	void(*on_app_limited)(struct qtp_endpoint_s *ep, nd_uint64_t tm);
	void(*on_packet_acked)(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, qtp_cc_param_t *ccp);
	void(*on_delay_send)(struct qtp_endpoint_s *ep);
	nd_uint64_t(*get_next_send_time)(struct qtp_endpoint_s *ep);
	void(*on_update_rtt)(struct qtp_endpoint_s *ep, nd_uint_t rtt_smp, nd_uint64_t curr_tm);
	void(*destroy)(struct qtp_endpoint_s *ep, struct qtp_cc_s *cc);
	void(*dump)(struct qtp_endpoint_s *ep);
}qtp_cc_fp_t;

typedef struct qtp_cc_s{
	/// @fp: 函数指针列表
	qtp_cc_fp_t			*fp;
	/// @cwnd: 拥塞窗口
	nd_uint_t			cwnd;
	/// @inflight: 已发送但未确认的数据, 该值由endpoint维护
	nd_uint_t			inflight;
	/// @max_rate_limit: 限制最大发送速率，默认值为0时不生效
	nd_uint_t			max_rate_limit;
}qtp_cc_t;

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_CC_H_20190322__