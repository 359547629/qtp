#include "qtp_pre_build.h"
#include "qtp_tools.h"

#ifdef __ND_WIN32__
#pragma warning(disable:4996)
#endif

nd_bool_t
qtp_is_inner_addr(struct sockaddr *addr, int af_inet)
{
	if (af_inet == AF_INET) {
		long ip = ((struct sockaddr_in *)(addr))->sin_addr.s_addr;
		nd_uint8_t* p = (nd_uint8_t*)(&ip);

		if (p[0] == 127 || p[0] == 10
			|| (p[0] == 172 && p[1] < 32)
			|| (p[0] == 192 && p[1] == 168)) {
			return 1;
		}
	}
	return 0;
}

void 
qtp_rate_to_str(nd_uint64_t rate, char *buf)
{
	if (rate < 1000)
		sprintf(buf, "%lluB", rate);
	else if (rate < 1000000)
		sprintf(buf, "%.2fKB", rate / 1024.0f);
	else
		sprintf(buf, "%.2fMB", rate / (1024 * 1024.0f));
}

int
qtp_addr_to_str(char* buf, const qtp_addr_t *addr)
{
	buf[0] = 0;

	if (!addr) return -1;

	if (addr->len == sizeof(struct sockaddr_in)) {
		nd_uint32_t ip = ((struct sockaddr_in*)addr->buf)->sin_addr.s_addr;
		int port = ntohs(((struct sockaddr_in*)addr->buf)->sin_port);
		nd_uint8_t* p = (nd_uint8_t*)(&ip);

		sprintf(buf, "%d.%d.%d.%d:%d",
			p[0], p[1], p[2], p[3],
			port);
		return 0;
	}

	nd_assert(0);
	return -1;
}

int
qtp_get_local_addr(ND_SOCKET s, qtp_addr_t *addr, int ipv6)
{
	int len;
	if (s < 0) return -1;

	if (ipv6) {
		len = sizeof(struct sockaddr_in6);
	}
	else {
		len = sizeof(struct sockaddr_in);
	}

	if (0 != getsockname(s, (struct sockaddr*)addr->buf, &len))
		return -1;

	addr->len = len;
	return 0;
}

int __try_get_ipv4_inetaddr_info(const char *host, const char *port, struct sockaddr *so_addr)
{
	struct sockaddr_in* ai;
	ai = (struct sockaddr_in*)so_addr;

	if (port)
		ai->sin_port = htons(atoi(port));
	else
		ai->sin_port = htons(0);

	ai->sin_addr.s_addr = inet_addr(host);

	if (INADDR_NONE != ai->sin_addr.s_addr) {
		so_addr->sa_family = AF_INET;
		return 0;
	}
	else {
		struct hostent *hp = gethostbyname(host);
		if (hp) {
			((struct sockaddr_in*)so_addr)->sin_family = hp->h_addrtype;
			memcpy((char*)&ai->sin_addr, hp->h_addr, hp->h_length);
			return 0;
		}
	}

	return -1;
}

int
qtp_get_inetaddr_info(const char *host, const char *port, struct sockaddr *so_addr, int ipv6)
{
	so_addr->sa_family = ipv6 ? AF_INET6 : AF_INET;

	if (!host || host[0] == 0) {
		if (ipv6) {
			struct in6_addr *in6 = &((struct sockaddr_in6*)so_addr)->sin6_addr;
			memset(in6, 0, sizeof(struct in6_addr));
			if (port)
				((struct sockaddr_in6*)so_addr)->sin6_port = htons(atoi(port));
			else
				((struct sockaddr_in6*)so_addr)->sin6_port = htons(0);
		}
		else {
			((struct sockaddr_in*)so_addr)->sin_addr.s_addr = htonl(0);

			if (port)
				((struct sockaddr_in*)so_addr)->sin_port = htons(atoi(port));
			else
				((struct sockaddr_in*)so_addr)->sin_port = htons(0);
		}

		return 0;
	}
	else {
		struct addrinfo hints;
		struct addrinfo *res;
		memset(&hints, 0, sizeof(struct addrinfo));
		hints.ai_family = so_addr->sa_family;
		hints.ai_socktype = SOCK_DGRAM;
#ifdef __ND_WIN32__
		hints.ai_protocol = ipv6 ? IPPROTO_IPV6 : IPPROTO_IPV4;
#else
		/// todo:
#endif
		hints.ai_flags = 0;

		res = NULL;
		if (getaddrinfo(host, port, &hints, &res) == -1 || !res) {
			if (res) freeaddrinfo(res);

			return __try_get_ipv4_inetaddr_info(host, port, so_addr);
		}

		memcpy(so_addr, res->ai_addr, res->ai_addrlen);
		freeaddrinfo(res);
		return 0;
	}
}

#ifdef __ND_WIN32__
#pragma warning(default:4996)
#endif