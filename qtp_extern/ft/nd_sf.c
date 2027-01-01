#include "nd_sf.h"
#include "nd_nat_api.h"

typedef struct recv_callback_s		recv_callback_t;
struct recv_callback_s
{
	void(*recv_cb)(recv_callback_t *rc);
	nd_uint64_t last_tm;
	send_file_info_t *si;
	ft_sender_t *fs;
};

static int ND_THREAD_CALL_PRO __sender_thread(void *p);
static int __sender_thread_i(void *p);

static void __destroy_sender(ft_sender_t *fs);
static int __do_sendfile(ft_sender_t *fs, nd_kvlist_t *kvlist);
static int __sendfile(ft_sender_t *fs, send_file_info_t *si);
static int __qtp_connect(ft_sender_t *fs);
static int __fs_send_packet(ft_sender_t *fs, ft_packet_t *pkt);
static int __fs_auth(ft_sender_t *fs);
static int __fs_qtp_recv_n(ft_sender_t *fs, char* buf, int buf_len);
static int __fs_recv_packet(ft_sender_t *fs, ft_packet_t *pkt);
static int __fs_file_init(ft_sender_t *fs, send_file_info_t *si);
static int __fs_check_task_pause(ft_sender_t *fs, nd_kvlist_t *kvlist);
static int __do_taskqueue_completed(ft_sender_t *fs, nd_kvlist_t *kvlist);
static int __do_mkdir(ft_sender_t *fs, nd_kvlist_t *kvlist);
static void __on_nat_event_cb(void* nat, int type, int msg, int err, void *task_kvlst, void *user_kvlst);
static int __chk_qtp_status(ft_sender_t *fs);

static ND_INLINE int __fs_check_shutdown(ft_sender_t *fs)
{
	if (fs->th.shut_down) {
		/// 避免覆盖其他错误码
		if (fs->error == 0)
			fs->error = FT_ERR_SHUTDOWN;
	}
	return fs->th.shut_down;
}

static void __destroy_sq_node_cb(nd_aq_node_t *node)
{
	if (node) {
		nd_kvlist_destroy(node->data);
		nd_free(node);
	}
}

static void __fs_notify_event(ft_sender_t* fs, int type, int msg, int err, void* task_kvlst)
{
	if (fs->on_event) {
		int error = err;
		if (err && fs->error)
			error = fs->error;
		fs->on_event(fs, type, msg, error, task_kvlst, fs->user_kvlist);
	}
}

static void __fs_set_qtp_opt(ft_sender_t* fs)
{
	int opt, optlen = sizeof(int);

	opt = nd_kvlist_get_u32(fs->kvcfg, FT_KEYNAME_QTP_MSS, 0);
	if (opt >= 32)
		qtpapi_ep_setopt(fs->ep_fd, EQTP_EP_OPT_NAME_MSS, &opt, optlen);

	opt = nd_kvlist_get_u32(fs->kvcfg, FT_KEYNAME_QTP_MAX_HEARTBEAT_TMO_SEC, 0);
	if (opt >= 3)
		qtpapi_ep_setopt(fs->ep_fd, EQTP_EP_OPT_NAME_KEEPALIVE_TMO, &opt, optlen);

	opt = nd_kvlist_get_u32(fs->kvcfg, FT_KEYNAME_QTP_CC_MODE, 0);
	if (opt == 0 || opt == 2) {
		qtp_opt_ccmode_t ccm;
		if (opt == 0)
			ccm.mode = EQTP_CC_MODE_BBR;
		else if (opt == 2)
			ccm.mode = EQTP_CC_MODE_BBR2;
		qtpapi_ep_setopt(fs->ep_fd, EQTP_EP_OPT_NAME_CCMODE, &ccm, sizeof(ccm));
	}

	opt = nd_kvlist_get_u32(fs->kvcfg, FT_KEYNAME_QTP_DEBUG, 0);
	qtpapi_ep_setopt(fs->ep_fd, EQTP_EP_OPT_NAME_DEBUG_INFO, &opt, optlen);
	qtpapi_ep_setopt(fs->ep_fd, EQTP_EP_OPT_NAME_DEBUG, &opt, optlen);

	opt = nd_kvlist_get_u32(fs->kvcfg, FT_KEYNAME_QTP_ENABLE_FEC, 0);
	qtpapi_ep_setopt(fs->ep_fd, EQTP_EP_OPT_NAME_FEC_ENABLE, &opt, optlen);

	opt = 1;
	qtpapi_ep_setopt(fs->ep_fd, EQTP_EP_OPT_NAME_STAT_INFO, &opt, optlen);

	if (fs->nat_info.nat && fs->nat_info.choose_addr_type == E_NAT_ADDR_TYPE_RELAYED) {
		opt = QTP_TURN_PREHEADER_LEN;
		qtpapi_ep_setopt(fs->ep_fd, EQTP_EP_OPT_NAME_PRE_HEADER_LEN, &opt, optlen);
	}
}

