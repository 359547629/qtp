/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_channel_udp.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_CHANNEL_UDP_H_20190322__
#define __ND_QTP_CHANNEL_UDP_H_20190322__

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
	/// @base: 公共数据部分, 必须声明为首个成员
	qtp_channel_t			base;
}qtp_channel_udp_t;

qtp_channel_udp_t*
qtp_ch_udp_create(struct qtp_evld_s *evld, int af, qtp_addr_t *local_addr, qtp_ch_param_t *param);

void
qtp_ch_udp_destroy(void *ich);

void
qtp_ch_udp_close(void *ich);

int
qtp_ch_udp_init(void *ich, qtp_addr_t *local_addr, int fd);

int
qtp_ch_udp_add_ep_event(void *ich, struct qtp_endpoint_s *ep, int ev);

void
qtp_ch_udp_del_ep_event(void *ich, struct qtp_endpoint_s *ep, int ev);

int
qtp_ch_udp_bind_ep(void *ich, struct qtp_endpoint_s *ep);

void
qtp_ch_udp_unbind_ep(void *ich, struct qtp_endpoint_s *ep);

int
qtp_ch_udp_send(void *ich, qtp_packet_t *pkt, qtp_addr_t *addr);

int
qtp_ch_udp_recv(void *ich, qtp_packet_t **out_pkt, qtp_addr_t *addr);

void
qtp_ch_udp_handle_read(qtp_event_context_t *ctx, qtp_event_t *ev);

void
qtp_ch_udp_handle_write(qtp_event_context_t *ctx, qtp_event_t *ev);

nd_bool_t
qtp_ch_udp_qevent_ready(void *ich, int ev);

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_CHANNEL_UDP_H_20190322__