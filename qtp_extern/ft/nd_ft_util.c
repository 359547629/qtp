#include "nd_ft_util.h"
#include "nd_md5.h"

int
ft_packet_read(char *buf, int buf_len, ft_packet_t *pkt)
{
	int pos = 0;
	int total;

	if (buf_len < FT_PACKET_HEAD_LEN)
		return -1;

	total = ntohl(*((nd_uint32_t*)(buf + pos)));
	pos += 4;

	if (total != buf_len)
		return -1;

	pkt->cmd = *(buf + pos);
	pos ++;

	pkt->ret = *(buf + pos);
	pos ++;

	pkt->kvtext.len = ntohs(*((nd_uint16_t*)(buf + pos)));
	pos += 2;

	if (buf_len < FT_PACKET_HEAD_LEN + pkt->kvtext.len)
		return -1;

	if (pkt->kvtext.len > 0) {
		pkt->kvtext.data = buf + pos;
		pos += pkt->kvtext.len;
	}

	pkt->data.len = buf_len - FT_PACKET_HEAD_LEN - pkt->kvtext.len;
	if (pkt->data.len > 0) {
		pkt->data.data = buf + pos;
		pos += pkt->data.len;
	}

	return pos;
}

int
ft_packet_write(char *buf, int buf_len, ft_packet_t *pkt)
{
	int pos = 0;
	int total = ft_packet_cdr_size(pkt);

	if (buf_len < total)
		return -1;

	*((nd_uint32_t*)(buf + pos)) = htonl(total);
	pos += 4;

	*(buf + pos) = pkt->cmd;
	pos ++;

	*(buf + pos) = pkt->ret;
	pos ++;

	*((nd_uint16_t*)(buf + pos)) = htons(pkt->kvtext.len);
	pos += 2;

	if (pkt->only_wr_head)
		return pos;

	if (pkt->kvtext.len > 0) {
		memcpy(buf + pos, pkt->kvtext.data, pkt->kvtext.len);
		pos += pkt->kvtext.len;
	}

	if (pkt->data.len > 0) {
		memcpy(buf + pos, pkt->data.data, pkt->data.len);
		pos += pkt->data.len;
	}
	return pos;
}

int
ft_parser_addr(const char* remote_addr, long *ip, int *port)
{
	struct sockaddr_in addr;
	if (0 != ft_parser_addr2(remote_addr, (struct sockaddr*)&addr))
		return -1;

	*ip = ntohl(addr.sin_addr.s_addr);
	*port = ntohs(addr.sin_port);
	return 0;
}

int
ft_parser_addr2(const char* remote_addr, struct sockaddr *so_addr)
{
	char ip[64];
	const char* pos = remote_addr;
	const char *port = NULL;
	int i = 0, found = 0;

	ip[0] = 0;

	while (*pos && i < 63) {
		if (*pos == ':') {
			ip[i] = 0;
			if (*(++pos)) port = pos;

			found = 1;
			break;
		}
		else {
			ip[i++] = *(pos++);
		}
	}

	if (!found)
		return -1;
	if (ip[0] == 0 && !port)
		return -1;

	return ft_get_addr_info(ip, port, so_addr);
}

int
ft_get_addr_info(const char *host, const char *port, struct sockaddr *so_addr)
{
	so_addr->sa_family = AF_INET;

	if (!host || host[0] == 0) {
		((struct sockaddr_in*)so_addr)->sin_addr.s_addr = htonl(0);
		if (port)
			((struct sockaddr_in*)so_addr)->sin_port = htons(atoi(port));
		else
			((struct sockaddr_in*)so_addr)->sin_port = htons(0);

		return 0;
	}
	else {
		struct addrinfo hints;
		struct addrinfo *res;
		memset(&hints, 0, sizeof(struct addrinfo));
		hints.ai_family = AF_INET;
		hints.ai_socktype = SOCK_DGRAM;
#ifdef __ND_WIN32__
		hints.ai_protocol = IPPROTO_IPV4;
#endif
		hints.ai_flags = 0;

		res = NULL;
		if (getaddrinfo(host, port, &hints, &res) == -1 || !res) {
			return -1;
		}

		memcpy(so_addr, res->ai_addr, res->ai_addrlen);
		freeaddrinfo(res);
		return 0;
	}
}

