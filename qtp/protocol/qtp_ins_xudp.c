#include "qtp_pre_build.h"
#include "qtp_ins_xudp.h"
#include "qtp_alloc.h"
#include "qtp_log.h"
#include "qtp_endpoint.h"
#include "qtp_evld_select.h"

static qtp_ins_fp_t __xudp_fp__ = {
	/// destroy
	&qtp_ins_xudp_destroy,
	/// start
	&qtp_ins_xudp_start,
	/// stop
	&qtp_ins_xudp_stop,
	/// wait
	&qtp_ins_xudp_wait
};

qtp_ins_xudp_t*
qtp_ins_xudp_create(qtp_ins_config_t *cfg)
{
	qtp_ins_xudp_t *qtp_ins = (qtp_ins_xudp_t*)nd_calloc(sizeof(qtp_ins_xudp_t));
	if (!qtp_ins)
		return NULL;

	qtp_ins->base.fp = &__xudp_fp__;

	if (0 != qtp_ins_init((qtp_ins_t*)qtp_ins, (qtp_ins_config_t*)cfg)) {
		qtp_ins_xudp_destroy(qtp_ins);
		return NULL;
	}

	return qtp_ins;
}

void
qtp_ins_xudp_destroy(void *iqtp_ins)
{
	qtp_ins_xudp_t *qtp_ins;
	qtp_ins = (qtp_ins_xudp_t *)iqtp_ins;

	if (!qtp_ins)
		return;

	/// 将stop(), wait()交给外部操作
	/*qtp_ins_xudp_stop(qtp_ins);
	qtp_ins_xudp_wait(qtp_ins);*/

	qtp_ins_uninit((qtp_ins_t*)qtp_ins);
	nd_free(qtp_ins);
}

int
qtp_ins_xudp_start(void *iqtp_ins)
{
	return qtp_ins_start((qtp_ins_t*)iqtp_ins);
}

void
qtp_ins_xudp_stop(void *iqtp_ins)
{
	qtp_ins_stop((qtp_ins_t*)iqtp_ins);
}

void
qtp_ins_xudp_wait(void *iqtp_ins)
{
	qtp_ins_wait((qtp_ins_t*)iqtp_ins);
}


