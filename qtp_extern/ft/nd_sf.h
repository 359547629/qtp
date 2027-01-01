#ifndef __ND_SF_H_20180525__
#define __ND_SF_H_20180525__

#include "nd_ft_util.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ft_sender_s ft_sender_t;
typedef void(*FS_ON_EVENT_CB)(void* fs, int type, int msg, int err, void* task_kvlst, void* user_kvlst);

struct ft_sender_s
{
	QTP_INS				ins;
	QTP_FD				ch_fd;
	QTP_FD				ep_fd;
	nd_aq_t				q;
	nd_thread_t			th;
	nd_kvlist_t			*kvcfg;
	nd_kvlist_t			*user_kvlist;
	volatile int		pause;
	FS_ON_EVENT_CB		on_event;
	void				*user_data;
	char				*snd_buf;
	char				*rcv_buf;
	int					file_block_size;
	int					send_pause_cmd;
	volatile int		error;
	volatile int		stop;
	/// 
	struct
	{
		void			*nat;
		volatile int	err;
		volatile int	choose_addr_valid;
		volatile struct sockaddr_in		choose_addr;
		volatile int	choose_addr_type;
		volatile ND_SOCKET	s;
	}nat_info;
};

typedef struct {
	nd_file_stat_t	st;
	ND_FILE			fd;
	nd_string_t		filename;
	nd_kvlist_t		*task_kvlst;
	nd_uint64_t		start_pos;
	nd_uint64_t		curr_pos;		/// 本次发送
	nd_uint64_t		update_inter_tm;
	struct
	{
		nd_uint64_t		start_ack_bytes;
		nd_uint64_t		total_send_bytes;
	}realtime_rate;
}send_file_info_t;

ft_sender_t*
ft_sender_create(const char *param);

int
ft_sender_run(ft_sender_t* fs);

int
ft_sender_add_task(ft_sender_t* fs, const char* kvtext);

void
ft_sender_stop(ft_sender_t* fs);

void
ft_sender_wait(ft_sender_t *fs);

void
ft_sender_destroy(ft_sender_t *fs);

int
ft_sender_set_opt(ft_sender_t *fs, const char* kvtext);

#ifdef __cplusplus
}
#endif

#endif /// __ND_SF_H_20180525__