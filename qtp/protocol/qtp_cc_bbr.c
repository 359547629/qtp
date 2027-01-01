#include "qtp_pre_build.h"
#include "qtp_cc_bbr.h"
#include "qtp_endpoint.h"
#include "qtp_alloc.h"
#include "qtp_log.h"
#include "qtp_channel.h"
#include "qtp_evld.h"
#include "qtp_global.h"

static qtp_cc_fp_t __st_cc_fp__ = {
	/// start
	&qtp_bbr_start,
	/// on_cc_event
	&qtp_bbr_on_cc_event,
	/// on_before_send_packet
	&qtp_bbr_on_before_send_packet,
	/// on_after_send_packet
	&qtp_bbr_on_after_send_packet,
	/// on_app_limited
	&qtp_bbr_on_app_limited,
	/// on_packet_acked
	&qtp_bbr_on_packet_acked,
	/// on_delay_send
	&qtp_bbr_on_delay_send,
	/// get_next_send_time
	&qtp_bbr_get_next_send_time,
	/// on_update_rtt
	&qtp_bbr_on_update_rtt,
	/// destroy
	&qtp_bbr_destroy,
	/// dump
	&qtp_bbr_dump
};

#define LARGE_RTT_RANGE 300000

static float s_delay_mode_rate_gain[] = {
	1.25, 0.75, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 
};

#define DEALY_MODE_RATE_GAIN_SIZE	\
	(sizeof(s_delay_mode_rate_gain) / sizeof(s_delay_mode_rate_gain[0]))

#define DEALY_MODE_MIN_RTT_EXPIRY_TM	(10*1000*1000)

static float s_wnd_gain = 2.0f;
static float s_high_gain = 2.885f;
static float s_drain_gain = 1.0f / 2.885f;
static nd_uint64_t s_delay_mode_max_cwnd = QTP_CC_MAX_CWND;
static nd_uint64_t s_delay_mode_min_cwnd = QTP_CC_MIN_CWND;
static nd_uint64_t s_delay_mode_init_cwnd = QTP_CC_MIN_CWND;
static nd_uint64_t s_delay_mode_probe_rtt_tm = 200 * 1000;

static void
__cal_next_packet_send_tm(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm);

static void
__bbr_maybe_enter_or_exit_probertt(qtp_endpoint_t *ep, qtp_cc_param_t *ccp);

static void
__bbr_enter_startup_mode(qtp_endpoint_t *ep);

static void
__bbr_enter_probebw_mode(qtp_endpoint_t *ep, nd_uint64_t curr_tm);

static void
__bbr_maybe_exit_startup_or_drain(qtp_endpoint_t *ep, nd_uint64_t curr_tm);

static void
__bbr_update_recovery_state(qtp_endpoint_t *ep, qtp_cc_param_t *ccp);

static void
__bbr_chk_full_bw_reached(qtp_endpoint_t *ep, qtp_cc_param_t *ccp);

static nd_uint32_t
__bbr_get_min_rtt(qtp_endpoint_t *ep);

static nd_uint64_t
__bbr_get_pacing_rate(qtp_endpoint_t *ep);

static void
__bbr_cal_cwnd(qtp_endpoint_t *ep, qtp_cc_param_t *ccp);

static nd_uint64_t
__bbr_get_cwnd(qtp_endpoint_t *ep);

static nd_uint64_t
__bbr_get_target_cwnd(qtp_endpoint_t *ep, float gain);

static void
__bbr_update_gain_pos(qtp_endpoint_t *ep, qtp_cc_param_t *ccp);

static void
__bbr_update_large_rtt(qtp_endpoint_t *ep, nd_uint_t rtt_us);

static ND_INLINE void
__bbr_restart_full_wnd_trace(struct qtp_endpoint_s *ep, nd_uint64_t curr_tm)
{
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)ep->cc;

	bbr->full_wnd_trace.now.end_seq = ep->tx.next_seq;
	bbr->full_wnd_trace.now.begin_tm = curr_tm;
	bbr->full_wnd_trace.now.max_rate = 0;
	bbr->full_wnd_trace.now.valid = 0;
}

static ND_INLINE int 
__bbr_rtt_maybe_too_large(qtp_endpoint_t *ep)
{
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)ep->cc;

	return bbr->large_rtt_monitor.st != LARGE_RTT_ST_FALSE;

}

static ND_INLINE int 
__bbr_long_loss_threshold_chk(qtp_endpoint_t *ep)
{
	float thr, loss_rate;
	qtp_cc_bbr_t *bbr;

	bbr = (qtp_cc_bbr_t *)ep->cc;

	loss_rate = ep->long_loss_info.loss_rate;

	if (bbr->max_rate.data[0].val < 5 * 1000 * 1000)
		thr = nd_max(bbr->loss_threshold, 0.5f);
	else if (bbr->max_rate.data[0].val < 10 * 1000 * 1000)
		thr = nd_max(bbr->loss_threshold, 0.4f);
	else if (bbr->max_rate.data[0].val < 20 * 1000 * 1000)
		thr = nd_max(bbr->loss_threshold, 0.3f);
	else
		thr = bbr->loss_threshold;

	if (loss_rate <= thr * 0.5f) return -1;
	else if (loss_rate <= thr) return 0;
	return 1;
}

