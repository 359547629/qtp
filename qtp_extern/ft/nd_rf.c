#include "nd_rf.h"
#include "nd_nat_api.h"

static void __destroy_recver(ft_recver_t *fr);
static int ND_THREAD_CALL_PRO __recver_thread(void *p);
static int __recver_thread_i(void *p);
static void __fr_notify_event(ft_recver_t *fr, int type, int msg, int err, void *kvlst);
static int __fr_qtp_accept(ft_recver_t *fr);
static int __fr_send_packet(ft_recver_t *fr, ft_packet_t *pkt);
static int __fr_qtp_recv_n(ft_recver_t *fr, char *buf, int buf_len);
static int __fr_recv_packet(ft_recver_t *fr, ft_packet_t *pkt);
static int __fr_auth(ft_recver_t *fr);
static int __fr_pre_process_task(ft_recver_t *fr, ft_packet_t *pkt, nd_kvlist_t *kvlist);
static int __do_recvfile(ft_recver_t *fr, ft_packet_t *pkt, nd_kvlist_t *task_kvlst);
static int __recvfile(ft_recver_t *fr, recv_file_info_t *ri);
static int __fr_file_init_ack(ft_recver_t *fr, recv_file_info_t *ri);
static int __do_taskqueue_completed(ft_recver_t *fr, ft_packet_t *pkt, nd_kvlist_t *kvlist);
static int __do_mkdir(ft_recver_t *fr, ft_packet_t *pkt, nd_kvlist_t *kvlist);
static void __on_nat_event_cb(void* nat, int type, int msg, int err, void *task_kvlst, void *user_kvlst);

int ND_CALL_PRO handle_after_recv(QTP_FD ch_fd, char *buf, int buf_len, char **new_buf, int *new_buf_len, qtp_ch_cb_param_t *param);
int ND_CALL_PRO handle_before_send(QTP_FD ch_fd, char *buf, int buf_len, char **new_buf, int *new_buf_len, qtp_ch_cb_param_t *param);
void ND_CALL_PRO handle_before_close(QTP_FD ch_fd, int s);
void ND_CALL_PRO handle_refresh(QTP_FD ch_fd, int s);
void ND_CALL_PRO handle_quit(QTP_FD ch_fd);

static ND_INLINE int __fr_check_shutdown(ft_recver_t *fr)
{
	if (fr->th.shut_down) {
		if (fr->error == 0)
			fr->error = FT_ERR_SHUTDOWN;
	}
	return fr->th.shut_down;
}

ft_recver_t*
ft_recver_create(const char *param)
{
	ft_recver_t *fr;
	const char* str;
	qtp_ins_config_t ins_config;

	fr = (ft_recver_t*)nd_calloc(sizeof(ft_recver_t));
	if (!fr)
		return NULL;

	fr->ch_fd = QTP_ERR_FD;
	fr->listen_ep_fd = QTP_ERR_FD;
	fr->ep_fd = QTP_ERR_FD;

	fr->snd_buf = nd_alloc(FT_PROBUF_SIZE);
	fr->rcv_buf = nd_alloc(FT_PROBUF_SIZE);
	if (!fr->snd_buf || !fr->snd_buf) {
		__destroy_recver(fr);
		return NULL;
	}

	fr->kvcfg = nd_kvlist_create(0);
	nd_kvlist_parser(fr->kvcfg, param, (int)strlen(param));

	str = nd_kvlist_get(fr->kvcfg, FT_KEYNAME_FILE_SAVE_PATH, "");
	if (!str || str[0] == 0) {
		__destroy_recver(fr);
		return NULL;
	}

	fr->what_if_file_exists = nd_kvlist_get_u32(fr->kvcfg, FT_KEYNAME_WHAT_IF_FILE_EXISTS, 0);
	fr->listen_port = nd_kvlist_get_u32(fr->kvcfg, FT_KEYNAME_LISTEN_PORT, 0);

	/// init qtp
	memset(&ins_config, 0, sizeof(qtp_ins_config_t));
	ins_config.protocol = EQTP_PROTOCOL_IP;
	ins_config.bind = 1;
	ins_config.evld_model = EQTP_EVLD_MODEL_SELECT;
	fr->ins = qtpapi_ins_create(&ins_config);
	if (!fr->ins) {
		__destroy_recver(fr);
		return NULL;
	}

	fr->nat_info.s = ND_INVALID_SOCKET;

	int has_nat = nd_kvlist_get_u32(fr->kvcfg, FT_KEYNAME_HAS_NAT, 0);
	if (has_nat) {
		if (0 == nd_kvlist_get_u32(fr->kvcfg, NAT_KEYNAME_IS_CHOOSER, 0)) {
			__destroy_recver(fr);
			return NULL;
		}
		fr->nat_info.s = ND_INVALID_SOCKET;
		fr->nat_info.nat = ndnat_create_ex(param, fr, __on_nat_event_cb);
		if (!fr->nat_info.nat) {
			__destroy_recver(fr);
			return NULL;
		}
		ndnat_run(fr->nat_info.nat);
	}
	else {
		qtp_addr_t local_addr;
		if (qtpapi_make_ipaddr(&local_addr, NULL, fr->listen_port, 0) != 0) {
			__destroy_recver(fr);
			return NULL;
		}
		fr->ch_fd = qtpapi_ch_create(fr->ins, EQTP_CH_TYPE_UDP, &local_addr, NULL);
		if (QTP_ERR_FD == fr->ch_fd) {
			__destroy_recver(fr);
			return NULL;
		}

		if (fr->listen_port == 0) {
			ND_SOCKET fd; int fd_len = sizeof(ND_SOCKET);
			struct sockaddr_in so_addr;
			int len = sizeof(struct sockaddr_in);
			memset(&so_addr, 0, sizeof(struct sockaddr_in));
			qtpapi_ch_getopt(fr->ch_fd, EQTP_CH_OPT_NAME_OS_SOCKET, (void*)&fd, &fd_len);
			getsockname(fd, (struct sockaddr*)&so_addr, &len);
			fr->listen_port = ntohs(so_addr.sin_port);
		}
	}

	fr->user_kvlist = nd_kvlist_create(0);

	fr->th.arg = fr;
	fr->th.fun_ptr = &__recver_thread;

	nd_thread_init(&fr->th);

	return fr;
}

