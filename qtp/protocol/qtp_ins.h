/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_ins.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_INS_H_20190322__
#define __ND_QTP_INS_H_20190322__

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"
#include "qtp_common_def.h"

#ifdef __cplusplus
extern "C" {
#endif

struct qtp_evld_s;

/// qtp_ins_fp_t: qtp_ins 函数指针集
typedef struct {
	void(*destroy)(void *iqtp_ins);
	int(*start)(void *iqtp_ins);
	void(*stop)(void *iqtp_ins);
	void(*wait)(void *iqtp_ins);
}qtp_ins_fp_t;

typedef struct qtp_ins_s
{
	/// @fp: 函数指针集
	qtp_ins_fp_t		*fp;
	/// @in_global: 在global全局队列的节点
	nd_queue_t			node_in_global;
	/// @config
	struct {
		/// 定时器队列初始化size
		nd_int_t		tq_size;
		/// @use_tq_wheel: 启用定时器轮[wheel + minheap]
		nd_int_t		use_tq_wheel;
		/// @evld_model: enum EQTP_EVLD_MODEL
		EQTP_EVLD_MODEL	evld_model;
		/// 
		nd_int_t		cycle_rd_cnt;
		nd_int_t		cycle_wr_cnt;
		nd_int_t		cycle_tq_cnt;
		nd_int_t		cycle_lockedq_cnt;
		nd_int_t		realtime_wakeup;
		nd_int_t		debug;
		/// @cycle_rd_limited_us: 每个cycle处理读的时间上限
		nd_int_t		cycle_rd_limited_us;
		/// @cycle_rd_limited_us: 每个cycle处理写的时间上限
		nd_int_t		cycle_wr_limited_us;
		/// @cycle_rd_limited_us: 每个cycle处理定时器队列的时间上限
		nd_int_t		cycle_tq_limited_us;
		nd_int_t		cycle_lockedq_limited_us;
	}config;

	/// @evld: select or iocp or epoll
	struct qtp_evld_s	*evld;
	/// @th: 运行evld的线程
	nd_thread_t			th;

	struct {
		/// @in_global: 是否在global托管队列
		volatile nd_uint8_t	in_global;
	}bitset;
}qtp_ins_t;

int
qtp_ins_init(qtp_ins_t* qtp_ins, qtp_ins_config_t *cfg);

void
qtp_ins_uninit(qtp_ins_t *qtp_ins);

int
qtp_ins_start(qtp_ins_t *qtp_ins);

void
qtp_ins_stop(qtp_ins_t *qtp_ins);

void
qtp_ins_wait(qtp_ins_t *qtp_ins);


#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_INS_H_20190322__