ft_sender_t*
ft_sender_create(const char *param)
{
	ft_sender_t *fs;
	qtp_ins_config_t ins_config;

	fs = (ft_sender_t*)nd_calloc(sizeof(ft_sender_t));
	if (!fs)
		return NULL;

	fs->ch_fd = QTP_ERR_FD;
	fs->ep_fd = QTP_ERR_FD;

	fs->snd_buf = nd_alloc(FT_PROBUF_SIZE);
	fs->rcv_buf = nd_alloc(FT_PROBUF_SIZE);
	if (!fs->snd_buf || !fs->snd_buf) {
		__destroy_sender(fs);
		return NULL;
	}

	fs->kvcfg = nd_kvlist_create(0);
	nd_kvlist_parser(fs->kvcfg, param, strlen(param));

	fs->file_block_size = nd_kvlist_get_u32(fs->kvcfg, FT_KEYNAME_FILE_BLOCK_SIZE, 4096);
	if (fs->file_block_size < 1024)
		fs->file_block_size = 1024;
	if (fs->file_block_size > FT_PROBUF_SIZE - 1024)
		fs->file_block_size = FT_PROBUF_SIZE - 1024;

	fs->send_pause_cmd = nd_kvlist_get_u32(fs->kvcfg, FT_KEYNAME_SEND_PAUSE_CMD, 0);

	nd_aq_init(&fs->q);
	fs->q.destroy_node = __destroy_sq_node_cb;

	/// init qtp
	memset(&ins_config, 0, sizeof(qtp_ins_config_t));
	ins_config.protocol = EQTP_PROTOCOL_IP;
	ins_config.bind = 1;
	ins_config.evld_model = EQTP_EVLD_MODEL_SELECT;
	fs->ins = qtpapi_ins_create(&ins_config);
	if (!fs->ins) {
		__destroy_sender(fs);
		return NULL;
	}

	fs->nat_info.s = ND_INVALID_SOCKET;

	int has_nat = nd_kvlist_get_u32(fs->kvcfg, FT_KEYNAME_HAS_NAT, 0);
	if (has_nat) {
		if (0 != nd_kvlist_get_u32(fs->kvcfg, NAT_KEYNAME_IS_CHOOSER, 0)) {
			__destroy_sender(fs);
			return NULL;
		}
		fs->nat_info.s = ND_INVALID_SOCKET;
		fs->nat_info.nat = ndnat_create_ex(param, fs, __on_nat_event_cb);
		if (!fs->nat_info.nat) {
			__destroy_sender(fs);
			return NULL;
		}
		ndnat_run(fs->nat_info.nat);
	}
	else {
		fs->ch_fd = qtpapi_ch_create(fs->ins, EQTP_CH_TYPE_UDP, NULL, NULL);
		if (QTP_ERR_FD == fs->ch_fd) {
			__destroy_sender(fs);
			return NULL;
		}
	}

	fs->user_kvlist = nd_kvlist_create(0);

	fs->th.arg = fs;
	fs->th.fun_ptr = &__sender_thread;

	nd_thread_init(&fs->th);

	return fs;
}

int 
ft_sender_run(ft_sender_t* fs)
{
	if (!fs) return -1;

	nd_thread_create(&fs->th);
	return 0;
}

int
ft_sender_add_task(ft_sender_t* fs, const char* kvtext)
{
	nd_aq_node_t *node;
	nd_kvlist_t *kvlist;

	if (!fs) return -1;

	node = nd_calloc(sizeof(nd_aq_node_t));
	if (!node)
		return -1;

	kvlist = nd_kvlist_create(0);
	if (!kvlist) {
		__destroy_sq_node_cb(node);
		return -1;
	}

	node->data = kvlist;
	nd_kvlist_parser(kvlist, kvtext, strlen(kvtext));
	if (0 != nd_aq_enqueue(&fs->q, node, -1)) {
		__destroy_sq_node_cb(node);
		return -1;
	}
	return 0;
}

void 
ft_sender_stop(ft_sender_t* fs)
{
	if (!fs) return;

	if (fs->stop == 0) {
		fs->stop = 1;
		if (fs->nat_info.nat) {
			ndnat_stop(fs->nat_info.nat);
		}
		if (QTP_ERR_FD != fs->ep_fd) {
			qtpapi_ep_shutdown(fs->ep_fd, 0);
		}
		nd_aq_shutdown(&fs->q);
		nd_thread_shutdown(&fs->th);
	}
}

void 
ft_sender_wait(ft_sender_t *fs)
{
	if (!fs) return;

	nd_thread_wait(&fs->th);
}

int
ft_sender_set_opt(ft_sender_t *fs, const char* kvtext)
{
	nd_kvlist_t *kvlist;
	const char* opt;
	int err;

	if (!fs || !kvtext)
		return -1;

	err = -1;
	kvlist = nd_kvlist_create(0);
	nd_kvlist_parser(kvlist, kvtext, strlen(kvtext));
	
	opt = nd_kvlist_get(kvlist, FT_KEYNAME_OPTION, "");
	if (!opt || opt[0] == 0) {
		goto do_end;
	}

	if (0 == strcmp(opt, FT_OPTION_SET_RATE_LIMIT)) {
		int ma = nd_kvlist_get_u32(kvlist, FT_KEYNAME_MAX_RATE, 0);
		if (fs->ep_fd != QTP_ERR_FD) {
			int optlen = sizeof(int);
			qtpapi_ep_setopt(fs->ep_fd, EQTP_EP_OPT_NAME_MAX_RATE_LIMIT, (void*)&ma, optlen);
			err = 0;
		}
	}

do_end:
	nd_kvlist_destroy(kvlist);
	return err;
}

void
ft_sender_destroy(ft_sender_t *fs)
{
	if (!fs) return;

	__destroy_sender(fs);
}

