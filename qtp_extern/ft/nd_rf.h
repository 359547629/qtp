#ifndef __ND_RF_H_20180525__
#define __ND_RF_H_20180525__

#include "nd_ft_util.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ft_recver_s ft_recver_t;
typedef void(*FR_ON_EVENT_CB)(void *fr, int type, int msg, int err, void *task_kvlst, void *user_kvlst);

struct ft_recver_s
{
	QTP_INS				ins;
	QTP_FD				ch_fd;
	QTP_FD				listen_ep_fd;
	QTP_FD				ep_fd;
	nd_thread_t			th;
	nd_kvlist_t			*kvcfg;
	nd_kvlist_t			*user_kvlist;
	volatile int		listen_port;
	volatile int		error;
	volatile int		pause;
	FR_ON_EVENT_CB		on_event;
	void				*user_data;
	char				*snd_buf;
	char				*rcv_buf;
	volatile int		stop;
	int					what_if_file_exists;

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
	nd_uint64_t		total_size;
	ND_FILE			fd;
	nd_string_t		filename;
	nd_string_t		tmp_filename;
	nd_kvlist_t		*task_kvlst;
	nd_uint64_t		start_pos;
	nd_uint64_t		curr_pos;
	int				enable_breakpoint;
}recv_file_info_t;

ft_recver_t*
ft_recver_create(const char *param);

int
ft_recver_run(ft_recver_t* fr);

void 
ft_recver_destroy(ft_recver_t* fr);

void
ft_recver_stop(ft_recver_t* fs);

void
ft_recver_wait(ft_recver_t *fr);

#ifdef __cplusplus
}
#endif

#endif /// __ND_RF_H_20180525__