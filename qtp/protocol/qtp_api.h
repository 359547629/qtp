/** Copyright (c) All rights reserved.
 * 
 * File:		qtp_api.h   
 * Version：	1.0
 * Author:		Fan tao tao
 * Email:	    359547629@qq.com
 * Date:		2019/03/22
 * Note:		
 *
 */

#ifndef __ND_QTP_API_H_20190322__
#define __ND_QTP_API_H_20190322__

#include "qtp_common_def.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef WIN32
	#ifdef _USRDLL
		#ifdef QTP_EXPORTS
			#define QTPAPI __declspec(dllexport)
		#else
			#define QTPAPI __declspec(dllimport)
		#endif
	#else
		#define QTPAPI
	#endif
#else
	#define QTPAPI
#endif

/// env

QTPAPI int
qtpapi_env_init(qtp_global_config_t *config, const char *param);

QTPAPI void
qtpapi_env_uninit();

/// tools

QTPAPI int
qtpapi_make_ipaddr(qtp_addr_t *out, const char *host, int port, int ipv6);

QTPAPI int
qtpapi_ipaddr_to_str(char* buf, const qtp_addr_t *addr);

QTPAPI int
qtpapi_make_epid(char *out_epid);

QTPAPI int
qtpapi_epid_to_str(const char *epid, char *str_buf);

/// ins

QTPAPI QTP_INS
qtpapi_ins_create(qtp_ins_config_t *cfg);

QTPAPI void
qtpapi_ins_stop(QTP_INS hins);

QTPAPI void
qtpapi_ins_wait(QTP_INS hins);

QTPAPI void
qtpapi_ins_destroy(QTP_INS hins);

/// channel

QTPAPI QTP_FD
qtpapi_ch_create(QTP_INS hins, EQTP_CH_TYPE ch_type, qtp_addr_t *local_addr, qtp_ch_param_t *param);

QTPAPI void
qtpapi_ch_shutdown(QTP_FD ch_fd);

QTPAPI void
qtpapi_ch_close(QTP_FD ch_fd);

QTPAPI int
qtpapi_ch_setopt(QTP_FD ch_fd, int opt_name, void *opt_val, int opt_len);

QTPAPI int
qtpapi_ch_getopt(QTP_FD ch_fd, int opt_name, void *opt_val, int *opt_len);

/// endpoint
QTPAPI QTP_FD
qtpapi_ep_create(QTP_FD ch_fd, char *epid, qtp_ep_param_t *param);

QTPAPI int
qtpapi_ep_listen(QTP_FD ep_fd);

QTPAPI int
qtpapi_ep_accept(QTP_FD ep_fd, QTP_FD *new_ep_fd, int msec);

QTPAPI int
qtpapi_ep_connect(QTP_FD ep_fd, qtp_addr_t *addr, int msec);


#define QTP_SFLAG_SND_N			0x0001
#define QTP_SFLAG_SND_OFFLINE	0x0002

QTPAPI int
qtpapi_ep_send(QTP_FD ep_fd, void *buf, int len, int msec, int flag);


#define QTP_RFLAG_RCV_N		0x0001

QTPAPI int
qtpapi_ep_recv(QTP_FD ep_fd, void *buf, int len, int msec, int flag);

QTPAPI void
qtpapi_ep_shutdown(QTP_FD ep_fd, int flag);

QTPAPI void
qtpapi_ep_close(QTP_FD ep_fd);

QTPAPI int
qtpapi_ep_setopt(QTP_FD ep_fd, int opt_name, void *opt_val, int opt_len);

QTPAPI int 
qtpapi_ep_getopt(QTP_FD ep_fd, int opt_name, void *opt_val, int *opt_len);

QTPAPI int
qtpapi_ep_geterr(QTP_FD ep_fd);

QTPAPI void
qtpapi_ep_print_info(QTP_FD ep_fd);

#ifdef QTP_HAS_IOVEC

QTPAPI int
qtpapi_ep_sendv(QTP_FD ep_fd, const qtp_iovec_t *iov, int iov_cnt, int msec, int flag);

QTPAPI int
qtpapi_ep_recvv(QTP_FD ep_fd, const qtp_iovec_t *iov, int iov_cnt, int msec, int flag);

QTPAPI int
qtpapi_ep_acceptv(QTP_FD ep_fd, QTP_FD *new_fd_lst, int new_fd_lst_size, int msec);

#endif /// QTP_HAS_IOVEC

/// xpoll

typedef void*	QTP_XPOLL;

/// @flag: EQTP_XPOLL_FLAG
QTPAPI QTP_XPOLL
qtpapi_xpoll_create(int flag);

QTPAPI void
qtpapi_xpoll_close(QTP_XPOLL xpoll);

QTPAPI int
qtpapi_xpoll_bind_ep(QTP_XPOLL xpoll, QTP_FD ep_fd);

QTPAPI void
qtpapi_xpoll_unbind_ep(QTP_XPOLL xpoll, QTP_FD ep_fd);

QTPAPI int
qtpapi_xpoll_add_event(QTP_XPOLL xpoll, QTP_FD ep_fd, int event, void *udata);

QTPAPI void
qtpapi_xpoll_del_event(QTP_XPOLL xpoll, QTP_FD ep_fd, int event);

QTPAPI int
qtpapi_xpoll_wait(QTP_XPOLL xpoll, qtp_xpoll_event_t *evlst, int size, int msec);

QTPAPI void
qtpapi_xpoll_wakeup(QTP_XPOLL xpoll);

#ifdef __cplusplus
}
#endif
#endif /// __ND_QTP_API_H_20190322__