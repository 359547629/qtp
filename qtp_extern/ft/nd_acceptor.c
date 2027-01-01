#include "nd_acceptor.h"

static void __destroy_acceptor(ft_acceptor_t *fa);
static int ND_THREAD_CALL_PRO __acceptor_thread(void *p);
static int __acceptor_thread_i(void *p);
static void __fa_notify_event(ft_acceptor_t *fa, int type, int msg, int err, void *task_kvlst);

static ND_INLINE int __fa_check_shutdown(ft_acceptor_t *fa)
{
	if (fa->th.shut_down) {
		if (fa->error == 0)
			fa->error = FT_ERR_SHUTDOWN;
	}
	return fa->th.shut_down;
}

static void __fa_notify_event(ft_acceptor_t *fa, int type, int msg, int err, void* task_kvlst)
{
	if (fa->on_event) {
		int error = err;
		if (err && fa->error)
			error = fa->error;
		fa->on_event(fa, type, msg, error, task_kvlst, NULL);
	}
}

ft_acceptor_t*
ft_acceptor_create(const char *param)
{
	ft_acceptor_t *fa;
	qtp_ins_config_t ins_config;
	qtp_addr_t local_addr;

	fa = (ft_acceptor_t*)nd_calloc(sizeof(ft_acceptor_t));
	if (!fa)
		return NULL;

	fa->ch_fd = QTP_ERR_FD;
	fa->listen_ep_fd = QTP_ERR_FD;

	fa->kvcfg = nd_kvlist_create(0);
	nd_kvlist_parser(fa->kvcfg, param, strlen(param));

	fa->listen_port = nd_kvlist_get_u32(fa->kvcfg, FT_KEYNAME_LISTEN_PORT, 0);

	/// init qtp
	memset(&ins_config, 0, sizeof(qtp_ins_config_t));
	ins_config.protocol = EQTP_PROTOCOL_IP;
	ins_config.bind = 1;
	ins_config.evld_model = EQTP_EVLD_MODEL_SELECT;
	fa->ins = qtpapi_ins_create(&ins_config);
	if (!fa->ins) {
		__destroy_acceptor(fa);
		return NULL;
	}

	if (qtpapi_make_ipaddr(&local_addr, NULL, fa->listen_port, 0) != 0) {
		__destroy_acceptor(fa);
		return NULL;
	}
	fa->ch_fd = qtpapi_ch_create(fa->ins, EQTP_CH_TYPE_UDP, &local_addr, NULL);
	if (QTP_ERR_FD == fa->ch_fd) {
		__destroy_acceptor(fa);
		return NULL;
	}

	if (fa->listen_port == 0) {
		ND_SOCKET fd; int fd_len = sizeof(ND_SOCKET);
		struct sockaddr_in so_addr;
		int len = sizeof(struct sockaddr_in);
		memset(&so_addr, 0, sizeof(struct sockaddr_in));
		qtpapi_ch_getopt(fa->ch_fd, EQTP_CH_OPT_NAME_OS_SOCKET, (void*)&fd, &fd_len);
		getsockname(fd, (struct sockaddr*)&so_addr, &len);
		fa->listen_port = ntohs(so_addr.sin_port);
	}

	fa->user_kvlist = nd_kvlist_create(0);

	fa->th.arg = fa;
	fa->th.fun_ptr = &__acceptor_thread;

	nd_thread_init(&fa->th);

	return fa;
}

void
ft_acceptor_destroy(ft_acceptor_t *fa)
{
	if (!fa) return;

	nd_thread_wait(&fa->th);

	__destroy_acceptor(fa);
}

int
ft_acceptor_run(ft_acceptor_t *fa)
{
	if (!fa) return -1;

	return nd_thread_create(&fa->th);
}

void
ft_acceptor_stop(ft_acceptor_t *fa)
{
	if (!fa) return;

	if (fa->stop == 0) {
		fa->stop = 1;
		if (QTP_ERR_FD != fa->listen_ep_fd) {
			qtpapi_ep_shutdown(fa->listen_ep_fd, 0);
		}
		nd_thread_shutdown(&fa->th);
	}
}

void
ft_acceptor_wait(ft_acceptor_t *fa)
{
	if (!fa) return;

	nd_thread_wait(&fa->th);
}

static void
__destroy_acceptor(ft_acceptor_t *fa)
{
	if (!fa) return;

	if (QTP_ERR_FD != fa->listen_ep_fd) {
		qtpapi_ep_close(fa->listen_ep_fd);
		fa->listen_ep_fd = QTP_ERR_FD;
	}

	if (QTP_ERR_FD != fa->ch_fd) {
		qtpapi_ch_close(fa->ch_fd);
		fa->ch_fd = QTP_ERR_FD;
	}

	nd_kvlist_destroy(fa->user_kvlist);
	nd_kvlist_destroy(fa->kvcfg);
	nd_thread_destroy(&fa->th);
	nd_free(fa);
}

static void __fa_set_socket_opt(ft_acceptor_t* fa, QTP_FD fd)
{
	int opt, optlen = sizeof(int);
	opt = nd_kvlist_get_u32(fa->kvcfg, FT_KEYNAME_QTP_MSS, 0);
	if (opt >= 32)
		qtpapi_ep_setopt(fd, EQTP_EP_OPT_NAME_MSS, &opt, optlen);
}

static int ND_THREAD_CALL_PRO __acceptor_thread(void *p)
{
	ft_acceptor_t *fa = (ft_acceptor_t*)p;
	int err = __acceptor_thread_i(p);
	__fa_notify_event(fa, FT_EVENT_TYPE_STATUS, FT_STATUS_QUIT, 0, NULL);
	return err;
}

static int __acceptor_thread_i(void *p)
{
	ft_acceptor_t *fa = (ft_acceptor_t*)p;

	if (0 != qtpapi_ep_listen(fa->listen_ep_fd)) {
		fa->error = FT_ERR_NET;
		return -1;
	}

	while (!__fa_check_shutdown(fa)) {
		QTP_FD fd;
		int ret = qtpapi_ep_accept(fa->listen_ep_fd, &fd, 300);
		if (ret == -1) {
			fa->error = FT_ERR_NET;
			return -1;
		}
		else if (ret == 0) {
			char buf[64];
			qtp_addr_t addr;
			int len = sizeof(qtp_addr_t);
			nd_kvlist_t *task_kvlst = nd_kvlist_create(0);

			qtpapi_ep_getopt(fd, EQTP_EP_OPT_NAME_REMOTE_ADDR, &addr, &len);
			qtpapi_ipaddr_to_str(buf, &addr);
			nd_kvlist_set(task_kvlst, "out_remote_addr", buf);
			nd_kvlist_set_u64(task_kvlst, "out_qtp_socket", (nd_uint64_t)fd);

			__fa_set_socket_opt(fa, fd);

			__fa_notify_event(fa, FT_EVENT_TYPE_STATUS, FT_STATUS_ACCEPT, 0, task_kvlst);
			nd_kvlist_destroy(task_kvlst);
		}
		else {
			/// time out, do nothing ...
		}
	}

	return 0;
}