static ND_INLINE int
__bbr_short_loss_threshold_chk(qtp_endpoint_t *ep)
{
	float thr, loss_rate;
	qtp_cc_bbr_t *bbr;

	bbr = (qtp_cc_bbr_t *)ep->cc;

	loss_rate = ep->short_loss_info.loss_rate;

	if (bbr->max_rate.data[0].val < 5 * 1000 * 1000)
		thr = nd_max(bbr->loss_threshold, 0.5f);
	else if (bbr->max_rate.data[0].val < 10 * 1000 * 1000)
		thr = nd_max(bbr->loss_threshold, 0.4f);
	else if (bbr->max_rate.data[0].val < 20 * 1000 * 1000)
		thr = nd_max(bbr->loss_threshold, 0.3f);
	else
		thr = bbr->loss_threshold;

	if (loss_rate <= thr * 0.5f) return -1;
	else if (loss_rate <= thr) return 0;
	return 1;
}

static int
__bbr_init(qtp_endpoint_t *ep, qtp_cc_bbr_t *bbr, qtp_opt_ccmode_t *ccm)
{
	bbr->base.fp = &__st_cc_fp__;

	bbr->round_trip.end = ep->tx.next_vir_seq - 1;
	bbr->recovery.status = NOT_IN_RECOVERY;

	bbr->max_rate.cmp = &nd_minmax_cmp_max;
	bbr->max_rate.max_len = DEALY_MODE_RATE_GAIN_SIZE + 2;

	bbr->new_min_rtt.cmp = &nd_minmax_cmp_min;
	bbr->new_min_rtt.max_len = 10 * 1000 * 1000;

	bbr->sm.rate_gain = 1.0;
	bbr->sm.cwnd_gain = s_wnd_gain;
	bbr->sm.cwnd = s_delay_mode_init_cwnd;
	bbr->sm.st = SM_BBR_STARTUP;
	bbr->packet_snd_tm_ctrl.burst_tokens = 10;

	/// config
	bbr->bitset.enable_large_rtt = 1;
	bbr->bitset.enable_probe_min_rtt = 0;

	bbr->loss_threshold = 0.1f;

	bbr->base.cwnd = (nd_uint_t)bbr->sm.cwnd;

	return 0;
}

qtp_cc_bbr_t*
qtp_bbr_create(struct qtp_endpoint_s *ep, qtp_opt_ccmode_t *ccm)
{
	qtp_cc_bbr_t *bbr;
	bbr = qtp_calloc(sizeof(qtp_cc_bbr_t));
	if (!bbr)
		return NULL;

	if (0 != __bbr_init(ep, bbr, ccm)) {
		qtp_free(bbr);
		return NULL;
	}

	return bbr;
}

void
qtp_bbr_destroy(struct qtp_endpoint_s *ep, struct qtp_cc_s *cc)
{
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)cc;

	if (bbr) {
		qtp_free(bbr);
	}
}

int
qtp_bbr_start(struct qtp_endpoint_s *ep)
{
	__bbr_enter_startup_mode(ep);
	return 0;
}

void
qtp_bbr_on_delay_send(struct qtp_endpoint_s *ep)
{
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)ep->cc;

	bbr->packet_snd_tm_ctrl.was_last_send_delayed = 1;
}

