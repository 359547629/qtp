#ifndef __ND_NAT_H_20180627__
#define __ND_NAT_H_20180627__

#include "nd_nat_def.h"
#include "nd_ft_util.h"
#include "nd_stun.h"
#include "nd_turn.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void(*NDNAT_ON_EVENT_CB)(void* nat, int type, int msg, int err, void *task_kvlst, void *user_kvlst);

typedef struct
{
	struct sockaddr_in	so_addr;
	nd_uint64_t			last_tm;
	int					inter_tm_idx;
	int					status;
	nd_uint64_t			token;
}nat_addr_t;

typedef struct nat_addr_list_s
{
	nd_queue_t			queue;
	nat_addr_t			addr;
}nat_addr_list_t;

typedef struct
{
	ND_SOCKET			fd;
	int					bind_port;
}nat_socket_t;

typedef enum
{
	E_NAT_STATUS_ZERO = 0,
	E_NAT_STATUS_END,
}E_NAT_STATUS;


typedef struct
{
	nd_mutex_t			addr_mutex;
	nat_addr_list_t		addr_lst;
	nd_uint64_t			punch_token_base;
}nat_punch_data_t;

typedef struct success_addr_s
{
	nd_queue_t			queue;
	struct sockaddr_in	so_addr;
	int					type;
}success_addr_t;

typedef struct
{
	nd_thread_t			th;
	nd_kvlist_t			*kvcfg;
	nd_kvlist_t			*user_kvlist;
	void				*user_data;
	NDNAT_ON_EVENT_CB	on_event;
	volatile int		stop;
	volatile int		error;
	volatile int		status;
	int					is_chooser;
	int					so_detach;
	int					auto_exchange_inner_addr;

	nd_uint64_t			start_tm, min_tmo, max_tmo;
	/// 
	nat_socket_t		sk;
	nat_punch_data_t	punch_data;

	nat_stun_t			*stun;
	nd_turn_t			*turn;

	nd_mutex_t			success_addr_lst_mutex;
	success_addr_t		success_addr_lst;
	volatile int		choose_addr_type;
}nd_nat_t;

nd_nat_t*
nd_nat_create(const char *param);

void
nd_nat_destroy(nd_nat_t *nat);

void
nd_nat_stop(nd_nat_t *nat);

void
nd_nat_wait(nd_nat_t *nat);

int
nd_nat_run(nd_nat_t *nat);

void
nat_put_cmd(nd_nat_t *nat, const char* kvtext);

#ifdef __cplusplus
}
#endif

#endif /// __ND_NAT_H_20180627__