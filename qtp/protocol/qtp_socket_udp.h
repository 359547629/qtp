/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_socket_udp.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_SOCKET_UDP_20190322__
#define __ND_QTP_SOCKET_UDP_20190322__

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"
#include "qtp_common_def.h"

#ifdef __cplusplus
extern "C" {
#endif


ND_SOCKET
qtp_socket_udp_create(int af, struct sockaddr *local_addr, int addr_len);

void
qtp_socket_udp_shutdown(ND_SOCKET s);

void
qtp_socket_udp_close(ND_SOCKET s);

void
qtp_socket_udp_close2(ND_SOCKET *s);

int
qtp_socket_udp_set_noblock(ND_SOCKET s, int b);

int
qtp_socket_udp_send(ND_SOCKET s, void *buf, int buf_len, struct sockaddr *addr, int addr_len);

int
qtp_socket_udp_recv(ND_SOCKET s, void *buf, int buf_len, struct sockaddr *addr, int *addr_len);

int
qtp_socket_udp_create_pair(int af, ND_SOCKET *s, struct sockaddr **bind_addr, int **bind_addr_len);

#ifdef QTP_HAS_MCAST

int
qtp_socket_udp_join_group(ND_SOCKET s, int af, qtp_mreq_t *r);

int
qtp_socket_udp_leave_group(ND_SOCKET s, int af, qtp_mreq_t *r);

#endif

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_SOCKET_UDP_20190322__