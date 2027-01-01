#ifndef __ND_STUN_H_20180627__
#define __ND_STUN_H_20180627__

#include "nd_nat_def.h"
#include "nd_ft_util.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
	E_STUN_STATUS_BIND = 1,
	E_STUN_STATUS_BIND_OK,
}E_STUN_STATUS;

typedef struct
{
	struct sockaddr_in	stun_addr;
	struct sockaddr_in	my_mapped_addr;
	ND_SOCKET			s;
	int					so_detach;
	int					status;				
	nd_uint8_t			trans_id[12];
	nd_uint64_t			retry_tmo;
	nd_uint64_t			last_snd_tm;
	nd_uint64_t			start_tm, delay_start_tmo;
}nat_stun_t;

nat_stun_t*
nd_stun_create(nd_kvlist_t *kvcfg, ND_SOCKET s);

void
nd_stun_destroy(nat_stun_t *stun);

int
nd_stun_send_bind_request(nat_stun_t *stun);

void
nd_stun_do_next_request(nat_stun_t *stun);

int
nd_stun_handle_recv_message(nat_stun_t *stun, char *buf, int buf_len, struct sockaddr* remote_addr);

#ifdef __cplusplus
}
#endif

#endif /// __ND_STUN_H_20180627__