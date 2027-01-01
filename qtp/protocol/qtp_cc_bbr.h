/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_cc_bbr.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_CC_BBR_H_20190322__
#define __ND_QTP_CC_BBR_H_20190322__

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"
#include "qtp_common_def.h"
#include "qtp_packet.h"
#include "qtp_cc.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
	/// @base: 公共数据部分, 必须声明为首个成员
	qtp_cc_t				base;

	/// @app_limited：应用层无法提供足够数据发送
	struct {
		/// @end_phase_vir_seq: 标识一个limited周期结束
		nd_uint16_t			end_phase_vir_seq;
		/// @is_limited: 是否无法提供足够数据发送
		nd_int8_t			is_limited;
	}app_limited;

	struct {
		/// 上一次基于时延发送的时间
		nd_uint64_t			last_delayed_packet_sent_time;
		/// 下一个分组的理想发送时间
		nd_uint64_t			ideal_next_packet_send_time;
		/// @burst_tokens: 指定burst send的分组数
		nd_int_t			burst_tokens;
		/// @was_last_send_delayed: 上次是否是基于时延的发送
		nd_int8_t			was_last_send_delayed;
	}packet_snd_tm_ctrl;

	struct {
#define NOT_IN_RECOVERY			0
#define CONSERVATION			1
#define GROWTH					2
		nd_int8_t			status;
		nd_uint16_t			end;
		nd_uint32_t			end_seq;
		nd_uint32_t			ack_cnt;
	}recovery;

	struct {
		nd_uint64_t			count;
		nd_uint16_t			end;
	}round_trip;

	struct {
		nd_uint_t			rtt;
		nd_uint64_t			update_tm;
	}min_rtt;

	struct {
#define LARGE_RTT_ST_FALSE	0
#define LARGE_RTT_ST_MAYBE	1
#define LARGE_RTT_ST_TRUE	2
		nd_int8_t			st;
		nd_int8_t			maybe_cnt;
		nd_int8_t			true_cnt;
		nd_uint16_t			first_vir_seq_after_acked;
		nd_uint_t			srtt;	
	}large_rtt_monitor;

	struct {
#define SM_BBR_STARTUP			0
#define SM_BBR_PROBE_MAX_BW		1
#define SM_BBR_PROBE_MIN_RTT	2
#define SM_BBR_PROBE_DRAIN		3
		nd_int8_t			st;

		float				rate_gain;
		float				cwnd_gain;
		nd_int8_t			rate_gain_pos;
		nd_uint64_t			rate_gain_begin_tm;
		nd_uint64_t			rate_dec_begin_tm;
		nd_uint32_t			rate_dec_end_seq;
		nd_uint64_t			exit_probe_rtt_at;
		nd_uint64_t			exit_drain_at;
		nd_uint64_t			cwnd;
		nd_uint64_t			pacing_rate;
	}sm;

	struct {
		struct {
			nd_int_t		valid, app_limited;
			nd_uint64_t		begin_tm, end_tm;
			nd_uint32_t		end_seq;
			nd_uint64_t		max_rate, snd_rate, min_rtt;
		}now, last;
	}full_wnd_trace;

	/// 总计acked 字节数
	nd_uint64_t				total_delivered;
	nd_uint64_t				delivered_tm;
	nd_minmax_t				max_rate;
	nd_minmax_t				new_min_rtt;

	nd_uint64_t				bw_at_last_round;

	nd_uint16_t				last_snd_vir_seq;
	nd_uint8_t				full_bandwidth_not_reached_cnt;
	float					loss_threshold;

	struct {
		unsigned			at_full_bandwidth : 1;
		unsigned			last_sample_is_app_limited : 1;
		unsigned			enable_probe_min_rtt : 1;
		unsigned			enable_large_rtt : 1;
		unsigned			exiting_quiescence : 1;
		unsigned			probe_rtt_round_passed : 1;
	}bitset;
}qtp_cc_bbr_t;

qtp_cc_bbr_t*
qtp_bbr_create(struct qtp_endpoint_s *ep, qtp_opt_ccmode_t *ccm);

void
qtp_bbr_destroy(struct qtp_endpoint_s *ep, struct qtp_cc_s *cc);

int
qtp_bbr_start(struct qtp_endpoint_s *ep);

void 
qtp_bbr_on_delay_send(struct qtp_endpoint_s *ep);

void
qtp_bbr_on_app_limited(struct qtp_endpoint_s *ep, nd_uint64_t tm);

void
qtp_bbr_on_before_send_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, 
	nd_uint64_t tm);

void
qtp_bbr_on_after_send_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt,
	nd_uint64_t curr_tm);

nd_uint64_t
qtp_bbr_get_next_send_time(struct qtp_endpoint_s *ep);

void
qtp_bbr_on_packet_acked(struct qtp_endpoint_s *ep, qtp_packet_t *pkt,
	qtp_cc_param_t *ccp);

void
qtp_bbr_on_cc_event(struct qtp_endpoint_s *ep, qtp_cc_param_t *ccp);

void
qtp_bbr_on_update_rtt(struct qtp_endpoint_s *ep, nd_uint_t rtt_smp, 
	nd_uint64_t curr_tm);

void
qtp_bbr_dump(struct qtp_endpoint_s *ep);

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_CC_BBR_H_20190322__