static void
__destroy_sender(ft_sender_t *fs)
{
	if (!fs) return;

	nd_aq_destroy(&fs->q);

	if (QTP_ERR_FD != fs->ep_fd) {
		qtpapi_ep_close(fs->ep_fd);
		fs->ep_fd = QTP_ERR_FD;
	}

	if (QTP_ERR_FD != fs->ch_fd) {
		qtpapi_ch_close(fs->ch_fd);
		fs->ch_fd = QTP_ERR_FD;
	}

	if (fs->ins){
		qtpapi_ins_stop(fs->ins);
		qtpapi_ins_wait(fs->ins);
		qtpapi_ins_destroy(fs->ins);
		fs->ins = NULL;
	}

	nd_kvlist_destroy(fs->kvcfg);
	nd_kvlist_destroy(fs->user_kvlist);
	nd_thread_destroy(&fs->th);
	nd_free(fs->snd_buf);
	nd_free(fs->rcv_buf);

	if (fs->nat_info.nat) {
		ndnat_stop(fs->nat_info.nat);
		ndnat_wait(fs->nat_info.nat);
		ndnat_destroy(fs->nat_info.nat);
		if (fs->nat_info.s != ND_INVALID_SOCKET) {
			nd_socket_close(fs->nat_info.s);
			fs->nat_info.s = ND_INVALID_SOCKET;
		}
	}
	nd_free(fs);
}

static int
__qtp_connect(ft_sender_t *fs)
{
	char ip[32];
	int port, tmo, r;
	nd_uint64_t last_tm;
	QTP_XPOLL xpoll;
	qtp_xpoll_event_t evlst[1];
	qtp_addr_t conn_addr;

	tmo = nd_kvlist_get_u32(fs->kvcfg, FT_KEYNAME_CONNECT_TMO, 30);
	tmo *= 1000;

	if (fs->nat_info.nat) {
		qtp_ch_param_t param;

		last_tm = nd_get_ms();
		while (!__fs_check_shutdown(fs)) {
			if (fs->nat_info.choose_addr_valid) {
				ft_inet_addr_to_str2((struct sockaddr *)&fs->nat_info.choose_addr, ip, &port);
				break;
			}
			else {
				if (fs->nat_info.err) {
					fs->error = fs->nat_info.err;
					break;
				}
				nd_sleep(10);
			}
		}

		ndnat_stop(fs->nat_info.nat);

		if (!fs->nat_info.choose_addr_valid)
			return -1;

		param.os_socket = fs->nat_info.s;
		fs->ch_fd = qtpapi_ch_create(fs->ins, EQTP_CH_TYPE_UDP, NULL, &param);
		if (QTP_ERR_FD == fs->ch_fd) {
			fs->error = FT_ERR_NET;
			return -1;
		}

		/// fs->nat_info.s 由qtp接管
		fs->nat_info.s = ND_INVALID_SOCKET;
	}
	else {
		const char* remote_addr = nd_kvlist_get(fs->kvcfg, FT_KEYNAME_REMOTE_ADDR, "");
		struct sockaddr addr_tmp;

		if (0 != ft_parser_addr2(remote_addr, &addr_tmp)) {
			fs->error = FT_ERR_PARAM;
			return -1;
		}
		ft_inet_addr_to_str2((struct sockaddr *)&addr_tmp, ip, &port);
	}

	fs->ep_fd = qtpapi_ep_create(fs->ch_fd, NULL, NULL);
	if (QTP_ERR_FD == fs->ep_fd) {
		fs->error = FT_ERR_NET;
		return -1;
	}

	__fs_set_qtp_opt(fs);

	xpoll = qtpapi_xpoll_create(EQTP_XPOLL_FLAG_ONESHOT);
	if (!xpoll) {
		fs->error = FT_ERR_NET;
		return -1;
	}
	qtpapi_xpoll_bind_ep(xpoll, fs->ep_fd);
	/// 注册QTP_IO_WRITE事件等待连接完成
	qtpapi_xpoll_add_event(xpoll, fs->ep_fd, QTP_IO_WRITE, NULL);

	if (qtpapi_make_ipaddr(&conn_addr, ip, port, 0) != 0) {
		fs->error = FT_ERR_NET;
		goto end;
	}

	if (-1 == qtpapi_ep_connect(fs->ep_fd, &conn_addr, 0)) {
		fs->error = FT_ERR_NET;
		goto end;
	}

	last_tm = nd_get_ms();
	while (!__fs_check_shutdown(fs)) {
		if (nd_get_ms() - last_tm > tmo) {
			fs->error = FT_ERR_NET;
			goto end;
		}

		r = qtpapi_xpoll_wait(xpoll, evlst, 1, 100);
		if (r == -1) {
			fs->error = FT_ERR_NET;
			goto end;
		}
		else if (r > 0) {
			if (evlst[0].sig_event & QTP_IO_WRITE && evlst[0].ep_fd == fs->ep_fd){
				__chk_qtp_status(fs);

				goto end;
			}
			else{
				nd_assert(0);
				fs->error = FT_ERR_NET;
				goto end;
			}
		}

		nd_sleep(100);
	}

end:
	qtpapi_xpoll_unbind_ep(xpoll, fs->ep_fd);
	qtpapi_xpoll_close(xpoll);

	if (fs->error == 0)
		return 0;
	return -1;
}

