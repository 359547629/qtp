/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_channel_qeudp.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/10/24
 * Note:		
 *
 */

#ifndef __ND_QTP_CHANNEL_QEUDP_H_20191024__
#define __ND_QTP_CHANNEL_QEUDP_H_20191024__

#include "qtp_pre_build.h"
#include "qtp_common_def.h"
#include "nd_core/nd_core.h"
#include "qtp_channel.h"

#ifdef __cplusplus
extern "C" {
#endif

struct qtp_evld_s;

typedef struct
{
	nd_uint64_t		last_tm;
	nd_uint64_t		total_io_cnt;
	nd_uint64_t		total_io_ctrl;
	nd_uint64_t		total_io_bytes;

	nd_uint64_t		cyc_cnt0, cyc_cnt1;
	nd_uint64_t		io_pending_cnt;
	nd_uint64_t		wait_cnt;
	nd_uint64_t		io_bytes_persec;
	nd_uint64_t		io_cnt_persec;
	nd_uint64_t		pkt_acked_cnt;
	nd_uint64_t		send_call_tm;
}qtp_qech_sndthr_debug_t;

typedef struct
{
	nd_uint64_t		last_tm;
	nd_uint64_t		total_io_cnt;
	nd_uint64_t		total_io_ctrl;
	nd_uint64_t		total_io_bytes;

	nd_uint64_t		cyc_cnt0, cyc_cnt1;
	nd_uint64_t		io_pending_cnt;
	nd_uint64_t		wait_cnt;
	nd_uint64_t		io_bytes_persec;
	nd_uint64_t		io_cnt_persec;
}qtp_qech_rcvthr_debug_t;

typedef struct
{
	/// @base: 公共数据部分, 必须声明为首个成员
	qtp_channel_t			base;
	nd_thread_t				th_snd;
	nd_thread_t				th_rcv;
	struct {
		nd_queue_t			queue;
		nd_queue_t			queue2;
		volatile nd_uint_t	size;
		volatile nd_uint_t	size2;
		nd_spinlock_t		lock;
	}rd_q;
	struct {
		nd_queue_t			queue;
		nd_spinlock_t		lock;
		nd_mutex_t			cdt_lock;
		nd_cond_t			cdt;
		volatile nd_uint_t	size;
		volatile nd_uint_t	size2;
	} wr_q;
	nd_uint_t				wrq_highwater;
	nd_uint_t				rdq_highwater;

	qtp_qech_sndthr_debug_t	*snd_debug;
	qtp_qech_rcvthr_debug_t *rcv_debug;
}qtp_channel_qeudp_t;

qtp_channel_qeudp_t*
qtp_ch_qeudp_create(struct qtp_evld_s *evld, int af, qtp_addr_t *local_addr, qtp_ch_param_t *param);

void
qtp_ch_qeudp_destroy(void *ich);

void
qtp_ch_qeudp_close(void *ich);

int
qtp_ch_qeudp_init(void *ich, qtp_addr_t *local_addr, int fd);

int
qtp_ch_qeudp_add_ep_event(void *ich, struct qtp_endpoint_s *ep, int ev);

void
qtp_ch_qeudp_del_ep_event(void *ich, struct qtp_endpoint_s *ep, int ev);

int
qtp_ch_qeudp_bind_ep(void *ich, struct qtp_endpoint_s *ep);

void
qtp_ch_qeudp_unbind_ep(void *ich, struct qtp_endpoint_s *ep);

nd_bool_t
qtp_ch_qeudp_qevent_ready(void *ich, int ev);

int
qtp_ch_qeudp_send(void *ich, qtp_packet_t *pkt, qtp_addr_t *addr);

int
qtp_ch_qeudp_recv(void *ich, qtp_packet_t **out_pkt, qtp_addr_t *addr);

int
qtp_ch_qeudp_recvv(void *ich, qtp_packet_iov_t *iov, int size);

void
qtp_ch_qeudp_handle_read(qtp_event_context_t *ctx, qtp_event_t *ev);

void
qtp_ch_qeudp_handle_write(qtp_event_context_t *ctx, qtp_event_t *ev);

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_CHANNEL_QEUDP_H_20191024__