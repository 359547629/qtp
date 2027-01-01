#include "qtp_pre_build.h"
#include "qtp_cc_bbr2.h"
#include "qtp_endpoint.h"
#include "qtp_alloc.h"
#include "qtp_log.h"
#include "qtp_channel.h"
#include "qtp_evld.h"
#include "qtp_global.h"

static qtp_cc_fp_t __st_cc_fp__ = {
	/// start
	&qtp_bbr2_start,
	/// on_cc_event
	&qtp_bbr2_on_cc_event,
	/// on_before_send_packet
	&qtp_bbr2_on_before_send_packet,
	/// on_after_send_packet
	&qtp_bbr2_on_after_send_packet,
	/// on_app_limited
	&qtp_bbr2_on_app_limited,
	/// on_packet_acked
	&qtp_bbr2_on_packet_acked,
	/// on_delay_send
	&qtp_bbr2_on_delay_send,
	/// get_next_send_time
	&qtp_bbr2_get_next_send_time,
	/// on_update_rtt
	&qtp_bbr2_on_update_rtt,
	/// destroy
	&qtp_bbr2_destroy,
	/// dump
	&qtp_bbr2_dump
};

//#define DEBUG_LOG

#define MAX_UINT64_NUM			((nd_uint64_t)0-(nd_uint64_t)1)
#define STARTUP_FULL_LOSS_THRESHOLD	3
#define STARTUP_FULL_BW_THRESHOLD	1.25f
#define STARTUP_FULL_BW_COUNT	3
#define MIN_RTT_INIT_US			(500*1000)
#define MIN_LOSS_THRES			0.03f
#define PROBE_RTT_DURATION		(200*1000)
#define PROBE_RTT_PERIOD		(2500*1000)
#define CYCLES_BETWEEN_PROBERTT	2
#define PROBE_RTT_MIN_ROUND		2
#define EXTRA_INCENTIVE			4000

static float s_wnd_gain = 1.0f;
static float s_high_gain = 2.885f;
static float s_drain_gain = 1.0f / 2.885f;
static float s_probe_rtt_gain = 0.5f;
static float s_probe_bw_probe_up_rate_gain = 1.25f;
static float s_probe_bw_probe_down_rate_gain = 0.75f;
static float s_inflight_hi_headroom_gain = 0.85f;
static float s_beta = 0.3f;
static nd_uint64_t s_delay_mode_max_cwnd = QTP_CC_MAX_CWND;
static nd_uint64_t s_delay_mode_min_cwnd = QTP_CC_MIN_CWND;
static nd_uint64_t s_delay_mode_init_cwnd = QTP_CC_MIN_CWND;

static void
__cal_next_packet_send_tm(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm);

static void
__restore_loss_rate(qtp_endpoint_t *ep);

static void
__bbr2_enter_startup_mode(qtp_endpoint_t *ep);

static void
__bbr2_enter_probebw_mode(qtp_endpoint_t *ep, nd_uint64_t curr_tm);

static void
__bbr2_enter_probertt_mode(qtp_endpoint_t *ep, nd_uint64_t curr_tm);

static void
__bbr2_update_probebw_mode(qtp_endpoint_t *ep, qtp_cc_param_t *ccp);

static void
__bbr2_chk_full_bw_reached(qtp_endpoint_t *ep, qtp_cc_param_t *ccp);

static nd_uint32_t
__bbr2_get_min_rtt(qtp_endpoint_t *ep, int use_which);

static nd_uint64_t
__bbr2_get_pacing_rate(qtp_endpoint_t *ep);

static void
__bbr2_cal_cwnd(qtp_endpoint_t *ep, qtp_cc_param_t *ccp);

static nd_uint64_t
__bbr2_get_cwnd(qtp_endpoint_t *ep);

static void
__bbr2_cal_target_cwnd(qtp_endpoint_t *ep);

static nd_uint64_t
__bbr2_get_target_cwnd(qtp_endpoint_t *ep, float gain);

static nd_uint64_t
__bbr2_get_bdp(qtp_endpoint_t *ep, float gain);

static nd_uint64_t
__bbr2_get_estimate_bw(qtp_endpoint_t *ep);

static nd_uint64_t
__bbr2_get_max_bw(qtp_endpoint_t *ep);

static void
__bbr2_update_max_bw(qtp_endpoint_t *ep, nd_uint64_t sample_bw);

static void
__bbr2_advance_max_bw(qtp_endpoint_t *ep);


static int
__bbr2_init(qtp_endpoint_t *ep, qtp_cc_bbr2_t *bbr, qtp_opt_ccmode_t *ccm)
{
	bbr->base.fp = &__st_cc_fp__;

	bbr->s_probe_rtt_duration = PROBE_RTT_DURATION;
	bbr->s_probe_rtt_period = PROBE_RTT_PERIOD;

	bbr->round_trip.end = ep->tx.next_vir_seq - 1;

	bbr->sm.rate_gain = 1.0f;
	bbr->sm.cwnd_gain = s_wnd_gain;
	bbr->sm.cwnd = s_delay_mode_init_cwnd;
	bbr->sm.st = SM_BBR2_STARTUP;
	bbr->packet_snd_tm_ctrl.burst_tokens = 4;

	bbr->loss_rate_estimate.loss_threshold_base = 0;
	bbr->base.cwnd = (nd_uint_t)bbr->sm.cwnd;

	bbr->new_min_rtt.cmp = &nd_minmax_cmp_min;
	bbr->new_min_rtt.max_len = 2;
	nd_minmax_reset(&bbr->new_min_rtt, MIN_RTT_INIT_US, 0, NULL);

	bbr->last_cycle_min_rtt[0] = bbr->last_cycle_min_rtt[1] = MIN_RTT_INIT_US;

	bbr->bitset.force_low_latency = 0;

	return 0;
}

qtp_cc_bbr2_t*
qtp_bbr2_create(struct qtp_endpoint_s *ep, qtp_opt_ccmode_t *ccm)
{
	qtp_cc_bbr2_t *bbr;
	bbr = qtp_calloc(sizeof(qtp_cc_bbr2_t));
	if (!bbr)
		return NULL;

	if (0 != __bbr2_init(ep, bbr, ccm)) {
		qtp_free(bbr);
		return NULL;
	}

	return bbr;
}

void
qtp_bbr2_destroy(struct qtp_endpoint_s *ep, struct qtp_cc_s *cc)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)cc;

	if (bbr) {
		qtp_free(bbr);
	}
}

int
qtp_bbr2_start(struct qtp_endpoint_s *ep)
{
	__bbr2_enter_startup_mode(ep);
	return 0;
}

void
qtp_bbr2_on_delay_send(struct qtp_endpoint_s *ep)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	bbr->packet_snd_tm_ctrl.was_last_send_delayed = 1;
}

