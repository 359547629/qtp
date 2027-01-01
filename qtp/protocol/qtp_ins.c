#include "qtp_pre_build.h"
#include "qtp_ins.h"
#include "qtp_alloc.h"
#include "qtp_log.h"
#include "qtp_global.h"
#include "qtp_evld.h"
#include "qtp_evld_select.h"
#include "qtp_evld_qevent.h"


static int ND_THREAD_CALL_PRO
__event_thread(void *p);

static void ND_THREAD_CALL_PRO
__event_thread_cleanup(void *p);

static int
__run(qtp_ins_t *qtp_ins, int msec)
{
	nd_err_t r;
	nd_uint64_t curr_tm, tmo_us, begin_tm;

	curr_tm = nd_get_ts();
	begin_tm = curr_tm;
	nd_timer_que_dispatch(qtp_ins->evld->timer_que, curr_tm/* + 2000*/, qtp_ins->config.cycle_tq_limited_us, qtp_ins->config.cycle_tq_cnt);
	/// 定时器很多时, nd_timer_que_dispatch()会耗费大量时间, 这里需要重新获取curr_tm
	curr_tm = nd_get_ts();

	if (qtp_ins->evld->bitset.debug) {
		qtp_ins->evld->debug_info.tq_disp_cnt = qtp_ins->evld->timer_que->total_disp_cnt;
		qtp_ins->evld->debug_info.tq_disp_tm_persec += curr_tm - begin_tm;
	}

	tmo_us = nd_min(msec, 20) * 1000 + 1;
	tmo_us = nd_timer_que_cal_next_expire_tv(qtp_ins->evld->timer_que, curr_tm, tmo_us);
	
	if (tmo_us > 0) {
		/// 如果已有事件就绪, 则不等待
		if (!nd_queue_is_empty(qtp_ins->evld->posted_ev_que) ||
			!nd_queue_is_empty(&qtp_ins->evld->locked_posted_ev_que) ||
			!nd_queue_is_empty(&qtp_ins->evld->locked_posted_ev_que2)) {
			tmo_us = 0;
			if (qtp_ins->evld->bitset.debug)
				qtp_ins->evld->debug_info.wait_disp_queue_noempty_persec++;
		}
	}

	if (qtp_ins->evld->bitset.debug) {
		begin_tm = nd_get_ts();
	}
	r = qtp_ins->evld->fp->wait_event(qtp_ins->evld, tmo_us, 0);
	if (qtp_ins->evld->bitset.debug) {
		nd_uint64_t tmp;
		tmp = nd_get_ts();
		qtp_ins->evld->debug_info.wait_disp_tm_persec += tmp - begin_tm;
		begin_tm = tmp;

		qtp_ins->evld->debug_info.wait_disp_tmo_persec += tmo_us;
	}
	if (-1 == r || -3 == r) {
		/// 避免因网络禁用或者其他原因导致的busy wait
		if (tmo_us > 0) nd_sleep((nd_milli_sec_t)nd_min(tmo_us / 1000, 10));
		if (qtp_ins->evld->bitset.debug)
			qtp_ins->evld->debug_info.sleep_tm_persec += nd_min(tmo_us / 1000, 10) * 1000;
	}

	if (qtp_ins->evld->bitset.debug) {
		begin_tm = nd_get_ts();
	}
	qtp_ins->evld->fp->process_posted_event(qtp_ins->evld);
	if (qtp_ins->evld->bitset.debug) {
		nd_uint64_t tmp;
		tmp = nd_get_ts();
		qtp_ins->evld->debug_info.postedq_disp_tm_persec += tmp - begin_tm;	
		begin_tm = tmp;
	}
	
	/// fd destroy 是在locked queue处理，因此locked queue应最后处理
	qtp_ins->evld->fp->process_locked_posted_event(qtp_ins->evld);
	if (qtp_ins->evld->bitset.debug) {
		nd_uint64_t tmp;
		tmp = nd_get_ts();
		qtp_ins->evld->debug_info.lockedq_disp_tm_persec += tmp - begin_tm;
		begin_tm = tmp;

		qtp_ins->evld->debug_info.cycle_cnt++;

		if (tmp - qtp_ins->evld->debug_info.last_tm >= 1000000) {
			qtp_ins->evld->debug_info.last_tm = tmp;
			if (qtp_log_enable(ND_LOG_LV_DUMP)) {
				qtp_evld_dump(qtp_ins->evld);
			}
		}
	}
	
	return 0;
}

