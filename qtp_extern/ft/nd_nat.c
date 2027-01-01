#include "nd_nat.h"
#include "turn/protocol.h"

static int ND_THREAD_CALL_PRO __nat_thread(void *p);
static int __nat_thread_i(void *p);

static void __destroy_nat(nd_nat_t *nat);
static int __run_event_loop(nd_nat_t *nat, int msec);
static int __handle_recv(nd_nat_t *nat, nat_socket_t *sk);
static void __handle_turn_recv(nd_nat_t *nat);
static void __do_punch(nd_nat_t *nat);
static void __do_stun(nd_nat_t *nat);
static void __do_turn(nd_nat_t *nat);
static int __check_packet_type(nd_nat_t *nat, char *buf, int len);
static int __build_punch_packet_and_send(nd_nat_t *nat, int cmd, nat_socket_t *sk, nat_addr_t *addr, nd_kvlist_t *req);
static int __process_punch_packet(nd_nat_t *nat, nat_socket_t *sk, char *buf, int len, struct sockaddr_in *remote_addr);
static void __add_success_addr(nd_nat_t *nat, struct sockaddr_in *addr, int is_turn);
static void __choose_success_addr(nd_nat_t *nat);
static void __do_notify_local_addr(nd_nat_t *nat);

static nd_uint_t s_punch_inter_tm[] = { 100, 500, 1000, 500, 1000, 500, 1000, 1000, 2000};
#define PUNCH_INTER_TM_SIZE		(sizeof(s_punch_inter_tm) / sizeof(s_punch_inter_tm[0]))

static ND_INLINE int __nat_get_addr_type(struct sockaddr_in *addr, int is_turn)
{
	if (is_turn)
		return E_NAT_ADDR_TYPE_RELAYED;
	else {
		if (nd_is_inner_addr((struct sockaddr*)addr))
			return E_NAT_ADDR_TYPE_INNER;
		else
			return E_NAT_ADDR_TYPE_PUB;
	}
}

typedef enum
{
	E_NAT_PKT_TYPE_STUN = 1,
	E_NAT_PKT_TYPE_PUNCH,
}E_NAT_PKT_TYPE;

static void __notify_event(nd_nat_t *nat, int type, int msg, int err, void* task_kvlst)
{
	if (nat->on_event) {
		int error = err;
		if (err && nat->error)
			error = nat->error;
		nat->on_event(nat, type, msg, error, task_kvlst, nat->user_kvlist);
	}
}

static ND_INLINE nd_uint64_t __make_punch_token(nd_nat_t *nat)
{
	nat->punch_data.punch_token_base++;
	if (nat->punch_data.punch_token_base == 0)
		nat->punch_data.punch_token_base++;
	return nat->punch_data.punch_token_base;
}



static ND_INLINE int __nat_check_shutdown(nd_nat_t *nat)
{
	if (nat->th.shut_down) {
		if (nat->error == 0)
			nat->error = FT_ERR_SHUTDOWN;
	}
	return nat->th.shut_down;
}

