#include "nd_stun.h"
#include "turn/util_sys.h"
#include "turn/util_crypto.h"
#include "turn/util_net.h"
#include "turn/protocol.h"

static ND_INLINE int __stun_send_msg(nat_stun_t *stun, int total_len, const struct iovec* iov, int iovlen)
{
	stun->last_snd_tm = nd_get_ms();
	return turn_send_message(stun->s, (struct sockaddr*)&stun->stun_addr, sizeof(struct sockaddr_in), total_len, iov, iovlen);
}

nat_stun_t*
nd_stun_create(nd_kvlist_t *kvcfg, ND_SOCKET s)
{
	const char *str;
	nat_stun_t *stun = nd_calloc(sizeof(nat_stun_t));
	if (!stun)
		return NULL;

	str = nd_kvlist_get(kvcfg, NAT_KEYNAME_STUN_SERVER_ADDR, "");
	if (0 != ft_parser_addr2(str, (struct sockaddr*)&stun->stun_addr)) {
		nd_stun_destroy(stun);
		return NULL;
	}

	stun->s = s;
	stun->so_detach = 1;
	if (stun->s == ND_INVALID_SOCKET) {
		stun->so_detach = 0;
		stun->s = nd_udp_socket_create(0);
		if (stun->s == ND_INVALID_SOCKET) {
			nd_stun_destroy(stun);
			return NULL;
		}
		nd_socket_set_nonblocking(stun->s, 1);
	}

	stun->delay_start_tmo = nd_kvlist_get_u64(kvcfg, NAT_KEYNAME_STUN_DELAY_TMO, 0);
	stun->delay_start_tmo *= 1000;

	stun->retry_tmo = nd_kvlist_get_u64(kvcfg, NAT_KEYNAME_STUN_RETRY_TMO, 500);
	if (stun->retry_tmo < 100) stun->retry_tmo = 100;
	if (stun->retry_tmo > 5000) stun->retry_tmo = 5000;

	turn_generate_transaction_id(stun->trans_id);
	stun->status = E_STUN_STATUS_BIND;
	stun->start_tm = nd_get_ms();
	return stun;
}

void
nd_stun_destroy(nat_stun_t *stun)
{
	if (!stun)
		return;

	if (stun->so_detach == 0 && stun->s != ND_INVALID_SOCKET) {
		nd_socket_close(stun->s);
	}

	nd_free(stun);
}

void
nd_stun_do_next_request(nat_stun_t *stun)
{
	nd_uint64_t now = nd_get_ms();

	if (now - stun->start_tm < stun->delay_start_tmo)
		return;

	switch (stun->status)
	{
	case E_STUN_STATUS_BIND:
	{
		if (now - stun->last_snd_tm > stun->retry_tmo)
			nd_stun_send_bind_request(stun);
	}
	break;
	default:
		break;
	}
}

int
nd_stun_send_bind_request(nat_stun_t *stun)
{
	struct turn_msg_hdr* hdr = NULL;
	struct turn_attr_hdr* attr = NULL;
	struct iovec iov[16];
	size_t index = 0;
	ssize_t nb = -1;
	uint16_t tabu[16];
	size_t tabu_size = sizeof(tabu) / sizeof(uint16_t);

	/* Allocate request */
	hdr = turn_msg_binding_request_create(0, stun->trans_id, &iov[index]);
	index++;

	if (-1 == __stun_send_msg(stun, ntohs(hdr->turn_msg_len) + sizeof(struct turn_msg_hdr), iov, index)) {
		net_iovec_free_data(iov, index);
		return -1;
	}

	net_iovec_free_data(iov, index);

	return 0;
}

int
nd_stun_handle_recv_message(nat_stun_t *stun, char *buf, int buf_len, struct sockaddr* remote_addr)
{
	uint16_t tabu[1500];
	size_t tabu_size = sizeof(tabu) / sizeof(uint16_t);
	struct turn_message message;
	uint16_t hdr_msg_type, method;
	int ret_ok;

	if (turn_parse_message(buf, buf_len, &message, tabu, &tabu_size) == -1) {
		return -1;
	}

	hdr_msg_type = htons(message.msg->turn_msg_type);
	method = STUN_GET_METHOD(hdr_msg_type);
	ret_ok = (!STUN_IS_ERROR_RESP(hdr_msg_type));

	switch (stun->status)
	{
	case E_STUN_STATUS_BIND:
	{
		if (method != STUN_METHOD_BINDING ||
			0 != memcmp(message.msg->turn_msg_id, stun->trans_id, 12)) {
			return 0;
		}

		if (ret_ok && message.xor_mapped_addr) {
			int len = 0;
			turn_xor_addr_decode(message.xor_mapped_addr->turn_attr_address1, ntohs(message.xor_mapped_addr->turn_attr_len) - 4, ntohs(message.xor_mapped_addr->turn_attr_port),
				message.msg->turn_msg_id, (struct sockaddr*)&stun->my_mapped_addr, &len);

			stun->status = E_STUN_STATUS_BIND_OK;
		}
	}
	break;
	default:
	break;
	}

	return 0;
}