void 
ft_recver_destroy(ft_recver_t* fr)
{
	if (!fr) return;

	nd_thread_wait(&fr->th);

	__destroy_recver(fr);
}

int
ft_recver_run(ft_recver_t* fr)
{
	if (!fr) return -1;

	return nd_thread_create(&fr->th);
}

void
ft_recver_stop(ft_recver_t* fr)
{
	if (!fr) return;

	if (fr->stop == 0) {
		fr->stop = 1;
		if (fr->nat_info.nat) {
			ndnat_stop(fr->nat_info.nat);
		}
		if (QTP_ERR_FD != fr->ep_fd) {
			qtpapi_ep_shutdown(fr->ep_fd, 0);
		}
		nd_thread_shutdown(&fr->th);
	}
}

void
ft_recver_wait(ft_recver_t *fr)
{
	if (!fr) return;

	nd_thread_wait(&fr->th);
}

static void
__destroy_recver(ft_recver_t *fr)
{
	if (!fr) return;

	if (QTP_ERR_FD != fr->ep_fd) {
		qtpapi_ep_close(fr->ep_fd);
		fr->ep_fd = QTP_ERR_FD;
	}

	if (QTP_ERR_FD != fr->listen_ep_fd) {
		qtpapi_ep_close(fr->listen_ep_fd);
		fr->listen_ep_fd = QTP_ERR_FD;
	}
		
	if (QTP_ERR_FD != fr->ch_fd) {
		qtpapi_ch_close(fr->ch_fd);
		fr->ch_fd = QTP_ERR_FD;
	}

	if (fr->ins){
		qtpapi_ins_stop(fr->ins);
		qtpapi_ins_wait(fr->ins);
		qtpapi_ins_destroy(fr->ins);
		fr->ins = NULL;
	}

	nd_kvlist_destroy(fr->user_kvlist);
	nd_kvlist_destroy(fr->kvcfg);
	nd_thread_destroy(&fr->th);
	nd_free(fr->snd_buf);
	nd_free(fr->rcv_buf);

	if (fr->nat_info.nat) {
		ndnat_stop(fr->nat_info.nat);
		ndnat_wait(fr->nat_info.nat);
		ndnat_destroy(fr->nat_info.nat);
		if (fr->nat_info.s != ND_INVALID_SOCKET) {
			nd_socket_close(fr->nat_info.s);
			fr->nat_info.s = ND_INVALID_SOCKET;
		}
	}

	nd_free(fr);
}

static int ND_THREAD_CALL_PRO __recver_thread(void *p)
{
	ft_recver_t* fr = (ft_recver_t*)p;
	int err = __recver_thread_i(p);
	__fr_notify_event(fr, FT_EVENT_TYPE_STATUS, FT_STATUS_QUIT, 0, NULL);
	return err;
}

static int __recver_thread_i(void *p)
{
	ft_packet_t rcv_pkt;
	ft_recver_t* fr = (ft_recver_t*)p;
	int err = 0;

	__fr_notify_event(fr, FT_EVENT_TYPE_STATUS, FT_STATUS_CONNECT_START, 0, NULL);
	err = __fr_qtp_accept(fr);
	__fr_notify_event(fr, FT_EVENT_TYPE_STATUS, FT_STATUS_CONNECT_END, err, NULL);

	if (QTP_ERR_FD != fr->listen_ep_fd) {
		qtpapi_ep_close(fr->listen_ep_fd);
		fr->listen_ep_fd = QTP_ERR_FD;
	}

	if (err) return err;

	__fr_notify_event(fr, FT_EVENT_TYPE_STATUS, FT_STATUS_AUTH_START, 0, NULL);
	err = __fr_auth(fr);
	__fr_notify_event(fr, FT_EVENT_TYPE_STATUS, FT_STATUS_AUTH_END, err, NULL);

	if (err) return err;

	while (!__fr_check_shutdown(fr)) {
		nd_kvlist_clear(fr->user_kvlist);

		ft_packet_zero(&rcv_pkt);
		err = __fr_recv_packet(fr, &rcv_pkt);
		if (err) {
			fr->error = FT_ERR_NET;
			return err;
		}
	
		if (rcv_pkt.cmd != FT_CMD_TASK_INIT) {
			fr->error = FT_ERR_NET_PROTOCOL;
			return -1;
		}
		else {
			nd_kvlist_t *task_kvlst;
			int task_que_completed = 0;
			const char* method;
			task_kvlst = nd_kvlist_create(0);
			nd_kvlist_parser(task_kvlst, rcv_pkt.kvtext.data, rcv_pkt.kvtext.len);
			method = nd_kvlist_get(task_kvlst, FT_KEYNAME_METHOD, "");

			err = __fr_pre_process_task(fr, &rcv_pkt, task_kvlst);
			if (err) {
				nd_kvlist_destroy(task_kvlst);
				break;
			}

			if (0 == strcmp(FT_METHOD_SENDFILE, method)) {
				__fr_notify_event(fr, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_INIT, 0, task_kvlst);
				err = __do_recvfile(fr, &rcv_pkt, task_kvlst);
				__fr_notify_event(fr, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_COMPLETED, err, task_kvlst);
			}
			else if (0 == strcmp(method, FT_METHOD_MKDIR)) {
				__fr_notify_event(fr, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_INIT, 0, task_kvlst);
				err = __do_mkdir(fr, &rcv_pkt, task_kvlst);
				__fr_notify_event(fr, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_COMPLETED, err, task_kvlst);
			}
			else if (0 == strcmp(method, FT_METHOD_TASKQUEUE_COMPLETED)) {
				task_que_completed = 1;
				err = __do_taskqueue_completed(fr, &rcv_pkt, task_kvlst);
				__fr_notify_event(fr, FT_EVENT_TYPE_STATUS, FT_STATUS_TASKQUEUE_COMPLETED, err, task_kvlst);
			}
			else {
				err = -1;
			}

			nd_kvlist_destroy(task_kvlst);
			if (err || task_que_completed)
				break;
		}
	}
	return err;
}