nd_nat_t*
nd_nat_create(const char *param)
{
	nd_nat_t *nat;

	nat = (nd_nat_t*)nd_calloc(sizeof(nd_nat_t));
	if (!nat)
		return NULL;

	nd_queue_init(&nat->punch_data.addr_lst.queue);
	nd_mutex_init(&nat->punch_data.addr_mutex);

	nd_queue_init(&nat->success_addr_lst.queue);
	nd_mutex_init(&nat->success_addr_lst_mutex);

	nat->punch_data.punch_token_base = nd_get_ts();

	nat->kvcfg = nd_kvlist_create(0);
	nd_kvlist_parser(nat->kvcfg, param, strlen(param));
	nat->is_chooser = nd_kvlist_get_u32(nat->kvcfg, NAT_KEYNAME_IS_CHOOSER, 0);
	nat->auto_exchange_inner_addr = nd_kvlist_get_u32(nat->kvcfg, NAT_KEYNAME_AUTO_EXCHANGE_INNER_ADDR, 1);

	nat->user_kvlist = nd_kvlist_create(0);
	nat->sk.bind_port = nd_kvlist_get_u32(nat->kvcfg, NAT_KEYNAME_BIND_PORT, 0);
	nat->sk.fd = nd_udp_socket_create(nat->sk.bind_port);
	if (nat->sk.fd == ND_INVALID_SOCKET) {
		__destroy_nat(nat);
		return NULL;
	}

	if (nat->sk.bind_port == 0) {
		struct sockaddr_in so_addr;
		int len = sizeof(struct sockaddr_in);
		getsockname(nat->sk.fd, (struct sockaddr*)&so_addr, &len);
		nat->sk.bind_port = ntohs(so_addr.sin_port);
	}

	nd_kvlist_set_u32(nat->kvcfg, NAT_KEYNAME_OUT_BIND_PORT, nat->sk.bind_port);

	nd_socket_set_nonblocking(nat->sk.fd, 1);

	nat->max_tmo = nd_kvlist_get_u64(nat->kvcfg, NAT_KEYNAME_MAX_TOTAL_TMO, 20);
	nat->max_tmo *= 1000;
	if (nat->max_tmo < 2000) nat->max_tmo = 2000;

	nat->min_tmo = nd_kvlist_get_u64(nat->kvcfg, NAT_KEYNAME_MIN_TOTAL_TMO, 0);
	nat->min_tmo *= 1000;
	if (nat->min_tmo > nat->max_tmo)
		nat->min_tmo = nat->max_tmo;

	nat->start_tm = nd_get_ms();

	if (1 == nd_kvlist_get_u32(nat->kvcfg, NAT_KEYNAME_HAS_STUN, 0)) {
		/// stun 共用穿透的socket
		nat->stun = nd_stun_create(nat->kvcfg, nat->sk.fd);
		if (!nat->stun) {
			;
		}
		else {
			nat->stun->so_detach = 1;
		}
	}

	if (nat->is_chooser && 1 == nd_kvlist_get_u32(nat->kvcfg, NAT_KEYNAME_HAS_TURN, 0)) {
		/// turn 使用单独的socket
		nat->turn = nd_turn_create(nat->kvcfg, ND_INVALID_SOCKET);
		if (!nat->turn) {
			;
		}
	}

	nat->th.arg = nat;
	nat->th.fun_ptr = &__nat_thread;

	nd_thread_init(&nat->th);

	return nat;
}

void
nd_nat_destroy(nd_nat_t *nat)
{
	if (!nat) return;

	nd_thread_wait(&nat->th);
	__destroy_nat(nat);
}

int
nd_nat_run(nd_nat_t *nat)
{
	if (!nat) return -1;

	return nd_thread_create(&nat->th);
}

void
nd_nat_stop(nd_nat_t *nat)
{
	if (!nat) return;

	if (nat->stop == 0) {
		nat->stop = 1;
		nd_thread_shutdown(&nat->th);
	}
}

void
nd_nat_wait(nd_nat_t *nat)
{
	if (!nat) return;

	nd_thread_wait(&nat->th);
}