static void
__cal_next_packet_send_tm(qtp_endpoint_t *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm)
{
	nd_uint64_t delay, r;
	nd_int32_t seq_diff;
	qtp_cc_bbr_t *bbr;

	bbr = (qtp_cc_bbr_t *)ep->cc;
	r = __bbr_get_pacing_rate(ep);

	seq_diff = nd_seq_cmp(ep->tx.next_seq, ep->tx.next_ack_seq);
	if (seq_diff >= 0 && seq_diff < 4 &&
		bbr->recovery.status == NOT_IN_RECOVERY) {
		bbr->packet_snd_tm_ctrl.burst_tokens = (nd_int_t)(__bbr_get_cwnd(ep) / 1452);
		if (bbr->packet_snd_tm_ctrl.burst_tokens > 10 - seq_diff)
			bbr->packet_snd_tm_ctrl.burst_tokens = 10 - seq_diff;
	}


	if (bbr->packet_snd_tm_ctrl.burst_tokens > 0) {
		bbr->packet_snd_tm_ctrl.burst_tokens--;
		bbr->packet_snd_tm_ctrl.was_last_send_delayed = 0;
		bbr->packet_snd_tm_ctrl.last_delayed_packet_sent_time = 0;
		bbr->packet_snd_tm_ctrl.ideal_next_packet_send_time = 0;
		return;
	}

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
qtp_bbr_get_next_send_time(struct qtp_endpoint_s *ep)
{
	nd_uint64_t t;
	qtp_cc_bbr_t *bbr;

	bbr = (qtp_cc_bbr_t *)ep->cc;

	t = bbr->packet_snd_tm_ctrl.ideal_next_packet_send_time;
	if (!ep->bitset.Xnagle_enable &&
		bbr->base.inflight < s_delay_mode_min_cwnd && 
		nd_seq_cmp(ep->tx.next_seq, ep->tx.next_ack_seq) < 16)
		t = 0;
	else if (bbr->full_wnd_trace.last.valid) {
		if (bbr->full_wnd_trace.last.max_rate > s_delay_mode_min_cwnd &&
			bbr->base.inflight < __bbr_get_cwnd(ep) / 2 &&
			bbr->full_wnd_trace.last.max_rate > bbr->full_wnd_trace.last.snd_rate) {
			t = 0;
		}
	}
	
	return t;
}

void 
qtp_bbr_on_app_limited(struct qtp_endpoint_s *ep, nd_uint64_t tm)
{
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)ep->cc;

	bbr->app_limited.end_phase_vir_seq = bbr->last_snd_vir_seq;
	bbr->app_limited.is_limited = 1;
}

static void 
__bbr_maybe_enter_or_exit_probertt(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)ep->cc;

	if (!bbr->bitset.enable_probe_min_rtt)
		return;

	if (ccp->min_rtt_expired && 
		bbr->sm.st != SM_BBR_PROBE_MIN_RTT && 
		!bbr->bitset.exiting_quiescence) {

		bbr->sm.st = SM_BBR_PROBE_MIN_RTT;
		bbr->sm.rate_gain = 1.0;
		bbr->sm.exit_probe_rtt_at = 0;

		memset(&bbr->full_wnd_trace.now, 0, sizeof(bbr->full_wnd_trace.now));
		memset(&bbr->full_wnd_trace.last, 0, sizeof(bbr->full_wnd_trace.last));
	}

	if (bbr->sm.st == SM_BBR_PROBE_MIN_RTT) {

		nd_uint64_t curr_tm;
		curr_tm = ccp->tm;

		memset(&bbr->full_wnd_trace.now, 0, sizeof(bbr->full_wnd_trace.now));
		memset(&bbr->full_wnd_trace.last, 0, sizeof(bbr->full_wnd_trace.last));

		qtp_bbr_on_app_limited(ep, ccp->tm);

		if (bbr->sm.exit_probe_rtt_at == 0) {
			if (bbr->base.inflight < s_delay_mode_min_cwnd + 1452) {
				bbr->sm.exit_probe_rtt_at = curr_tm + s_delay_mode_probe_rtt_tm;
				bbr->bitset.probe_rtt_round_passed = 0;
			}
		}
		else {
			if (ccp->new_round)
				bbr->bitset.probe_rtt_round_passed = 1;
			if (bbr->bitset.probe_rtt_round_passed &&
				curr_tm >= bbr->sm.exit_probe_rtt_at) {

				bbr->min_rtt.update_tm = curr_tm;
				if (!bbr->bitset.at_full_bandwidth)
					__bbr_enter_startup_mode(ep);
				else
					__bbr_enter_probebw_mode(ep, curr_tm);
			}
		}
	}

	bbr->bitset.exiting_quiescence = 0;
}

static void
__bbr_enter_startup_mode(qtp_endpoint_t *ep)
{
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)ep->cc;

	bbr->sm.st = SM_BBR_STARTUP;
	bbr->sm.rate_gain = s_high_gain;
	bbr->sm.cwnd_gain = s_high_gain;
}

static void
__bbr_enter_probebw_mode(qtp_endpoint_t *ep, nd_uint64_t curr_tm)
{
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)ep->cc;

	bbr->sm.st = SM_BBR_PROBE_MAX_BW;
	bbr->sm.cwnd_gain = s_wnd_gain;

	srand((nd_uint_t)curr_tm);
	bbr->sm.rate_gain_pos = ((nd_uint_t)rand()) % (DEALY_MODE_RATE_GAIN_SIZE - 1);
	if (bbr->sm.rate_gain_pos == 1)
		bbr->sm.rate_gain_pos++;

	bbr->sm.rate_gain_begin_tm = curr_tm;
	bbr->sm.rate_gain = s_delay_mode_rate_gain[bbr->sm.rate_gain_pos];
}