static void
__restart_round(qtp_cc_bbr2_t *bbr)
{
	bbr->round_trip.end = bbr->last_snd_vir_seq;
	bbr->bytes_lost_in_round = 0;
}

static void
__cal_next_packet_send_tm(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm)
{
	nd_uint64_t delay, r;
	//nd_int32_t seq_diff;
	qtp_cc_bbr2_t *bbr;

	bbr = (qtp_cc_bbr2_t *)ep->cc;
	r = __bbr2_get_pacing_rate(ep);

	/*{
		seq_diff = nd_seq_cmp(ep->tx.next_seq, ep->tx.next_ack_seq);
		if (seq_diff >= 0 && seq_diff < 4) {
			bbr->packet_snd_tm_ctrl.burst_tokens = (nd_int_t)(__bbr2_get_cwnd(ep) / 1452);
			if (bbr->packet_snd_tm_ctrl.burst_tokens > 4 - seq_diff)
				bbr->packet_snd_tm_ctrl.burst_tokens = 4 - seq_diff;
		}

		if (bbr->packet_snd_tm_ctrl.burst_tokens > 0) {
			bbr->packet_snd_tm_ctrl.burst_tokens--;
			bbr->packet_snd_tm_ctrl.was_last_send_delayed = 0;
			bbr->packet_snd_tm_ctrl.last_delayed_packet_sent_time = 0;
			bbr->packet_snd_tm_ctrl.ideal_next_packet_send_time = 0;
			return;
		}
	}*/

	delay = (nd_uint64_t)qtp_packet_length(pkt) * 1000 * 1000 / r;
	if (delay > QTP_TX_MAX_INTER_USEC)
		delay = QTP_TX_MAX_INTER_USEC;

	if (bbr->packet_snd_tm_ctrl.was_last_send_delayed) {
		int app_limted, making_up_for_lost_time;
		app_limted = 0, making_up_for_lost_time = 0;

		bbr->packet_snd_tm_ctrl.ideal_next_packet_send_time += delay;

		if (bbr->packet_snd_tm_ctrl.last_delayed_packet_sent_time &&
			curr_tm > bbr->packet_snd_tm_ctrl.last_delayed_packet_sent_time + delay) {
			app_limted = 1;
		}
		if (bbr->packet_snd_tm_ctrl.ideal_next_packet_send_time <= curr_tm) {
			making_up_for_lost_time = 1;
		}

		if (making_up_for_lost_time && !app_limted)
			bbr->packet_snd_tm_ctrl.last_delayed_packet_sent_time = curr_tm;
		else {
			bbr->packet_snd_tm_ctrl.was_last_send_delayed = 0;
			bbr->packet_snd_tm_ctrl.last_delayed_packet_sent_time = 0;
		}
	}
	else {
		nd_uint64_t in = bbr->packet_snd_tm_ctrl.ideal_next_packet_send_time + delay;
		bbr->packet_snd_tm_ctrl.ideal_next_packet_send_time = nd_max(in, curr_tm + delay);
	}
}

nd_uint64_t
qtp_bbr2_get_next_send_time(struct qtp_endpoint_s *ep)
{
	nd_uint64_t t;
	qtp_cc_bbr2_t *bbr;

	bbr = (qtp_cc_bbr2_t *)ep->cc;

	t = bbr->packet_snd_tm_ctrl.ideal_next_packet_send_time;
	
	return t;
}

void 
qtp_bbr2_on_app_limited(struct qtp_endpoint_s *ep, nd_uint64_t tm)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	if (bbr->base.inflight >= bbr->sm.cwnd)
		return;

	bbr->app_limited.end_phase_vir_seq = bbr->last_snd_vir_seq;
	bbr->app_limited.is_limited = 1;
}

static void
__bbr2_enter_startup_mode(qtp_endpoint_t *ep)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	bbr->sm.st = SM_BBR2_STARTUP;
	bbr->sm.rate_gain = s_high_gain;
	bbr->sm.cwnd_gain = s_high_gain;
}

static void
__enter_probe_down_phase(qtp_endpoint_t *ep, nd_uint64_t curr_tm,
	nd_uint_t probed_too_high, nd_uint_t stopped_risky_probe)
{
	nd_uint64_t cycle_period;
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	bbr->sm.cycle.bitset.last_cycle_probed_too_high = probed_too_high;
	bbr->sm.cycle.bitset.last_cycle_stopped_risky_probe = stopped_risky_probe;

	bbr->sm.cycle.cycle_start_time = curr_tm;
	bbr->sm.cycle.cycle_phase = CYCLE_PROBE_DOWN;
	bbr->sm.cycle.rounds_in_phase = 0;
	bbr->sm.cycle.phase_start_time = curr_tm;

	++bbr->sm.cycle.cycle_count;

	cycle_period = bbr->s_probe_rtt_period / CYCLES_BETWEEN_PROBERTT;
	srand((nd_uint_t)curr_tm);
	bbr->sm.cycle.probe_wait_time = (cycle_period * 2 / 2500 + rand() % (cycle_period / 2500)) * 1000;
	bbr->sm.cycle.bitset.has_advanced_max_bw = 0;
	__restart_round(bbr);
}

static void
__enter_probe_cruise_phase(qtp_endpoint_t *ep, nd_uint64_t curr_tm)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	if (bbr->sm.cycle.cycle_phase == CYCLE_PROBE_DOWN && bbr->sm.cycle.bitset.has_advanced_max_bw == 0){
		__bbr2_advance_max_bw(ep);
		bbr->sm.cycle.bitset.has_advanced_max_bw = 1;
	}

	bbr->sm.cycle.cycle_phase = CYCLE_PROBE_CRUISE;
	bbr->sm.cycle.rounds_in_phase = 0;
	bbr->sm.cycle.phase_start_time = curr_tm;
	bbr->sm.cycle.bitset.is_sample_for_probing = 0;
}

static void
__enter_probe_refill_phase(qtp_endpoint_t *ep, nd_uint64_t curr_tm)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	if (bbr->sm.cycle.cycle_phase == CYCLE_PROBE_DOWN && bbr->sm.cycle.bitset.has_advanced_max_bw == 0){
		__bbr2_advance_max_bw(ep);
		bbr->sm.cycle.bitset.has_advanced_max_bw = 1;
	}

	bbr->sm.cycle.cycle_phase = CYCLE_PROBE_REFILL;
	bbr->sm.cycle.rounds_in_phase = 0;
	bbr->sm.cycle.phase_start_time = curr_tm;
	bbr->sm.cycle.bitset.is_sample_for_probing = 0;
	bbr->sm.cycle.bitset.last_cycle_stopped_risky_probe = 0;

	bbr->bandwidth_lo = 0;
	bbr->inflight_lo = 0;
	__restart_round(bbr);
}