static void __fr_notify_event(ft_recver_t *fr, int type, int msg, int err, void *task_kvlst)
{
	if (fr->on_event) {
		int error = err;
		if (err && fr->error)
			error = fr->error;
		fr->on_event(fr, type, msg, error, task_kvlst, fr->user_kvlist);
	}
}

static int __set_listen_qtp_opt(ft_recver_t *fr)
{
	if (fr->nat_info.nat && fr->nat_info.choose_addr_type == E_NAT_ADDR_TYPE_RELAYED) {
		NDTURN turn;
		qtp_callback_list_t cl;

		turn = ndnat_get_turn(fr->nat_info.nat);
		if (0 != qtpapi_ch_setopt(fr->ch_fd, EQTP_CH_OPT_NAME_USER_DATA, turn, sizeof(void*))) {
			return -1;
		}
		ndnat_turn_add_ref(turn);

		cl.handle_before_send_cb = handle_before_send;
		cl.handle_after_recv_cb = handle_after_recv;
		cl.handle_before_close_cb = handle_before_close;
		cl.handle_refresh_cb = handle_refresh;
		cl.handle_quit_cb = handle_quit;

		qtpapi_ch_setopt(fr->ch_fd, EQTP_CH_OPT_NAME_CALLBACK_LIST, (void*)&cl, sizeof(cl));
	}

	return 0;
}