void
nat_put_cmd(nd_nat_t *nat, const char* kvtext)
{
	nd_kvlist_t *kvlst;
	const char *cmd;

	if (nat->th.shut_down)
		return;

	kvlst = nd_kvlist_create(0);
	if (!kvlst) {
		return;
	}

	nd_kvlist_parser(kvlst, kvtext, strlen(kvtext));
	cmd = nd_kvlist_get(kvlst, NAT_KEYNAME_CMD, "");
	if (strcmp(cmd, NAT_CMD_EXCHANGE_ADDR) == 0) {
		ft_addr_3parts_t *lst, *next;
		const char *addr_lst;

		addr_lst = nd_kvlist_get(kvlst, NAT_KEYNAME_3PARTS_ADDR_LIST, "");
		lst = ft_parser_addr_3parts_list(addr_lst);
		if (!lst) {
			nd_kvlist_destroy(kvlst);
			return;
		}

		next = lst;
		/// 将该地址加入punch列表	
		nd_mutex_lock(&nat->punch_data.addr_mutex);

		while (next) {
			int b = 0;
			if (!nd_queue_is_empty(&nat->punch_data.addr_lst.queue)) {
				nd_queue_t *q;
				nat_addr_list_t *it;
				nd_queue_for_each(q, &nat->punch_data.addr_lst.queue)
				{
					it = nd_queue_data(q, nat_addr_list_t, queue);
					if (0 == nd_addr_cmp(&it->addr.so_addr, &next->addr)) {
						b = 1;
						break;
					}
				}
			}
			if (!b) {
				nat_addr_list_t *new_addr = nd_calloc(sizeof(nat_addr_list_t));
				memcpy(&new_addr->addr.so_addr, &next->addr, sizeof(struct sockaddr_in));
				nd_queue_insert_tail(&nat->punch_data.addr_lst.queue, &new_addr->queue);
			}

			next = next->next;
		}

		nd_mutex_unlock(&nat->punch_data.addr_mutex);

		ft_free_addr_3parts_list(lst);
	}
	else if (strcmp(cmd, NAT_CMD_CHOOSE_ADDR) == 0) {
		if (nat->is_chooser == 0) {
			ft_addr_3parts_t *lst;
			const char *addr_lst;

			addr_lst = nd_kvlist_get(kvlst, NAT_KEYNAME_3PARTS_ADDR_LIST, "");
			lst = ft_parser_addr_3parts_list(addr_lst);
			if (!lst) {
				nd_kvlist_destroy(kvlst);
				return;
			}
			
			__add_success_addr(nat, (struct sockaddr_in*)&lst->addr, lst->type);	
			ft_free_addr_3parts_list(lst);
		}
	}

	nd_kvlist_destroy(kvlst);
}

static void
__destroy_nat(nd_nat_t *nat)
{
	nd_queue_t *q;
	success_addr_t *e;
	nat_addr_list_t *li;

	if (!nat) return;

	nd_kvlist_destroy(nat->user_kvlist);
	nd_kvlist_destroy(nat->kvcfg);
	nd_thread_destroy(&nat->th);

	if (nat->so_detach == 0 && nat->sk.fd != ND_INVALID_SOCKET) {
		nd_socket_close(nat->sk.fd);
		nat->sk.fd = ND_INVALID_SOCKET;
	}

	if (nat->stun) {
		nd_stun_destroy(nat->stun);
		nat->stun = NULL;
	}

	if (nat->turn) {
		nd_turn_destroy(nat->turn);
		nat->turn = NULL;
	}

	/// 
	nd_mutex_lock(&nat->success_addr_lst_mutex);
	while (!nd_queue_is_empty(&nat->success_addr_lst.queue)) {
		q = nd_queue_head(&nat->success_addr_lst.queue);
		e = nd_queue_data(q, success_addr_t, queue);
		nd_queue_remove(q);
		nd_free(e);
	}
	nd_mutex_unlock(&nat->success_addr_lst_mutex);
	nd_mutex_destroy(&nat->success_addr_lst_mutex);

	/// 
	nd_mutex_lock(&nat->punch_data.addr_mutex);
	while (!nd_queue_is_empty(&nat->punch_data.addr_lst.queue)) {
		q = nd_queue_head(&nat->punch_data.addr_lst.queue);
		li = nd_queue_data(q, nat_addr_list_t, queue);
		nd_queue_remove(q);
		nd_free(li);
	}
	nd_mutex_unlock(&nat->punch_data.addr_mutex);

	nd_mutex_destroy(&nat->punch_data.addr_mutex);
	nd_free(nat);
}

static int ND_THREAD_CALL_PRO __nat_thread(void *p)
{
	nd_nat_t *nat = (nd_nat_t*)p;
	int err = __nat_thread_i(p);

	/// 如果turn已经开通, 但是却没有选择使用turn, 最好及时通知turn server关闭该通道
	if (nat->turn
		&& nat->turn->status == E_TURN_STATUS_DATA_TRANS
		&& nat->choose_addr_type != E_NAT_ADDR_TYPE_RELAYED
		) {

		nd_turn_send_refresh_allocation(nat->turn, 0);
	}

	__notify_event(nat, NAT_EVENT_TYPE_STATUS, NAT_STATUS_QUIT, 0, NULL);
	return err;
}