static int
__fs_check_task_pause(ft_sender_t *fs, nd_kvlist_t *kvlist)
{
	int err;
	ft_packet_t snd_pkt;
	int notify_pause = 1;

	while (fs->pause) {
		if (__fs_check_shutdown(fs)) {
			return -1;
		}
		if (notify_pause) {
			notify_pause = 0;
			__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_PAUSE, 0, kvlist);
			if (fs->send_pause_cmd) {		
				ft_packet_zero(&snd_pkt);
				snd_pkt.cmd = FT_CMD_TASK_PAUSE;
				err = __fs_send_packet(fs, &snd_pkt);
				if (err) {
					fs->error = FT_ERR_NET;
					return err;
				}
			}
		}
		nd_sleep(100);
		continue;
	}
	if (notify_pause == 0) {
		__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_CONTINUE, 0, kvlist);
		if (fs->send_pause_cmd) {
			ft_packet_zero(&snd_pkt);
			snd_pkt.cmd = FT_CMD_TASK_CONTINUE;
			err = __fs_send_packet(fs, &snd_pkt);
			if (err) {
				fs->error = FT_ERR_NET;
				return err;
			}
		}
	}

	return 0;
}

static int __chk_qtp_status(ft_sender_t *fs)
{
	int status = -1; int len = sizeof(status);

	qtpapi_ep_getopt(fs->ep_fd, EQTP_EP_OPT_NAME_STATUS, &status, &len);
	if (status == 4)
		return 0;
	else {
		fs->error = FT_ERR_NET;
		return -1;
	}
}

static int ND_THREAD_CALL_PRO __sender_thread(void *p)
{
	ft_sender_t *fs = (ft_sender_t*)p;
	int r = __sender_thread_i(p);
	__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_QUIT, 0, NULL);
	return r;
}
static int __sender_thread_i(void *p)
{
	ft_sender_t *fs = (ft_sender_t*)p;
	int err = 0;

	if (fs->nat_info.nat) {
		/// 等待
	}
	/// connect
	__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_CONNECT_START, 0, NULL);
	err = __qtp_connect(fs);
	__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_CONNECT_END, err, NULL);
	if (err != 0)
		return -1;

	/// auth
	__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_AUTH_START, 0, NULL);
	err = __fs_auth(fs);
	__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_AUTH_END, err, NULL);
	if (err != 0)
		return -1;

	/// send file
	while (!__fs_check_shutdown(fs)) {
		nd_aq_node_t *qnode = NULL;
		nd_kvlist_t *task_kvlist;
		int task_que_completed = 0;
		const char *method;

		err = __chk_qtp_status(fs);
		if (err) {
			return err;
		}

		if (0 != nd_aq_dequeue(&fs->q, &qnode, 1000) || !qnode) {
			continue;
		}

		nd_kvlist_clear(fs->user_kvlist);
		task_kvlist = (nd_kvlist_t*)qnode->data;
		method = nd_kvlist_get(task_kvlist, FT_KEYNAME_METHOD, "");

		/// 如果指定将本端pause通知给对端，则仅允许：
		///     a. 当前是sendfile task, 且文件发送已开始且未完成，才能暂停
		/// 这是因为:
		///     1. 新任务的FT_CMD_TASK_INIT尚未发给对端，对端将无法取得被pause task的上下文(task_kvlist)
		///     2. sendfile时，sdk反馈给应用层的进度通知并非完全实时同步，应用层在调用pause时，sdk底层实际可能已经完成
		///     3. mkdir, taskque_end 等任务执行极其快速，且对端在收到FT_CMD_TASK_INIT后就立即执行了，此时本端即使pause，但对端实际却已完成
		/// 无论如何(即使不启用send_pause_cmd)，pause都可能被滞后，甚至不被执行，因此，应用层调用pause后，应该在on_event()回调函数里面
		/// 等待FT_STATUS_TASK_PAUSE消息通知，该消息指明了当前哪个任务被暂停
		if (fs->send_pause_cmd == 0) {
			err = __fs_check_task_pause(fs, task_kvlist);
			if (err) {
				__destroy_sq_node_cb(qnode);
				return err;
			}
		}
			
		if (0 == strcmp(method, FT_METHOD_SENDFILE)) {
			__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_INIT, 0, task_kvlist);
			err = __do_sendfile(fs, task_kvlist);
			__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_COMPLETED, err, task_kvlist);
		}
		else if (0 == strcmp(method, FT_METHOD_MKDIR)) {
			__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_INIT, 0, task_kvlist);
			err = __do_mkdir(fs, task_kvlist);
			__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_COMPLETED, err, task_kvlist);
		}
		else if (0 == strcmp(method, FT_METHOD_TASKQUEUE_COMPLETED)) {
			task_que_completed = 1;
			err = __do_taskqueue_completed(fs, task_kvlist);
			__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_TASKQUEUE_COMPLETED, err, task_kvlist);
		}
		else {
			err = -1;
		}

		__destroy_sq_node_cb(qnode);

		if (err || task_que_completed)
			return err;
	}

	return 0;
}

static int __fs_send_packet(ft_sender_t *fs, ft_packet_t *pkt)
{
	int comp = 0, r, pkt_len;

	pkt_len = ft_packet_cdr_size(pkt);
	r = ft_packet_write(fs->snd_buf, FT_PROBUF_SIZE, pkt);
	if (r < 0)
		return -1;

	while (!__fs_check_shutdown(fs)) {
		if (comp == pkt_len)
			break;
		r = qtpapi_ep_send(fs->ep_fd, fs->snd_buf + comp, pkt_len - comp, 100, QTP_SFLAG_SND_N);
		if (r == -1)
			return -1;
		else if (r > 0)
			comp += r;

		nd_assert(comp <= pkt_len);
	}
	return (comp == pkt_len) ? 0 : -1;
}

static int __fs_qtp_recv_n(ft_sender_t *fs, char* buf, int buf_len)
{
	int comp = 0, r;
	while (!__fs_check_shutdown(fs)) {
		if (comp == buf_len)
			break;
		r = qtpapi_ep_recv(fs->ep_fd, buf + comp, buf_len - comp, 300, QTP_RFLAG_RCV_N);
		if (r == -1)
			return -1;
		else if (r > 0)
			comp += r;
	}
	return (comp == buf_len) ? 0 : -1;
}

