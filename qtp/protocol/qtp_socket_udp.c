#include "qtp_pre_build.h"
#include "qtp_socket_udp.h"
#include "qtp_alloc.h"
#include "qtp_log.h"

ND_SOCKET
qtp_socket_udp_create(int af, struct sockaddr *local_addr, int addr_len)
{
	ND_SOCKET s;
	int val;

	s = socket(af, SOCK_DGRAM, 0);
	if (s == ND_INVALID_SOCKET) {
		return ND_INVALID_SOCKET;
	}

#ifdef __ND_WIN32__
	#define ND_QTP_SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR,12)
	if (1) {
		DWORD udp_opt = 0, udp_btr = 0;
		WSAIoctl(s, ND_QTP_SIO_UDP_CONNRESET, &udp_opt, sizeof(udp_opt), NULL, 0, &udp_btr, NULL, NULL);
	}
#endif

	val = 1;
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (char*)&val, sizeof(val));

	if (local_addr && addr_len > 0) {
		if (0 != bind(s, (struct sockaddr *)local_addr, addr_len)) {
			qtp_socket_udp_close(s);
			return ND_INVALID_SOCKET;
		}
	}
	else {
		/// udp socket如果没有bind, 并且没有先调用sendto, 则recvfrom会出错(10022)
		/// 因此, 我们这里强制绑定
		struct sockaddr *ba;
		struct sockaddr_in6 sa6;
		struct sockaddr_in sa;
		int na;
		memset(&sa6, 0, sizeof(sa6));
		memset(&sa, 0, sizeof(sa));
		if (af == AF_INET6) {
			ba = (struct sockaddr *)&sa6;
			na = sizeof(sa6);
		}
		else {
			ba = (struct sockaddr *)&sa;
			na = sizeof(sa);
		}
		ba->sa_family = af;
		if (0 != bind(s, ba, na)) {
			qtp_socket_udp_close(s);
			return ND_INVALID_SOCKET;
		}
	}
	return s;
}

void
qtp_socket_udp_shutdown(ND_SOCKET s)
{
	if (s != ND_INVALID_SOCKET) {
#ifdef __ND_WIN32__
		shutdown(s, SD_BOTH);
#else
		shutdown(s, SHUT_RDWR);
#endif
	}
}

void
qtp_socket_udp_close(ND_SOCKET s)
{
	if (s != ND_INVALID_SOCKET) {
#ifdef __ND_WIN32__
		closesocket(s);
#else
		close(s);
#endif
	}
}

void
qtp_socket_udp_close2(ND_SOCKET *s)
{
	if (*s != ND_INVALID_SOCKET) {
#ifdef __ND_WIN32__
		closesocket(*s);
#else
		close(*s);
#endif
		*s = ND_INVALID_SOCKET;
	}
}

int
qtp_socket_udp_set_noblock(ND_SOCKET s, int b)
{
#ifdef __ND_WIN32__
	unsigned long val;
	val = b;
	if (0 != ioctlsocket(s, FIONBIO, &val))
		return -1;
	else
		return 0;
#else
	if (-1 == fcntl(s, F_SETFL, b ? O_NONBLOCK : 0))
		return -1;
	else
		return 0;
#endif
}

int
qtp_socket_udp_send(ND_SOCKET s, void *buf, int buf_len, struct sockaddr *addr, int addr_len)
{
	int err;
	err = sendto(s, buf, buf_len, 0, addr, addr_len);

#ifdef __ND_WIN32__
	if (err == SOCKET_ERROR) {
		DWORD ec = GetLastError();
		if (ec == WSAEWOULDBLOCK ||
		ec == WSAETIMEDOUT) {
		return -2;
		}
		//return -1;
		return -3;
	}
#else
	if (err == -1) {
		if (errno == EWOULDBLOCK || 
			errno == EAGAIN || 
			errno == ETIMEDOUT) {
			return -2;
		}
		/*if (errno == ENETUNREACH ||
			errno == EINTR)
			return -3;
		return -1;*/
		return -3;
	}

#endif

	if (err != buf_len) {
		nd_assert(0);
		return -1;
	}

	return err;
}

int
qtp_socket_udp_recv(ND_SOCKET s, void *buf, int buf_len, struct sockaddr *addr, int *addr_len)
{
	int err;
	err = recvfrom(s, buf, buf_len, 0, addr, addr_len);

#ifdef __ND_WIN32__
	if (err == SOCKET_ERROR) {
		DWORD ec = GetLastError();
		if (ec == WSAEWOULDBLOCK || 
			ec == WSAENETRESET ||
			ec == WSAETIMEDOUT) {
			return -2;
		}
		return -1;
	}
#else
	if (err == -1) {
		if (errno == EWOULDBLOCK || 
			errno == EAGAIN || 
			errno == ETIMEDOUT) {
			return -2;
		}
		if (errno == EINTR)
			return -3;
		return -1;
	}
#endif

	return err;
}

