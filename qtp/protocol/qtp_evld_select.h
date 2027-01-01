/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_evld_select.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_EVLD_SELECT_H_20190322__
#define __ND_QTP_EVLD_SELECT_H_20190322__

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

	/// @wakeup: 用于唤醒select
	struct {
		ND_SOCKET			fd[2];
		qtp_addr_t			addr[2];
		nd_uint8_t			error;
	}wakeup;
}qtp_select_t;

int
qtp_select_add_ch_wait_event(void *ievld, struct qtp_channel_s *ch, int ev);

void
qtp_select_del_ch_wait_event(void *ievld, struct qtp_channel_s *ch, int ev);

int
qtp_select_add_ch_posted_event(void *ievld, struct qtp_channel_s *ch, int ev);

void
qtp_select_del_ch_posted_event(void *ievld, struct qtp_channel_s *ch, int ev);

int
qtp_select_locked_post_event(void *ievld, nd_ulong_t msg, void *param, nd_ulong_t nparam, void(*free)(void *param));

int
qtp_select_locked_post_event2(void *ievld, qtp_locked_posted_event_t *lev);

int
qtp_select_bind_ch(void *ievld, struct qtp_channel_s *ch);

void
qtp_select_unbind_ch(void *ievld, struct qtp_channel_s *ch);

qtp_select_t*
qtp_select_create(struct qtp_ins_s *ins);

void
qtp_select_destroy(void *ievld);

void
qtp_select_shutdown(void *ievld);

void
qtp_select_close(void *ievld);

void
qtp_select_wakeup(void *ievld);

int
qtp_select_process_posted_event(void *ievld);

int
qtp_select_process_locked_posted_event(void *ievld);

int
qtp_select_wait_event(void *ievld, nd_uint64_t us, int flag);

int 
qtp_select_schedule_timer(void *ievld, nd_tq_node_t *nd, nd_uint64_t new_tm);

int
qtp_select_upate_schedule_timer(void *ievld, nd_tq_node_t *nd, nd_uint64_t new_tm);

void
qtp_select_remove_timer(void *ievld, nd_tq_node_t *nd);

const char*
qtp_select_get_name();

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_EVLD_SELECT_H_20190322__