ft_addr_3parts_t*
ft_parser_addr_3parts_list(const char* str)
{
	int status, i;
	nd_string_t ip, port, type;
	ft_addr_3parts_t *lst;

	lst = NULL;

	nd_string_init2(&ip, 32);
	nd_string_init2(&port, 32);
	nd_string_init2(&type, 32);

#define PA3_ST_FIND_IP		1
#define PA3_ST_FIND_PORT	2
#define PA3_ST_FIND_TYPE	3
#define PA3_ST_FIND_UNKNOWN	4

	status = PA3_ST_FIND_IP;

	for (i = 0; str[i]; i++) {
		switch (str[i]) {
		case ':':
		{
			if (status == PA3_ST_FIND_IP)
				status = PA3_ST_FIND_PORT;
			else if (status == PA3_ST_FIND_PORT)
				status = PA3_ST_FIND_TYPE;
			else if (status == PA3_ST_FIND_TYPE)
				status = PA3_ST_FIND_UNKNOWN;
		}
		break;
		case '|':
		{
			status = PA3_ST_FIND_IP;
			if (ip.len > 0 || port.len > 0) {
				ft_addr_3parts_t *p = nd_calloc(sizeof(ft_addr_3parts_t));
				if (-1 == ft_get_addr_info(ip.data, port.data, (struct sockaddr*)&p->addr)) {
					nd_free(p);
				}
				else {
					if (type.len > 0) p->type = atoi(type.data);
					p->next = lst;
					lst = p;
				}
			}
			nd_string_clear(&ip);
			nd_string_clear(&port);
			nd_string_clear(&type);
		}
		break;
		default:
		{
			if (status == PA3_ST_FIND_IP)
				nd_string_append_chr(&ip, str[i]);
			else if (status == PA3_ST_FIND_PORT)
				nd_string_append_chr(&port, str[i]);
			else if (status == PA3_ST_FIND_TYPE)
				nd_string_append_chr(&type, str[i]);
		}
		break;
		}
	}

	if (status != PA3_ST_FIND_PORT) {
		if (ip.len > 0 || port.len > 0) {
			ft_addr_3parts_t *p = nd_calloc(sizeof(ft_addr_3parts_t));
			if (-1 == ft_get_addr_info(ip.data, port.data, (struct sockaddr*)&p->addr)) {
				nd_free(p);
			}
			else {
				if (type.len > 0) p->type = atoi(type.data);
				p->next = lst;
				lst = p;
			}
		}
	}

	nd_string_release(&ip);
	nd_string_release(&port);
	nd_string_release(&type);

	return lst;
}

void
ft_free_addr_3parts_list(ft_addr_3parts_t *lst)
{
	ft_addr_3parts_t *next;
	while (lst) {
		next = lst->next;
		nd_free(lst);
		lst = next;
	}
}

void 
ft_str_append_user_inet_field(nd_string_t *str, nd_kvlist_t *kvlist)
{
	nd_queue_t *q;
	nd_kvpair_t* p;
	nd_size_t pre_len = strlen(FT_USER_INET_FIELD_PREFIX);

	nd_queue_for_each(q, &kvlist->head)
	{
		p = nd_queue_data(q, nd_kvpair_t, queue);
		if (p->k.len > pre_len && 0 == strncmp(p->k.data, FT_USER_INET_FIELD_PREFIX, pre_len)) {
			nd_string_append_fmt(str, "%s:%s\r", p->k.data, p->v.data);
		}
	}
}

void
ft_md5_buf(const char *buf, int buf_len, char *md5)
{
	unsigned char digest[16];
	md5_state_t md5state;
	int i;

	md5_init(&md5state);
	md5_append(&md5state, (const void*)buf, buf_len);
	md5_finish(&md5state, digest);

	for (i = 0; i < 16; i++) {
		sprintf((char*)(md5 + i * 2), "%02x", digest[i]);
	}
	md5[32] = '\0';
}

char* 
ft_inet_addr_to_str(char* buf, struct sockaddr *addr)
{
	nd_uint32_t ip = ((struct sockaddr_in*)addr)->sin_addr.s_addr;
	int port = ntohs(((struct sockaddr_in*)addr)->sin_port);
	nd_uint8_t* p = (nd_uint8_t*)(&ip);

	sprintf(buf, "%d.%d.%d.%d:%d",
		p[0], p[1], p[2], p[3],
		port);
	return buf;
}

int
ft_inet_addr_to_str2(struct sockaddr *addr, char *ip, int *port)
{
	nd_uint32_t ip_tmp = ((struct sockaddr_in*)addr)->sin_addr.s_addr;
	nd_uint8_t* p = (nd_uint8_t*)(&ip_tmp);
	*port = ntohs(((struct sockaddr_in*)addr)->sin_port);

	sprintf(ip, "%d.%d.%d.%d", p[0], p[1], p[2], p[3]);
	return 0;
}