static void __do_notify_local_addr(nd_nat_t *nat)
{
	struct sockaddr_in al[4];
	int n, i;

	if (0 == nat->auto_exchange_inner_addr)
		return;

	n = nd_get_local_addrlist(nat->sk.fd, nat->sk.bind_port, al, sizeof(al) / sizeof(al[0]));
	if (n == 0)
		return;
	else {
		nd_string_t str;
		char addr[32];
		int type;
		nd_kvlist_t *task_kvlst = nd_kvlist_create(0);
		nd_string_init2(&str, 256);
		for (i = 0; i < n; i++) {
			type = __nat_get_addr_type(&al[i], 0);
			ft_inet_addr_to_str(addr, (struct sockaddr*)&al[i]);
			if (i == 0)
				nd_string_append_fmt(&str, "%s:%d", addr, type);
			else
				nd_string_append_fmt(&str, "|%s:%d", addr, type);
		}
		nd_kvlist_set(task_kvlst, NAT_KEYNAME_3PARTS_ADDR_LIST, str.data);
		nd_kvlist_set(task_kvlst, NAT_KEYNAME_CMD, NAT_CMD_EXCHANGE_ADDR);
		nd_string_release(&str);

		__notify_event(nat, NAT_EVENT_TYPE_STATUS, NAT_STATUS_SEND_CMD, 0, task_kvlst);
		nd_kvlist_destroy(task_kvlst);
	}
}

static int __nat_thread_i(void *p)
{
	int err = 0;
	nd_nat_t *nat = (nd_nat_t*)p;
	nd_uint64_t curr;

	curr = nd_get_ms();

	__do_notify_local_addr(nat);

	while (!__nat_check_shutdown(nat)) {

		__run_event_loop(nat, 50);

		/// 这里检查是否已穿透完成
		__choose_success_addr(nat);
		if (nat->status == E_NAT_STATUS_END) {	
			break;
		}

		__do_punch(nat);
		__do_stun(nat);
		__do_turn(nat);
		
		if (nd_get_ms() - curr > nat->max_tmo) {
			nat->status = E_NAT_STATUS_END;
			__notify_event(nat, NAT_EVENT_TYPE_STATUS, NAT_STATUS_COMPLETED, FT_ERR_TMO, NULL);
			break;
		}
	}

	if (nat->status != E_NAT_STATUS_END) {
		nat->status = E_NAT_STATUS_END;
		__notify_event(nat, NAT_EVENT_TYPE_STATUS, NAT_STATUS_COMPLETED, FT_ERR_SHUTDOWN, NULL);
	}

	return 0;
}

static int __run_event_loop(nd_nat_t *nat, int msec)
{
	fd_set rd_set;
	struct timeval tv;
	int ready, valid, m, width;

	valid = 0;
	m = -1;
	memset(&rd_set, 0, sizeof(rd_set));

	tv.tv_sec = msec / 1000; 
	tv.tv_usec = (msec % 1000) * 1000;

	if (nat->sk.fd != ND_INVALID_SOCKET) {
		FD_SET(nat->sk.fd, &rd_set);
		valid = 1;
#ifndef __ND_WIN32__
		if (nat->sk.fd > m) {
			m = nat->sk.fd;
		}
#endif
	}

	if (nat->turn && nat->turn->s != ND_INVALID_SOCKET) {
		FD_SET(nat->turn->s, &rd_set);
		valid = 1;
#ifndef __ND_WIN32__
		if (nat->turn->s > m) {
			m = nat->turn->s;
		}
#endif
	}
	
	if (valid == 0) {
		nd_sleep(msec);
		return 0;
	}

#ifdef __ND_WIN32__
	width = 0;
#else
	if (m == -1) {
		nd_sleep(msec);
		return 0;
	}
	width = m + 1;
#endif

	ready = select(width, &rd_set, NULL, NULL, &tv);

	if (ready < 0) {
		nd_sleep(msec);
		return -1;
	}
	else if (ready == 0)
		return 0;
	else {
		if (FD_ISSET(nat->sk.fd, &rd_set))
			__handle_recv(nat, &nat->sk);
		if (nat->turn) {
			if (FD_ISSET(nat->turn->s, &rd_set)) {
				__handle_turn_recv(nat);
			}
		}
	}

	return 0;
}

