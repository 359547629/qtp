/** Copyright (c) All rights reserved.
*
* File:			qtp_xpoll.h
* Version：		1.0
* Author:		Fan tao tao
* Email:	    359547629@qq.com
* Date:			2019/03/22
* Note:
*
*/

#ifndef __ND_QTP_XPOLL_20190322__
#define __ND_QTP_XPOLL_20190322__

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"
#include "qtp_common_def.h"
#include "qtp_notify.h"

#ifdef __cplusplus
extern "C" {
#endif

struct qtp_endpoint_s;

typedef struct qtp_xpitem_s
{
	QTP_FD				ep_fd;
	/// @rbnode: node in xpoll->rbtree
	nd_queue_t			qnode_in_ep;
	int					in_ep;
	nd_queue_t			qnode_in_xpoll;
	/// @qnode: node in xpoll->rdlst
	nd_queue_t			qnode;
	/// 是否在@xpoll->rdy_lst队列
	int					rdy;
	qtp_notify_t		notify;
	void				*udata;
	void				*xpoll;
	int					in_xpoll;
	nd_uint64_t			last_sig_rd_tm, last_sig_wr_tm;
	nd_uint64_t			last_poll_rd_tm, last_poll_wr_tm;
}qtp_xpitem_t;

#define __XPITEM_EV_LOCK(n)			nd_spinlock_lock(&(n)->ev_lock)
#define __XPITEM_EV_UNLOCK(n)		nd_spinlock_unlock(&(n)->ev_lock)
#define __XPITEM_EV_LOCK_INIT(n)	nd_spinlock_init(&(n)->ev_lock)
#define __XPITEM_EV_LOCK_DESTROY(n)	nd_spinlock_destroy(&(n)->ev_lock)

typedef struct
{
	/// 注册列表
	struct {
		nd_queue_t				lst;
		nd_spinlock_t			lock;
	}reg_eps;

	/// 就绪ep列表
	/// @xpoll->rdy_lock: 这个锁是多余的
#define __XPOLL_RDY_LOCK(x)			nd_spinlock_lock(&(x)->rdy_lock)
#define __XPOLL_RDY_UNLOCK(x)		nd_spinlock_unlock(&(x)->rdy_lock)
#define __XPOLL_RDY_LOCK_INIT(x)	nd_spinlock_init(&(x)->rdy_lock)
#define __XPOLL_RDY_LOCK_DESTROY(x)	nd_spinlock_destroy(&(x)->rdy_lock)
	nd_spinlock_t				rdy_lock;
	nd_queue_t					rdy_lst;
	volatile int				rdy_size;

	nd_mutex_t					cdt_mutex;
	nd_cond_t					cdt;
	volatile int				wakeup;
	int							flag;
}qtp_xpoll_t;

qtp_xpoll_t*
qtp_xpoll_create(int flag);

void 
qtp_xpoll_close(qtp_xpoll_t *xpoll);

int
qtp_xpoll_bind_ep(qtp_xpoll_t *xpoll, struct qtp_endpoint_s *ep);

int
qtp_xpoll_unbind_ep(qtp_xpoll_t *xpoll, struct qtp_endpoint_s *ep);

int
qtp_xpoll_add_event(qtp_xpoll_t *xpoll, struct qtp_endpoint_s *ep, int event, void *udata);

int
qtp_xpoll_del_event(qtp_xpoll_t *xpoll, struct qtp_endpoint_s *ep, int event);

int
qtp_xpoll_wait(qtp_xpoll_t *xpoll, qtp_xpoll_event_t *evlst, int size, int msec);

void
qtp_xpoll_wakeup(qtp_xpoll_t *xpoll);

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_XPOLL_20190322__