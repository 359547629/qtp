#include "nd_turn.h"

#include "turn/util_sys.h"
#include "turn/util_crypto.h"
#include "turn/util_net.h"
#include "turn/protocol.h"

#define ND_TURN_MAX_QTP_BUF_SIZE		(1500 * 2)

static ND_INLINE void __generate_transaction_id(nd_turn_t *turn)
{
	if (!turn->trans_id_valid) {
		turn_generate_transaction_id(turn->trans_id);
		turn->trans_id_valid = 1;
	}
}

static ND_INLINE int __turn_send_msg(nd_turn_t *turn, int total_len, const struct iovec* iov, int iovlen)
{
	turn->last_snd_tm = nd_get_ms();
	turn->last_keeplive_tm = turn->last_snd_tm;
	return turn_send_message(turn->s, (struct sockaddr*)&turn->serv_addr, turn->serv_addr_len, total_len, iov, iovlen);
}


nd_turn_t*
nd_turn_create(nd_kvlist_t *kvcfg, ND_SOCKET s)
{
	nd_turn_t *turn = nd_calloc(sizeof(nd_turn_t));
	if (!turn)
		return NULL;

	nd_mutex_init(&turn->ref_cnt_mutex);

	nd_mutex_lock(&turn->ref_cnt_mutex);
	turn->ref_cnt = 1;
	nd_mutex_unlock(&turn->ref_cnt_mutex);

	nd_string_init(&turn->user);
	nd_string_init(&turn->pwd);
	nd_string_init(&turn->do_main);
	nd_string_init(&turn->software);

	turn->snd_buf = nd_alloc(ND_TURN_MAX_QTP_BUF_SIZE);
	turn->rcv_buf = nd_alloc(ND_TURN_MAX_QTP_BUF_SIZE);
	if (!turn->snd_buf || !turn->rcv_buf) {
		nd_turn_destroy(turn);
		return NULL;
	}

	{
		const char *turn_addr = nd_kvlist_get(kvcfg, NAT_KEYNAME_TURN_SERVER_ADDR, "");
		if (0 != ft_parser_addr2(turn_addr, (struct sockaddr*)&turn->serv_addr)) {
			nd_turn_destroy(turn);
			return NULL;
		}
		turn->serv_addr_len = sizeof(struct sockaddr_in);
	}

	turn->s = s;
	turn->so_detach = 1;
	if (turn->s == ND_INVALID_SOCKET) {
		turn->so_detach = 0;
		turn->s = nd_udp_socket_create(0);
		if (turn->s == ND_INVALID_SOCKET) {
			nd_turn_destroy(turn);
			return NULL;
		}
		nd_socket_set_nonblocking(turn->s, 1);
	}

	turn->delay_start_tmo = nd_kvlist_get_u64(kvcfg, NAT_KEYNAME_TURN_DELAY_TMO, 0);
	turn->delay_start_tmo *= 1000;

	turn->retry_tmo = nd_kvlist_get_u64(kvcfg, NAT_KEYNAME_TURN_RETRY_TMO, 1000);
	if (turn->retry_tmo < 100) turn->retry_tmo = 100;
	if (turn->retry_tmo > 10000) turn->retry_tmo = 10000;

	nd_string_assign(&turn->do_main, nd_kvlist_get(kvcfg, NAT_KEYNAME_TURN_DOMAIN, "mydomain.com"), ND_STRING_NOLEN);
	nd_string_assign(&turn->software, nd_kvlist_get(kvcfg, NAT_KEYNAME_TURN_SOFTWARE, "my_turn_client 1.0"), ND_STRING_NOLEN);
	nd_string_assign(&turn->user, nd_kvlist_get(kvcfg, NAT_KEYNAME_TURN_USERNAME, "u1"), ND_STRING_NOLEN);
	nd_string_assign(&turn->pwd, nd_kvlist_get(kvcfg, NAT_KEYNAME_TURN_PASSWORD, "p1"), ND_STRING_NOLEN);

	{
		char buf[512];
		buf[0] = 0;
#ifdef WIN32
		_snprintf(buf, sizeof(buf) - 1, "%s:%s:%s", turn->user.data, turn->do_main.data, turn->pwd.data);
#else
		snprintf(buf, sizeof(buf) - 1, "%s:%s:%s", turn->user.data, turn->do_main.data, turn->pwd.data);
#endif
		buf[sizeof(buf) - 1] = 0;

		crypto_md5_generate(turn->auth_md5, (unsigned char*)buf, strlen(buf));
	}

	turn->life_time = 120;

	turn->status = E_TURN_STATUS_ALLOC_ADDRESS_1;
	turn->keeplive_inter_tm = 10 * 1000;
	turn->refresh_inter_tm = 30 * 1000;
	turn->pre_header_len = QTP_TURN_PREHEADER_LEN;
	turn->surpport_multi_peer = 1;
	turn->relay_protocol = IPPROTO_UDP;
	turn->family = STUN_ATTR_FAMILY_IPV4;

	turn->start_tm = nd_get_ms();

	return turn;
}