static int __fs_recv_packet(ft_sender_t *fs, ft_packet_t *pkt)
{
	int total;
	if (0 != __fs_qtp_recv_n(fs, fs->rcv_buf, FT_PACKET_HEAD_LEN))
		return -1;

	total = ntohl(*((nd_uint32_t*)fs->rcv_buf));
	if (total - FT_PACKET_HEAD_LEN > 0) {
		if (0 != __fs_qtp_recv_n(fs, fs->rcv_buf + FT_PACKET_HEAD_LEN, total - FT_PACKET_HEAD_LEN))
			return -1;
	}

	if (-1 == ft_packet_read(fs->rcv_buf, total, pkt))
		return -1;

	return 0;
}

#if 1
///
static int __fs_qtp_recv_n_x(ft_sender_t *fs, char* buf, int buf_len, recv_callback_t *rc)
{
	int comp = 0, r;
	while (!__fs_check_shutdown(fs)) {
		if (comp == buf_len)
			break;
		r = qtpapi_ep_recv(fs->ep_fd, buf + comp, buf_len - comp, 300, QTP_RFLAG_RCV_N);
		if (r == -1)
			return -1;
		else if (r > 0)
			comp += r;

		if (rc && rc->recv_cb) {
			rc->recv_cb(rc);
		}
	}
	return (comp == buf_len) ? 0 : -1;
}

static int __fs_recv_packet_x(ft_sender_t *fs, ft_packet_t *pkt, recv_callback_t *rc)
{
	int total;
	if (0 != __fs_qtp_recv_n_x(fs, fs->rcv_buf, FT_PACKET_HEAD_LEN, rc))
		return -1;

	total = ntohl(*((nd_uint32_t*)fs->rcv_buf));
	if (total - FT_PACKET_HEAD_LEN > 0) {
		if (0 != __fs_qtp_recv_n_x(fs, fs->rcv_buf + FT_PACKET_HEAD_LEN, total - FT_PACKET_HEAD_LEN, rc))
			return -1;
	}

	if (-1 == ft_packet_read(fs->rcv_buf, total, pkt))
		return -1;

	return 0;
}
#endif

static int __fs_auth(ft_sender_t *fs)
{
	nd_string_t str;
	ft_packet_t snd_pkt, rcv_pkt;
	ft_packet_zero(&snd_pkt);
	ft_packet_zero(&rcv_pkt);

	nd_string_init(&str);
	nd_string_resize(&str, 2048);
	nd_string_format(&str,
		FT_KEYNAME_AUTH_MSG":%s\r",
		nd_kvlist_get(fs->kvcfg, FT_KEYNAME_AUTH_MSG, ""));

	ft_str_append_user_inet_field(&str, fs->kvcfg);

	snd_pkt.cmd = FT_CMD_AUTH;
	snd_pkt.kvtext.data = str.data;
	snd_pkt.kvtext.len = str.len;

	if (0 != __fs_send_packet(fs, &snd_pkt)) {
		fs->error = FT_ERR_NET;
		nd_string_release(&str);
		return -1;
	}

	nd_string_release(&str);

	if (0 != __fs_recv_packet(fs, &rcv_pkt)) {
		fs->error = FT_ERR_NET;
		return -1;
	}

	if (rcv_pkt.cmd != FT_CMD_AUTH_ACK || 0 != rcv_pkt.ret) {
		fs->error = FT_ERR_AUTH_MSG;
		return -1;
	}

	return 0;
}

