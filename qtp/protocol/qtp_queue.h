/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_queue.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_QUEUE_H_20190322__
#define __ND_QTP_QUEUE_H_20190322__

#ifdef __cplusplus
extern "C" {
#endif

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"
#include "qtp_common_def.h"
#include "qtp_alloc.h"
#include "qtp_packet.h"

struct qtp_endpoint_s;

/// send queue
typedef struct
{
	nd_queue_t			queue;
	nd_spinlock_t		lock;
	volatile nd_uint_t	max_size;
	volatile nd_uint_t	size;
	volatile nd_uint_t	free_size;
}qtp_txq_t;

nd_int_t 
qtp_txq_init(struct qtp_endpoint_s *ep, qtp_txq_t *q);

void
qtp_txq_destroy(struct qtp_endpoint_s *ep, qtp_txq_t *q);

qtp_packet_t*
qtp_txq_dequeue(struct qtp_endpoint_s *ep, int max_len);

nd_int_t
qtp_txq_enqueue_stream(struct qtp_endpoint_s *ep, char *buf, int len);

nd_int_t
qtp_txq_enqueue_streamv(struct qtp_endpoint_s *ep, const nd_iovec_t *iov, int iov_cnt, nd_iovec_pos_t *vpos);

static ND_INLINE void 
qtp_txq_broadcast(qtp_txq_t *q) {
	;
}

/// recv queue

typedef struct
{
	nd_queue_t			queue;
	nd_spinlock_t		lock;
	volatile nd_int_t	size;
	volatile nd_int_t	available_bytes;
	volatile nd_int_t	rd_size;
}qtp_rxq_t;

nd_int_t 
qtp_rxq_init(struct qtp_endpoint_s *ep, qtp_rxq_t *q);

void
qtp_rxq_destroy(struct qtp_endpoint_s *ep, qtp_rxq_t *q);

static ND_INLINE nd_int_t 
qtp_rxq_size(qtp_rxq_t *q)
{
	nd_int_t size;
	size = q->size;
	return size > 0 ? size : 0;
}

nd_int_t
qtp_rxq_enqueue_lst(struct qtp_endpoint_s *ep, qtp_packet_t *lst);

nd_int_t
qtp_rxq_read(struct qtp_endpoint_s *ep, char *buf, int len);

nd_int_t
qtp_rxq_readv(struct qtp_endpoint_s *ep, const nd_iovec_t *iov, int iov_cnt, nd_iovec_pos_t *vpos);

static ND_INLINE void
qtp_rxq_broadcast(qtp_rxq_t *q) {
}

/// accept queue

typedef struct
{
	nd_spinlock_t		mutex;
	nd_queue_t			queue;
	volatile nd_uint32_t size;
	volatile nd_uint_t	backlog;
	volatile nd_uint8_t	shutdown;
}qtp_acq_t;

void
qtp_acq_init(qtp_acq_t *q);

void 
qtp_acq_destroy(qtp_acq_t *q);

int 
qtp_acq_remove(qtp_acq_t *q, struct qtp_endpoint_s *ep);

nd_int_t
qtp_acq_enqueue(qtp_acq_t *q, struct qtp_endpoint_s *ep);

int
qtp_acq_dequeue(qtp_acq_t *q, struct qtp_endpoint_s *listen_ep, int *ep_lst, int ep_lst_cnt, nd_milli_sec_t msec);

static ND_INLINE void 
qtp_acq_broadcast(qtp_acq_t *q)
{
}

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_QUEUE_H_20190322__