long
nd_turn_add_ref(nd_turn_t *turn)
{
	long ref = 0;
	if (turn) {
		nd_mutex_lock(&turn->ref_cnt_mutex);
		ref = ++turn->ref_cnt;
		nd_mutex_unlock(&turn->ref_cnt_mutex);
	}
	return ref;
}

long
nd_turn_dec_ref(nd_turn_t *turn)
{
	long ref = 0;
	if (turn) {
		nd_mutex_lock(&turn->ref_cnt_mutex);
		ref = --turn->ref_cnt;
		nd_mutex_unlock(&turn->ref_cnt_mutex);
	}
	return ref;
}


void 
nd_turn_destroy(nd_turn_t *turn)
{
	if (!turn)
		return;

	if (0 == nd_turn_dec_ref(turn)) {
		nd_string_release(&turn->user);
		nd_string_release(&turn->pwd);
		nd_string_release(&turn->do_main);
		nd_string_release(&turn->software);

		if (turn->so_detach == 0 && turn->s != ND_INVALID_SOCKET) {
			nd_socket_close(turn->s);
		}

		nd_free(turn->snd_buf);
		nd_free(turn->rcv_buf);
		nd_mutex_destroy(&turn->ref_cnt_mutex);
		nd_free(turn);
	}
}

void
nd_turn_do_next_request(nd_turn_t *turn)
{
	nd_uint64_t now = nd_get_ms();

	if (now - turn->start_tm < turn->delay_start_tmo)
		return;

	switch (turn->status)
	{
	case E_TURN_STATUS_ALLOC_ADDRESS_1:
	{
		if (now - turn->last_snd_tm > turn->retry_tmo)
			nd_turn_send_alloc_address_request(turn, 0);
	}
	break;
	case E_TURN_STATUS_ALLOC_ADDRESS_2:
	{
		if (now - turn->last_snd_tm > turn->retry_tmo)
			nd_turn_send_alloc_address_request(turn, 1);
	}
	break;
	default:
		break;
	}
}

