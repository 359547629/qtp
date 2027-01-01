#include "nd_socket.h"

ND_SOCKET
nd_udp_socket_create(int bind_port)
{
	ND_SOCKET s = ND_INVALID_SOCKET;

	s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s == ND_INVALID_SOCKET)
		return ND_INVALID_SOCKET;

#ifdef __ND_WIN32__
#define ND_QTP_SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR,12)
	if (1) {
		DWORD udp_opt = 0, udp_btr = 0;
		WSAIoctl(s, ND_QTP_SIO_UDP_CONNRESET, &udp_opt, sizeof(udp_opt), NULL, 0, &udp_btr, NULL, NULL);
	}
#endif

	if (1){
		struct sockaddr_in so_addr;

		memset(&so_addr, 0, sizeof(so_addr));
		so_addr.sin_family = AF_INET;
		so_addr.sin_addr.s_addr = htonl(0);
		so_addr.sin_port = htons(bind_port);

		if (0 != bind(s, (struct sockaddr*)&so_addr, sizeof(so_addr))) {
			nd_socket_close(s);
			return ND_INVALID_SOCKET;
		}
	}

	return s;
}

void
nd_socket_close(ND_SOCKET s)
{
	if (s != ND_INVALID_SOCKET) {
#ifdef __ND_WIN32__
		closesocket(s);
#else
		close(s);
#endif
	}
}

int
nd_socket_set_nonblocking(ND_SOCKET s, int b)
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
nd_recvfrom(ND_SOCKET s, void *buf, int buf_len, struct sockaddr *remote_addr, int *addr_len)
{
	int len;

	len = recvfrom(s, buf, buf_len, 0, remote_addr, addr_len);

#ifdef __ND_WIN32__
	if (len == SOCKET_ERROR) {
		DWORD ec = GetLastError();
		if (ec == WSAEWOULDBLOCK || ec == WSAENETRESET) {
			return ND_RET_AGAIN;
		}
		else
			return ND_RET_ERROR;
	}
#else
	if (len == -1) {
		if (errno == EWOULDBLOCK || errno == EAGAIN || errno == EINTR) {
			return ND_RET_AGAIN;
		}
		else
			return ND_RET_ERROR;
	}
#endif
	return len;
}

int 
nd_sendto(ND_SOCKET s, void *buf, int len, struct sockaddr *addr, int addr_len)
{
	int err;

	err = sendto(s, buf, len, 0, (struct sockaddr*)addr, addr_len);

#ifdef __ND_WIN32__
	if (err == SOCKET_ERROR) {
		if (GetLastError() == WSAEWOULDBLOCK) {
			return ND_RET_AGAIN;
		}
		else
			return ND_RET_ERROR;
	}
#else
	if (err == -1) {
		if (errno == EWOULDBLOCK || errno == EAGAIN || errno == EINTR) {
			return ND_RET_AGAIN;
		}
		else
			return ND_RET_ERROR;
	}
#endif

	if (err != len) {
		return ND_RET_ERROR;
	}

	return len;
}

#ifdef __ND_WIN32__
int
nd_get_local_addrlist(ND_SOCKET s, int bind_port, struct sockaddr_in *addr_lst, int size)
{
	int i, cnt;
	char host[255];

	cnt = 0;
	if(gethostname(host,sizeof(host))==SOCKET_ERROR) {
		return 0;
	}
	else {
		struct hostent *p = gethostbyname(host);
		if (!p) {
			return 0;
		}
		
		for (i = 0; p->h_addr_list[i] && cnt < size; i++) {
			memcpy(&addr_lst[cnt].sin_addr, p->h_addr_list[i], sizeof(struct in_addr));
			addr_lst[cnt].sin_port = htons(bind_port);
			if (ntohl(addr_lst[cnt].sin_addr.s_addr) != 0 &&
				nd_is_inner_addr((struct sockaddr*)&addr_lst[cnt])) {
				cnt++;
			}
		}
	}

	return cnt;
}
#elif defined __ND_IOS
/// for getifaddrs()
#include <ifaddrs.h>
int
nd_get_local_addrlist(ND_SOCKET s, int bind_port, struct sockaddr_in *addr_lst, int size)
{
	int cnt = 0;
	struct ifaddrs *if_addrs = NULL;
	struct ifaddrs *if_addr = NULL;
	void *tmp = NULL;

	if (0 == getifaddrs(&if_addrs)) {    
		for (if_addr = if_addrs; if_addr != NULL && cnt < size; if_addr = if_addr->ifa_next) {
			if (if_addr->ifa_addr->sa_family == AF_INET) {
				if (ntohl(((struct sockaddr_in*)if_addr->ifa_addr)->sin_addr.s_addr) != 0 &&
					nd_is_inner_addr(if_addr->ifa_addr)) {
					memcpy(&addr_lst[cnt], (struct sockaddr_in*)if_addr->ifa_addr, sizeof(struct sockaddr_in));
					addr_lst[cnt].sin_port = htons(bind_port);
					cnt++;
				}
			}
		}
		freeifaddrs(if_addrs);
		if_addrs = NULL;
	}
	return cnt;
}

#else
int
nd_get_local_addrlist(ND_SOCKET s, int bind_port, struct sockaddr_in *addr_lst, int size)
{
	char buf[512];
	struct ifconf ifc;
	struct ifreq *ifreq;
	int i, cnt;

	cnt = 0;

	ifc.ifc_len = sizeof(buf);
	ifc.ifc_buf = buf;
	ioctl(s, SIOCGIFCONF, &ifc);
	ifreq = (struct ifreq*)ifc.ifc_buf;

	for (i = (ifc.ifc_len / sizeof(struct ifreq)); i > 0 && cnt < size; i--)
	{
		if (ifreq->ifr_flags == AF_INET){ //for ipv4
			if (ntohl(((struct sockaddr_in*)&ifreq->ifr_addr)->sin_addr.s_addr) != 0 &&
				nd_is_inner_addr(&ifreq->ifr_addr)) {
				memcpy(&addr_lst[cnt], (struct sockaddr_in*)&ifreq->ifr_addr, sizeof(struct sockaddr_in));
				addr_lst[cnt].sin_port = htons(bind_port);
				cnt++;
			}
			ifreq++;	
		}
	}

	return cnt;
}
#endif

int
nd_addr_cmp(struct sockaddr_in *a1, struct sockaddr_in *a2)
{
	if (((struct sockaddr_in*)a1)->sin_addr.s_addr == ((struct sockaddr_in*)a2)->sin_addr.s_addr
		&& ((struct sockaddr_in*)a1)->sin_port == ((struct sockaddr_in*)a2)->sin_port)
		return 0;
	return -1;
}