static int __fr_qtp_accept(ft_recver_t *fr)
{
	nd_uint64_t last_tm;
	int tmo = nd_kvlist_get_u32(fr->kvcfg, FT_KEYNAME_ACCEPT_TMO, 30);

	if (tmo < 3) tmo = 3;
	tmo *= 1000;

	if (fr->nat_info.nat) {
		qtp_ch_param_t param;

		last_tm = nd_get_ms();
		while (!__fr_check_shutdown(fr)) {
			if (fr->nat_info.choose_addr_valid) {
				break;
			}
			else {
				if (fr->nat_info.err) {
					fr->error = fr->nat_info.err;
					break;
				}
				nd_sleep(10);
			}
		}

		ndnat_stop(fr->nat_info.nat);

		if (!fr->nat_info.choose_addr_valid)
			return -1;

		param.os_socket = fr->nat_info.s;
		fr->ch_fd = qtpapi_ch_create(fr->ins, EQTP_CH_TYPE_UDP, NULL, &param);
		if (QTP_ERR_FD == fr->ch_fd) {
			fr->error = FT_ERR_NET;
			return -1;
		}

		/// fr->nat_info.s 由qtp接管
		fr->nat_info.s = ND_INVALID_SOCKET;

		__set_listen_qtp_opt(fr);
	}

	fr->listen_ep_fd = qtpapi_ep_create(fr->ch_fd, NULL, NULL);
	if (QTP_ERR_FD == fr->listen_ep_fd) {
		fr->error = FT_ERR_NET;
		return -1;
	}

	if (0 != qtpapi_ep_listen(fr->listen_ep_fd)) {
		fr->error = FT_ERR_NET;
		return -1;
	}

	last_tm = nd_get_ms();
	while (!__fr_check_shutdown(fr) && nd_get_ms() - last_tm < tmo) {
		int ret = qtpapi_ep_accept(fr->listen_ep_fd, &fr->ep_fd, 300);
		if (ret == -1) {
			fr->error = FT_ERR_NET;
			return -1;
		}
		if (ret == 0) {
			char buf[64];
			struct sockaddr addr;
			qtp_addr_t qtp_addr;
			int len = sizeof(qtp_addr_t);

			memset(&addr, 0, sizeof(addr));
			qtpapi_ep_getopt(fr->ep_fd, EQTP_EP_OPT_NAME_REMOTE_ADDR, &qtp_addr, &len);
			memcpy(&addr, &qtp_addr, sizeof(struct sockaddr));
			ft_inet_addr_to_str(buf, &addr);
			nd_kvlist_set(fr->kvcfg, "out_remote_addr", buf);

			{
				int opt, optlen = sizeof(int);
				opt = nd_kvlist_get_u32(fr->kvcfg, FT_KEYNAME_QTP_MSS, 0);
				if (opt >= 32) {
					qtpapi_ep_setopt(fr->ep_fd, EQTP_EP_OPT_NAME_MSS, &opt, optlen);
				}

				opt = nd_kvlist_get_u32(fr->kvcfg, FT_KEYNAME_QTP_MAX_HEARTBEAT_TMO_SEC, 0);
				if (opt >= 3)
					qtpapi_ep_setopt(fr->ep_fd, EQTP_EP_OPT_NAME_KEEPALIVE_TMO, &opt, optlen);

				opt = nd_kvlist_get_u32(fr->kvcfg, FT_KEYNAME_QTP_CC_MODE, 0);
				if (opt == 0 || opt == 2) {
					qtp_opt_ccmode_t ccm;
					if (opt == 0)
						ccm.mode = EQTP_CC_MODE_BBR;
					else if (opt == 2)
						ccm.mode = EQTP_CC_MODE_BBR2;
					qtpapi_ep_setopt(fr->ep_fd, EQTP_EP_OPT_NAME_CCMODE, &ccm, sizeof(ccm));
				}

				opt = nd_kvlist_get_u32(fr->kvcfg, FT_KEYNAME_QTP_DEBUG, 0);
				qtpapi_ep_setopt(fr->ep_fd, EQTP_EP_OPT_NAME_DEBUG_INFO, &opt, optlen);
				qtpapi_ep_setopt(fr->ep_fd, EQTP_EP_OPT_NAME_DEBUG, &opt, optlen);

				opt = nd_kvlist_get_u32(fr->kvcfg, FT_KEYNAME_QTP_ENABLE_FEC, 0);
				qtpapi_ep_setopt(fr->ep_fd, EQTP_EP_OPT_NAME_FEC_ENABLE, &opt, optlen);

				opt = 1;
				qtpapi_ep_setopt(fr->ep_fd, EQTP_EP_OPT_NAME_STAT_INFO, &opt, optlen);

				if (fr->nat_info.nat && fr->nat_info.choose_addr_type == E_NAT_ADDR_TYPE_RELAYED) {
					opt = QTP_TURN_PREHEADER_LEN;
					qtpapi_ep_setopt(fr->ep_fd, EQTP_EP_OPT_NAME_PRE_HEADER_LEN, &opt, optlen);
				}
			}

			return 0;
		}
	}

	fr->error = FT_ERR_NET;
	return -1;
}

static int __fr_auth(ft_recver_t* fr)
{
	int err = 0;
	const char* auth_msg;
	const char* str;
	nd_kvlist_t *kvlst;
	ft_packet_t snd_pkt, rcv_pkt;

	ft_packet_zero(&snd_pkt);
	ft_packet_zero(&rcv_pkt);

	if (0 != __fr_recv_packet(fr, &rcv_pkt)) {
		fr->error = FT_ERR_NET;
		return -1;
	}

	if (rcv_pkt.cmd != FT_CMD_AUTH) {
		fr->error = FT_ERR_NET_PROTOCOL;
		return -1;
	}
	
	auth_msg = nd_kvlist_get(fr->kvcfg, FT_KEYNAME_AUTH_MSG, "");

	kvlst = nd_kvlist_create(0);
	nd_kvlist_parser(kvlst, rcv_pkt.kvtext.data, rcv_pkt.kvtext.len);
	
	str = nd_kvlist_get(kvlst, FT_KEYNAME_AUTH_MSG, "");

	if (0 != strcmp(auth_msg, str)) {
		fr->error = FT_ERR_AUTH_MSG;
		err = -1;
	}

	nd_kvlist_destroy(kvlst);

	snd_pkt.cmd = FT_CMD_AUTH_ACK;
	snd_pkt.ret = (err ? 1 : 0);

	if (0 != __fr_send_packet(fr, &snd_pkt)) {
		fr->error = FT_ERR_NET;
		return -1;
	}
	
	return err;
}

static int __fr_send_packet(ft_recver_t *fr, ft_packet_t *pkt)
{
	int comp = 0, r, pkt_len;

	pkt_len = ft_packet_cdr_size(pkt);
	r = ft_packet_write(fr->snd_buf, FT_PROBUF_SIZE, pkt);
	if (r < 0) {
		return -1;
	}

	while (!__fr_check_shutdown(fr)) {
		if (comp == pkt_len)
			break;
		r = qtpapi_ep_send(fr->ep_fd, fr->snd_buf + comp, pkt_len - comp, 100, QTP_SFLAG_SND_N);
		if (r == -1)
			return -1;
		else if (r > 0)
			comp += r;
	}
	return (comp == pkt_len) ? 0 : -1;
}

static int __fr_qtp_recv_n(ft_recver_t *fr, char* buf, int buf_len)
{
	int comp = 0, r;
	while (!__fr_check_shutdown(fr)) {
		if (comp == buf_len)
			break;
		r = qtpapi_ep_recv(fr->ep_fd, buf + comp, buf_len - comp, 300, QTP_RFLAG_RCV_N);
		if (r == -1)
			return -1;
		else if (r > 0)
			comp += r;
	}
	return (comp == buf_len) ? 0 : -1;
}