static int __fs_file_init(ft_sender_t *fs, send_file_info_t *si)
{
	nd_string_t str;
	char *ptr;
	char uuid[64];
	int len = 0;
	nd_kvlist_t *kvlst;
	ft_packet_t snd_pkt, rcv_pkt;

	ptr = nd_string_rfind_chr(&si->filename, ND_PATH_SEPCH);
	if (!ptr) {
		fs->error = FT_ERR_PARAM;
		return -1;
	}
	ptr++;
	if (*ptr == 0){
		fs->error = FT_ERR_PARAM;
		return -1;
	}

	ft_packet_zero(&snd_pkt);
	ft_packet_zero(&rcv_pkt);

	nd_string_init(&str);
	nd_string_resize(&str, 2048);

	if (1) {
		nd_string_append_fmt(&str, "%s|%llu|%llu", si->filename.data, si->st.file_size, si->st.file_mtime);
		ft_md5_buf(str.data, str.len, uuid);
	}

	nd_string_clear(&str);
	nd_string_format(&str,
		FT_KEYNAME_METHOD":%s\r"
		FT_KEYNAME_TASK_TOKEN":%s\r"
		FT_KEYNAME_FILE_NAME":%s\r"
		FT_KEYNAME_SHORT_PATH":%s\r"
		FT_KEYNAME_FILE_SIZE":%llu\r"
		FT_KEYNAME_FILE_UUID":%s\r"
		FT_KEYNAME_FILE_ENABLE_BREAKPOINT":%s\r",
		nd_kvlist_get(si->task_kvlst, FT_KEYNAME_METHOD, ""),
		nd_kvlist_get(si->task_kvlst, FT_KEYNAME_TASK_TOKEN, ""),
		ptr,
		nd_kvlist_get(si->task_kvlst, FT_KEYNAME_SHORT_PATH, ""),
		si->st.file_size,
		uuid,
		nd_kvlist_get(si->task_kvlst, FT_KEYNAME_FILE_ENABLE_BREAKPOINT, "")
		);

	ft_str_append_user_inet_field(&str, si->task_kvlst);

	snd_pkt.cmd = FT_CMD_TASK_INIT;
	snd_pkt.kvtext.data = str.data;
	snd_pkt.kvtext.len = str.len;

	if (0 != __fs_send_packet(fs, &snd_pkt)) {
		fs->error = FT_ERR_NET;
		nd_string_release(&str);
		return -1;
	}

	nd_string_release(&str);

	if (0 != __fs_recv_packet(fs, &rcv_pkt)) {
		fs->error = FT_ERR_NET;
		return -1;
	}

	if (rcv_pkt.cmd != FT_CMD_TASK_INIT_ACK || 0 != rcv_pkt.ret) {
		fs->error = FT_ERR_NET;
		return -1;
	}

	kvlst = nd_kvlist_create(0);
	nd_kvlist_parser(kvlst, rcv_pkt.kvtext.data, rcv_pkt.kvtext.len);

	si->start_pos = nd_kvlist_get_u64(kvlst, "start_pos", 0);
	if (si->start_pos > si->st.file_size) {
		if (0 == nd_kvlist_get_u32(si->task_kvlst, FT_KEYNAME_FILE_ENABLE_BREAKPOINT, 0)) {
			fs->error = FT_ERR_FILE_NOMATCH;
			nd_kvlist_destroy(kvlst);
			return -1;
		}
		else {
			/// 启用断点续传时,如果接收方与发送方文件不匹配,为避免该文件总是发送失败，因此强制对端从0开始
			si->start_pos = 0;
			ft_packet_zero(&snd_pkt);
			snd_pkt.cmd = FT_CMD_FILE_RESET_START_POS;
			if (0 != __fs_send_packet(fs, &snd_pkt)) {
				fs->error = FT_ERR_NET;
				nd_kvlist_destroy(kvlst);
				return -1;
			}
		}
	}

	nd_kvlist_destroy(kvlst);

	if (0 != nd_file_seek(si->fd, si->start_pos)) {
		fs->error = FT_ERR_FILE;
		return -1;
	}

	nd_kvlist_set_u64(si->task_kvlst, FT_OUT_KEYNAME_FILE_START_POS, si->start_pos);

	return 0;
}

static int __do_sendfile(ft_sender_t *fs, nd_kvlist_t *task_kvlist)
{
	int err;
	send_file_info_t si;

	memset(&si, 0, sizeof(send_file_info_t));
	nd_string_init(&si.filename);
	si.task_kvlst = task_kvlist;
	si.fd = ND_INVALID_FILE;
	nd_string_assign(&si.filename, nd_kvlist_get(task_kvlist, FT_KEYNAME_FULL_FILE_NAME, ""), ND_STRING_NOLEN);
	nd_string_replace_chr(&si.filename, ND_PATH_SEPCH_OTHER, ND_PATH_SEPCH);

	si.update_inter_tm = nd_kvlist_get_u32(si.task_kvlst, FT_KEYNAME_FILE_UPDATE_TIME, 1000);
	if (si.update_inter_tm < 100) si.update_inter_tm = 100;

	err = __sendfile(fs, &si);

	if (si.fd != ND_INVALID_FILE)
		nd_file_close(si.fd);

	nd_string_release(&si.filename);
	return err;
}

static nd_uint64_t __get_file_ack_pos(ft_sender_t *fs, send_file_info_t *si)
{
	nd_uint64_t	ack_bytes_curr, unack_bytes, ack_pos;
	int opt_len;
	ack_bytes_curr = 0;
	opt_len = sizeof(ack_bytes_curr);
	qtpapi_ep_getopt(fs->ep_fd, EQTP_EP_OPT_NAME_ACK_BYTES, &ack_bytes_curr, &opt_len);

	/// 已发送数据 - 已ack数据 = 未确认的数据(即还在qtp协议栈缓冲区. 注意, 这里指应用层所有未被确认的数据，即包含应用层协议头在内)
	unack_bytes = si->realtime_rate.total_send_bytes - (ack_bytes_curr - si->realtime_rate.start_ack_bytes);
	if (unack_bytes > fs->file_block_size) {
		/// 尽可能减掉协议头的长度，但可能存在几个协议头长度的偏差)
		unack_bytes -= (unack_bytes / fs->file_block_size) * FT_PACKET_HEAD_LEN;
	}
	/// 已发送文件长度 - 未确认的数据 = 实际对端接收的文件长度
	ack_pos = si->curr_pos - unack_bytes;
	if (ack_pos > si->curr_pos)
		ack_pos = si->curr_pos;

	return ack_pos;
}
static void __recv_cb_notify_file_pos(recv_callback_t *rc)
{
	nd_uint64_t curr_tm = nd_get_ms();

	if (curr_tm - rc->last_tm > rc->si->update_inter_tm) {
		int rate = 0, rate_len = sizeof(int);
		nd_uint64_t	ack_pos = __get_file_ack_pos(rc->fs, rc->si);
		nd_kvlist_set_u64(rc->si->task_kvlst, FT_OUT_KEYNAME_FILE_CURR_ACK_POS, ack_pos);

		
		qtpapi_ep_getopt(rc->fs->ep_fd, EQTP_EP_OPT_NAME_ACK_RATE, &rate, &rate_len);
		nd_kvlist_set_u32(rc->si->task_kvlst, FT_OUT_KEYNAME_FILE_ACK_RATE, rate);

		__fs_notify_event(rc->fs, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_UPDATE, 0, rc->si->task_kvlst);
		rc->last_tm = curr_tm;
	}
}

