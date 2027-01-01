/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_evld_qevent.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/10/24
 * Note:		
 *
 */

#ifndef __ND_QTP_EVLD_QEVENT_H_20191024__
#define __ND_QTP_EVLD_QEVENT_H_20191024__

#include "qtp_pre_build.h"
#include "qtp_common_def.h"
#include "nd_core/nd_core.h"
#include "qtp_evld.h"


#ifdef __cplusplus
extern "C" {
#endif

struct qtp_channel_s;
struct qtp_ins_s;

typedef struct
{
	/// @base: 公共数据部分, 必须声明为首个成员
	qtp_evld_t				base;

	nd_mutex_t				cdt_mutex;
	nd_cond_t				cdt;
}qtp_qevent_t;

int
qtp_qevent_add_ch_wait_event(void *ievld, struct qtp_channel_s *ch, int ev);

void
qtp_qevent_del_ch_wait_event(void *ievld, struct qtp_channel_s *ch, int ev);

int
qtp_qevent_add_ch_posted_event(void *ievld, struct qtp_channel_s *ch, int ev);

void
qtp_qevent_del_ch_posted_event(void *ievld, struct qtp_channel_s *ch, int ev);

int
qtp_qevent_locked_post_event(void *ievld, nd_ulong_t msg, void *param, nd_ulong_t nparam, void(*free)(void *param));

int
qtp_qevent_locked_post_event2(void *ievld, qtp_locked_posted_event_t *lev);

int
qtp_qevent_bind_ch(void *ievld, struct qtp_channel_s *ch);

void
qtp_qevent_unbind_ch(void *ievld, struct qtp_channel_s *ch);

qtp_qevent_t*
qtp_qevent_create(struct qtp_ins_s *ins);

void
qtp_qevent_destroy(void *ievld);

void
qtp_qevent_shutdown(void *ievld);

void
qtp_qevent_close(void *ievld);

void
qtp_qevent_wakeup(void *ievld);

int
qtp_qevent_process_posted_event(void *ievld);

int
qtp_qevent_process_locked_posted_event(void *ievld);

int
qtp_qevent_wait_event(void *ievld, nd_uint64_t us, int flag);

int 
qtp_qevent_schedule_timer(void *ievld, nd_tq_node_t *nd, nd_uint64_t new_tm);

int
qtp_qevent_upate_schedule_timer(void *ievld, nd_tq_node_t *nd, nd_uint64_t new_tm);

void
qtp_qevent_remove_timer(void *ievld, nd_tq_node_t *nd);

const char*
qtp_qevent_get_name();

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_EVLD_QEVENT_H_20191024__