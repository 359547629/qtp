#include "qtp_pre_build.h"
#include "qtp_epid.h"
#include "qtp_global.h"

static const char __s_hex_code[] = "0123456789ABCDEF";

void
qtp_epid_tostr(const char *epid, char *buf)
{
	int i, n;
	for (i = 0, n = 0; i < QTP_EPID_LEN; ++i) {
		buf[n++] = __s_hex_code[(((unsigned char*)epid)[i] & 0xf0) >> 4];
		buf[n++] = __s_hex_code[((unsigned char*)epid)[i] & 0x0f];
	}
}


static nd_uint32_t st_epid_seed = 0;
int 
__rand_bytes(nd_uint8_t* buf, int len)
{
	int i;

	i = 0;
	srand((nd_uint_t)time(NULL));
	while (i + 4 <= len) {
		nd_uint32_t v = (((rand() & 0xFFFF) << 16) | (rand() & 0xFFFF));
		*((nd_uint32_t *)(buf + i)) = v;
		i += 4;
	}

	for (; i < len; i++) {
		nd_uint8_t v = (rand() % 256);
		buf[i] = v;
	}
	return 0;
}

#ifdef __ND_WIN32__

#include <objbase.h>
int
qtp_epid_gen(char *epid)
{
	GUID guid;
	CoCreateGuid(&guid);
	memcpy(epid, &guid, QTP_EPID_LEN);
	return 0;
}

#else


int __get_mac_addr(char* mac, char* eth0)
{
	static int first_call = 1;
	static char mac_addr[6] = {0};

	if (first_call) {
		
#ifdef __ND_IOS
		struct ifaddrs *iflist, *cur;
		struct sockaddr_dl *sdl;
		nd_bool_t found = 0;
		if (getifaddrs(&iflist) == 0) {
			for (cur = iflist; cur; cur = cur->ifa_next) {
				if (cur->ifa_addr && cur->ifa_addr->sa_family == AF_LINK &&
					strcmp(cur->ifa_name, eth0) == 0) {
					sdl = (struct sockaddr_dl *)cur->ifa_addr;
					if (sdl->sdl_alen == 6) {
						memcpy(mac_addr, LLADDR(sdl), sdl->sdl_alen);
						found = 1;
						break;
					}
				}
			}
			freeifaddrs(iflist);
		}

		if (!found)
			return -1;
#else
		struct ifreq rq;
		int s;
		char mac_addr[30];

		first_call = 0;
		s = socket(AF_INET, SOCK_STREAM, 0);
		if (s == -1) {
			return -1;
		}
		memset(&rq, 0, sizeof(rq));
		strncpy(rq.ifr_name, eth0, sizeof(rq.ifr_name) - 1);

		if ((ioctl(s, SIOCGIFHWADDR, &rq)) < 0) {
			close(s);
			return -1;
		}
		memcpy(mac_addr, rq.ifr_hwaddr.sa_data, 6);
		close(s);
#endif
		memcpy(mac, mac_addr, 6);
		return 0;
	}

	if ( *(nd_uint32_t*)mac_addr == 0 && 
		*(nd_uint16_t*)(mac_addr + 4) == 0)
		return -1;

	memcpy(mac, mac_addr, 6);
	return 0;
}

int
qtp_epid_gen(char *epid)
{
	char mac_addr[6];
	*((nd_uint32_t*)epid) = (nd_uint32_t)nd_get_ts();

	nd_spinlock_lock(&g_qtp_global->epid_seed_lock);
	*((nd_uint32_t*)(epid + 4)) = ++st_epid_seed;
	nd_spinlock_unlock(&g_qtp_global->epid_seed_lock);

	*((nd_uint16_t*)(epid + 8)) = (nd_uint16_t)getpid();
	if (0 != __get_mac_addr(epid + 10, "eth0")) {
		__rand_bytes((nd_uint8_t*)(epid + 10), 6);
	}
	return 0;
}

#endif