static void
__bbr_maybe_exit_startup_or_drain(qtp_endpoint_t *ep, nd_uint64_t curr_tm)
{
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)ep->cc;

	if (bbr->sm.st == SM_BBR_STARTUP && bbr->bitset.at_full_bandwidth) {
		bbr->sm.st = SM_BBR_PROBE_DRAIN;
		bbr->sm.rate_gain = s_drain_gain;
		bbr->sm.cwnd_gain = s_high_gain;
		bbr->sm.exit_drain_at = curr_tm + nd_min(500 * 1000, ep->rtt_stat.rtt);
	}
	if (bbr->sm.st == SM_BBR_PROBE_DRAIN) {
		if (bbr->base.inflight <= __bbr_get_target_cwnd(ep, 1) ||
			curr_tm > bbr->sm.exit_drain_at) {
			__bbr_enter_probebw_mode(ep, curr_tm);
		}
	}
}

static void 
__bbr_update_recovery_state(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)ep->cc;

	if (ccp->loss_info.cnt > 0)
		bbr->recovery.end_seq = nd_seq_dec(ep->tx.next_seq);

	switch (bbr->recovery.status)
	{
	case NOT_IN_RECOVERY:
		if (ccp->loss_info.cnt > 0) {
			bbr->recovery.status = CONSERVATION;
			/// round trip 总是使用vir_seq
			bbr->round_trip.end = bbr->last_snd_vir_seq;
		}
		break;
	case CONSERVATION:
		if (ccp->new_round)
			bbr->recovery.status = GROWTH;
		break;
	case GROWTH:
		if (ccp->loss_info.cnt == 0 &&
			nd_seq_cmp(ep->tx.next_ack_seq, bbr->recovery.end_seq) > 0) {
			bbr->recovery.status = NOT_IN_RECOVERY;
		}
		break;
	}
}

static void 
__bbr_chk_full_bw_reached(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	nd_uint64_t bw;
	qtp_cc_bbr_t *bbr;

	bbr = (qtp_cc_bbr_t *)ep->cc;

	/*if (__bbr_long_loss_threshold_chk(ep) >= 0 ||
		__bbr_short_loss_threshold_chk(ep) >= 0) {
		bbr->bitset.at_full_bandwidth = 1;
		}*/

	if (bbr->bitset.last_sample_is_app_limited)
		return;

	bw = (nd_uint64_t)(bbr->bw_at_last_round * 1.25f);
	if (bbr->max_rate.data[0].val >= bw) {
		bbr->bw_at_last_round = bbr->max_rate.data[0].val;
		bbr->full_bandwidth_not_reached_cnt = 0;
	}
	else {
		bbr->full_bandwidth_not_reached_cnt++;
		if (bbr->full_bandwidth_not_reached_cnt >= 3
			/*|| bbr->recovery.status != NOT_IN_RECOVERY*/) {
			bbr->bitset.at_full_bandwidth = 1;
		}
	}
}

static nd_uint32_t 
__bbr_get_min_rtt(qtp_endpoint_t *ep)
{
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)ep->cc;

	if (bbr->min_rtt.rtt == 0)
		return 100000;
	return bbr->min_rtt.rtt;
}

static nd_uint64_t 
__bbr_get_pacing_rate(qtp_endpoint_t *ep)
{
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)ep->cc;

	if (bbr->sm.pacing_rate == 0) {
		return (nd_uint64_t)(s_high_gain * 1000 * 1000 * s_delay_mode_init_cwnd) / __bbr_get_min_rtt(ep);
	}
	return bbr->sm.pacing_rate;
}

static void 
__bbr_cal_pacing_rate(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	nd_uint64_t target_rate;
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)ep->cc;

	if (bbr->max_rate.data[0].val == 0)
		return;

	target_rate = (nd_uint64_t)(bbr->sm.rate_gain * bbr->max_rate.data[0].val);
	if (bbr->full_wnd_trace.last.valid) {
		target_rate = (nd_uint64_t)(bbr->sm.rate_gain * bbr->full_wnd_trace.last.snd_rate);
	}

	if (bbr->recovery.status != NOT_IN_RECOVERY) {
		bbr->sm.pacing_rate = (nd_uint64_t)(bbr->sm.rate_gain * bbr->max_rate.data[2].val);
	}
	if (bbr->bitset.at_full_bandwidth) {
		bbr->sm.pacing_rate = target_rate;
		return;
	}
	if (bbr->sm.pacing_rate == 0 && 
		bbr->min_rtt.rtt) {
		bbr->sm.pacing_rate = 1000 * 1000 * s_delay_mode_init_cwnd / __bbr_get_min_rtt(ep);
		return;
	}

	if (bbr->sm.pacing_rate < target_rate)
		bbr->sm.pacing_rate = target_rate;
}