static void
__enter_probe_up_phase(qtp_endpoint_t *ep, nd_uint64_t curr_tm)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	bbr->sm.cycle.cycle_phase = CYCLE_PROBE_UP;
	bbr->sm.cycle.rounds_in_phase = 0;
	bbr->sm.cycle.phase_start_time = curr_tm;
	bbr->sm.cycle.bitset.is_sample_for_probing = 1;

	bbr->sm.cycle.probe_up_rounds = 0;
	bbr->sm.cycle.probe_up_threshold = bbr->sm.cwnd;
	bbr->sm.cycle.probe_up_acked = 0;

	bbr->bw_at_last_round = 0;
	bbr->sm.cycle.bitset.probeup_at_full_bandwidth = 0;
	__restart_round(bbr);
}

static void
__update_probebw_rate_gain(qtp_cc_bbr2_t *bbr)
{
	if (bbr->sm.cycle.cycle_phase == CYCLE_PROBE_UP){
		bbr->sm.rate_gain = s_probe_bw_probe_up_rate_gain;
	}
	else if (bbr->sm.cycle.cycle_phase == CYCLE_PROBE_DOWN){
		bbr->sm.rate_gain = s_probe_bw_probe_down_rate_gain;
	}
	else{
		bbr->sm.rate_gain = 1.0f;
	}

	/// 根据基础丢失率补偿rate_gain以适应高丢包率网络
	if (bbr->sm.cycle.cycle_phase == CYCLE_PROBE_UP)
		bbr->sm.rate_gain *= (1 + bbr->loss_rate_estimate.loss_threshold_base);
	else
		bbr->sm.rate_gain *= (1 + nd_max(0, bbr->loss_rate_estimate.loss_threshold_base - MIN_LOSS_THRES));
}

static void
__bbr2_enter_probebw_mode(qtp_endpoint_t *ep, nd_uint64_t curr_tm)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	bbr->sm.st = SM_BBR2_PROBE_MAX_BW;
	bbr->sm.cwnd_gain = s_wnd_gain;

	if (bbr->sm.cycle.cycle_phase == CYCLE_NOT_STARTED){
		__enter_probe_down_phase(ep, curr_tm, 0, 0);
	}
	else{
		bbr->sm.cycle.cycle_start_time = curr_tm;
		if (bbr->sm.cycle.cycle_phase == CYCLE_PROBE_CRUISE){
			__enter_probe_cruise_phase(ep, curr_tm);
		}
		else if (bbr->sm.cycle.cycle_phase == CYCLE_PROBE_REFILL){
			__enter_probe_refill_phase(ep, curr_tm);
		}
	}

	__update_probebw_rate_gain(bbr);
}

static void
__bbr2_enter_probertt_mode(qtp_endpoint_t *ep, nd_uint64_t curr_tm)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	bbr->sm.st = SM_BBR2_PROBE_MIN_RTT;
	bbr->sm.rate_gain = 1.0f;
	bbr->sm.cwnd_gain = 1.0f;
	bbr->sm.cycle.phase_start_time = curr_tm;
	bbr->sm.cycle.phase_valid_time = 0;

	/// 大时延时动态调整probe rtt的周期
	bbr->s_probe_rtt_period = nd_min(20 * 1000 * 1000, nd_max(PROBE_RTT_PERIOD, __bbr2_get_min_rtt(ep, 2) * PROBE_RTT_MIN_ROUND * 10));
	bbr->s_probe_rtt_duration = nd_min(2 * 1000 * 1000, nd_max(PROBE_RTT_DURATION, __bbr2_get_min_rtt(ep, 2) * PROBE_RTT_MIN_ROUND));
}

static nd_bool_t
__maybe_inflight_too_high(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	if (bbr->loss_rate_estimate.loss_rate > bbr->loss_rate_estimate.loss_threshold_high)
		return 1;

	return 0;
}

static void
__chk_excessive_loss(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	if (bbr->bitset.at_full_bandwidth)
		return;

	if (ccp->loss_info.bytes > 0)
		++bbr->loss_events_in_round;

	if (!ccp->new_round)
		return;

	if (bbr->loss_events_in_round >= STARTUP_FULL_LOSS_THRESHOLD &&
		__maybe_inflight_too_high(ep, ccp)){
#ifdef DEBUG_LOG
		//printf("quit startup by excessive_loss.\n");
#endif // DEBUG_LOG
		bbr->inflight_hi = __bbr2_get_target_cwnd(ep, 1.0f);
		bbr->bitset.at_full_bandwidth = 1;
	}

	bbr->loss_events_in_round = 0;
}

static nd_bool_t
__maybe_adapt_upper_bounds(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	if (__maybe_inflight_too_high(ep, ccp)){
		if (bbr->sm.cycle.bitset.is_sample_for_probing){
			bbr->sm.cycle.bitset.is_sample_for_probing = 0;

			if (!bbr->app_limited.is_limited){
				bbr->inflight_hi = nd_max(bbr->base.inflight + ccp->ack_info.bytes, __bbr2_get_bdp(ep, 1.0f));
			}
			/// ADAPTED_PROBED_TOO_HIGH
			return 1;
		}
		return 0;
	}

	//bbr->inflight_hi为初值则不做更新
	if (bbr->inflight_hi == 0)
		return 0;

	if (bbr->base.inflight + ccp->ack_info.bytes > bbr->inflight_hi){
		bbr->inflight_hi = bbr->base.inflight + ccp->ack_info.bytes;
	}
	return 0;
}

static nd_bool_t
__maybe_time_to_probe_bandwidth(qtp_endpoint_t *ep, nd_uint64_t curr_tm)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	return curr_tm > bbr->sm.cycle.cycle_start_time + bbr->sm.cycle.probe_wait_time;
}