int 
nd_turn_send_alloc_address_request(nd_turn_t *turn, int has_nonce)
{
	struct turn_msg_hdr* hdr = NULL;
	struct turn_attr_hdr* attr = NULL;
	struct iovec iov[16];
	size_t index = 0;
	ssize_t nb = -1;
	uint16_t tabu[16];
	size_t tabu_size = sizeof(tabu) / sizeof(uint16_t);

	if (turn->user.len == 0 || turn->do_main.len == 0) {
		return -1;
	}

	if (has_nonce && turn->nonce_len == 0) {
		net_iovec_free_data(iov, index);
		return -1;
	}

	__generate_transaction_id(turn);

	/* Allocate request */
	hdr = turn_msg_allocate_request_create(0, turn->trans_id, &iov[index]);
	index++;

	if (has_nonce)
	{
		/* NONCE */
		attr = turn_attr_nonce_create(turn->nonce, turn->nonce_len, &iov[index]);
		hdr->turn_msg_len += iov[index].iov_len;
		index++;

		/* REALM */
		attr = turn_attr_realm_create(turn->do_main.data, turn->do_main.len, &iov[index]);
		hdr->turn_msg_len += iov[index].iov_len;
		index++;

		/* USERNAME */
		attr = turn_attr_username_create(turn->user.data, turn->user.len, &iov[index]);
		hdr->turn_msg_len += iov[index].iov_len;
		index++;

		/* LIFETIME */
		attr = turn_attr_lifetime_create(turn->life_time, &iov[index]);
		hdr->turn_msg_len += iov[index].iov_len;
		index++;

		/* SOFTWARE */
		attr = turn_attr_software_create(turn->software.data, turn->software.len, &iov[index]);
		hdr->turn_msg_len += iov[index].iov_len;
		index++;

		/* REQUESTED-TRANSPORT */
		attr = turn_attr_requested_transport_create(turn->relay_protocol, &iov[index]);
		hdr->turn_msg_len += iov[index].iov_len;
		index++;

		/* REQUESTED-ADDRESS-FAMILY */
		attr = turn_attr_requested_address_family_create(turn->family, &iov[index]);
		hdr->turn_msg_len += iov[index].iov_len;
		index++;

		if (turn_add_message_integrity(iov, &index, turn->auth_md5, 16, 1) == -1)
		{
			/* MESSAGE-INTEGRITY option has to be in message, so
			* deallocate ressources and return
			*/
			net_iovec_free_data(iov, index);
			return -1;
		}
	}

	if (__turn_send_msg(turn, ntohs(hdr->turn_msg_len) + sizeof(struct turn_msg_hdr), iov, index) == -1) {
		net_iovec_free_data(iov, index);
		return -1;
	}

	net_iovec_free_data(iov, index);

	return 0;
}

int 
nd_turn_send_refresh_allocation(nd_turn_t *turn, int life_time)
{
	struct turn_msg_hdr* hdr = NULL;
	struct turn_attr_hdr* attr = NULL;
	struct iovec iov[16];
	size_t index = 0;

	__generate_transaction_id(turn);

	/* Refresh request */
	hdr = turn_msg_refresh_request_create(0, turn->trans_id, &iov[index]);
	index++;

	/* NONCE */
	attr = turn_attr_nonce_create(turn->nonce, turn->nonce_len, &iov[index]);
	hdr->turn_msg_len += iov[index].iov_len;
	index++;

	/* REALM */
	attr = turn_attr_realm_create(turn->do_main.data, turn->do_main.len, &iov[index]);
	hdr->turn_msg_len += iov[index].iov_len;
	index++;

	/* USERNAME */
	attr = turn_attr_username_create(turn->user.data, turn->user.len, &iov[index]);
	hdr->turn_msg_len += iov[index].iov_len;
	index++;

	/* LIFETIME */
	attr = turn_attr_lifetime_create(life_time, &iov[index]);
	hdr->turn_msg_len += iov[index].iov_len;
	index++;

	/* SOFTWARE */
	attr = turn_attr_software_create(turn->software.data, turn->software.len, &iov[index]);
	hdr->turn_msg_len += iov[index].iov_len;
	index++;

	if (turn_add_message_integrity(iov, &index, turn->auth_md5, 16, 1) == -1)
	{
		/* MESSAGE-INTEGRITY option has to be in message, so
		* deallocate ressources and return
		*/
		net_iovec_free_data(iov, index);
		return -1;
	}

	if (__turn_send_msg(turn, ntohs(hdr->turn_msg_len) + sizeof(struct turn_msg_hdr), iov, index) == -1)
	{
		net_iovec_free_data(iov, index);
		return -1;
	}

	net_iovec_free_data(iov, index);

	return 0;
}