static int __fr_recv_packet(ft_recver_t *fr, ft_packet_t *pkt)
{
	int total;
	if (0 != __fr_qtp_recv_n(fr, fr->rcv_buf, FT_PACKET_HEAD_LEN)) {
		return -1;
	}

	total = ntohl(*((nd_uint32_t*)fr->rcv_buf));
	if (total < 0 || total > FT_PROBUF_SIZE) {
		nd_assert(0);
		return -1;
	}
	if (total - FT_PACKET_HEAD_LEN > 0) {
		if (0 != __fr_qtp_recv_n(fr, fr->rcv_buf + FT_PACKET_HEAD_LEN, total - FT_PACKET_HEAD_LEN)) {
			return -1;
		}
	}

	if (-1 == ft_packet_read(fr->rcv_buf, total, pkt)) {
		return -1;
	}

	return 0;
}

static int __fr_pre_process_task(ft_recver_t *fr, ft_packet_t *pkt, nd_kvlist_t *task_kvlst)
{
	const char *method = nd_kvlist_get(task_kvlst, FT_KEYNAME_METHOD, "");
	if (0 == strcmp(FT_METHOD_SENDFILE, method)) {
		/// todo: 可以考虑在此先确定最终要保存的文件名，这样应用层可以直接在
		/// FT_STATUS_TASK_INIT消息内获取之
	}

	return 0;
}

static int __do_recvfile(ft_recver_t *fr, ft_packet_t *pkt, nd_kvlist_t *task_kvlst)
{
	recv_file_info_t ri;
	int err = 0;

	const char* fuuid = nd_kvlist_get(task_kvlst, FT_KEYNAME_FILE_UUID, "");
	const char* short_path = nd_kvlist_get(task_kvlst, FT_KEYNAME_SHORT_PATH, "");
	const char* filename = nd_kvlist_get(task_kvlst, FT_KEYNAME_FILE_NAME, "");
	const char* old_save_path = nd_kvlist_get(fr->kvcfg, FT_KEYNAME_FILE_SAVE_PATH, "");
	const char* new_save_path = nd_kvlist_get(task_kvlst, FT_KEYNAME_FILE_SAVE_PATH, "");

	if (fuuid[0] == 0 || filename[0] == 0) {
		fr->error = FT_ERR_PARAM;
		return -1;
	}

	nd_string_init(&ri.filename);
	nd_string_init(&ri.tmp_filename);
	memset(&ri, 0, sizeof(recv_file_info_t));

	ri.task_kvlst = task_kvlst;

	nd_string_resize(&ri.filename, MAX_PATH);
	nd_string_resize(&ri.tmp_filename, MAX_PATH);

	ri.total_size = nd_kvlist_get_u64(task_kvlst, FT_KEYNAME_FILE_SIZE, 0);
	nd_kvlist_set_u64(task_kvlst, FT_OUT_KEYNAME_FILE_SIZE, ri.total_size);
	ri.enable_breakpoint = nd_kvlist_get_u32(task_kvlst, FT_KEYNAME_FILE_ENABLE_BREAKPOINT, 0);

	if (!new_save_path || new_save_path[0] == 0)
		nd_string_assign(&ri.filename, old_save_path, ND_STRING_NOLEN);
	else
		nd_string_assign(&ri.filename, new_save_path, ND_STRING_NOLEN);

	nd_string_append(&ri.filename, short_path, ND_STRING_NOLEN);
	nd_string_replace_chr(&ri.filename, ND_PATH_SEPCH_OTHER, ND_PATH_SEPCH);

	if (ri.filename.len == 0 || 0 != nd_dir_create(ri.filename.data)) {	
		nd_string_release(&ri.filename);
		nd_string_release(&ri.tmp_filename);
		if (ri.filename.len == 0)
			fr->error = FT_ERR_PARAM;
		else
			fr->error = FT_ERR_DIR;
		return -1;
	}

	if (ri.filename.data[ri.filename.len - 1] != ND_PATH_SEPCH)
		nd_string_append_chr(&ri.filename, ND_PATH_SEPCH);

	nd_string_assign(&ri.tmp_filename, ri.filename.data, ri.filename.len);
	nd_string_append_fmt(&ri.tmp_filename, "%s_%s.tmp", filename, fuuid);

	nd_string_append(&ri.filename, filename, ND_STRING_NOLEN);

	/// 如果目标文件已经存在
	if (0 == ft_file_exists(ri.filename.data)) {
		switch (fr->what_if_file_exists) {
		case 1:
			{
				nd_string_t	left, right;
				int i = 0;
				char* pos;
				nd_string_init(&left);
				nd_string_resize(&left, MAX_PATH);

				nd_string_init(&right);
				nd_string_resize(&right, 16);
				pos = nd_string_rfind_chr_until(&ri.filename, '.', ND_PATH_SEPCH);
				if (pos) {			
					nd_string_assign(&left, ri.filename.data, pos - ri.filename.data);
					nd_string_assign(&right, pos, ND_STRING_NOLEN);
				}
				do {
					i++;
					if (i < 10)
						nd_string_format(&ri.filename, "%s(%d)%s", left.data, i, right.data);
					else 
						nd_string_format(&ri.filename, "%s(%d_%llu)%s", left.data, i, nd_get_ts(), right.data);
				} while (0 == ft_file_exists(ri.filename.data));

				nd_string_release(&left);
				nd_string_release(&right);
			}
			break;
		case 0:
		default:		
			break;
		}
	}

	nd_kvlist_set(task_kvlst, FT_OUT_KEYNAME_OUT_SAVE_FILENAME, ri.filename.data);
	nd_kvlist_set(task_kvlst, FT_OUT_KEYNAME_OUT_SAVE_FILENAME_TMP, ri.tmp_filename.data);
	
	err = __recvfile(fr, &ri);

	if (ri.fd != ND_INVALID_FILE)
		nd_file_close(ri.fd);

	if (err && ri.enable_breakpoint == 0) {
		nd_file_delete(ri.tmp_filename.data);
	}

	if (err == 0) {
		err = nd_file_rename(ri.filename.data, ri.tmp_filename.data, 1);
		if (err) {
			fr->error = FT_ERR_FILE_RENAME;
		}
	}

	nd_string_release(&ri.filename);
	nd_string_release(&ri.tmp_filename);

	return err;
}

