/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_event.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_EVENT_H_20190322__
#define __ND_QTP_EVENT_H_20190322__

#include "qtp_pre_build.h"
#include "qtp_common_def.h"
#include "nd_core/nd_core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define QTP_EVENT_RD		(0x0001)
#define QTP_EVENT_WR		(0x0002)

typedef enum{
	EQTP_LOCKED_MSG_EVLD_SHUTDOWN = 1,

	EQTP_LOCKED_MSG_CH_SHUTDOWN = 20,
	EQTP_LOCKED_MSG_CH_CLOSE,
	EQTP_LOCKED_MSG_CH_DESTROY,
	EQTP_LOCKED_MSG_CH_SET_REFRESH_TIMER,
	EQTP_LOCKED_MSG_CH_CREATE,

	EQTP_LOCKED_MSG_EP_CONNECT = 40,
	EQTP_LOCKED_MSG_EP_S_QUE_HAS_NEW_DATA,
	EQTP_LOCKED_MSG_EP_R_ZERO_WND_CHANGE,
	EQTP_LOCKED_MSG_EP_SHUTDOWN,
	EQTP_LOCKED_MSG_EP_CLOSE,
	EQTP_LOCKED_MSG_EP_DESTROY,
	EQTP_LOCKED_MSG_EP_DEBUG_INFO,
	EQTP_LOCKED_MSG_EP_CHANGE_CCMODE,
	EQTP_LOCKED_MSG_EP_STAT_INFO,
	EQTP_LOCKED_MSG_EP_SET_MAX_RATE_LIMIT
}EQTP_LOCKED_MSG;

struct qtp_channel_s;

typedef struct {
	void				*caller;
}qtp_event_context_t;

typedef struct qtp_locked_posted_event_s {
	nd_uint8_t			donot_destroy;
	nd_queue_t			queue;
	nd_ulong_t			msg;
	nd_ulong_t			nparam;
	void				*param;
	void(*handle_event)(qtp_event_context_t *ctx, struct qtp_locked_posted_event_s *ev);
	void(*free)(void *param);
}qtp_locked_posted_event_t;

typedef struct qtp_event_s {
	nd_queue_t			queue;
	void(*handle_event)(qtp_event_context_t *ctx, struct qtp_event_s *ev);
	void				*token;
	struct qtp_channel_s *ch;
	nd_uint8_t			in_wait_q;
	nd_uint8_t			in_posted_q;
}qtp_event_t;

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_EVENT_H_20190322__