int
nd_turn_handle_before_send(nd_turn_t *turn, char *buf, int buf_len, char **new_buf, int *new_buf_len, void *qtp_ei)
{
	struct turn_msg_hdr* hdr = NULL;
	struct turn_attr_hdr* attr = NULL;
	struct iovec iov[16];
	size_t index = 0;

	__generate_transaction_id(turn);

	/* Send indication */
	hdr = turn_msg_send_indication_create(0, turn->trans_id, &iov[index]);
	index++;

	/* NONCE */
	attr = turn_attr_nonce_create(turn->nonce, turn->nonce_len, &iov[index]);
	hdr->turn_msg_len += iov[index].iov_len;
	index++;

	/* REALM */
	attr = turn_attr_realm_create(turn->do_main.data, turn->do_main.len, &iov[index]);
	hdr->turn_msg_len += iov[index].iov_len;
	index++;

	/* USERNAME */
	attr = turn_attr_username_create(turn->user.data, turn->user.len, &iov[index]);
	hdr->turn_msg_len += iov[index].iov_len;
	index++;

	/* SOFTWARE */
	attr = turn_attr_software_create(turn->software.data, turn->software.len, &iov[index]);
	hdr->turn_msg_len += iov[index].iov_len;
	index++;

	/* DATA */
	attr = turn_attr_data_create(buf, buf_len, &iov[index]);
	hdr->turn_msg_len += iov[index].iov_len;
	index++;

	/* XOR-PEER-ADDRESS */
	if (turn->peer_addr_len) {
		attr = turn_attr_xor_peer_address_create((struct sockaddr*)&turn->peer_addr, STUN_MAGIC_COOKIE, turn->trans_id, &iov[index]);
		hdr->turn_msg_len += iov[index].iov_len;
		index++;
	}

	if (turn_add_message_integrity(iov, &index, turn->auth_md5, 16, 1) == -1)
	{
		/* MESSAGE-INTEGRITY option has to be in message, so
		* deallocate ressources and return
		*/
		net_iovec_free_data(iov, index);
		return -1;
	}

	if (1) {
		int i, pos = 0, max_len;
		max_len = turn->pre_header_len + buf_len;

		for (i = 0; i < index; i++) {
			if (pos + iov[i].iov_len > max_len) {
				net_iovec_free_data(iov, index);
				return -1;
			}
			if (iov[i].iov_len && iov[i].iov_base) {
				memcpy(turn->snd_buf + pos, iov[i].iov_base, iov[i].iov_len);
				pos += iov[i].iov_len;
			}
		}

		*new_buf_len = pos;
		*new_buf = turn->snd_buf;
		net_iovec_free_data(iov, index);

		turn->last_keeplive_tm = nd_get_ms();
		return 0;
	}

	return -1;
}

int
nd_turn_handle_after_recv(nd_turn_t *turn, char *buf, int buf_len, char** new_buf, int *new_buf_len, void *qtp_ei)
{
	return nd_turn_handle_recv_message(turn, buf, buf_len, new_buf, new_buf_len, qtp_ei);
}

void
nd_turn_handle_before_close(nd_turn_t *turn, int s)
{
	if (-1 == s) {
		return;
	}

	if (turn->status >= E_TURN_STATUS_CREATE_PERMISSION) {
		nd_turn_send_refresh_allocation(turn, 0);
	}
}

void
nd_turn_handle_refresh(nd_turn_t *turn, int s)
{
	if (-1 == s) {
		return;
	}

	if (turn->status >= E_TURN_STATUS_CREATE_PERMISSION && turn->status < E_TURN_STATUS_END) {

		nd_uint64_t now = nd_get_ms();

		if (now - turn->last_refrsh_tm > turn->refresh_inter_tm ||
			now - turn->last_keeplive_tm > turn->keeplive_inter_tm) {

			nd_turn_send_refresh_allocation(turn, turn->life_time);
			turn->last_refrsh_tm = now;
			turn->last_keeplive_tm = now;
		}
	}
}