static void __handle_turn_recv(nd_nat_t *nat)
{
	int len, addr_len;
	char buf[1500];
	struct sockaddr_in remote_addr;
	addr_len = sizeof(remote_addr);
	len = nd_recvfrom(nat->turn->s, buf, sizeof(buf), (struct sockaddr*)&remote_addr, &addr_len);
	if (len <= 0)
		return;

	if (nat->turn->status != E_TURN_STATUS_DATA_TRANS) {
		nd_turn_handle_recv_message(nat->turn, buf, len, NULL, NULL, NULL);
		if (nat->turn->status == E_TURN_STATUS_DATA_TRANS) {
			__add_success_addr(nat, (struct sockaddr_in*)&nat->turn->relayed_addr, E_NAT_ADDR_TYPE_RELAYED);
		}
	}
}

static int __handle_recv(nd_nat_t *nat, nat_socket_t *sk)
{
	int len, addr_len, pkt_type;
	char buf[1500];
	struct sockaddr_in remote_addr;
	addr_len = sizeof(remote_addr);

	len = nd_recvfrom(sk->fd, buf, sizeof(buf), (struct sockaddr*)&remote_addr, &addr_len);
	if (len <= 0)
		return -1;

	pkt_type = __check_packet_type(nat, buf, len);
	switch (pkt_type) {
	case E_NAT_PKT_TYPE_PUNCH:
	{
		__process_punch_packet(nat, sk, buf, len, &remote_addr);
	}
	break;
	case E_NAT_PKT_TYPE_STUN:
	{
		if (nat->stun) {
			if (nat->stun->status != E_STUN_STATUS_BIND_OK) {
				nd_stun_handle_recv_message(nat->stun, buf, len, (struct sockaddr*)&remote_addr);
				if (nat->stun->status == E_STUN_STATUS_BIND_OK) {
					char buf[128]; 
					int type;
					nd_kvlist_t *task_kvlst = nd_kvlist_create(0);

					type = __nat_get_addr_type((struct sockaddr_in*)&nat->stun->my_mapped_addr, 0);
					ft_inet_addr_to_str(buf, (struct sockaddr*)&nat->stun->my_mapped_addr);
					sprintf(buf + strlen(buf), ":%d", type);

					nd_kvlist_set(task_kvlst, NAT_KEYNAME_3PARTS_ADDR_LIST, buf);
					nd_kvlist_set(task_kvlst, NAT_KEYNAME_CMD, NAT_CMD_EXCHANGE_ADDR);

					__notify_event(nat, NAT_EVENT_TYPE_STATUS, NAT_STATUS_SEND_CMD, 0, task_kvlst);
					nd_kvlist_destroy(task_kvlst);
				}
			}
		}
	}
	break;
	default:
		break;
	}
	return 0;
}