static void 
__bbr_cal_cwnd(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	nd_uint64_t target_wnd;
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)ep->cc;

	if (bbr->sm.st == SM_BBR_PROBE_MIN_RTT)
		return;

	target_wnd = __bbr_get_target_cwnd(ep, bbr->sm.cwnd_gain);

	if (bbr->bitset.at_full_bandwidth) {
		if (bbr->base.inflight + ccp->ack_info.bytes >= bbr->sm.cwnd)
			bbr->sm.cwnd = nd_min(target_wnd, bbr->sm.cwnd + ccp->ack_info.bytes);
		else
			bbr->sm.cwnd = nd_min(target_wnd, bbr->sm.cwnd);
	}
	else if (bbr->sm.cwnd < target_wnd || 
		bbr->total_delivered < s_delay_mode_init_cwnd)
		bbr->sm.cwnd += ccp->ack_info.bytes;

	bbr->sm.cwnd = nd_bound(bbr->sm.cwnd, s_delay_mode_min_cwnd, s_delay_mode_max_cwnd);
}

static nd_uint64_t 
__bbr_get_cwnd(qtp_endpoint_t *ep)
{
	nd_uint64_t cwnd;
	qtp_cc_bbr_t *bbr;

	bbr = (qtp_cc_bbr_t *)ep->cc;

	cwnd = bbr->sm.cwnd;

	if (bbr->sm.st == SM_BBR_PROBE_MIN_RTT)
		return s_delay_mode_min_cwnd;

	if (cwnd < s_delay_mode_min_cwnd)
		cwnd = s_delay_mode_min_cwnd;
	return cwnd;
}

static nd_uint64_t 
__bbr_get_target_cwnd(qtp_endpoint_t *ep, float gain)
{
	nd_uint64_t cwnd;
	qtp_cc_bbr_t *bbr;

	bbr = (qtp_cc_bbr_t *)ep->cc;
	cwnd = __bbr_get_min_rtt(ep) * bbr->max_rate.data[0].val / (1000 * 1000);
	cwnd = (nd_uint64_t)(cwnd * gain);

	if (bbr->full_wnd_trace.last.valid) {
		nd_uint64_t rtt, rate;
		float f = gain;
		if ((__bbr_long_loss_threshold_chk(ep) > 0 && __bbr_short_loss_threshold_chk(ep) > 0) || 
			__bbr_rtt_maybe_too_large(ep)) {
			f = 1.0f;
		}
		/// 防止rtt过小导致计算出的cwnd太小
		rtt = nd_max(1000, bbr->full_wnd_trace.last.min_rtt);
		rate = bbr->full_wnd_trace.last.max_rate;

		/// todo: 临时措施, 这里需要优化. 
		///       目前full wnd的测量并不精细, 可能会出现一个full wnd期间返回的ack偏少,
		///       导致测量的last.max_rate偏小, 因此暂以bbr->max_rate为参照,避免瞬间失速
		rate = nd_max(rate, bbr->max_rate.data[0].val / 2);

		cwnd = (nd_uint64_t)(f * (rate * rtt)) / (1000 * 1000);
	}

	if (cwnd == 0) {
		cwnd = (nd_uint64_t)(gain * s_delay_mode_init_cwnd);
	}
	if (cwnd < s_delay_mode_min_cwnd) cwnd = s_delay_mode_min_cwnd;

	return cwnd;
}

static void 
__bbr_update_gain_pos(qtp_endpoint_t *ep, qtp_cc_param_t *ccp)
{
	int go;
	nd_uint64_t mrtt, curr_tm;
	qtp_cc_bbr_t *bbr;

	bbr = (qtp_cc_bbr_t *)ep->cc;
	curr_tm = ccp->tm;
	mrtt = __bbr_get_min_rtt(ep);
	go = 0;

	if (curr_tm - bbr->sm.rate_gain_begin_tm > mrtt)
		go = 1;

	if (bbr->sm.rate_gain > 1.0 && 
		bbr->base.inflight < __bbr_get_target_cwnd(ep, bbr->sm.rate_gain)) {
		go = 0;
	}

	if (bbr->sm.rate_gain < 1.0 && 
		bbr->base.inflight <= __bbr_get_target_cwnd(ep, 1)) {
		go = 1;
	}

	if (go) {
		if (bbr->sm.rate_gain < 1.0) {
			if (bbr->sm.rate_dec_begin_tm) {
				bbr->sm.rate_dec_begin_tm = 0;
				bbr->sm.rate_dec_end_seq = ep->tx.next_seq;
			}
		}

		bbr->sm.rate_gain_pos++;
		if (bbr->sm.rate_gain_pos >= DEALY_MODE_RATE_GAIN_SIZE)
			bbr->sm.rate_gain_pos = 0;

		bbr->sm.rate_gain_begin_tm = curr_tm;
		bbr->sm.rate_gain = s_delay_mode_rate_gain[bbr->sm.rate_gain_pos];

		if (bbr->sm.rate_gain < 1.0) {
			if (bbr->sm.rate_dec_begin_tm == 0) {
				bbr->sm.rate_dec_begin_tm = curr_tm;
				bbr->sm.rate_dec_end_seq = 0;
			}
		}
	}
}