static void
__update_probe_up_phase(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	qtp_cc_bbr2_t *bbr;
	nd_bool_t is_risky;
	nd_uint32_t delta, gain;

	bbr = (qtp_cc_bbr2_t *)ep->cc;

	if (bbr->sm.cycle.rounds_in_phase > 64 || ccp->tm > bbr->sm.cycle.phase_start_time + bbr->sm.cycle.probe_wait_time){
		__enter_probe_down_phase(ep, ccp->tm, 0, 0);
		return;
	}

	if (__maybe_adapt_upper_bounds(ep, ccp)){
#ifdef DEBUG_LOG
		printf("loss_rate=%.2f, loss_threshold=%.2f\n", bbr->loss_rate_estimate.loss_rate, bbr->loss_rate_estimate.loss_threshold_base);
#endif // DEBUG_LOG
		__restore_loss_rate(ep);
		__enter_probe_down_phase(ep, ccp->tm, 1, 0);
		return;
	}

	if (nd_seq_diff(ep->tx.max_seq, ep->tx.next_seq) <= 0){
		/// 发送窗口已用满，再增加cwnd无意义
		goto no_grow;
	}
	else{
		if (bbr->base.inflight + ccp->ack_info.bytes <= bbr->sm.cwnd - ep->mss){
			/// Not fully utilizing cwnd, so can't safely grow.
			goto no_grow;
		}
		if (bbr->inflight_hi == 0 || bbr->sm.cwnd <= bbr->inflight_hi - ep->mss){
			/// Not fully using inflight_hi, so don't grow it.
			goto no_grow;
		}
	}

	/// add inflight_hi by 1,2,4,8,... per round
	bbr->sm.cycle.probe_up_acked += ccp->ack_info.bytes;
	if (bbr->sm.cycle.probe_up_acked >= bbr->sm.cycle.probe_up_threshold){
		delta = (nd_uint32_t)(bbr->sm.cycle.probe_up_acked / bbr->sm.cycle.probe_up_threshold);
		bbr->sm.cycle.probe_up_acked -= delta * bbr->sm.cycle.probe_up_threshold;
		bbr->inflight_hi += delta * ep->mss;
	}

	if (ccp->new_round){
		++bbr->sm.cycle.probe_up_rounds;
		gain = 1 << nd_min(30, bbr->sm.cycle.probe_up_rounds);
		bbr->sm.cycle.probe_up_threshold = nd_max(bbr->sm.cwnd / gain, ep->mss);
	}

no_grow:
	is_risky = 0;
	/// 判断是否进入probe down
	if (bbr->sm.cycle.bitset.last_cycle_probed_too_high && bbr->base.inflight >= bbr->inflight_hi){
		is_risky = 1;
	}
	else if (bbr->sm.cycle.rounds_in_phase > 0){
		/// 检查是否已达最大带宽
		if (ccp->new_round) {
			__bbr2_chk_full_bw_reached(ep, ccp);
		}
	}

	if (is_risky || bbr->sm.cycle.bitset.probeup_at_full_bandwidth){
		__enter_probe_down_phase(ep, ccp->tm, 0, is_risky);
	}
}

static void
__update_probe_down_phase(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	qtp_cc_bbr2_t *bbr;
	nd_uint64_t curr_tm;
	bbr = (qtp_cc_bbr2_t *)ep->cc;
	curr_tm = ccp->tm;

	if (bbr->sm.cycle.rounds_in_phase == 1 && ccp->new_round){
		bbr->sm.cycle.bitset.is_sample_for_probing = 0;

		if (!bbr->bitset.last_sample_is_app_limited){
			__bbr2_advance_max_bw(ep);
			bbr->sm.cycle.bitset.has_advanced_max_bw = 1;
		}

		if (!bbr->sm.cycle.bitset.last_cycle_probed_too_high &&
			bbr->sm.cycle.bitset.last_cycle_stopped_risky_probe){
			__enter_probe_refill_phase(ep, curr_tm);
			return;
		}
	}

	__maybe_adapt_upper_bounds(ep, ccp);

	if (__maybe_time_to_probe_bandwidth(ep, curr_tm)){
		__enter_probe_refill_phase(ep, curr_tm);
	}

	// force to enter cruise
	if (curr_tm > bbr->sm.cycle.cycle_start_time + bbr->sm.cycle.probe_wait_time / 5)
		__enter_probe_cruise_phase(ep, curr_tm);

	if (bbr->inflight_hi && bbr->base.inflight > bbr->inflight_hi * s_inflight_hi_headroom_gain)
		return;

	if (bbr->sm.cycle.rounds_in_phase >= 1 &&
		(bbr->base.inflight <= __bbr2_get_bdp(ep, bbr->sm.cwnd_gain) + ep->mss))
		__enter_probe_cruise_phase(ep, curr_tm);
}

static void
__update_probe_cruise_phase(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	__maybe_adapt_upper_bounds(ep, ccp);

	if (__maybe_time_to_probe_bandwidth(ep, ccp->tm)){
		__enter_probe_refill_phase(ep, ccp->tm);
	}
}

static void
__update_probe_refill_phase(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;
	__maybe_adapt_upper_bounds(ep, ccp);

	if (bbr->sm.cycle.rounds_in_phase > 0 && ccp->new_round){
		__enter_probe_up_phase(ep, ccp->tm);
	}
}

static void
__bbr2_update_probebw_mode(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	qtp_cc_bbr2_t *bbr;
	nd_uint64_t curr_tm;
	bbr = (qtp_cc_bbr2_t *)ep->cc;
	curr_tm = ccp->tm;

	switch (bbr->sm.cycle.cycle_phase)
	{
	case CYCLE_PROBE_UP:
		{
			__update_probe_up_phase(ep, ccp);
		}
		break;
	case CYCLE_PROBE_DOWN:
		{
			__update_probe_down_phase(ep, ccp);
			if (bbr->sm.cycle.cycle_phase != CYCLE_PROBE_DOWN){
				/// 一个cycle结束，可能需要进入probe rtt周期
				if (curr_tm > bbr->min_rtt.update_tm + bbr->s_probe_rtt_period){
					__bbr2_enter_probertt_mode(ep, curr_tm);
				}
			}
		}
		break;
	case CYCLE_PROBE_CRUISE:
		{
			__update_probe_cruise_phase(ep, ccp);
			/// 为了尽可能让多条流同步进入probe rtt阶段，增加在cruise相位进入probe rtt的动作
			if (curr_tm > bbr->min_rtt.update_tm + bbr->s_probe_rtt_period){
				__bbr2_enter_probertt_mode(ep, curr_tm);
			}
		}
		break;
	case CYCLE_PROBE_REFILL:
		{
			__update_probe_refill_phase(ep, ccp);
		}
		break;
	default:
		{
			nd_assert(0);
		}
		break;
	}

	if (bbr->sm.st == SM_BBR2_PROBE_MAX_BW){
		__update_probebw_rate_gain(bbr);
	}
}

static void 
__bbr2_chk_full_bw_reached(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	nd_uint64_t bw_th;
	qtp_cc_bbr2_t *bbr;

	bbr = (qtp_cc_bbr2_t *)ep->cc;

	if (bbr->bitset.last_sample_is_app_limited)
		return;

	if (bbr->bitset.at_full_bandwidth == 0){
		bw_th = (nd_uint64_t)(bbr->bw_at_last_round * STARTUP_FULL_BW_THRESHOLD);
		if (__bbr2_get_max_bw(ep) >= bw_th) {
			bbr->bw_at_last_round = __bbr2_get_max_bw(ep);
			bbr->full_bandwidth_not_reached_cnt = 0;
		}
		else {
			bbr->full_bandwidth_not_reached_cnt++;
			if (bbr->full_bandwidth_not_reached_cnt >= STARTUP_FULL_BW_COUNT) {
				bbr->bitset.at_full_bandwidth = 1;
			}
		}
	}
	else{
		bw_th = (nd_uint64_t)(bbr->bw_at_last_round * s_probe_bw_probe_up_rate_gain);
		if (bbr->max_bw.bw >= bw_th) {
			bbr->bw_at_last_round = bbr->max_bw.bw;
			bbr->full_bandwidth_not_reached_cnt = 0;
		}
		else {
			bbr->full_bandwidth_not_reached_cnt++;
			if (bbr->full_bandwidth_not_reached_cnt >= 3) {
				bbr->sm.cycle.bitset.probeup_at_full_bandwidth = 1;
			}
		}
	}
}

