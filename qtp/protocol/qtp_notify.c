#include "qtp_pre_build.h"
#include "qtp_notify.h"

static void 
__sys_signal(struct qtp_notify_s* nf, struct qtp_endpoint_s *ep, int sig_event)
{
	qtp_sys_notify_t *sn = (qtp_sys_notify_t *)nf;

	nd_mutex_lock(&sn->mutex);

	if (!(sig_event & sn->base.reg_event) ||
		(sig_event & sn->base.sig_event) == sig_event) {
		nd_mutex_unlock(&sn->mutex);
		return;
	}
	
	sn->base.sig_event |= (sig_event & sn->base.reg_event);
	nd_cond_signal(&sn->cdt);
	nd_mutex_unlock(&sn->mutex);
}

int
qtp_sys_notify_init(qtp_sys_notify_t *sn, int reg_event)
{
	nd_mutex_init(&sn->mutex);
	nd_cond_init(&sn->cdt, &sn->mutex);
	sn->base.notify = &__sys_signal;
	sn->base.sig_event = 0;
	sn->base.reg_event = reg_event;
	return 0;
}

int
qtp_sys_notify_recycle(qtp_sys_notify_t *sn, int reg_event)
{
	sn->base.sig_event = 0;
	sn->base.reg_event = reg_event;
	return 0;
}

void
qtp_sys_notify_destroy(qtp_sys_notify_t *sn)
{
	nd_cond_destroy(&sn->cdt);
	nd_mutex_destroy(&sn->mutex);
}

int 
qtp_sys_notify_wait(qtp_sys_notify_t *sn, int msec, int *sig_event)
{
	int r;
	r = 0;
	*sig_event = 0;

	nd_mutex_lock(&sn->mutex);
	if (msec == 0) {
		r = -2;
	}
	else if (msec < 0) {
		while (r == 0 && sn->base.sig_event == 0) {
			r = nd_cond_time_wait(&sn->cdt, msec);
		}
	}
	else {
		nd_uint64_t begin_tm, curr_tm;
		int wt_tm;
		begin_tm = nd_get_ms();
		wt_tm = msec;
		while (sn->base.sig_event == 0) {
			r = nd_cond_time_wait(&sn->cdt, wt_tm);
			if (r != 0)
				break;

			curr_tm = nd_get_ms();
			if (curr_tm - begin_tm >= (nd_uint64_t)msec) {
				r = -2;
				break;
			}
			wt_tm = (int)((nd_uint64_t)msec - (curr_tm - begin_tm));
		}
	}

	*sig_event = sn->base.sig_event;
	sn->base.sig_event = 0;
	nd_mutex_unlock(&sn->mutex);

	if (*sig_event)
		return 0;

	return r;
}

int
qtp_sys_notify_wait2(qtp_sys_notify_t *sn, int msec, int *sig_event)
{
	int r;
	r = 0;
	*sig_event = 0;

	nd_mutex_lock(&sn->mutex);
	if (msec == 0) {
		r = -2;
	}
	else {
		while (r == 0 && sn->base.sig_event == 0) {
			r = nd_cond_time_wait(&sn->cdt, msec);
		}
		
	}
	*sig_event = sn->base.sig_event;
	sn->base.sig_event = 0;
	nd_mutex_unlock(&sn->mutex);

	if (*sig_event)
		return 0;

	return r;
}