static int __process_punch_packet(nd_nat_t *nat, nat_socket_t *sk, char *buf, int len, struct sockaddr_in *remote_addr)
{
	nd_uint64_t token;
	nat_addr_t	addr;
	nd_kvlist_t *kvlst;
	ft_packet_t rcv_pkt;
	int err = 0;

	ft_packet_zero(&rcv_pkt);

	if (-1 == ft_packet_read(buf, len, &rcv_pkt))
		return -1;

	if (rcv_pkt.kvtext.len == 0 || rcv_pkt.cmd < __ft_cmd_pad3 || rcv_pkt.cmd > __ft_cmd_pad4)
		return -1;

	kvlst = nd_kvlist_create(0);
	nd_kvlist_parser(kvlst, rcv_pkt.kvtext.data, rcv_pkt.kvtext.len);

	token = nd_kvlist_get_u64(kvlst, NAT_KEYNAME_PUNCH_TOKEN, 0);
	if (token == 0) {
		err = -1;
		goto do_end;
	}

	
	if (1) {
		const char* s1 = nd_kvlist_get(kvlst, NAT_KEYNAME_PEER_AUTH_MSG, "");
		const char* s2 = nd_kvlist_get(nat->kvcfg, NAT_KEYNAME_MY_AUTH_MSG, "");
		if (0 != strcmp(s1, s2)) {
			err = -1;
			goto do_end;
		}
	}

	if (1) {
		nat_addr_list_t* find = NULL;
		/// 将该地址加入punch列表	
		nd_mutex_lock(&nat->punch_data.addr_mutex);
		if (!nd_queue_is_empty(&nat->punch_data.addr_lst.queue)) {
			nd_queue_t *q;
			nat_addr_list_t *addr;
			nd_queue_for_each(q, &nat->punch_data.addr_lst.queue)
			{
				addr = nd_queue_data(q, nat_addr_list_t, queue);
				if (0 == nd_addr_cmp(&addr->addr.so_addr, remote_addr)) {
					find = addr;
					break;
				}
			}
		}
		if (!find) {
			find = nd_calloc(sizeof(nat_addr_list_t));
			memcpy(&find->addr.so_addr, remote_addr, sizeof(struct sockaddr_in));
			find->addr.token = __make_punch_token(nat);
			nd_queue_insert_tail(&nat->punch_data.addr_lst.queue, &find->queue);
		}
		memcpy(&addr, &find->addr, sizeof(addr));
		nd_mutex_unlock(&nat->punch_data.addr_mutex);
	}

	switch (rcv_pkt.cmd) {
	case NAT_CMD_PUNCH:
	{
		err = __build_punch_packet_and_send(nat, NAT_CMD_PUNCH_ACK, sk, &addr, kvlst);
	}
	break;
	case NAT_CMD_PUNCH_ACK:
	{
		if (token == addr.token && nat->is_chooser) {
			struct sockaddr_in punch_addr;
			const char *s = nd_kvlist_get(kvlst, NAT_KEYNAME_PUNCH_TO_ADDR, "");
			if (0 == ft_parser_addr2(s, (struct sockaddr*)&punch_addr)) {
				int type = __nat_get_addr_type(&punch_addr, 0);
				__add_success_addr(nat, &punch_addr, type);
			}
		}
	}
	break;
	default:
		err = -1;
		break;
	}

do_end:
	nd_kvlist_destroy(kvlst);
	return err;
}

static void __do_punch(nd_nat_t *nat)
{
	nd_uint64_t curr;
	int lst_cnt;
#define MAX_ADDR_SIZE	(16)
	nat_addr_t* addr_lst[MAX_ADDR_SIZE];

	if (nat->sk.fd == ND_INVALID_SOCKET)
		return;

	curr = nd_get_ms();
	lst_cnt = 0;
	nd_mutex_lock(&nat->punch_data.addr_mutex);
	if (!nd_queue_is_empty(&nat->punch_data.addr_lst.queue)) {
		nd_queue_t *q;
		nat_addr_list_t *addr;
		nd_queue_for_each(q, &nat->punch_data.addr_lst.queue)
		{
			addr = nd_queue_data(q, nat_addr_list_t, queue);
			if (addr->addr.last_tm == 0 || curr - addr->addr.last_tm > s_punch_inter_tm[addr->addr.inter_tm_idx]) {
				addr->addr.inter_tm_idx++;
				if (addr->addr.inter_tm_idx > PUNCH_INTER_TM_SIZE - 1)
					addr->addr.inter_tm_idx = PUNCH_INTER_TM_SIZE - 1;

				if (addr->addr.token == 0) {
					addr->addr.token = __make_punch_token(nat);
				}
				addr_lst[lst_cnt++] = &addr->addr;
				if (lst_cnt >= MAX_ADDR_SIZE)
					break;
			}
		}
	}
	nd_mutex_unlock(&nat->punch_data.addr_mutex);

	if (lst_cnt > 0) {
		int i;
		for (i = 0; i < lst_cnt; i++) {
			__build_punch_packet_and_send(nat, NAT_CMD_PUNCH, &nat->sk, addr_lst[i], NULL);
			addr_lst[i]->last_tm = nd_get_ms();
		}
	}
}