static int ND_THREAD_CALL_PRO __evld_thread(void *p)
{
	int tmo;
	qtp_ins_t *qtp_ins = (qtp_ins_t*)p;

	if (g_qtp_global->config.thread_start_cb) {
		g_qtp_global->config.thread_start_cb(0);
	}

	if (qtp_ins->config.realtime_wakeup)
		tmo = 20;
	else
		tmo = 10;

#ifdef __ND_WIN32__
	timeBeginPeriod(1);
#endif

	while (!qtp_ins->evld->bitset.exit) {
		
		__run(qtp_ins, tmo);
	}

#ifdef __ND_WIN32__
	timeEndPeriod(1);
#endif

	if (g_qtp_global->config.thread_exit_cb)
		g_qtp_global->config.thread_exit_cb(0);

	return 0;
}

static void ND_THREAD_CALL_PRO __evld_thread_cleanup(void *p)
{
	qtp_ins_t *qtp_ins = (qtp_ins_t*)p;
}


static int
__init_evld(qtp_ins_t *qtp_ins)
{
	if (qtp_ins->config.evld_model == EQTP_EVLD_MODEL_SELECT) {
		qtp_ins->evld = (qtp_evld_t *)qtp_select_create(qtp_ins);
		if (!qtp_ins->evld) 
			return -1;
	}
	else if (qtp_ins->config.evld_model == EQTP_EVLD_MODEL_QEVENT) {
		qtp_ins->evld = (qtp_evld_t *)qtp_qevent_create(qtp_ins);
		if (!qtp_ins->evld)
			return -1;
	}
	else {
		qtp_log(ND_LOG_LV_ERROR, "[__init_evld()] unsupported evld: type=%d",
			qtp_ins->config.evld_model);
		return -1;
	}

	qtp_ins->evld->bitset.debug = qtp_ins->config.debug ? 1 : 0;

	return 0;
}

int
qtp_ins_init(qtp_ins_t* qtp_ins, qtp_ins_config_t *cfg)
{
	/// check config

	qtp_ins->config.cycle_rd_cnt = cfg->cycle_rd_cnt;
	qtp_ins->config.cycle_wr_cnt = cfg->cycle_wr_cnt;
	qtp_ins->config.cycle_tq_cnt = cfg->cycle_tq_cnt;
	qtp_ins->config.cycle_lockedq_cnt = cfg->cycle_lockedq_cnt;

	qtp_ins->config.cycle_rd_limited_us = cfg->cycle_rd_limited_us;
	qtp_ins->config.cycle_wr_limited_us = cfg->cycle_wr_limited_us;
	qtp_ins->config.cycle_tq_limited_us = cfg->cycle_tq_limited_us;
	qtp_ins->config.cycle_lockedq_limited_us = cfg->cycle_lockedq_limited_us;

	/// timer queue config
	qtp_ins->config.tq_size = cfg->tq_size;
	if (qtp_ins->config.tq_size == 0)
		qtp_ins->config.tq_size = 1024;

	qtp_ins->config.use_tq_wheel = cfg->use_tq_wheel;

	qtp_ins->config.realtime_wakeup = cfg->not_realtime_wakeup ? 0 : 1;
	qtp_ins->config.debug = cfg->debug;

	/// create event_loop_driver
	qtp_ins->config.evld_model = cfg->evld_model;
	if (0 != __init_evld(qtp_ins)) {
		return -1;
	}

	return 0;
}

void
qtp_ins_uninit(qtp_ins_t *qtp_ins)
{
	qtp_global_unbind_ins(qtp_ins);

	if (qtp_ins->evld) {
		qtp_ins->evld->fp->destroy(qtp_ins->evld);
	}

	nd_thread_destroy(&qtp_ins->th);
}

int
qtp_ins_start(qtp_ins_t *qtp_ins)
{
	qtp_ins->th.arg = qtp_ins;
	qtp_ins->th.fun_ptr = &__evld_thread;
	qtp_ins->th.cleanup_ptr = &__evld_thread_cleanup;
	nd_thread_init(&qtp_ins->th);
	nd_thread_create(&qtp_ins->th);
	return 0;
}

void
qtp_ins_stop(qtp_ins_t *qtp_ins)
{
	if (qtp_ins->evld) {
		qtp_ins->evld->fp->shutdown(qtp_ins->evld);
	}
}

void
qtp_ins_wait(qtp_ins_t *qtp_ins)
{
	nd_thread_wait(&qtp_ins->th);
}