static int __sendfile(ft_sender_t *fs, send_file_info_t *si)
{
	int err = 0;
	int rd_len;
	size_t got;
	ft_packet_t snd_pkt, rcv_pkt;
	nd_uint64_t last_tm;
	
	int opt_len;

	if (si->filename.len == 0)
		return -1;
#ifdef __ND_WIN32__
	{
		wchar_t *ws = nd_str_utf8_to_wcs(si->filename.data);
		if (!ws)
			return -1;
		si->fd = CreateFileW(ws, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
		nd_free(ws);
		if (si->fd == ND_INVALID_FILE) {
			fs->error = FT_ERR_FILE;
			return -1;
		}
	}
#else
	si->fd = open(si->filename.data, O_RDONLY, 0640);
	if (si->fd == ND_INVALID_FILE) {
		fs->error = FT_ERR_FILE;
		return -1;
	}
#endif

	if (0 != nd_file_stat(si->fd, &si->st)) {
		fs->error = FT_ERR_FILE;
		return -1;
	}

	nd_kvlist_set_u64(si->task_kvlst, FT_OUT_KEYNAME_FILE_SIZE, si->st.file_size);

	if (0 != __fs_file_init(fs, si))
		return -1;

	/// 应101ppt要求，刚开始传输时，先notify当前已发送位置（断点续传），
	/// 因为@__fs_file_init()会重新校验并协商断点续传起始位置，所以在此notify
	{
		nd_kvlist_set_u64(si->task_kvlst, FT_OUT_KEYNAME_FILE_CURR_POS, si->curr_pos);
		nd_kvlist_set_u64(si->task_kvlst, FT_OUT_KEYNAME_FILE_CURR_ACK_POS, si->curr_pos);
		__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_UPDATE, 0, si->task_kvlst);
	}

	err = 0;
	last_tm = 0;/// nd_get_ms();

	opt_len = sizeof(si->realtime_rate.start_ack_bytes);
	qtpapi_ep_getopt(fs->ep_fd, EQTP_EP_OPT_NAME_ACK_BYTES, &si->realtime_rate.start_ack_bytes, &opt_len);

	while (1) {
		if (__fs_check_shutdown(fs)) {
			err = -1;
			break;
		}

		/// 不会溢出
		if (si->start_pos + si->curr_pos + fs->file_block_size < si->st.file_size)
			rd_len = fs->file_block_size;
		else
			rd_len = (int)(si->st.file_size - si->start_pos - si->curr_pos);
		if (rd_len == 0)
			break;

		/// 这里检查pause,确保文件数据未发完
		err = __fs_check_task_pause(fs, si->task_kvlst);
		if (err)
			break;

		got = 0;
		if (0 != nd_file_read(si->fd, fs->snd_buf + FT_PACKET_HEAD_LEN, rd_len, &got) || got != rd_len) {
			fs->error = FT_ERR_FILE;
			err = -1;
			break;
		}

		ft_packet_zero(&snd_pkt);
		snd_pkt.cmd = FT_CMD_FILE_DATA;
		snd_pkt.data.len = rd_len;
		snd_pkt.only_wr_head = 1;

		err = __fs_send_packet(fs, &snd_pkt);
		if (err) {
			fs->error = FT_ERR_NET;
			break;
		}

		si->curr_pos += rd_len;
		si->realtime_rate.total_send_bytes += ft_packet_cdr_size(&snd_pkt);

		if (nd_get_ms() - last_tm > si->update_inter_tm) {	
			int rate = 0, rate_len = sizeof(int);
			qtpapi_ep_getopt(fs->ep_fd, EQTP_EP_OPT_NAME_SND_RATE, &rate, &rate_len);
			nd_kvlist_set_u32(si->task_kvlst, FT_OUT_KEYNAME_FILE_RATE, rate);
			nd_kvlist_set_u64(si->task_kvlst, FT_OUT_KEYNAME_FILE_CURR_POS, si->curr_pos);

			if (1) {
				/// 增加对已ack数据的获取 2018-07-17
				nd_uint64_t	ack_pos = __get_file_ack_pos(fs, si);
				nd_kvlist_set_u64(si->task_kvlst, FT_OUT_KEYNAME_FILE_CURR_ACK_POS, ack_pos);

				rate = 0, rate_len = sizeof(int);
				qtpapi_ep_getopt(fs->ep_fd, EQTP_EP_OPT_NAME_ACK_RATE, &rate, &rate_len);
				nd_kvlist_set_u32(si->task_kvlst, FT_OUT_KEYNAME_FILE_ACK_RATE, rate);
			}
			
			__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_UPDATE, 0, si->task_kvlst);
			last_tm = nd_get_ms();
		}
	}

	if (si->start_pos + si->curr_pos != si->st.file_size) {
		err = -1;
	}

	if (err == 0 && si->start_pos + si->curr_pos == si->st.file_size) {

		int need_notify = 0;
		int rate = 0, rate_len = sizeof(int);
		qtpapi_ep_getopt(fs->ep_fd, EQTP_EP_OPT_NAME_SND_RATE, &rate, &rate_len);
		nd_kvlist_set_u32(si->task_kvlst, FT_OUT_KEYNAME_FILE_RATE, rate);
		nd_kvlist_set_u64(si->task_kvlst, FT_OUT_KEYNAME_FILE_CURR_POS, si->curr_pos);

		ft_packet_zero(&rcv_pkt);
#if 1
		{
			recv_callback_t rc;
			rc.last_tm = 0;
			rc.fs = fs;
			rc.recv_cb = &__recv_cb_notify_file_pos;
			rc.si = si;
			err = __fs_recv_packet_x(fs, &rcv_pkt, &rc);
			need_notify = 1;
		}
#else
		{
			__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_UPDATE, 0, si->task_kvlst);
			err = __fs_recv_packet(fs, &rcv_pkt);
		}