static nd_uint32_t 
__bbr2_get_min_rtt(qtp_endpoint_t *ep, int use_which)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	switch (use_which)
	{
	case 0:
		{
			/// short_min_rtt
			if (bbr->new_min_rtt.data[0].val == 0)
				return MIN_RTT_INIT_US;
			return (nd_uint32_t)bbr->new_min_rtt.data[0].val;
		}
	case 1:
		{
			/// medium_min_rtt
			if (bbr->min_rtt.rtt == 0)
				return MIN_RTT_INIT_US;
			return bbr->min_rtt.rtt;
		}
	case 2:
		{
			/// long_min_rtt
			if (bbr->min_rtt.rtt == 0)
				return bbr->last_cycle_min_rtt[0];
			return nd_min(bbr->last_cycle_min_rtt[0], bbr->min_rtt.rtt);
		}
	default:
		{
			nd_assert(0);
			return MIN_RTT_INIT_US;
		}
	}
}

static nd_uint64_t 
__bbr2_get_pacing_rate(qtp_endpoint_t *ep)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	if (bbr->sm.pacing_rate == 0) {
		return (nd_uint64_t)(s_high_gain * 1000 * 1000 * s_delay_mode_init_cwnd) / __bbr2_get_min_rtt(ep, 2);
	}
	return bbr->sm.pacing_rate;
}

static void 
__bbr2_cal_pacing_rate(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	nd_uint64_t target_rate;
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	if (__bbr2_get_max_bw(ep) == 0)
		return;

	if (bbr->bandwidth_lo == 0)
		target_rate = (nd_uint64_t)(bbr->sm.rate_gain * __bbr2_get_estimate_bw(ep));
	else
		target_rate = __bbr2_get_estimate_bw(ep);

	if (bbr->bitset.at_full_bandwidth) {
		bbr->sm.pacing_rate = target_rate;
		return;
	}

	if (bbr->sm.pacing_rate < target_rate)
		bbr->sm.pacing_rate = target_rate;
}

static nd_uint64_t
__limit_cwnd_by_mode(qtp_endpoint_t *ep)
{
	qtp_cc_bbr2_t *bbr;
	nd_uint64_t inflight_lo, inflight_hi, inflight_hi_headroom;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	inflight_lo = bbr->inflight_lo == 0 ? MAX_UINT64_NUM : bbr->inflight_lo;
	inflight_hi = bbr->inflight_hi == 0 ? MAX_UINT64_NUM : bbr->inflight_hi;
	inflight_hi_headroom = bbr->inflight_hi == 0 ? MAX_UINT64_NUM : 
		(nd_uint64_t)(bbr->inflight_hi * s_inflight_hi_headroom_gain);

	switch (bbr->sm.st)
	{
	case SM_BBR2_STARTUP:
	case SM_BBR2_PROBE_DRAIN:
		{
			return nd_min(bbr->sm.cwnd, inflight_lo);
		}
		break;
	case SM_BBR2_PROBE_MAX_BW:
		{
			if (bbr->sm.cycle.cycle_phase == CYCLE_PROBE_CRUISE){
				return nd_min(bbr->sm.cwnd, nd_min(inflight_lo, inflight_hi_headroom));
			}
			else{
				return nd_min(bbr->sm.cwnd, nd_min(inflight_lo, inflight_hi));
			}
		}
		break;
	case SM_BBR2_PROBE_MIN_RTT:
		{
			return nd_min(bbr->sm.cwnd,
				nd_min(__bbr2_get_target_cwnd(ep, s_probe_rtt_gain),
				nd_min(inflight_lo, inflight_hi_headroom)));
		}
		break;
	default:
		{
			nd_assert(0);
			return bbr->sm.cwnd;
		}
		break;
	}
}

static void
__bbr2_cal_target_cwnd(qtp_endpoint_t *ep)
{
	nd_uint64_t cwnd;
	nd_uint32_t short_min_rtt, min_rtt_two_cycle, min_rtt_three_cycle, delta_rtt;
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	min_rtt_two_cycle = __bbr2_get_min_rtt(ep, 2);
	
	if (bbr->sm.st == SM_BBR2_PROBE_MAX_BW)
		bbr->incentive_rtt = bbr->stat_rtt.rtt_variation << 3;
	else if (bbr->sm.st == SM_BBR2_PROBE_MIN_RTT)
		bbr->incentive_rtt = 0;
	else
		bbr->incentive_rtt = bbr->stat_rtt.rtt_variation << 1;
	
	cwnd = (min_rtt_two_cycle + bbr->incentive_rtt) * __bbr2_get_max_bw(ep) / (1000 * 1000);
	cwnd = (nd_uint64_t)(cwnd * (1 + bbr->loss_rate_estimate.loss_threshold_base));

	if (bbr->bitset.force_low_latency){
		short_min_rtt = __bbr2_get_min_rtt(ep, 0);
		min_rtt_three_cycle = nd_min(bbr->last_cycle_min_rtt[1], min_rtt_two_cycle);

		/// 在低时延网络下多条流同时传输时，可能出现多条流的cwnd最小值叠加起来远超BDP，此时需要抑制每条流的发送速率
		if (bbr->sm.st == SM_BBR2_STARTUP || (bbr->sm.st == SM_BBR2_PROBE_MAX_BW &&
			(bbr->sm.cycle.cycle_phase == CYCLE_PROBE_UP || bbr->sm.cycle.cycle_phase == CYCLE_PROBE_REFILL))){
			/// do nothing
		}
		else{
			delta_rtt = short_min_rtt - min_rtt_three_cycle;
			delta_rtt = nd_max(0, (int)delta_rtt);
			if (delta_rtt > min_rtt_three_cycle / 2 + EXTRA_INCENTIVE){
				if (bbr->bandwidth_lo == 0){
					bbr->bandwidth_lo = __bbr2_get_max_bw(ep) * 4 / 5;
				}
				else{
					bbr->bandwidth_lo = nd_max(bbr->bandwidth_lo * 4 / 5, 10000);
				}
			}
		}
	}

	bbr->sm.target_wnd = cwnd;
}

static nd_uint64_t
__bbr2_get_target_cwnd(qtp_endpoint_t *ep, float gain)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	return nd_bound((nd_uint64_t)(bbr->sm.target_wnd * gain), s_delay_mode_min_cwnd, s_delay_mode_max_cwnd);
}