static int __build_punch_packet_and_send(nd_nat_t *nat, int cmd, nat_socket_t *sk, nat_addr_t *addr, nd_kvlist_t *req)
{
	char buf[1500];
	char addr_str[64];
	int r, pkt_len;
	nd_string_t str;
	ft_packet_t snd_pkt;

	nd_string_init(&str);
	nd_string_resize(&str, 1024);
	ft_packet_zero(&snd_pkt);

	ft_inet_addr_to_str(addr_str, (struct sockaddr*)&addr->so_addr);

	snd_pkt.cmd = cmd;

	if (req) {
		nd_string_format(&str,
			NAT_KEYNAME_PEER_AUTH_MSG":%s\r"
			NAT_KEYNAME_TIMESTAMP":%s\r"
			NAT_KEYNAME_PUNCH_TOKEN":%s\r"
			NAT_KEYNAME_PUNCH_TO_ADDR":%s\r",
			nd_kvlist_get(nat->kvcfg, NAT_KEYNAME_PEER_AUTH_MSG, ""),
			nd_kvlist_get(req, NAT_KEYNAME_TIMESTAMP, ""),
			nd_kvlist_get(req, NAT_KEYNAME_PUNCH_TOKEN, ""),
			addr_str
			);
	}
	else {
		nd_string_format(&str,
			NAT_KEYNAME_PEER_AUTH_MSG":%s\r"
			NAT_KEYNAME_TIMESTAMP":%llu\r"
			NAT_KEYNAME_PUNCH_TOKEN":%llu\r"
			NAT_KEYNAME_PUNCH_TO_ADDR":%s\r",
			nd_kvlist_get(nat->kvcfg, NAT_KEYNAME_PEER_AUTH_MSG, ""),
			nd_get_ms(),
			addr->token,
			addr_str
			);
	}
	
	
	snd_pkt.kvtext.data = str.data;
	snd_pkt.kvtext.len = str.len;

	pkt_len = ft_packet_cdr_size(&snd_pkt);
	r = ft_packet_write(buf, sizeof(buf), &snd_pkt);
	nd_string_release(&str);
	if (r != pkt_len)
		return -1;

	r = nd_sendto(sk->fd, buf, pkt_len, (struct sockaddr*)&addr->so_addr, sizeof(struct sockaddr_in));
	return r == pkt_len ? 0 : -1;
}

static int __check_packet_type(nd_nat_t *nat, char *buf, int len)
{
	if (0 == turn_message_check(buf, len))
		return E_NAT_PKT_TYPE_STUN;
	else
		return E_NAT_PKT_TYPE_PUNCH;
}

static void __do_stun(nd_nat_t *nat)
{
	if (!nat->stun)
		return;

	nd_stun_do_next_request(nat->stun);
}

static void __do_turn(nd_nat_t *nat)
{
	if (!nat->turn)
		return;

	nd_turn_do_next_request(nat->turn);
}

static void __add_success_addr(nd_nat_t *nat, struct sockaddr_in *addr, int type)
{
	success_addr_t *e, *new_e;

	nd_mutex_lock(&nat->success_addr_lst_mutex);

	/// 先检查该地址是否已存在
	if (!nd_queue_is_empty(&nat->success_addr_lst.queue)) {
		nd_queue_t *q;
		nd_queue_for_each(q, &nat->success_addr_lst.queue)
		{
			e = nd_queue_data(q, success_addr_t, queue);
			if (0 == nd_addr_cmp(&e->so_addr, addr)) {
				nd_mutex_unlock(&nat->success_addr_lst_mutex);
				return;
			}
		}
	}

	/// 创建新地址
	new_e = (success_addr_t*)nd_calloc(sizeof(success_addr_t));
	new_e->type = type;
	memcpy(&new_e->so_addr, addr, sizeof(struct sockaddr_in));

	/// 按照type升序插入
	if (!nd_queue_is_empty(&nat->success_addr_lst.queue)) {
		int b = 0;
		nd_queue_t *q;
		nd_queue_for_each(q, &nat->success_addr_lst.queue)
		{
			e = nd_queue_data(q, success_addr_t, queue);
			if (e->type > new_e->type) {
				nd_queue_insert_before(q, &new_e->queue);
				b = 1;
				break;
			}
		}
		if (!b)
			nd_queue_insert_tail(&nat->success_addr_lst.queue, &new_e->queue);
	}
	else {
		nd_queue_insert_tail(&nat->success_addr_lst.queue, &new_e->queue);
	}

	nd_mutex_unlock(&nat->success_addr_lst_mutex);
}

