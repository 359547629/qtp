/** Copyright (c) 2018-2019
* All rights reserved.
*
* 文件名称:		nd_aq.h
* 摘	 要:	异步队列
*
* 当前版本：	1.0
* 作	 者:	范涛涛(FTT)
* 操	 作:	新建
* 完成日期:	2018年05月25日
*/
#ifndef __ND_AQ_H_20180525__
#define __ND_AQ_H_20180525__

#include "nd_core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nd_aq_node_s	nd_aq_node_t;

struct nd_aq_node_s
{
	nd_queue_t queue;
	void	*data;
};

typedef struct
{
	nd_mutex_t			mutex;
	nd_cond_t			cdt_customer;
	nd_cond_t			cdt_producer;
	nd_aq_node_t		que;
	nd_int_t			high_water;
	volatile nd_int_t	size;
	volatile nd_int8_t	shut_down;
	void(*destroy_node)(nd_aq_node_t* node);
}nd_aq_t;

nd_int_t
nd_aq_init(nd_aq_t *q);

void
nd_aq_destroy(nd_aq_t *q);

void
nd_aq_clear(nd_aq_t *q, int signal);

void
nd_aq_shutdown(nd_aq_t *q);


/// @msec: 0: noblock
nd_int_t
nd_aq_enqueue(nd_aq_t *q, nd_aq_node_t* node, int msec);

nd_int_t
nd_aq_dequeue(nd_aq_t *q, nd_aq_node_t** node, int msec);

#ifdef __cplusplus
}
#endif

#endif /// __ND_AQ_H_20180525__
