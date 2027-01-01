#ifndef __ND_FT_ACCEPTOR_H_20180606__
#define __ND_FT_ACCEPTOR_H_20180606__

#include "nd_ft_util.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void(*FT_ACCEPTOR_ON_EVENT_CB)(void* acceptor, int type, int msg, int err, void *task_kvlst, void *user_kvlst);

typedef struct 
{
	QTP_INS				ins;
	QTP_FD				ch_fd;
	QTP_FD				listen_ep_fd;
	nd_thread_t			th;
	nd_kvlist_t			*kvcfg;
	nd_kvlist_t			*user_kvlist;
	void				*user_data;
	FT_ACCEPTOR_ON_EVENT_CB	on_event;
	int					listen_port;
	int					stop;
	int					error;
}ft_acceptor_t;

ft_acceptor_t*
ft_acceptor_create(const char *param);

void
ft_acceptor_destroy(ft_acceptor_t *fa);

void
ft_acceptor_stop(ft_acceptor_t *fa);

void
ft_acceptor_wait(ft_acceptor_t *fa);

int
ft_acceptor_run(ft_acceptor_t* fa);

#ifdef __cplusplus
}
#endif

#endif /// __ND_FT_ACCEPTOR_H_20180606__