static void __choose_success_addr(nd_nat_t *nat)
{
	success_addr_t succ;
	int got = 0;

	nd_mutex_lock(&nat->success_addr_lst_mutex);

	if (!nd_queue_is_empty(&nat->success_addr_lst.queue)) {
		nd_queue_t *q;
		success_addr_t *e;
		q = nd_queue_head(&nat->success_addr_lst.queue);
		e = nd_queue_data(q, success_addr_t, queue);
		memcpy(&succ, e, sizeof(succ));
		got = 1;
	}

	nd_mutex_unlock(&nat->success_addr_lst_mutex);

	if (got) {
		char buf[128];
		if (nat->is_chooser) {
			if (succ.type == E_NAT_ADDR_TYPE_INNER || nd_get_ms() - nat->start_tm >= nat->min_tmo) {
				nd_kvlist_t *task_kvlst = nd_kvlist_create(0);
				/// 1. 选择地址
				ft_inet_addr_to_str(buf, (struct sockaddr*)&succ.so_addr);
				sprintf(buf + strlen(buf), ":%d", succ.type);

				nd_kvlist_set(task_kvlst, NAT_KEYNAME_3PARTS_ADDR_LIST, buf);
				nd_kvlist_set(task_kvlst, NAT_KEYNAME_CMD, NAT_CMD_CHOOSE_ADDR);
				__notify_event(nat, NAT_EVENT_TYPE_STATUS, NAT_STATUS_SEND_CMD, 0, task_kvlst);

				/// 2. 完成
				nd_kvlist_clear(task_kvlst);

				nd_kvlist_set(task_kvlst, NAT_KEYNAME_3PARTS_ADDR_LIST, buf);
				if (succ.type == E_NAT_ADDR_TYPE_RELAYED) {
					if (nat->turn) {
						nd_kvlist_set_u64(task_kvlst, NAT_KEYNAME_OUT_RAW_SOCKET, nat->turn->s);
						nat->turn->so_detach = 1;
					}
				}
				else {
					nd_kvlist_set_u64(task_kvlst, NAT_KEYNAME_OUT_RAW_SOCKET, nat->sk.fd);
					nat->so_detach = 1;
				}

				__notify_event(nat, NAT_EVENT_TYPE_STATUS, NAT_STATUS_COMPLETED, 0, task_kvlst);
				nd_kvlist_destroy(task_kvlst);

				nat->choose_addr_type = succ.type;
				nat->status = E_NAT_STATUS_END;
			}	
		}
		else {
			nd_kvlist_t *task_kvlst = nd_kvlist_create(0);

			ft_inet_addr_to_str(buf, (struct sockaddr*)&succ.so_addr);
			sprintf(buf + strlen(buf), ":%d", succ.type);

			nd_kvlist_set(task_kvlst, NAT_KEYNAME_3PARTS_ADDR_LIST, buf);
			nd_kvlist_set_u64(task_kvlst, NAT_KEYNAME_OUT_RAW_SOCKET, nat->sk.fd);
			nat->so_detach = 1;
			__notify_event(nat, NAT_EVENT_TYPE_STATUS, NAT_STATUS_COMPLETED, 0, task_kvlst);
			nd_kvlist_destroy(task_kvlst);

			nat->choose_addr_type = succ.type;
			nat->status = E_NAT_STATUS_END;
		}
	}
}