static nd_uint64_t
__bbr2_get_bdp(qtp_endpoint_t *ep, float gain)
{
	nd_uint64_t cwnd;
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	cwnd = __bbr2_get_min_rtt(ep, 2) * __bbr2_get_max_bw(ep) / (1000 * 1000);

	return nd_bound((nd_uint64_t)(cwnd * gain), s_delay_mode_min_cwnd, s_delay_mode_max_cwnd);
}

static void 
__bbr2_cal_cwnd(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	nd_uint64_t target_wnd;
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	target_wnd = __bbr2_get_target_cwnd(ep, bbr->sm.cwnd_gain);

	if (target_wnd < bbr->sm.cwnd / 2){
		/// 避免大幅降窗阻碍窗口滑动
		target_wnd = (bbr->sm.cwnd + target_wnd) / 2;
	}

	if (bbr->bitset.at_full_bandwidth) {
		/// 从PROBE_RTT阶段退出时有可能出现inflight大于cwnd，应修正
		bbr->sm.cwnd = nd_max(bbr->sm.cwnd, bbr->base.inflight - ep->mss);

		bbr->sm.cwnd = nd_min(target_wnd, bbr->sm.cwnd + ccp->ack_info.bytes);
	}
	else if (bbr->sm.cwnd < target_wnd || bbr->sm.cwnd < 2 * s_delay_mode_init_cwnd){
		bbr->sm.cwnd += ccp->ack_info.bytes;
	}

	bbr->sm.cwnd = __limit_cwnd_by_mode(ep);
	
	bbr->sm.cwnd = nd_bound(bbr->sm.cwnd, s_delay_mode_min_cwnd, s_delay_mode_max_cwnd);
}

static nd_uint64_t 
__bbr2_get_cwnd(qtp_endpoint_t *ep)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	return bbr->sm.cwnd;
}

static nd_uint64_t
__bbr2_get_estimate_bw(qtp_endpoint_t *ep)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	if (bbr->bandwidth_lo == 0){
		return __bbr2_get_max_bw(ep);
	}
	else{
		return nd_min(bbr->bandwidth_lo, __bbr2_get_max_bw(ep));
	}
}

static nd_uint64_t
__bbr2_get_max_bw(qtp_endpoint_t *ep)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	return nd_max(bbr->max_bw.bw, bbr->max_bw.advance_bw);
}

static void
__bbr2_update_max_bw(qtp_endpoint_t *ep, nd_uint64_t sample_bw)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	bbr->max_bw.bw = nd_max(bbr->max_bw.bw, sample_bw);
}

static void
__bbr2_advance_max_bw(qtp_endpoint_t *ep)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	if (bbr->max_bw.bw != 0){
		bbr->max_bw.advance_bw = bbr->max_bw.bw;
		/// 避免因拥塞导致测量带宽急剧减小
		bbr->max_bw.bw = bbr->max_bw.advance_bw / 5;
	}
}

void
qtp_bbr2_on_before_send_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t tm)
{
	/// do nothing
}

void
qtp_bbr2_on_after_send_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	if (pkt->fec_type != QTP_PACKET_TYPE_FEC_REDUNDANCY)
		bbr->last_snd_vir_seq = pkt->seg.vir_seq;

	bbr->total_bytes_sent += qtp_packet_length(pkt);

	pkt->delivered = bbr->total_delivered;
	pkt->delivered_tm = (bbr->delivered_tm == 0) ? curr_tm : bbr->delivered_tm;

	pkt->total_bytes_sent = bbr->total_bytes_sent;
	pkt->total_bytes_sent_at_last_acked_packet = bbr->total_bytes_sent_at_last_acked_packet;
	pkt->last_acked_packet_send_time = bbr->last_acked_packet_send_time;

	pkt->bitset.app_limited = bbr->app_limited.is_limited;

	__cal_next_packet_send_tm(ep, pkt, curr_tm);
}

void
qtp_bbr2_on_packet_acked(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, qtp_cc_param_t *ccp)
{
	nd_uint64_t curr_tm, ack_us, snd_us, delivery_rate, inflight_sample;
	nd_uint32_t pkt_len;
	qtp_cc_bbr2_t *bbr;

	if (!pkt) return;

	bbr = (qtp_cc_bbr2_t *)ep->cc;
	curr_tm = ccp->tm;
	pkt_len = qtp_packet_length(pkt);

	bbr->total_delivered += pkt_len;
	bbr->delivered_tm = curr_tm;
	bbr->total_bytes_sent_at_last_acked_packet = pkt->total_bytes_sent;
	bbr->last_acked_packet_send_time = pkt->sent_tm;

	if (bbr->app_limited.is_limited
		&& (nd_int16_t)(ep->tx.max_ack_vir_seq - bbr->app_limited.end_phase_vir_seq) > 0) {
		bbr->app_limited.is_limited = 0;
	}

	if (ccp->ack_orderly != 1)
		return;

	/// 更新ack round trip
	if ((nd_int16_t)(ep->tx.max_ack_vir_seq - bbr->round_trip.end) > 0) {
		bbr->round_trip.end = bbr->last_snd_vir_seq + 1;
		bbr->round_trip.count++;
		ccp->new_round = 1;
	}

	/// 计算最大带宽
	ack_us = curr_tm - pkt->delivered_tm;
	if (ack_us < RTT_MIN) ack_us = RTT_MIN;

	delivery_rate = 1000 * 1000 * (bbr->total_delivered - pkt->delivered) / ack_us;

	if (pkt->last_acked_packet_send_time != 0){
		snd_us = pkt->sent_tm - pkt->last_acked_packet_send_time;
		if (snd_us < RTT_MIN) snd_us = RTT_MIN;

		delivery_rate = nd_min(delivery_rate, 1000 * 1000 * (pkt->total_bytes_sent -
			pkt->total_bytes_sent_at_last_acked_packet) / snd_us);
	}

	bbr->bitset.last_sample_is_app_limited = pkt->bitset.app_limited;

	if (delivery_rate > bbr->bandwidth_latest){
		bbr->bandwidth_latest = delivery_rate;
	}

	/// 更新最大速率
	if (delivery_rate > __bbr2_get_max_bw(ep) || !pkt->bitset.app_limited) {
		__bbr2_update_max_bw(ep, delivery_rate);
	}

	/// packet发送时的inflight取packet在inflight期间acked的总数
	inflight_sample = bbr->total_delivered - pkt->delivered;
	bbr->inflight_latest = nd_max(bbr->inflight_latest, inflight_sample);

	/// 用于每轮结束重置inflight_/bandwidth_latest时使用
	if (ccp->new_round){
		ccp->last_acked_bandwidth_sample = delivery_rate;
		ccp->last_acked_inflight_sample = inflight_sample;
	}
}