void
qtp_bbr_on_before_send_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t tm)
{
	/// do nothing
}

void
qtp_bbr_on_after_send_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm)
{
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)ep->cc;

	if (pkt->fec_type != QTP_PACKET_TYPE_FEC_REDUNDANCY)
		bbr->last_snd_vir_seq = pkt->seg.vir_seq;

	pkt->delivered = bbr->total_delivered;

	if (ep->tx.buf_lst.cnt == 0)
		pkt->delivered_tm = curr_tm;
	else
		pkt->delivered_tm = bbr->delivered_tm;

	if (ep->tx.buf_lst.cnt == 0 && 
		bbr->app_limited.is_limited) {
		bbr->bitset.exiting_quiescence = 1;
	}

	pkt->bitset.app_limited = bbr->app_limited.is_limited;

	__cal_next_packet_send_tm(ep, pkt, curr_tm);

	if (!qtp_ep_cc_can_send(ep)) {
		if (bbr->full_wnd_trace.now.begin_tm == 0 &&
			bbr->sm.st == SM_BBR_PROBE_MAX_BW) {
			__bbr_restart_full_wnd_trace(ep, curr_tm);
			return;
		}
	}
	
}

void
qtp_bbr_on_packet_acked(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, qtp_cc_param_t *ccp)
{
	nd_uint64_t curr_tm, ack_us, snd_us;
	nd_uint32_t pkt_len;
	nd_uint64_t delivery_rate, rate_us;
	qtp_cc_bbr_t *bbr;

	bbr = (qtp_cc_bbr_t *)ep->cc;

	if (!pkt) return;

	curr_tm = ccp->tm;
	pkt_len = qtp_packet_length(pkt);

	ack_us = curr_tm - pkt->delivered_tm;
	if (ack_us < 50) ack_us = 50;

	snd_us = curr_tm - pkt->sent_tm;
	if (snd_us < 50) snd_us = 50;

	//rate_us = nd_max(ack_us, snd_us);
	rate_us = snd_us;

	if (bbr->app_limited.is_limited
		&& (nd_int16_t)(ep->tx.max_ack_vir_seq - bbr->app_limited.end_phase_vir_seq) > 0) {
		bbr->app_limited.is_limited = 0;
	}

	if (ccp->ack_orderly != -1) {
		/// 更新min_rtt
		if (bbr->min_rtt.rtt && 
			curr_tm - bbr->min_rtt.update_tm > DEALY_MODE_MIN_RTT_EXPIRY_TM)
			ccp->min_rtt_expired = 1;
		if (bbr->min_rtt.rtt == 0 || 
			ccp->min_rtt_expired || 
			snd_us < bbr->min_rtt.rtt) {
			bbr->min_rtt.rtt = (nd_uint_t)snd_us;
			bbr->min_rtt.update_tm = curr_tm;
		}

		if (bbr->recovery.status != NOT_IN_RECOVERY) {
			if ((nd_int16_t)(pkt->seg.vir_seq - bbr->recovery.end) > 0)
				bbr->recovery.ack_cnt++;
		}
	}

	if (bbr->sm.st != SM_BBR_PROBE_MAX_BW) {
		memset(&bbr->full_wnd_trace.now, 0, sizeof(bbr->full_wnd_trace.now));
		memset(&bbr->full_wnd_trace.last, 0, sizeof(bbr->full_wnd_trace.last));
	}

	if (ccp->ack_orderly != 1)
		return;

	/// 更新ack round trip
	if ((nd_int16_t)(ep->tx.max_ack_vir_seq - bbr->round_trip.end) > 0) {
		bbr->round_trip.end = bbr->last_snd_vir_seq;
		bbr->round_trip.count++;
		ccp->new_round = 1;
	}

	bbr->total_delivered += pkt_len;
	bbr->delivered_tm = curr_tm;

	delivery_rate = 1000 * 1000 * (bbr->total_delivered - pkt->delivered) / rate_us;
	if (delivery_rate < 16 * 1024) delivery_rate = 16 * 1024;

	bbr->bitset.last_sample_is_app_limited = pkt->bitset.app_limited;

	/// 更新最大速率
	if (delivery_rate >= bbr->max_rate.data[0].val || 
		!pkt->bitset.app_limited || 
		ccp->min_rtt_expired) {
		minmax_user_data_t ud;
		ud.u1 = bbr->total_delivered - pkt->delivered;
		nd_minmax_update(&bbr->max_rate, delivery_rate, bbr->round_trip.count, &ud);
	}

	if (bbr->full_wnd_trace.now.begin_tm == 0) {
		if (bbr->sm.st == SM_BBR_PROBE_MAX_BW &&
			bbr->full_wnd_trace.last.valid &&
			delivery_rate > bbr->full_wnd_trace.last.max_rate) {

			__bbr_restart_full_wnd_trace(ep, curr_tm);
		}
	}

	if (bbr->full_wnd_trace.now.begin_tm) {
		/// 更新 full_wnd_trace
		if (bbr->full_wnd_trace.now.min_rtt == 0 || 
			rate_us < bbr->full_wnd_trace.now.min_rtt)
			bbr->full_wnd_trace.now.min_rtt = rate_us;

		if (pkt->bitset.app_limited)
			bbr->full_wnd_trace.now.app_limited = 1;

		if (delivery_rate >= bbr->full_wnd_trace.now.max_rate) {
			bbr->full_wnd_trace.now.valid = 1;
			bbr->full_wnd_trace.now.max_rate = delivery_rate;
		}

		/// 检测 full_wnd_trace 是否结束 
		if (nd_seq_cmp(ep->tx.next_ack_seq, bbr->full_wnd_trace.now.end_seq) >= 0) {
			if (bbr->full_wnd_trace.now.valid) {
				if (!bbr->full_wnd_trace.now.app_limited ||
					bbr->full_wnd_trace.now.max_rate >= bbr->full_wnd_trace.last.max_rate) {
					nd_uint64_t rate;
					rate = (bbr->full_wnd_trace.last.max_rate + bbr->full_wnd_trace.now.max_rate) / 2;
					bbr->full_wnd_trace.last = bbr->full_wnd_trace.now;
					bbr->full_wnd_trace.last.snd_rate = nd_max(bbr->full_wnd_trace.last.snd_rate, rate);
				}
			}
			memset(&bbr->full_wnd_trace.now, 0, sizeof(bbr->full_wnd_trace.now));
		}
	}
}

