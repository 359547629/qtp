#ifndef __ND_TURN_H_20180627__
#define __ND_TURN_H_20180627__

#include "nd_nat_def.h"
#include "nd_ft_util.h"

#ifdef __cplusplus
extern "C" {
#endif


typedef enum {
	E_TURN_STATUS_ALLOC_ADDRESS_1 = 0,
	E_TURN_STATUS_ALLOC_ADDRESS_2,
	E_TURN_STATUS_CREATE_PERMISSION,
	E_TURN_STATUS_DATA_TRANS,
	E_TURN_STATUS_END,
}E_TURN_STATUS;

typedef struct
{
	ND_SOCKET		s;
	int				surpport_multi_peer;
	nd_string_t		user;
	nd_string_t		pwd;
	nd_uint8_t		auth_md5[16];

	nd_string_t		do_main;
	nd_string_t		software;

	nd_uint8_t		nonce[513];
	int				nonce_len;

	nd_uint8_t		trans_id[12];
	int				trans_id_valid;

	nd_uint_t		life_time;			/// msec
	nd_uint_t		life_time_begin;

	struct sockaddr_in serv_addr;
	int				serv_addr_len;

	struct sockaddr_in relayed_addr;
	int				relayed_addr_len;

	struct sockaddr_in peer_addr;
	int				peer_addr_len;

	struct sockaddr_in my_mapped_addr;
	int				my_mapped_addr_len;

	int				status;
	int				err;
	int				pre_header_len;
	int				so_detach;
	int				relay_protocol;
	int				family;
	nd_uint64_t		retry_tmo;
	nd_uint64_t		last_keeplive_tm;
	nd_uint64_t		keeplive_inter_tm;
	nd_uint64_t		last_snd_tm;
	nd_uint64_t		last_refrsh_tm;
	nd_uint64_t		refresh_inter_tm;
	nd_uint64_t		start_tm, delay_start_tmo;
	char			*snd_buf;
	char			*rcv_buf;

	/// 
	nd_mutex_t		ref_cnt_mutex;
	long			ref_cnt;
}nd_turn_t;

nd_turn_t* 
nd_turn_create(nd_kvlist_t *kvcfg, ND_SOCKET s);

void 
nd_turn_destroy(nd_turn_t *turn);

long
nd_turn_add_ref(nd_turn_t *turn);

long
nd_turn_dec_ref(nd_turn_t *turn);

void
nd_turn_do_next_request(nd_turn_t *turn);

int
nd_turn_send_alloc_address_request(nd_turn_t *turn, int has_nonce);

int
nd_turn_send_refresh_allocation(nd_turn_t *turn, int life_time);

/// handle xxx
int
nd_turn_handle_before_send(nd_turn_t *turn, char *buf, int buf_len, char **new_buf, int *new_buf_len, void *qtp_ei);

int
nd_turn_handle_after_recv(nd_turn_t *turn, char *buf, int buf_len, char** new_buf, int *new_buf_len, void *qtp_ei);

void
nd_turn_handle_before_close(nd_turn_t *turn, int s);

void
nd_turn_handle_refresh(nd_turn_t *turn, int s);

int
nd_turn_handle_recv_message(nd_turn_t *turn, char *buf, int buf_len, char** new_buf, int *new_buf_len, void *qtp_ei);


#ifdef __cplusplus
}
#endif

#endif /// __ND_TURN_H_20180627__