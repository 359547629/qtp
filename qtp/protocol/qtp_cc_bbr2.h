/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_cc_bbr2.h   
 * Version：	1.0
 * Author:		Chen Jun Nan
 * Email:	    312320583@qq.com
 * Date:		2019/11/12
 * Note:		
 *
 */

#ifndef __ND_QTP_CC_BBR2_H_20191112__
#define __ND_QTP_CC_BBR2_H_20191112__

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
		nd_uint64_t			count;
		nd_uint16_t			end;
	}round_trip;

	struct {
		nd_uint_t			rtt;
		nd_uint64_t			update_tm;
	}min_rtt;

	struct {
		nd_uint64_t			bw;
		nd_uint64_t			advance_bw;
	}max_bw;

	struct {
		nd_int_t			lost_count[3];
		nd_int_t			acked_count[3];
		nd_uint8_t			curr_index;
		float				loss_rate;
		float				last_high_loss_rate;
		float				loss_threshold_base;
		float				loss_threshold_high;
		float				loss_threshold_low;
	}loss_rate_estimate;

	struct {
		nd_uint32_t			last_rtt_smp;
		nd_uint32_t			rtt_variation;
	}stat_rtt;

	struct {
#define SM_BBR2_STARTUP			0
#define SM_BBR2_PROBE_MAX_BW	1
#define SM_BBR2_PROBE_MIN_RTT	2
#define SM_BBR2_PROBE_DRAIN		3
		nd_int8_t			st;

		struct {
#define CYCLE_NOT_STARTED		0
#define CYCLE_PROBE_UP			1
#define CYCLE_PROBE_DOWN		2
#define CYCLE_PROBE_CRUISE		3
#define CYCLE_PROBE_REFILL		4
			nd_int8_t		cycle_phase;

			nd_uint64_t		cycle_start_time;
			nd_uint64_t		phase_start_time;
			nd_uint64_t		phase_valid_time;
			nd_uint32_t		rounds_in_phase;
			nd_uint64_t		probe_wait_time;
			nd_uint8_t		probe_up_rounds;
			nd_uint64_t		probe_up_threshold;
			nd_uint64_t		probe_up_acked;
			nd_uint64_t		cycle_count;

			struct {
				unsigned	last_cycle_probed_too_high : 1;
				unsigned	last_cycle_stopped_risky_probe : 1;
				unsigned	has_advanced_max_bw : 1;
				unsigned	is_sample_for_probing : 1;
				unsigned	probeup_at_full_bandwidth : 1;
			}bitset;
		}cycle;

		float				rate_gain;
		float				cwnd_gain;
		nd_uint64_t			cwnd;
		nd_uint64_t			target_wnd;
		nd_uint64_t			pacing_rate;
	}sm;

	//int						temp_count;
	nd_uint64_t				s_probe_rtt_duration;
	nd_uint64_t				s_probe_rtt_period;
	nd_uint32_t				last_cycle_min_rtt[2];
	nd_minmax_t				new_min_rtt;
	nd_uint64_t				inflight_hi;
	nd_uint64_t				inflight_lo;
	nd_uint64_t				bandwidth_lo;
	/// 每轮维护一个inflight和bandwidth
	nd_uint64_t				inflight_latest;
	nd_uint64_t				bandwidth_latest;
	nd_uint64_t				bytes_lost_in_round;

	nd_uint8_t				loss_events_in_round;
	/// 总计acked 字节数
	nd_uint64_t				total_delivered;
	nd_uint64_t				delivered_tm;
	nd_uint64_t				total_bytes_sent;
	nd_uint64_t				total_bytes_sent_at_last_acked_packet;
	nd_uint64_t				last_acked_packet_send_time;
	nd_uint64_t				bw_at_last_round;
	nd_uint16_t				last_snd_vir_seq;
	nd_uint8_t				full_bandwidth_not_reached_cnt;
	nd_uint32_t				incentive_rtt;

	struct {
		unsigned			at_full_bandwidth : 1;
		unsigned			last_sample_is_app_limited : 1;
		/// 仅适用于深队列有线网络下多条流的最小cwnd叠加值大于3倍BDP时使用，可以抑制缓存队列的占用
		unsigned			force_low_latency : 1;
	}bitset;
}qtp_cc_bbr2_t;

qtp_cc_bbr2_t*
qtp_bbr2_create(struct qtp_endpoint_s *ep, qtp_opt_ccmode_t *ccm);

void
qtp_bbr2_destroy(struct qtp_endpoint_s *ep, struct qtp_cc_s *cc);

int
qtp_bbr2_start(struct qtp_endpoint_s *ep);

void 
qtp_bbr2_on_delay_send(struct qtp_endpoint_s *ep);

void
qtp_bbr2_on_app_limited(struct qtp_endpoint_s *ep, nd_uint64_t tm);

void
qtp_bbr2_on_before_send_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, 
	nd_uint64_t tm);

void
qtp_bbr2_on_after_send_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt,
	nd_uint64_t curr_tm);

nd_uint64_t
qtp_bbr2_get_next_send_time(struct qtp_endpoint_s *ep);

void
qtp_bbr2_on_packet_acked(struct qtp_endpoint_s *ep, qtp_packet_t *pkt,
	qtp_cc_param_t *ccp);

void
qtp_bbr2_on_cc_event(struct qtp_endpoint_s *ep, qtp_cc_param_t *ccp);

void
qtp_bbr2_on_update_rtt(struct qtp_endpoint_s *ep, nd_uint_t rtt_smp, 
	nd_uint64_t curr_tm);

void
qtp_bbr2_dump(struct qtp_endpoint_s *ep);

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_CC_BBR2_H_20191112__