static int __fr_check_file_exists(ft_recver_t *fr, recv_file_info_t *ri)
{
	ND_FILE fd;
#ifdef __ND_WIN32__
	{
		wchar_t *ws = nd_str_utf8_to_wcs(ri->filename.data);
		if (!ws)
			return -1;

		fd = CreateFileW(ws, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
		nd_free(ws);
	}
#else
	fd = open(ri->filename.data, O_RDONLY, 0640);
#endif
	if (fd == ND_INVALID_FILE) {
		return -1;
	}

	if (fd != ND_INVALID_FILE)
		nd_file_close(fd);

	return 0;
}

static int __fr_file_init_ack(ft_recver_t *fr, recv_file_info_t *ri)
{
	ft_packet_t snd_pkt;
	nd_string_t str;
	int err;

	nd_string_init(&str);
	nd_string_resize(&str, 256);

	ft_packet_zero(&snd_pkt);

	nd_string_format(&str,
		"start_pos:%llu\r",
		ri->start_pos);

	ft_str_append_user_inet_field(&str, ri->task_kvlst);

	snd_pkt.cmd = FT_CMD_TASK_INIT_ACK;
	snd_pkt.kvtext.data = str.data;
	snd_pkt.kvtext.len = (int)str.len;

	err = __fr_send_packet(fr, &snd_pkt);

	nd_string_release(&str);
		
	return err;
}

static int __open_file(ft_recver_t *fr, recv_file_info_t *ri, int delete_and_reopen)
{
	if (delete_and_reopen == 0) {
#ifdef __ND_WIN32__
		{
			wchar_t *ws = nd_str_utf8_to_wcs(ri->tmp_filename.data);
			if (!ws) {
				fr->error = FT_ERR_FILE;
				return -1;
			}

			if (ri->enable_breakpoint)
				ri->fd = CreateFileW(ws, GENERIC_WRITE, FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
			else
				ri->fd = CreateFileW(ws, GENERIC_WRITE, FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

			nd_free(ws);
		}
#else
		if (ri->enable_breakpoint)
			ri->fd = open(ri->tmp_filename.data, O_RDWR | O_CREAT, 0640);
		else
			ri->fd = open(ri->tmp_filename.data, O_RDWR | O_CREAT | O_TRUNC, 0640);
#endif	
	}
	else {
		if (ri->fd != ND_INVALID_FILE) {
			nd_file_close(ri->fd);
			ri->fd = ND_INVALID_FILE;
		}
		nd_file_delete(ri->tmp_filename.data);
#ifdef __ND_WIN32__
		{
			wchar_t *ws = nd_str_utf8_to_wcs(ri->tmp_filename.data);
			if (!ws) {
				fr->error = FT_ERR_FILE;
				return -1;
			}
			ri->fd = CreateFileW(ws, GENERIC_WRITE, FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

			nd_free(ws);
		}
#else
		ri->fd = open(ri->tmp_filename.data, O_RDWR | O_CREAT | O_TRUNC, 0640);
#endif	
	}

	if (ri->fd == ND_INVALID_FILE) {
		fr->error = FT_ERR_FILE;
		return -1;
	}
	return 0;
}

static int __recvfile(ft_recver_t *fr, recv_file_info_t *ri)
{
	nd_file_stat_t st;
	int flag = 0, err = 0;
	size_t wr_len;
	ft_packet_t snd_pkt, rcv_pkt;
	nd_uint64_t last_tm;
	int update_inter_tm;
	
	if (0 != __open_file(fr, ri, 0)) {
		fr->error = FT_ERR_FILE;
		return -1;
	}

	if (0 != nd_file_stat(ri->fd, &st)) {
		fr->error = FT_ERR_FILE;
		return -1;
	}

	if (ri->enable_breakpoint)
		ri->start_pos = st.file_size;

	nd_file_seekend(ri->fd, NULL);

	if (0 != __fr_file_init_ack(fr, ri)) {
		fr->error = FT_ERR_NET;
		return -1;
	}

	{
		nd_kvlist_set_u64(ri->task_kvlst, FT_OUT_KEYNAME_FILE_START_POS, ri->start_pos);
		nd_kvlist_set_u64(ri->task_kvlst, FT_OUT_KEYNAME_FILE_CURR_POS, ri->curr_pos);
		__fr_notify_event(fr, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_UPDATE, 0, ri->task_kvlst);
	}

	err = 0;
	last_tm = 0;/// nd_get_ms();
	update_inter_tm = nd_kvlist_get_u32(ri->task_kvlst, FT_KEYNAME_FILE_UPDATE_TIME, 1000);
	if (update_inter_tm < 100) update_inter_tm = 100;

	while (1) {
		if (__fr_check_shutdown(fr))
			return -1;
		
		if (ri->start_pos + ri->curr_pos == ri->total_size)
			break;
		if (ri->start_pos + ri->curr_pos > ri->total_size) {
			fr->error = FT_ERR_FILE_NOMATCH;
			/// 不匹配? 删除本地临时文件, 避免下一次重发时继续出错
			nd_file_close(ri->fd);
			ri->fd = ND_INVALID_FILE;
			nd_file_delete(ri->tmp_filename.data);
			return -1;
		}

		ft_packet_zero(&rcv_pkt);
		if (0 != __fr_recv_packet(fr, &rcv_pkt)) {
			fr->error = FT_ERR_NET;
			return -1;
		}

		if (rcv_pkt.cmd == FT_CMD_TASK_PAUSE) {
			/// continue 将继续阻塞在__fr_recv_packet上
			__fr_notify_event(fr, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_PAUSE, 0, ri->task_kvlst);
			continue;
		}
		else if (rcv_pkt.cmd == FT_CMD_TASK_CONTINUE) {
			/// continue 将继续阻塞在__fr_recv_packet上
			__fr_notify_event(fr, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_CONTINUE, 0, ri->task_kvlst);
			continue;
		}
		else if (rcv_pkt.cmd == FT_CMD_FILE_RESET_START_POS) {
			/// 发送端请求重置start_pos，这意味着发送端校验 接收端反馈的断点续传起始位置时出错，因此发送了该请求,
			/// 所以，在此需删除原临时文件，并从起始位置0开始接收
			if (ri->curr_pos != 0) {
				fr->error = FT_ERR_FILE;
				return -1;
			}
			else if (0 != __open_file(fr, ri, 1)){
				fr->error = FT_ERR_FILE;
				return -1;
			}
			ri->start_pos = 0;
		}
		else if (rcv_pkt.cmd != FT_CMD_FILE_DATA) {
			fr->error = FT_ERR_NET;
			return -1;
		}

		wr_len = 0;
		if (0 != nd_file_write(ri->fd, rcv_pkt.data.data, rcv_pkt.data.len, &wr_len) || wr_len != rcv_pkt.data.len){
			fr->error = FT_ERR_FILE;
			return -1;
		}

		ri->curr_pos += wr_len;

		if (nd_get_ms() - last_tm > update_inter_tm) {
			int rate = 0, rate_len = sizeof(int);
			qtpapi_ep_getopt(fr->ep_fd, EQTP_EP_OPT_NAME_RCV_RATE, &rate, &rate_len);
			nd_kvlist_set_u32(ri->task_kvlst, FT_OUT_KEYNAME_FILE_RATE, rate);
			nd_kvlist_set_u64(ri->task_kvlst, FT_OUT_KEYNAME_FILE_START_POS, ri->start_pos);
			nd_kvlist_set_u64(ri->task_kvlst, FT_OUT_KEYNAME_FILE_CURR_POS, ri->curr_pos);

			__fr_notify_event(fr, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_UPDATE, 0, ri->task_kvlst);
			last_tm = nd_get_ms();
		}
	}
	if (ri->start_pos + ri->curr_pos != ri->total_size)
		err = -1;

	if (err == 0 && ri->start_pos + ri->curr_pos == ri->total_size) {
		int rate = 0, rate_len = sizeof(int);
		qtpapi_ep_getopt(fr->ep_fd, EQTP_EP_OPT_NAME_RCV_RATE, &rate, &rate_len);
		nd_kvlist_set_u32(ri->task_kvlst, FT_OUT_KEYNAME_FILE_RATE, rate);
		nd_kvlist_set_u64(ri->task_kvlst, FT_OUT_KEYNAME_FILE_START_POS, ri->start_pos);
		nd_kvlist_set_u64(ri->task_kvlst, FT_OUT_KEYNAME_FILE_CURR_POS, ri->curr_pos);

		__fr_notify_event(fr, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_UPDATE, 0, ri->task_kvlst);
		ft_packet_zero(&snd_pkt);
		snd_pkt.cmd = FT_CMD_TASK_COMPLETED;
		err = __fr_send_packet(fr, &snd_pkt);
	}

	return err;
}

static int __do_mkdir(ft_recver_t *fr, ft_packet_t *pkt, nd_kvlist_t *task_kvlst)
{
	nd_string_t str;
	ft_packet_t snd_pkt;
	int err = 0;

	const char* dir_path = nd_kvlist_get(task_kvlst, FT_KEYNAME_SHORT_PATH, "");
	const char* old_save_path = nd_kvlist_get(fr->kvcfg, FT_KEYNAME_FILE_SAVE_PATH, "");
	const char* new_save_path = nd_kvlist_get(task_kvlst, FT_KEYNAME_FILE_SAVE_PATH, "");

	nd_string_init(&str);
	nd_string_resize(&str, MAX_PATH);

	if (!new_save_path || new_save_path[0] == 0) {
		nd_string_assign(&str, old_save_path, ND_STRING_NOLEN);
	}
	else {
		nd_string_assign(&str, new_save_path, ND_STRING_NOLEN);
	}
	
	if (str.data[str.len - 1] != ND_PATH_SEPCH_OTHER && str.data[str.len - 1] != ND_PATH_SEPCH)
		nd_string_append_chr(&str, ND_PATH_SEPCH);

	if (*dir_path == ND_PATH_SEPCH_OTHER || *dir_path == ND_PATH_SEPCH)
		dir_path++;

	nd_string_append(&str, dir_path, ND_STRING_NOLEN);

	nd_string_replace_chr(&str, ND_PATH_SEPCH_OTHER, ND_PATH_SEPCH);

	if (0 != nd_dir_create(str.data)) {
		fr->error = FT_ERR_DIR;
		err = -1;
	}

	if (err == 0) {
		ft_packet_zero(&snd_pkt);
		snd_pkt.cmd = FT_CMD_TASK_COMPLETED;
		err = __fr_send_packet(fr, &snd_pkt);
	}

	return err;
}

static int __do_taskqueue_completed(ft_recver_t *fr, ft_packet_t *pkt, nd_kvlist_t *task_kvlst)
{
	ft_packet_t snd_pkt;
	int err;

	ft_packet_zero(&snd_pkt);
	snd_pkt.cmd = FT_CMD_TASKQUEUE_COMPLETED_ACK;

	err = __fr_send_packet(fr, &snd_pkt);

	return err;
}

static void __on_nat_event_cb(void* nat, int type, int msg, int err, void *task_kvlst, void *user_kvlst)
{
	/// 注意: nat的event是在nat的线程上下文执行的
	ft_recver_t *fr = (ft_recver_t*)ndnat_get_user_data(nat);
	if (!fr)
		return;
	if (type != NAT_EVENT_TYPE_STATUS)
		return;

	switch (msg) {
	case NAT_STATUS_SEND_CMD:
	{
		fr->on_event(fr, type, msg, err, task_kvlst, user_kvlst);
	}
	break;
	case NAT_STATUS_COMPLETED:
	{
		if (err == 0) {
			ft_addr_3parts_t *lst;
			const char *addr = nd_kvlist_get(task_kvlst, NAT_KEYNAME_3PARTS_ADDR_LIST, "");

			lst = ft_parser_addr_3parts_list(addr);
			if (lst) {
				memcpy((void*)&fr->nat_info.choose_addr, &lst->addr, sizeof(struct sockaddr_in));
				fr->nat_info.choose_addr_type = lst->type;
				ft_free_addr_3parts_list(lst);
			}

			fr->nat_info.s = (ND_SOCKET)nd_kvlist_get_u64(task_kvlst, NAT_KEYNAME_OUT_RAW_SOCKET, ND_INVALID_SOCKET);
			fr->nat_info.choose_addr_valid = 1;
		}
		else {
			fr->nat_info.err = err;
		}

		fr->on_event(fr, type, msg, err, task_kvlst, user_kvlst);
	}
	break;
	default:
		break;
	}
}

int ND_CALL_PRO handle_after_recv(QTP_FD ch_fd, char *buf, int buf_len, char **new_buf, int *new_buf_len, qtp_ch_cb_param_t *param)
{
	NDTURN turn = NULL;
	int opt_len = sizeof(void*);

	if (QTP_ERR_FD == ch_fd) {
		return -1;
	}
	
	if (0 != qtpapi_ch_getopt(ch_fd, EQTP_CH_OPT_NAME_USER_DATA, (void*)&turn, &opt_len) || !turn) {
		assert(0);
		return -1;
	}

	return ndnat_turn_handle_after_recv(turn, buf, buf_len, new_buf, new_buf_len, param);
}

int ND_CALL_PRO handle_before_send(QTP_FD ch_fd, char *buf, int buf_len, char **new_buf, int *new_buf_len, qtp_ch_cb_param_t *param)
{
	NDTURN turn = NULL;
	int opt_len = sizeof(void*);

	if (QTP_ERR_FD == ch_fd) {
		return -1;
	}

	if (0 != qtpapi_ch_getopt(ch_fd, EQTP_CH_OPT_NAME_USER_DATA, (void*)&turn, &opt_len) || !turn) {
		return -1;
	}

	return ndnat_turn_handle_before_send(turn, buf, buf_len, new_buf, new_buf_len, param);
}

void ND_CALL_PRO handle_before_close(QTP_FD ch_fd, int s)
{
	NDTURN turn = NULL;
	int opt_len = sizeof(void*);

	if (QTP_ERR_FD == ch_fd) {
		return;
	}

	if (0 != qtpapi_ch_getopt(ch_fd, EQTP_CH_OPT_NAME_USER_DATA, (void*)&turn, &opt_len) || !turn) {
		return;
	}

	ndnat_turn_handle_before_close(turn, s);
}

void ND_CALL_PRO handle_refresh(QTP_FD ch_fd, int s)
{
	NDTURN turn = NULL;
	int opt_len = sizeof(void*);

	if (QTP_ERR_FD == ch_fd) {
		return;
	}

	if (0 != qtpapi_ch_getopt(ch_fd, EQTP_CH_OPT_NAME_USER_DATA, (void*)&turn, &opt_len) || !turn) {
		return;
	}

	ndnat_turn_handle_refresh(turn, s);
}

void ND_CALL_PRO handle_quit(QTP_FD ch_fd)
{
	NDTURN turn = NULL;
	int opt_len = sizeof(void*);

	if (QTP_ERR_FD == ch_fd) {
		return;
	}

	if (0 != qtpapi_ch_getopt(ch_fd, EQTP_CH_OPT_NAME_USER_DATA, (void*)&turn, &opt_len) || !turn) {
		return;
	}

	ndnat_turn_destroy(turn);
}