/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_cc_fixrate.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/10/24
 * Note:		
 *
 */

#ifndef __ND_QTP_CC_FIXRATE_H_20191024__
#define __ND_QTP_CC_FIXRATE_H_20191024__

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"
#include "qtp_common_def.h"
#include "qtp_packet.h"
#include "qtp_cc.h"

#ifdef __cplusplus
extern "C" {
#endif

struct qtp_endpoint_s;

typedef struct {
	/// @base: 公共数据部分, 必须声明为首个成员
	qtp_cc_t				base;
	struct {
		/// 上一次基于时延发送的时间
		nd_uint64_t			last_delayed_packet_sent_time;
		/// 下一个分组的理想发送时间
		nd_uint64_t			ideal_next_packet_send_time;
		/// @was_last_send_delayed: 上次是否是基于时延的发送
		nd_int8_t			was_last_send_delayed;
	}rate_ctrl;

	/// @snd_rate: 发送速率, bytes/sec
	nd_uint64_t				snd_rate;
}qtp_cc_fixrate_t;

qtp_cc_fixrate_t*
qtp_fixrate_create(struct qtp_endpoint_s *ep, qtp_opt_ccmode_t *ccm);

void
qtp_fixrate_destroy(struct qtp_endpoint_s *ep, struct qtp_cc_s *cc);

int
qtp_fixrate_start(struct qtp_endpoint_s *ep);

void 
qtp_fixrate_on_delay_send(struct qtp_endpoint_s *ep);

void
qtp_fixrate_on_app_limited(struct qtp_endpoint_s *ep, nd_uint64_t tm);

void
qtp_fixrate_on_before_send_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt,
	nd_uint64_t tm);

void
qtp_fixrate_on_after_send_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt,
	nd_uint64_t curr_tm);

nd_uint64_t
qtp_fixrate_get_next_send_time(struct qtp_endpoint_s *ep);

void
qtp_fixrate_on_packet_acked(struct qtp_endpoint_s *ep, qtp_packet_t *pkt,
	qtp_cc_param_t *ccp);

void
qtp_fixrate_on_cc_event(struct qtp_endpoint_s *ep, qtp_cc_param_t *ccp);

void
qtp_fixrate_on_update_rtt(struct qtp_endpoint_s *ep, nd_uint_t rtt_smp,
	nd_uint64_t curr_tm);

void
qtp_fixrate_dump(struct qtp_endpoint_s *ep);

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_CC_FIXRATE_H_20191024__