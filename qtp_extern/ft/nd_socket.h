#ifndef __ND_SOCKET_H_20180627__
#define __ND_SOCKET_H_20180627__

#include "nd_core.h"

#ifdef __cplusplus
extern "C" {
#endif

ND_SOCKET
nd_udp_socket_create(int bind_port);

void
nd_socket_close(ND_SOCKET s);

int
nd_socket_set_nonblocking(ND_SOCKET s, int b);

int
nd_recvfrom(ND_SOCKET s, void *buf, int buf_len, struct sockaddr *remote_addr, int *addr_len);

int
nd_sendto(ND_SOCKET s, void *buf, int len, struct sockaddr *addr, int addr_len);

int
nd_get_local_addrlist(ND_SOCKET s, int bind_port, struct sockaddr_in *addr_lst, int size);

static ND_INLINE nd_bool_t
nd_is_inner_addr(struct sockaddr *addr)
{
	long ip = ((struct sockaddr_in *)(addr))->sin_addr.s_addr;
	nd_uint8_t* p = (nd_uint8_t*)(&ip);

	if (p[0] == 127 || p[0] == 10
		|| (p[0] == 172 && p[1] < 32)
		|| (p[0] == 192 && p[1] == 168)) {
		return 1;
	}
	return 0;
}

int
nd_addr_cmp(struct sockaddr_in *a1, struct sockaddr_in *a2);

#ifdef __cplusplus
}
#endif

#endif /// __ND_SOCKET_H_20180627__