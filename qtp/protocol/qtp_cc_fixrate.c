#include "qtp_pre_build.h"
#include "qtp_cc_fixrate.h"
#include "qtp_endpoint.h"
#include "qtp_alloc.h"
#include "qtp_log.h"
#include "qtp_channel.h"
#include "qtp_evld.h"
#include "qtp_global.h"

static qtp_cc_fp_t __st_fr_cc_fp__ = {
	/// start
	&qtp_fixrate_start,
	/// on_cc_event
	&qtp_fixrate_on_cc_event,
	/// on_before_send_packet
	&qtp_fixrate_on_before_send_packet,
	/// on_after_send_packet
	&qtp_fixrate_on_after_send_packet,
	/// on_app_limited
	&qtp_fixrate_on_app_limited,
	/// on_packet_acked
	&qtp_fixrate_on_packet_acked,
	/// on_delay_send
	&qtp_fixrate_on_delay_send,
	/// get_next_send_time
	&qtp_fixrate_get_next_send_time,
	/// on_update_rtt
	&qtp_fixrate_on_update_rtt,
	/// destroy
	&qtp_fixrate_destroy,
	/// dump
	&qtp_fixrate_dump
};

qtp_cc_fixrate_t*
qtp_fixrate_create(struct qtp_endpoint_s *ep, qtp_opt_ccmode_t *ccm)
{
	qtp_cc_fixrate_t *cc;
	cc = qtp_calloc(sizeof(qtp_cc_fixrate_t));
	if (!cc)
		return NULL;

	cc->base.fp = &__st_fr_cc_fp__;
	cc->snd_rate = ccm->fixrate_snd_rate;
	cc->base.cwnd = QTP_CC_MAX_CWND;

	return cc;
}

void
qtp_fixrate_destroy(struct qtp_endpoint_s *ep, struct qtp_cc_s *cc)
{
	qtp_cc_fixrate_t *fr_cc;
	fr_cc = (qtp_cc_fixrate_t *)cc;

	if (fr_cc) {
		qtp_free(fr_cc);
	}
}

int
qtp_fixrate_start(struct qtp_endpoint_s *ep)
{
	return 0;
}

void
qtp_fixrate_on_delay_send(struct qtp_endpoint_s *ep)
{
	qtp_cc_fixrate_t *cc;
	cc = (qtp_cc_fixrate_t *)ep->cc;

	cc->rate_ctrl.was_last_send_delayed = 1;
}

void
qtp_fixrate_on_app_limited(struct qtp_endpoint_s *ep, nd_uint64_t tm)
{

}

void
qtp_fixrate_on_before_send_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t tm)
{

}

static void
__cal_next_packet_send_tm(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm)
{
	nd_uint64_t delay, r;
	qtp_cc_fixrate_t *cc;

	cc = (qtp_cc_fixrate_t *)ep->cc;
	r = cc->snd_rate;

	delay = (nd_uint64_t)qtp_packet_length(pkt) * 1000 * 1000 / r;

	if (cc->rate_ctrl.was_last_send_delayed) {
		int app_limted, making_up_for_lost_time;
		app_limted = 0, making_up_for_lost_time = 0;

		cc->rate_ctrl.ideal_next_packet_send_time += delay;

		if (cc->rate_ctrl.last_delayed_packet_sent_time &&
			curr_tm > cc->rate_ctrl.last_delayed_packet_sent_time + delay) {
			app_limted = 1;
		}
		if (cc->rate_ctrl.ideal_next_packet_send_time <= curr_tm) {
			making_up_for_lost_time = 1;
		}

		if (making_up_for_lost_time && !app_limted)
			cc->rate_ctrl.last_delayed_packet_sent_time = curr_tm;
		else {
			cc->rate_ctrl.was_last_send_delayed = 0;
			cc->rate_ctrl.last_delayed_packet_sent_time = 0;
		}
	}
	else {
		nd_uint64_t in = cc->rate_ctrl.ideal_next_packet_send_time + delay;
		cc->rate_ctrl.ideal_next_packet_send_time = nd_max(in, curr_tm + delay);
	}
}

void
qtp_fixrate_on_after_send_packet(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, nd_uint64_t curr_tm)
{
	qtp_cc_fixrate_t *cc;
	cc = (qtp_cc_fixrate_t *)ep->cc;

	__cal_next_packet_send_tm(ep, pkt, curr_tm);
}

nd_uint64_t
qtp_fixrate_get_next_send_time(struct qtp_endpoint_s *ep)
{
	qtp_cc_fixrate_t *cc;
	cc = (qtp_cc_fixrate_t *)ep->cc;

	return cc->rate_ctrl.ideal_next_packet_send_time;
}

void
qtp_fixrate_on_packet_acked(struct qtp_endpoint_s *ep, qtp_packet_t *pkt, qtp_cc_param_t *ccp)
{

}

void
qtp_fixrate_on_cc_event(struct qtp_endpoint_s *ep, qtp_cc_param_t *ccp)
{

}

void
qtp_fixrate_on_update_rtt(struct qtp_endpoint_s *ep, nd_uint_t rtt_smp, nd_uint64_t curr_tm)
{

}

void
qtp_fixrate_dump(struct qtp_endpoint_s *ep)
{

}