static void
__restore_loss_rate(qtp_endpoint_t *ep)
{
	nd_uint8_t i;
	nd_uint64_t ack_sum, loss_sum;
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	if (bbr->loss_rate_estimate.loss_rate <= bbr->loss_rate_estimate.loss_threshold_high)
		return;

	bbr->loss_rate_estimate.last_high_loss_rate = bbr->loss_rate_estimate.loss_rate;

	for (i = 0; i < 3; i++){
		if (bbr->loss_rate_estimate.acked_count[i] > 0 && (float)bbr->loss_rate_estimate.lost_count[i] /
			(bbr->loss_rate_estimate.lost_count[i] + bbr->loss_rate_estimate.acked_count[i]) >
			bbr->loss_rate_estimate.loss_threshold_base + 0.01f){
			bbr->loss_rate_estimate.lost_count[i] = bbr->loss_rate_estimate.acked_count[i] = 0;
		}
	}

	for (i = 0, ack_sum = 0, loss_sum = 0; i < 3; i++){
		ack_sum += bbr->loss_rate_estimate.acked_count[i];
		loss_sum += bbr->loss_rate_estimate.lost_count[i];
	}
	if (ack_sum > 0){
		bbr->loss_rate_estimate.loss_rate = (float)loss_sum / (ack_sum + loss_sum);
	}
	else{
		bbr->loss_rate_estimate.loss_rate = 0;
	}
}

static void
__update_loss_rate(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	nd_uint8_t index, i;
	nd_uint64_t ack_sum, loss_sum;
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	index = bbr->loss_rate_estimate.curr_index;
	bbr->loss_rate_estimate.lost_count[index] += ccp->loss_info.cnt;
	bbr->loss_rate_estimate.acked_count[index] += ccp->ack_info.cnt;

	if (bbr->loss_rate_estimate.acked_count[index] > 150){
		for (i = 0, ack_sum = 0, loss_sum = 0; i < 3; i++){
			ack_sum += bbr->loss_rate_estimate.acked_count[i];
			loss_sum += bbr->loss_rate_estimate.lost_count[i];
		}
		if (ack_sum + loss_sum > 0){
			bbr->loss_rate_estimate.loss_rate = (float)loss_sum / (ack_sum + loss_sum);

			if (qtp_ep_has_fec(ep) && ep->fec->config.enable){
				/// 开启fec后统计到的丢包率会比实际丢包率低，因此根据经验公式进行补偿
				bbr->loss_rate_estimate.loss_rate *= 1.1f;
			}

			/// 调整丢失阈值
			if (bbr->loss_rate_estimate.loss_rate < bbr->loss_rate_estimate.loss_threshold_low){
				bbr->loss_rate_estimate.loss_threshold_base = (bbr->loss_rate_estimate.loss_threshold_base + bbr->loss_rate_estimate.loss_rate) / 2;
			}
			else if (bbr->loss_rate_estimate.loss_rate > bbr->loss_rate_estimate.loss_threshold_high){
				bbr->loss_rate_estimate.loss_threshold_base += (bbr->loss_rate_estimate.loss_rate - bbr->loss_rate_estimate.loss_threshold_base) / 
					nd_bound(500000 / __bbr2_get_min_rtt(ep, 2) + 1, 2, 20);
			}

			bbr->loss_rate_estimate.loss_threshold_high = bbr->loss_rate_estimate.loss_threshold_base * 1.1f + MIN_LOSS_THRES;
			bbr->loss_rate_estimate.loss_threshold_low = nd_max(bbr->loss_rate_estimate.loss_threshold_base * 0.85f - MIN_LOSS_THRES, 0.001f);
		}
#ifdef DEBUG_LOG
		/*printf("index=%u, loss_rate=%.3f, lost_count=%llu, acked_count=%llu, loss_thres=%.3f\n",
		index, bbr->loss_rate_estimate.loss_rate, bbr->loss_rate_estimate.lost_count[index], bbr->loss_rate_estimate.acked_count[index], bbr->loss_rate_estimate.loss_threshold_base);*/
#endif // DEBUG_LOG
		index = (index + 1) % 3;
		bbr->loss_rate_estimate.lost_count[index] = bbr->loss_rate_estimate.acked_count[index] = 0;
		bbr->loss_rate_estimate.curr_index = index;
	}
}

