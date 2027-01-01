/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_tools.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_TOOLS_20190322__
#define __ND_QTP_TOOLS_20190322__

#include "qtp_pre_build.h"
#include "nd_core/nd_core.h"
#include "qtp_common_def.h"

#ifdef __cplusplus
extern "C" {
#endif

int
qtp_get_inetaddr_info(const char *host, const char *port, 
					  struct sockaddr *so_addr, int ipv6);

nd_bool_t
qtp_is_inner_addr(struct sockaddr *addr, int af_inet);

void
qtp_rate_to_str(nd_uint64_t rate, char *buf);

int
qtp_addr_to_str(char* buf, const qtp_addr_t *addr);

int
qtp_get_local_addr(ND_SOCKET s, qtp_addr_t *addr, int ipv6);

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_TOOLS_20190322__