void
qtp_bbr_on_cc_event(struct qtp_endpoint_s *ep, qtp_cc_param_t *ccp)
{
	nd_uint64_t ack_bytes, curr_tm;
	qtp_cc_bbr_t *bbr;

	bbr = (qtp_cc_bbr_t *)ep->cc;
	curr_tm = ccp->tm;
	ack_bytes = ccp->ack_info.bytes;

	if (ccp->loss_info.bytes > 0) {
		bbr->packet_snd_tm_ctrl.burst_tokens = 0;
		bbr->recovery.ack_cnt = 0;
	}

	if (ccp->ack_info.bytes > 0 || ccp->loss_info.bytes > 0)
		__bbr_update_recovery_state(ep, ccp);


	/// 更新gain pos
	if (bbr->sm.st == SM_BBR_PROBE_MAX_BW) {
		__bbr_update_gain_pos(ep, ccp);
	}

	/// 检查是否已达最大带宽 
	if (ccp->new_round && !bbr->bitset.at_full_bandwidth) {
		__bbr_chk_full_bw_reached(ep, ccp);
	}

	__bbr_maybe_exit_startup_or_drain(ep, curr_tm);
	__bbr_maybe_enter_or_exit_probertt(ep, ccp);

	__bbr_cal_pacing_rate(ep, ccp);
	__bbr_cal_cwnd(ep, ccp);

	/// 更新@ep->cc->cwnd
	ep->cc->cwnd = (nd_uint_t)__bbr_get_cwnd(ep);
}

void
qtp_bbr_on_update_rtt(struct qtp_endpoint_s *ep, nd_uint_t rtt_smp, nd_uint64_t curr_tm)
{
	qtp_cc_bbr_t *bbr;
	bbr = (qtp_cc_bbr_t *)ep->cc;

	nd_minmax_update(&bbr->new_min_rtt, rtt_smp, curr_tm, NULL);

	__bbr_update_large_rtt(ep, rtt_smp);

	if (bbr->sm.st == SM_BBR_PROBE_MIN_RTT) {
		if (bbr->min_rtt.rtt == 0 || 
			rtt_smp < bbr->min_rtt.rtt) {

			bbr->min_rtt.rtt = rtt_smp;
			bbr->min_rtt.update_tm = curr_tm;
			if (!bbr->bitset.at_full_bandwidth)
				__bbr_enter_startup_mode(ep);
			else
				__bbr_enter_probebw_mode(ep, curr_tm);
		}
	}
}