void
qtp_bbr2_on_cc_event(struct qtp_endpoint_s *ep, qtp_cc_param_t *ccp)
{
	nd_uint64_t curr_tm;
	qtp_cc_bbr2_t *bbr;
	nd_bool_t is_probing_for_bandwidth;

	bbr = (qtp_cc_bbr2_t *)ep->cc;
	curr_tm = ccp->tm;

	__update_loss_rate(ep, ccp);

	bbr->bytes_lost_in_round += ccp->loss_info.bytes;

	/// 调整inflight_lo/bandwidth_lo
	is_probing_for_bandwidth = (bbr->sm.st == SM_BBR2_STARTUP) ||
		(bbr->sm.st == SM_BBR2_PROBE_MAX_BW && 
		(bbr->sm.cycle.cycle_phase == CYCLE_PROBE_UP || bbr->sm.cycle.cycle_phase == CYCLE_PROBE_REFILL));
	if (ccp->new_round && !is_probing_for_bandwidth){
		if (bbr->loss_rate_estimate.loss_rate > bbr->loss_rate_estimate.loss_threshold_high){
			if (bbr->inflight_lo == 0) bbr->inflight_lo = __bbr2_get_cwnd(ep);
			
			if (bbr->bandwidth_lo == 0) bbr->bandwidth_lo = __bbr2_get_max_bw(ep);
			
			bbr->bandwidth_lo = nd_max(bbr->bandwidth_latest, (nd_uint64_t)(bbr->bandwidth_lo * (1.0f - s_beta)));
			bbr->inflight_lo = nd_max(bbr->inflight_latest, (nd_uint64_t)(bbr->inflight_lo * (1.0f - s_beta)));

			__restore_loss_rate(ep);
		}
	}
	
	/// 运行状态机
	switch (bbr->sm.st)
	{
	case SM_BBR2_STARTUP:
		{
			/// 检查是否已达最大带宽 
			if (ccp->new_round && !bbr->bitset.at_full_bandwidth) {
				__bbr2_chk_full_bw_reached(ep, ccp);
			}

			__chk_excessive_loss(ep, ccp);

			if (bbr->bitset.at_full_bandwidth){
				/// enter probe drain
				bbr->sm.st = SM_BBR2_PROBE_DRAIN;
				bbr->sm.rate_gain = s_drain_gain;
				bbr->sm.cwnd_gain = s_high_gain;
			}
		}
		break;
	case SM_BBR2_PROBE_DRAIN:
		{
			if (bbr->base.inflight <= __bbr2_get_target_cwnd(ep, 1.0f)){
				__bbr2_enter_probebw_mode(ep, curr_tm);
			}
		}
		break;
	case SM_BBR2_PROBE_MAX_BW:
		{
			if (ccp->new_round){
				if (bbr->sm.cycle.phase_start_time != curr_tm){
					++bbr->sm.cycle.rounds_in_phase;
				}
			}
			
			__bbr2_update_probebw_mode(ep, ccp);
		}
		break;
	case SM_BBR2_PROBE_MIN_RTT:
		{
			if (bbr->sm.cycle.phase_valid_time == 0){
				if (bbr->base.inflight <= __bbr2_get_target_cwnd(ep, s_probe_rtt_gain) + ep->mss ||
					curr_tm >= bbr->sm.cycle.phase_start_time + bbr->s_probe_rtt_duration){
					/// inflight降到0.5倍BDP或者已经进入该状态过久后开始计时
					bbr->sm.cycle.phase_valid_time = curr_tm;

					bbr->last_cycle_min_rtt[1] = nd_min(bbr->last_cycle_min_rtt[0], __bbr2_get_min_rtt(ep, 1));
					bbr->last_cycle_min_rtt[0] = __bbr2_get_min_rtt(ep, 1);

					/// reset min_rtt
					bbr->min_rtt.rtt = ep->rtt_stat.rtt_smp;
					bbr->min_rtt.update_tm = curr_tm;
				}
			}
			else if (curr_tm >= bbr->sm.cycle.phase_valid_time + bbr->s_probe_rtt_duration){
				__bbr2_enter_probebw_mode(ep, curr_tm);
			}
		}
		break;
	default:
		{
			nd_assert(0);
		}
		break;
	}

	__bbr2_cal_pacing_rate(ep, ccp);
	__bbr2_cal_target_cwnd(ep);
	__bbr2_cal_cwnd(ep, ccp);

	/// 更新@ep->cc->cwnd
	ep->cc->cwnd = (nd_uint_t)__bbr2_get_cwnd(ep);

	if (ccp->new_round){
		bbr->bandwidth_latest = ccp->last_acked_bandwidth_sample;
		bbr->inflight_latest = ccp->last_acked_inflight_sample;
		bbr->bytes_lost_in_round = 0;
	}

#ifdef DEBUG_LOG
	if (bbr->temp_count++ % 10 == 0){
		printf("st=%d, phase=%d, inflight=%lu, cwnd=%llu, ift_hi=%llu, ift_lo=%llu, bw_lo=%llu, "
			"target=%llu, min_rtt=%lu, rounds=%llu, max_bw=%llu, rate_gain=%.2f, inc_rtt=%u ,loss_rate=%.3f, loss_thres=%.3f\n",
			bbr->sm.st, bbr->sm.cycle.cycle_phase, bbr->base.inflight, bbr->sm.cwnd, bbr->inflight_hi, bbr->inflight_lo, bbr->bandwidth_lo,
			__bbr2_get_target_cwnd(ep, bbr->sm.cwnd_gain), __bbr2_get_min_rtt(ep, 1), bbr->round_trip.count,
			__bbr2_get_max_bw(ep), bbr->sm.rate_gain, bbr->incentive_rtt, bbr->loss_rate_estimate.loss_rate, bbr->loss_rate_estimate.loss_threshold_base);
	}
#endif // DEBUG_LOG

}

static void
__update_stat_rtt(qtp_endpoint_t *ep, nd_uint_t rtt_smp)
{
	nd_uint32_t delta_rtt;
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	delta_rtt = (bbr->stat_rtt.last_rtt_smp > rtt_smp) ? (bbr->stat_rtt.last_rtt_smp - rtt_smp) : (rtt_smp - bbr->stat_rtt.last_rtt_smp);
	bbr->stat_rtt.last_rtt_smp = rtt_smp;
	bbr->stat_rtt.rtt_variation -= ((int)(bbr->stat_rtt.rtt_variation - delta_rtt)) >> 5;
}

void
qtp_bbr2_on_update_rtt(struct qtp_endpoint_s *ep, nd_uint_t rtt_smp, nd_uint64_t curr_tm)
{
	qtp_cc_bbr2_t *bbr;
	bbr = (qtp_cc_bbr2_t *)ep->cc;

	if (bbr->min_rtt.rtt == 0 || rtt_smp < bbr->min_rtt.rtt){
		bbr->min_rtt.rtt = rtt_smp;
		bbr->min_rtt.update_tm = curr_tm;
	}

	nd_minmax_update(&bbr->new_min_rtt, rtt_smp, bbr->round_trip.count, NULL);

	__update_stat_rtt(ep, rtt_smp);
}

void
qtp_bbr2_dump(struct qtp_endpoint_s *ep)
{
	nd_uint64_t target_wnd, bdp;
	qtp_cc_bbr2_t *bbr = (qtp_cc_bbr2_t *)ep->cc;

	target_wnd = __bbr2_get_target_cwnd(ep, bbr->sm.cwnd_gain);
	bdp = __bbr2_get_min_rtt(ep, 2) * __bbr2_get_max_bw(ep) / (1000 * 1000);

	qtp_log2(ND_LOG_LV_DUMP, 0,
		"bbr: st=%d, inflight=%lu, cwnd=%llu, target_wnd=%llu, bdp=%llu, force_low_latency=%d, "
		"stat_rtt(variation=%u), short_min_rtt=%u, medium_min_rtt=%u, long_min_rtt=%u, incentive_rtt=%u, max_rate=%llu, "
		"pacing_rate=%llu, cwnd_gain=%.2f, rate_gain=%.2f, is_limited=%d, at_full_bandwidth=%d, bw_at_last_round=%llu "
		"cycle(phase=%d, inflight_hi=%llu, inflight_lo=%llu, bandwidth_lo=%llu, "
		"loss_rate=%.3f, last_high_loss_rate=%.3f, loss_threshold=%.3f, "
		"probed_too_high=%d, stopped_risky_probe=%d, has_advanced_max_bw=%d) \r\n",
		bbr->sm.st, bbr->base.inflight, bbr->sm.cwnd, target_wnd, bdp, bbr->bitset.force_low_latency,
		bbr->stat_rtt.rtt_variation, __bbr2_get_min_rtt(ep, 0), __bbr2_get_min_rtt(ep, 1), __bbr2_get_min_rtt(ep, 2), bbr->incentive_rtt, __bbr2_get_max_bw(ep),
		bbr->sm.pacing_rate, bbr->sm.cwnd_gain, bbr->sm.rate_gain, bbr->app_limited.is_limited, bbr->bitset.at_full_bandwidth, bbr->bw_at_last_round, 
		bbr->sm.cycle.cycle_phase, bbr->inflight_hi, bbr->inflight_lo, bbr->bandwidth_lo, 
		bbr->loss_rate_estimate.loss_rate, bbr->loss_rate_estimate.last_high_loss_rate, bbr->loss_rate_estimate.loss_threshold_base,
		bbr->sm.cycle.bitset.last_cycle_probed_too_high, bbr->sm.cycle.bitset.last_cycle_stopped_risky_probe, bbr->sm.cycle.bitset.has_advanced_max_bw);
}