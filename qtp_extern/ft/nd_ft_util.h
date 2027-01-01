#ifndef __ND_FT_UTIL_H_20180525__
#define __ND_FT_UTIL_H_20180525__

#include "nd_core.h"
#include "nd_aq.h"
#include "nd_kvlist.h"
#include "nd_file.h"
#include "nd_ft_common_def.h"
#include "nd_string.h"
#include "nd_socket.h"
#include "qtp_api.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FT_PROBUF_SIZE		(32*1024)
#define FT_PACKET_HEAD_LEN	8

typedef struct {
	char	*data;
	int		len;
}nd_buf_t;

/// packet
typedef struct {
	nd_uint8_t		cmd;
	nd_uint8_t		ret;
	nd_buf_t		kvtext;
	nd_buf_t		data;

	/// 
	int				only_wr_head;
}ft_packet_t;

/// total_len(4) + cmd(2) + kvtext_len(2) + kvtext(kvtext_len) + data(data_len)
static ND_INLINE int 
ft_packet_cdr_size(ft_packet_t *pkt)
{
	return FT_PACKET_HEAD_LEN + pkt->kvtext.len + pkt->data.len;
}

static ND_INLINE void 
ft_packet_zero(ft_packet_t *pkt)
{
	memset(pkt, 0, sizeof(ft_packet_t));
}

int
ft_packet_read(char *buf, int buf_len, ft_packet_t *pkt);

int
ft_packet_write(char *buf, int buf_len, ft_packet_t *pkt);

int
ft_get_addr_info(const char *host, const char *port, struct sockaddr *so_addr);

int
ft_parser_addr(const char* remote_addr, long *ip, int *port);

int
ft_parser_addr2(const char* remote_addr, struct sockaddr *so_addr);

void
ft_str_append_user_inet_field(nd_string_t *str, nd_kvlist_t *kvlist);

void
ft_md5_buf(const char *buf, int buf_len, char *md5);

char*
ft_inet_addr_to_str(char* buf, struct sockaddr *addr);

int
ft_inet_addr_to_str2(struct sockaddr *addr, char *ip, int *port);

typedef struct ft_addr_3parts_s
{
	struct sockaddr_in	addr;
	int					type;
	struct ft_addr_3parts_s *next;
}ft_addr_3parts_t;

/// return @lst size
ft_addr_3parts_t*
ft_parser_addr_3parts_list(const char* str);

void
ft_free_addr_3parts_list(ft_addr_3parts_t *lst);

#ifdef __cplusplus
}
#endif

#endif /// __ND_FT_UTIL_H_20180525__