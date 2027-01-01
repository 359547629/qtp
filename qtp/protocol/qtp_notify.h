/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_notify.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_NOTIFY_H_20190322__
#define __ND_QTP_NOTIFY_H_20190322__

#include "qtp_pre_build.h"
#include "qtp_common_def.h"
#include "nd_core/nd_core.h"

#ifdef __cplusplus
extern "C" {
#endif

struct qtp_endpoint_s;

typedef struct qtp_notify_s{
	nd_queue_t		node;
	void(*notify)(struct qtp_notify_s* nf, struct qtp_endpoint_s *ep, int ev);
	void			*data;
	/// 
	nd_spinlock_t	ev_lock;
	volatile int	reg_event;
	/// @signal_ev: 通知的事件
	volatile int	sig_event;
}qtp_notify_t;

typedef struct qtp_sys_notify_s{
	qtp_notify_t	base;
	nd_mutex_t		mutex;
	nd_cond_t		cdt;
	struct qtp_sys_notify_s *link;
}qtp_sys_notify_t;

int
qtp_sys_notify_init(qtp_sys_notify_t *sn, int reg_event);

int
qtp_sys_notify_recycle(qtp_sys_notify_t *sn, int reg_event);

void
qtp_sys_notify_destroy(qtp_sys_notify_t *sn);

int 
qtp_sys_notify_wait(qtp_sys_notify_t *sn, int msec, int *sig_event);

int
qtp_sys_notify_wait2(qtp_sys_notify_t *sn, int msec, int *sig_event);

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_NOTIFY_H_20190322__