int
qtp_socket_udp_create_pair(int af, ND_SOCKET *s, struct sockaddr **bind_addr, int **bind_addr_len)
{
	int addr_len, len;

	if (af == AF_INET) {
		struct sockaddr_in *a1 = (struct sockaddr_in *)bind_addr[0];
		struct sockaddr_in *a2 = (struct sockaddr_in *)bind_addr[1];
		a1->sin_addr.s_addr = a2->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		a1->sin_port = a2->sin_port = 0;
		a1->sin_family = a2->sin_family = AF_INET;

		addr_len = sizeof(struct sockaddr_in);
		*(bind_addr_len[0]) = *(bind_addr_len[1]) = addr_len;
	}
	else {
		struct sockaddr_in6 *a1 = (struct sockaddr_in6 *)bind_addr[0];
		struct sockaddr_in6 *a2 = (struct sockaddr_in6 *)bind_addr[1];
		a1->sin6_addr = in6addr_loopback;
		a2->sin6_addr = in6addr_loopback;
		a1->sin6_port = a2->sin6_port = 0;
		a1->sin6_family = a2->sin6_family = AF_INET6;

		addr_len = sizeof(struct sockaddr_in6);
		*(bind_addr_len[0]) = *(bind_addr_len[1]) = addr_len;
	}

	s[0] = qtp_socket_udp_create(af, bind_addr[0], addr_len);
	s[1] = qtp_socket_udp_create(af, bind_addr[1], addr_len);
	if (s[0] == ND_INVALID_SOCKET ||
		s[1] == ND_INVALID_SOCKET) {
		qtp_socket_udp_close(s[0]);
		qtp_socket_udp_close(s[1]);
		return -1;
	}

	len = addr_len;
	getsockname(s[0], (struct sockaddr*)bind_addr[0], &len);

	len = addr_len;
	getsockname(s[1], (struct sockaddr*)bind_addr[1], &len);
	return 0;
}

#ifdef QTP_HAS_MCAST

int
qtp_socket_udp_join_group(ND_SOCKET s, int af, qtp_mreq_t *r)
{
	if (!r || !r->multiaddr)
		return -1;

	if (af == AF_INET) {
		struct ip_mreq mreq;
		mreq.imr_multiaddr.s_addr = ((struct sockaddr_in *)r->multiaddr->buf)->sin_addr.s_addr;

		if (r->ipv4_interface_addr) {
			mreq.imr_interface.s_addr = ((struct sockaddr_in *)r->ipv4_interface_addr->buf)->sin_addr.s_addr;
		}
		else {
			mreq.imr_interface.s_addr = htonl(INADDR_ANY);
		}

		if (setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, (char *)&mreq, sizeof(mreq)) < 0) {
			return -1;
		}
		return 0;
	}
	else {
		struct ipv6_mreq mreq;
		mreq.ipv6mr_multiaddr = ((struct sockaddr_in6*)r->multiaddr->buf)->sin6_addr;
		mreq.ipv6mr_interface = r->ipv6_interface_idx;
		if (setsockopt(s, IPPROTO_IPV6, IPV6_ADD_MEMBERSHIP, (char *)&mreq, sizeof(mreq)) < 0) {
			return -1;
		}
		return 0;
	}

	return -1;
}

int
qtp_socket_udp_leave_group(ND_SOCKET s, int af, qtp_mreq_t *r)
{
	if (!r || !r->multiaddr)
		return -1;

	if (af == AF_INET) {
		struct ip_mreq mreq;
		mreq.imr_multiaddr.s_addr = ((struct sockaddr_in *)r->multiaddr->buf)->sin_addr.s_addr;

		if (r->ipv4_interface_addr) {
			mreq.imr_interface.s_addr = ((struct sockaddr_in *)r->ipv4_interface_addr->buf)->sin_addr.s_addr;
		}
		else {
			mreq.imr_interface.s_addr = htonl(INADDR_ANY);
		}

		if (setsockopt(s, IPPROTO_IP, IP_DROP_MEMBERSHIP, (char *)&mreq, sizeof(mreq)) < 0) {
			return -1;
		}
		return 0;
	}
	else {
		struct ipv6_mreq mreq;
		mreq.ipv6mr_multiaddr = ((struct sockaddr_in6*)r->multiaddr->buf)->sin6_addr;
		mreq.ipv6mr_interface = r->ipv6_interface_idx;
		if (setsockopt(s, IPPROTO_IPV6, IPV6_DROP_MEMBERSHIP, (char *)&mreq, sizeof(mreq)) < 0) {
			return -1;
		}
		return 0;
	}

	return -1;
}

#endif