#endif
		if (err == 0) {
			if (rcv_pkt.cmd != FT_CMD_TASK_COMPLETED || 0 != rcv_pkt.ret) {
				fs->error = FT_ERR_NET;
				err = -1;
			}
			/// 发送完成，确保 FT_OUT_KEYNAME_FILE_CURR_ACK_POS 被设为正确的值
			nd_kvlist_set_u64(si->task_kvlst, FT_OUT_KEYNAME_FILE_CURR_ACK_POS, si->curr_pos);
			if (need_notify) {
				__fs_notify_event(fs, FT_EVENT_TYPE_STATUS, FT_STATUS_TASK_UPDATE, 0, si->task_kvlst);
			}
		}
	}

	return err;
}

static int __do_mkdir(ft_sender_t *fs, nd_kvlist_t *task_kvlst)
{
	nd_string_t str;
	ft_packet_t snd_pkt, rcv_pkt;

	ft_packet_zero(&snd_pkt);

	nd_string_init(&str);
	nd_string_resize(&str, 1024);

	nd_string_format(&str,
		FT_KEYNAME_METHOD":%s\r"
		FT_KEYNAME_TASK_TOKEN":%s\r"
		FT_KEYNAME_DIR_PATH":%s\r",
		FT_METHOD_MKDIR,
		nd_kvlist_get(task_kvlst, FT_KEYNAME_TASK_TOKEN, ""),
		nd_kvlist_get(task_kvlst, FT_KEYNAME_DIR_PATH, "")
		);

	ft_str_append_user_inet_field(&str, task_kvlst);

	snd_pkt.cmd = FT_CMD_TASK_INIT;
	snd_pkt.kvtext.data = str.data;
	snd_pkt.kvtext.len = str.len;

	if (0 != __fs_send_packet(fs, &snd_pkt)) {
		fs->error = FT_ERR_NET;
		nd_string_release(&str);
		return -1;
	}

	nd_string_release(&str);

	ft_packet_zero(&rcv_pkt);
	if (0 != __fs_recv_packet(fs, &rcv_pkt)) {
		fs->error = FT_ERR_NET;
		return -1;
	}

	if (rcv_pkt.cmd != FT_CMD_TASK_COMPLETED || 0 != rcv_pkt.ret) {
		fs->error = FT_ERR_NET;
		return -1;
	}

	return 0;
}

static int __do_taskqueue_completed(ft_sender_t *fs, nd_kvlist_t *task_kvlst)
{
	nd_string_t str;
	ft_packet_t snd_pkt, rcv_pkt;
	int err;

	nd_string_init(&str);
	nd_string_resize(&str, 1024);

	nd_string_format(&str,
		FT_KEYNAME_METHOD":%s\r"
		FT_KEYNAME_TASK_TOKEN":%s\r",
		FT_METHOD_TASKQUEUE_COMPLETED,
		nd_kvlist_get(task_kvlst, FT_KEYNAME_TASK_TOKEN, "")
		);

	ft_str_append_user_inet_field(&str, task_kvlst);

	ft_packet_zero(&snd_pkt);
	snd_pkt.cmd = FT_CMD_TASKQUEUE_COMPLETED;
	snd_pkt.kvtext.data = str.data;
	snd_pkt.kvtext.len = str.len;

	err = __fs_send_packet(fs, &snd_pkt);
	if (err) {
		fs->error = FT_ERR_NET;
		return err;
	}

	ft_packet_zero(&rcv_pkt);
	err = __fs_recv_packet(fs, &rcv_pkt);
	if (err)
		fs->error = FT_ERR_NET;

	return err;
}

static void __on_nat_event_cb(void* nat, int type, int msg, int err, void *task_kvlst, void *user_kvlst)
{
	/// 注意: nat的event是在nat的线程上下文执行的
	ft_sender_t *fs = (ft_sender_t*)ndnat_get_user_data(nat);
	if (!fs)
		return;
	if (type != NAT_EVENT_TYPE_STATUS)
		return;

	switch (msg) {
	case NAT_STATUS_SEND_CMD:
	{
		fs->on_event(fs, type, msg, err, task_kvlst, user_kvlst);
	}
	break;
	case NAT_STATUS_COMPLETED:
	{
		if (err == 0) {
			ft_addr_3parts_t *lst;
			const char *addr = nd_kvlist_get(task_kvlst, NAT_KEYNAME_3PARTS_ADDR_LIST, "");

			lst = ft_parser_addr_3parts_list(addr);
			if (lst) {
				memcpy((void*)&fs->nat_info.choose_addr, &lst->addr, sizeof(struct sockaddr_in));
				fs->nat_info.choose_addr_type = lst->type;
				ft_free_addr_3parts_list(lst);
			}

			fs->nat_info.s = (ND_SOCKET)nd_kvlist_get_u64(task_kvlst, NAT_KEYNAME_OUT_RAW_SOCKET, ND_INVALID_SOCKET);
			fs->nat_info.choose_addr_valid = 1;
		}
		else {
			fs->nat_info.err = err;
		}

		fs->on_event(fs, type, msg, err, task_kvlst, user_kvlst);
	}
	break;
	default:
		break;
	}
}