int
nd_turn_handle_recv_message(nd_turn_t *turn, char *buf, int buf_len, char** new_buf, int *new_buf_len, void *qtp_ei)
{
	uint16_t tabu[1500];
	size_t tabu_size = sizeof(tabu) / sizeof(uint16_t);
	struct turn_message message;
	uint16_t hdr_msg_type, method;
	int ret_ok;

	if (turn_parse_message(buf, buf_len, &message, tabu, &tabu_size) == -1) {
		if (new_buf) *new_buf = buf;
		if (new_buf_len) *new_buf_len = buf_len;
		return 0;
	}

	hdr_msg_type = htons(message.msg->turn_msg_type);
	method = STUN_GET_METHOD(hdr_msg_type);
	ret_ok = (!STUN_IS_ERROR_RESP(hdr_msg_type));

	if (method == TURN_METHOD_REFRESH) {
	}

	if (method == TURN_METHOD_DATA) {

		if (message.peer_addr[0]
			&& turn->peer_addr_len == 0) /// 如果有未知程序连到turn的中继端口发数据? 因此,peer_addr一旦确定就不允许变动
		{
			turn_xor_addr_decode(message.peer_addr[0]->turn_attr_address,
				ntohs(message.peer_addr[0]->turn_attr_len) - 4,
				ntohs(message.peer_addr[0]->turn_attr_port),
				message.msg->turn_msg_id,
				(struct sockaddr*)&turn->peer_addr,
				&turn->peer_addr_len);
		}
	}

	switch (turn->status)
	{
	case E_TURN_STATUS_ALLOC_ADDRESS_1:
	{
		if (method != TURN_METHOD_ALLOCATE ||
			0 != memcmp(message.msg->turn_msg_id, turn->trans_id, 12)) {
			return -2;
		}

		if (1)
		{
			if (!message.nonce || ntohs(message.nonce->turn_attr_len) >= sizeof(turn->nonce) / sizeof(turn->nonce[0]))
				return -2;

			memcpy(turn->nonce, message.nonce->turn_attr_nonce1, ntohs(message.nonce->turn_attr_len));
			turn->nonce[ntohs(message.nonce->turn_attr_len)] = 0;
			turn->nonce_len = ntohs(message.nonce->turn_attr_len);
		}

		if (turn->nonce_len) {
			turn->status = E_TURN_STATUS_ALLOC_ADDRESS_2;
			turn->last_snd_tm = 0;
		}
	}
	break;
	case E_TURN_STATUS_ALLOC_ADDRESS_2:
	{
		if (method != TURN_METHOD_ALLOCATE ||
			0 != memcmp(message.msg->turn_msg_id, turn->trans_id, 12)) {
			return -2;
		}

		if (turn->nonce_len == 0) {
			turn->status = E_TURN_STATUS_END;
			turn->err = -1;
			return -2;
		}

		if (ret_ok) {
			turn->last_snd_tm = 0;

			turn->status = E_TURN_STATUS_DATA_TRANS;

			turn_xor_addr_decode(message.xor_mapped_addr->turn_attr_address1, ntohs(message.xor_mapped_addr->turn_attr_len) - 4, ntohs(message.xor_mapped_addr->turn_attr_port),
				message.msg->turn_msg_id, (struct sockaddr*)&turn->my_mapped_addr, &turn->my_mapped_addr_len);

			turn_xor_addr_decode(message.relayed_addr->turn_attr_address1, ntohs(message.relayed_addr->turn_attr_len) - 4, ntohs(message.relayed_addr->turn_attr_port),
				message.msg->turn_msg_id, (struct sockaddr*)&turn->relayed_addr, &turn->relayed_addr_len);
		}
	}
	break;
	case E_TURN_STATUS_DATA_TRANS:
	{
		if (message.data) {
			if (new_buf) *new_buf = (char*)message.data->turn_attr_data1;
			if (new_buf_len) *new_buf_len = ntohs(message.data->turn_attr_len);
			return 0;
		}
	}
	break;
	default:
	{
		if (message.data) {
			if (new_buf) *new_buf = (char*)message.data->turn_attr_data1;
			if (new_buf_len) *new_buf_len = ntohs(message.data->turn_attr_len);
			return 0;
		}
	}
	break;
	}

	return -2;
}