static void
__bbr_update_large_rtt(qtp_endpoint_t *ep, nd_uint_t rtt_us)
{
	nd_uint_t min_rtt;
	qtp_cc_bbr_t *bbr;

	bbr = (qtp_cc_bbr_t *)ep->cc;

	if (bbr->large_rtt_monitor.srtt == 0) {
		bbr->large_rtt_monitor.srtt = rtt_us;
	}
	else {
		bbr->large_rtt_monitor.srtt = ((bbr->large_rtt_monitor.srtt * 3 + rtt_us) >> 2);
	}

	if (!bbr->bitset.at_full_bandwidth || 
		bbr->sm.st != SM_BBR_PROBE_MAX_BW)
		return;

	if (bbr->new_min_rtt.data[0].val)
		min_rtt = (nd_uint_t)bbr->new_min_rtt.data[0].val;
	else
		min_rtt = (nd_uint_t)__bbr_get_min_rtt(ep);

	if (bbr->large_rtt_monitor.st == LARGE_RTT_ST_FALSE) {
		if (rtt_us > min_rtt + nd_max(LARGE_RTT_RANGE, min_rtt) ||
			bbr->large_rtt_monitor.srtt > min_rtt + nd_max(LARGE_RTT_RANGE, min_rtt)) {
			bbr->large_rtt_monitor.st = LARGE_RTT_ST_MAYBE;
			bbr->large_rtt_monitor.first_vir_seq_after_acked = ep->tx.max_ack_vir_seq;
			bbr->large_rtt_monitor.true_cnt = 0;
			bbr->large_rtt_monitor.maybe_cnt = 0;
		}
		return;
	}

	if (bbr->large_rtt_monitor.st == LARGE_RTT_ST_MAYBE) {
		if ((nd_int16_t)(ep->tx.max_ack_vir_seq - bbr->large_rtt_monitor.first_vir_seq_after_acked) > 0) {

			bbr->large_rtt_monitor.first_vir_seq_after_acked = ep->tx.max_ack_vir_seq;

			if (rtt_us > min_rtt + nd_max(LARGE_RTT_RANGE, min_rtt)) {
				bbr->large_rtt_monitor.maybe_cnt++;
				if (bbr->large_rtt_monitor.maybe_cnt >= 2) {
					bbr->large_rtt_monitor.st = LARGE_RTT_ST_TRUE;
				}
			}
			else {
				bbr->large_rtt_monitor.st = LARGE_RTT_ST_FALSE;
			}
		}
		return;
	}

	if (bbr->large_rtt_monitor.st == LARGE_RTT_ST_TRUE) {

		if ((nd_int16_t)(ep->tx.max_ack_vir_seq - bbr->large_rtt_monitor.first_vir_seq_after_acked) > 0) {
			bbr->large_rtt_monitor.first_vir_seq_after_acked = ep->tx.max_ack_vir_seq;
			if (rtt_us <= min_rtt + nd_max(LARGE_RTT_RANGE + 100000, min_rtt)) {
				bbr->large_rtt_monitor.true_cnt++;
				if (bbr->large_rtt_monitor.true_cnt >= 2) {
					bbr->large_rtt_monitor.st = LARGE_RTT_ST_FALSE;
					bbr->large_rtt_monitor.maybe_cnt = 0;

					bbr->sm.rate_gain_pos = 0;
					bbr->sm.rate_gain = 1.25;

					bbr->large_rtt_monitor.srtt = 0;

					bbr->packet_snd_tm_ctrl.was_last_send_delayed = 0;
					bbr->packet_snd_tm_ctrl.last_delayed_packet_sent_time = 0;
					bbr->packet_snd_tm_ctrl.ideal_next_packet_send_time = 0;
				}
			}
			else {
				bbr->large_rtt_monitor.true_cnt = 0;
			}
		}
	}

}

void
qtp_bbr_dump(struct qtp_endpoint_s *ep)
{
	qtp_cc_bbr_t *bbr = (qtp_cc_bbr_t *)ep->cc;
	nd_uint64_t target_wnd = __bbr_get_target_cwnd(ep, bbr->sm.cwnd_gain);

	qtp_log2(ND_LOG_LV_DUMP, 0,
		"bbr: st=%d, cwnd=%llu, target_wnd=%llu, min_rtt=%u, max_rate=%llu, "
		"pacing_rate=%llu, cwnd_gain=%.2f, rate_gain=%.2f, is_limited=%d, recovery.status=%d, at_full_bandwidth=%d, "
		"large_rtt_monitor(st=%d, srtt=%u),  bw_at_last_round=%llu, "
		"full_wnd_trace.last(valid=%d, app_limited=%d, max_rate=%llu, snd_rate=%llu, min_rtt=%llu)\r\n",
		bbr->sm.st, bbr->sm.cwnd, target_wnd, bbr->min_rtt.rtt, bbr->max_rate.data[0].val,
		bbr->sm.pacing_rate, bbr->sm.cwnd_gain, bbr->sm.rate_gain, bbr->app_limited.is_limited, bbr->recovery.status, bbr->bitset.at_full_bandwidth,
		bbr->large_rtt_monitor.st, bbr->large_rtt_monitor.srtt, bbr->bw_at_last_round,
		bbr->full_wnd_trace.last.valid, bbr->full_wnd_trace.last.app_limited, bbr->full_wnd_trace.last.max_rate, bbr->full_wnd_trace.last.snd_rate, bbr->full_wnd_trace.last.min_rtt);
}