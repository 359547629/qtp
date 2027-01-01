#include "nd_core/nd_core.h"
#include "protocol/qtp_api.h"
#include <map>

#define QTP_LOG		//printf
#define QTP_LOG_ARGS		printf

#define ONE_CYCLE_SEND		(8*1024)
#define ONE_CYCLE_RECV		(8*1024)
#define HDR_LEN				4
#define BUSI_TMO			(20*1000)

#define REPLY_PKT_LEN		(256)

void test_udp(nd_kvlist_t *kvlst);

struct qtp_atom
{
	qtp_atom(){
		nd_atom_init(&this->a_, 0);
	}
	~qtp_atom(){
		nd_atom_destroy(&this->a_);
	}
	nd_atom_t a_;
};

qtp_atom  g_atom_cnt;

#ifdef __cplusplus
extern "C" {
#endif

	void qtp_thread_start_cb(int arg)
	{
#if 0
#ifdef __ND_WIN32__
#if 0
		/// 如果cpu不够多， 绑定后性能反而变差
		int a = nd_atom_inc(&g_atom_cnt.a_);
		HANDLE h = GetCurrentThread();
		SetThreadAffinityMask(h, 0x0001 < (a - 1));
#endif
#else
		int i;
		cpu_set_t mask;
		CPU_ZERO(&mask);
		for (i = 4; i < 8; i++) {
			CPU_SET(i, &mask);
		}
		/* 设置cpu 亲和性(affinity)*/
		if (pthread_setaffinity_np(pthread_self(), sizeof(mask), &mask) < 0) {
			fprintf(stderr, "set thread affinity failed\n");
		}
#endif
#endif
	}

#ifdef __cplusplus
}
#endif

struct qtp_packet
{
	qtp_packet()
	{
		len_ = 0;
		rd_pos_ = wr_pos_ = 0;
		buf_ = NULL;
	}
	~qtp_packet()
	{
		if (this->buf_) {
			delete[]this->buf_;
		}
	}
	int create(int len)
	{
		this->len_ = len;
		this->buf_ = new char[this->len_];
		if (!this->buf_)
			return -1;

		return 0;
	}
	char* rd_ptr(){ return this->buf_ + rd_pos_; }
	char* wr_ptr(){ return this->buf_ + wr_pos_; }
public:
	int len_;
	int rd_pos_;
	int wr_pos_;
	char *buf_;
};

class thread_base
{
public:
	thread_base(){
		memset(&this->th_, 0, sizeof(this->th_));
		this->th_.arg = this;
		this->th_.fun_ptr = &thread_base::__thread_fun;

		nd_thread_init(&this->th_);
	}
	virtual ~thread_base(){
		nd_thread_destroy(&this->th_);
	}
public:
	virtual void svc() = 0;
	virtual void shut_down() { nd_thread_shutdown(&this->th_); }
	bool is_shut_down() { return (this->th_.shut_down != 0); }
	virtual int wait(int msec) {
		return nd_thread_time_wait(&this->th_, msec);
	}
	virtual int wait() {
		return nd_thread_wait(&this->th_);
	}
	virtual bool active(){
		if (0 == nd_thread_create(&this->th_)) {
			return true;
		}
		return false;
	}
public:
	nd_thread_t th_;
private:
	static int ND_THREAD_CALL_PRO __thread_fun(void* arg)
	{
		thread_base* p = (thread_base*)arg;
		p->svc();
		return 0;
	}
};

class qtp_server : public thread_base
{
public:
	struct ep_info
	{
		ep_info(qtp_server *q){
			this->qtp_ = q;
			this->fd_ = QTP_ERR_FD;
			this->err_ = 0;
			this->tmo_err_ = 0;
			this->epid_str_[0] = 0;
			this->begin_tm_ = this->end_tm_ = 0;
			this->rtt_ = 0;
			this->snd_cnt_ = this->rcv_cnt_ = 0;
			this->curr_snd_pkt_ = NULL;
			this->curr_rcv_pkt_ = NULL;
			this->rcv_hdr_len_ = 0;
			this->finished_ = 0;
			this->can_snd_ = 0;
			this->can_rcv_ = 1;
		}
		~ep_info(){
			if (fd_ != QTP_ERR_FD)
				qtpapi_ep_close(fd_);
			if (this->curr_snd_pkt_)
				delete this->curr_snd_pkt_;
			if (this->curr_rcv_pkt_)
				delete this->curr_rcv_pkt_;
		}
		void on_connected()
		{
			if (this->fd_ == QTP_ERR_FD) {
				nd_assert(0);
				this->err_ = 1;
				return;
			}
			get_epid();

			int keepalive = this->qtp_->ep_keeplive_sec_;
			qtpapi_ep_setopt(this->fd_, EQTP_EP_OPT_NAME_KEEPALIVE_TMO, &keepalive, sizeof(int));

			qtpapi_xpoll_add_event(this->qtp_->xpoll_, this->fd_, QTP_IO_READ, NULL);
		}
		void get_epid()
		{
			char epid[16];
			int epid_len = 16;
			/// 获取16字节EPID
			qtpapi_ep_getopt(this->fd_, EQTP_EP_OPT_NAME_UID, epid, &epid_len);
			/// 转为字符串格式
			qtpapi_epid_to_str(epid, this->epid_str_);
			/// 末尾加0
			this->epid_str_[32] = '\0';
		}
		qtp_packet* make_reply_packet(int len)
		{
			qtp_packet *pkt = new qtp_packet;
			if (!pkt ||
				0 != pkt->create(len + HDR_LEN)) {
				this->err_ = 1;
				if (pkt) {
					delete pkt;
				}
				return NULL;
			}
			*(nd_uint32_t*)pkt->buf_ = htonl(len);
			return pkt;
		}
		void on_send_packet(qtp_packet *pkt)
		{
			this->snd_cnt_++;
			delete pkt;
			qtpapi_xpoll_add_event(this->qtp_->xpoll_, this->fd_, QTP_IO_READ, NULL);
		}
		int is_error(){ return (this->err_ || this->tmo_err_) ? 1 : 0; }

		void do_check(nd_uint64_t curr_tm)
		{
		}
		void send()
		{
			int total_snd = 0;
			int r = 0;

			if (!this->curr_snd_pkt_) {
				return;
			}

			int snd = nd_min(this->curr_snd_pkt_->len_ - this->curr_snd_pkt_->rd_pos_, ONE_CYCLE_SEND);
			r = qtpapi_ep_send(this->fd_, this->curr_snd_pkt_->buf_ + this->curr_snd_pkt_->rd_pos_, snd, 0, 0);

			if (r == -1) {
				QTP_LOG("qtpapi_ep_send failed, ep=%d(%s), r=%d, err_code=%d\r\n", this->fd_, this->epid_str_, r, qtpapi_ep_geterr(this->fd_));
				this->err_ = 1;
				return;
			}

			if (r > 0) {
				this->curr_snd_pkt_->rd_pos_ += r;
				if (this->curr_snd_pkt_->rd_pos_ == this->curr_snd_pkt_->len_) {
					on_send_packet(this->curr_snd_pkt_);
					this->curr_snd_pkt_ = NULL;
					return;
				}
			}

			qtpapi_xpoll_add_event(this->qtp_->xpoll_, this->fd_, QTP_IO_WRITE, NULL);
		}

		void recv()
		{
			if (is_error()) return;

			if (!this->curr_rcv_pkt_) {
				int r = qtpapi_ep_recv(this->fd_, this->rcv_hdr_ + this->rcv_hdr_len_, HDR_LEN - this->rcv_hdr_len_, 0, 0);
				if (r == -1) {
					this->err_ = 1;
					QTP_LOG("qtpapi_ep_recv failed, ep=%d(%s), r=%d, err_code=%d\r\n", this->fd_, this->epid_str_, r, qtpapi_ep_geterr(this->fd_));
					return;
				}
				if (r == -2) {
					qtpapi_xpoll_add_event(this->qtp_->xpoll_, this->fd_, QTP_IO_READ, NULL);
					return;
				}
				this->rcv_hdr_len_ += r;
				if (this->rcv_hdr_len_ < HDR_LEN) {
					qtpapi_xpoll_add_event(this->qtp_->xpoll_, this->fd_, QTP_IO_READ, NULL);
					return;
				}
				int pkt_len = ntohl(*(nd_uint32_t*)this->rcv_hdr_);
				this->curr_rcv_pkt_ = new qtp_packet;
				if (!this->curr_rcv_pkt_ || 0 != this->curr_rcv_pkt_->create(pkt_len)) {
					this->err_ = 1;
					if (this->curr_rcv_pkt_) {
						delete this->curr_rcv_pkt_;
						this->curr_rcv_pkt_ = NULL;
					}
					QTP_LOG("fd=%d(%s), recv(): no buf\r\n", this->fd_, this->epid_str_);
					return;
				}
				this->rcv_hdr_len_ = 0;
			}

			int rcv = nd_min(this->curr_rcv_pkt_->len_ - this->curr_rcv_pkt_->wr_pos_, ONE_CYCLE_RECV);
			int r = qtpapi_ep_recv(this->fd_, this->curr_rcv_pkt_->buf_ + this->curr_rcv_pkt_->wr_pos_, rcv, 0, 0);

			if (r == -1) {
				this->err_ = 1;
				QTP_LOG("qtpapi_ep_recv failed, ep=%d(%s), r=%d, err_code=%d\r\n", this->fd_, this->epid_str_, r, qtpapi_ep_geterr(this->fd_));
				return;
			}

			if (r > 0) {
				this->curr_rcv_pkt_->wr_pos_ += r;
				if (this->curr_rcv_pkt_->wr_pos_ == this->curr_rcv_pkt_->len_) {
					qtp_packet *pkt = this->curr_rcv_pkt_;
					this->curr_rcv_pkt_ = NULL;
					on_recv_packet(pkt);
					/// wait for send
					return;
				}
			}

			qtpapi_xpoll_add_event(this->qtp_->xpoll_, this->fd_, QTP_IO_READ, NULL);
		}

		void on_recv_packet(qtp_packet *pkt)
		{
			this->rcv_cnt_++;
			if (!this->curr_snd_pkt_) {
				this->curr_snd_pkt_ = make_reply_packet(pkt->len_);
				if (!this->curr_snd_pkt_) {
					QTP_LOG("fd=%d(%s), recv(): no buf\r\n", this->fd_, this->epid_str_);
					this->err_ = 1;
					return;
				}
			}
			
			delete pkt;

			qtpapi_xpoll_add_event(this->qtp_->xpoll_, this->fd_, QTP_IO_WRITE, NULL);
		}

		int err_;
		int tmo_err_;
		int can_snd_, can_rcv_;
		QTP_FD fd_;
		qtp_server	*qtp_;
		char		epid_str_[33];
		nd_uint64_t	begin_tm_, end_tm_, rtt_;
		nd_int_t	snd_cnt_, rcv_cnt_;
		qtp_packet	*curr_snd_pkt_;
		qtp_packet	*curr_rcv_pkt_;
		char		rcv_hdr_[HDR_LEN];
		int			rcv_hdr_len_;
		int			finished_;
	};
public:
	qtp_server()
	{
		this->ch_ = QTP_ERR_FD;
		this->listen_fd_ = QTP_ERR_FD;
		this->xpoll_ = NULL;
		this->clients_cnt_ = 0;
		this->err_cnt_ = 0;
		this->use_qevent_ = 1;
		this->log_enable_ = 1;
		this->ep_log_on_ = 0;
		this->env_init_ = 0;
	}
	~qtp_server()
	{
		/// close xpoll
		if (this->xpoll_) {
			qtpapi_xpoll_close(this->xpoll_);
			this->xpoll_ = NULL;
		}

		/// close clients
		std::map<QTP_FD, ep_info*>::iterator it = this->clients_.begin();
		for (; it != this->clients_.end();) {
			ep_info *ep = it->second;
			this->clients_.erase(it++);
			delete ep;
		}

		/// close listen
		if (this->listen_fd_ != QTP_ERR_FD) {
			qtpapi_ep_close(this->listen_fd_);
			this->listen_fd_ = QTP_ERR_FD;
		}

		/// close channel;
		if (this->ch_ != QTP_ERR_FD) {
			qtpapi_ch_close(this->ch_);
			this->ch_ = QTP_ERR_FD;
		}

		if (this->ins_) {
			/// 因为我们在创建ins时, 指定了bind = 1, 所以ins由qtp自动释放
			/// do nothing
		}

		/// env
		if (this->env_init_)
			qtpapi_env_uninit();
	}
	int parse_argv()
	{
		this->max_client_ = nd_kvlist_get_u32(this->kvlst_, "max_eps", 0);
		printf("max_eps=%d\r\n", this->max_client_);
		if (this->max_client_ < 1) {
			printf("invalid [max_eps]\r\n");
			return -1;
		}

		this->listen_port_ = nd_kvlist_get_u32(this->kvlst_, "port", 1);
		printf("port=%d\r\n", this->listen_port_);

		this->ep_keeplive_sec_ = nd_kvlist_get_u32(this->kvlst_, "ep_keeplive", 30);
		QTP_LOG_ARGS("ep_keeplive=%d\r\n", this->ep_keeplive_sec_);
		if (this->ep_keeplive_sec_ < 5) {
			printf("invalid [ep_keeplive]\r\n");
			return -1;
		}

		this->use_qevent_ = nd_kvlist_get_u32(this->kvlst_, "use_qevent", 1);
		QTP_LOG_ARGS("use_qevent=%d\r\n", this->use_qevent_);

		this->use_tq_wheel_ = nd_kvlist_get_u32(this->kvlst_, "use_tq_wheel", 1);
		QTP_LOG_ARGS("use_tq_wheel=%d\r\n", this->use_tq_wheel_);

		/// pool
		this->pool_enable_ = nd_kvlist_get_u32(this->kvlst_, "pool_enable", 0);
		QTP_LOG_ARGS("pool_enable=%d\r\n", this->pool_enable_);

		this->ep_pool_size_ = nd_kvlist_get_u32(this->kvlst_, "ep_pool_size", -1);
		QTP_LOG_ARGS("ep_pool_size=%d\r\n", this->ep_pool_size_);

		/// log
		this->log_enable_ = nd_kvlist_get_u32(this->kvlst_, "log", 0);
		QTP_LOG_ARGS("log=%d\r\n", this->log_enable_);

		this->ep_log_on_ = nd_kvlist_get_u32(this->kvlst_, "log_ep", 0);
		QTP_LOG_ARGS("log_ep=%d\r\n", this->ep_log_on_);

		/// demo
		this->demo_xpoll_ev_cnt_ = nd_kvlist_get_u32(this->kvlst_, "demo_ev_cnt", 4096);
		QTP_LOG_ARGS("demo_ev_cnt=%d\r\n", this->demo_xpoll_ev_cnt_);
		if (this->demo_xpoll_ev_cnt_ < 1) {
			printf("invalid [demo_ev_cnt]\r\n");
			return -1;
		}

		return 0;
	}
	int open(nd_kvlist_t *kvlst)
	{
		this->kvlst_ = kvlst;

		if (0 != parse_argv()) {
			printf("parse_argv failed\r\n");
			return -1;
		}

		/// 初始化env
		qtp_global_config_t gc;
		memset(&gc, 0, sizeof(gc));

		if (this->log_enable_) {
			gc.log.level = 0xffff;
			gc.log.opt = nd_kvlist_get_u32(this->kvlst_, "log_opt", 1);
			QTP_LOG_ARGS("log_ep=%d\r\n", gc.log.opt);
			gc.log.max_file_len = 1024 * 1024 * 5;
			gc.log.fn = "./qtp_xpoll_s.log";
		}

		/// 设置线程回调, 用于线程绑定
		gc.thread_start_cb = &qtp_thread_start_cb;

		/// 预估当前进程的最大连接数
		gc.fd_table_init_size = this->max_client_ * 1.5;
		/// @ep_pool_size: <0: 复用，无上限, ep曾经创建过多少就复用多少
		///                =0: 不复用 
		///                >0: ep池上限size
		///                对于服务端，建议该值设为：最大连接数 或者 最大连接数/2
		gc.ep_pool_size = this->ep_pool_size_;

		if (this->pool_enable_) {
			/// 启用内存池
			gc.pool.enable = 1;
			/// 内存池低水位: 初始大小
			gc.pool.low_water_MB = nd_kvlist_get_u32(this->kvlst_, "pool_low", 0);
			/// 内存池高水位: 超出后将调用c库malloc，free
			gc.pool.high_water_MB = nd_kvlist_get_u32(this->kvlst_, "pool_high", 2048);
			QTP_LOG_ARGS("pool_low=%dMB\r\n", gc.pool.low_water_MB);
			QTP_LOG_ARGS("pool_high=%dMB\r\n", gc.pool.high_water_MB);
		}

		/// 开启sendmmsg/recvmmsg
		gc.enable_xmmsg = nd_kvlist_get_u32(this->kvlst_, "use_xmmsg", 1);
		QTP_LOG_ARGS("use_xmmsg=%d\r\n", gc.enable_xmmsg);
		if (gc.enable_xmmsg) {
			gc.xmmsg_snd_size = nd_kvlist_get_u32(this->kvlst_, "sendmmsg_cnt", 256);
			gc.xmmsg_rcv_size = nd_kvlist_get_u32(this->kvlst_, "recvmmsg_cnt", 256);
			QTP_LOG_ARGS("sendmmsg_cnt=%d\r\n", gc.xmmsg_snd_size);
			QTP_LOG_ARGS("recvmmsg_cnt=%d\r\n", gc.xmmsg_rcv_size);
		}

		/// 设置最大可用内存
		gc.total_mem_uplimit_MB = nd_kvlist_get_u32(this->kvlst_, "mem_uplimit", 20 * 1024);
		QTP_LOG_ARGS("mem_uplimit=%dMB\r\n", gc.total_mem_uplimit_MB);

		qtpapi_env_init(&gc, NULL);
		this->env_init_ = 1;

		/// 创建ins
		qtp_ins_config_t ic;
		memset(&ic, 0, sizeof(ic));
		ic.protocol = EQTP_PROTOCOL_IP;
		ic.evld_model = this->use_qevent_ ? EQTP_EVLD_MODEL_QEVENT : EQTP_EVLD_MODEL_SELECT;
		/// @ic.not_realtime_wakeup: 非实时唤醒
	    ///		=1: 适用于大并发/时延不敏感的场合(可能增加1-10ms时延)
		///		=0: 少量连接时延敏感
		ic.not_realtime_wakeup = 0;
		ic.debug = this->log_enable_ ? 1 : 0;

		/// 并发数 >10W，且IO次数超过20W次/S, 调优该参数
		ic.cycle_rd_limited_us = nd_kvlist_get_u32(this->kvlst_, "cyc_rd_us", 600 * 1000);
		ic.cycle_wr_limited_us = nd_kvlist_get_u32(this->kvlst_, "cyc_wr_us", 300 * 1000);
		ic.cycle_tq_limited_us = nd_kvlist_get_u32(this->kvlst_, "cyc_tq_us", 300 * 1000);
		ic.cycle_lockedq_limited_us = nd_kvlist_get_u32(this->kvlst_, "cyc_lockedq_us", 300 * 1000);
		QTP_LOG_ARGS("cyc_rd_us=%d\r\n", ic.cycle_rd_limited_us);
		QTP_LOG_ARGS("cyc_wr_us=%d\r\n", ic.cycle_wr_limited_us);
		QTP_LOG_ARGS("cyc_tq_us=%d\r\n", ic.cycle_tq_limited_us);
		QTP_LOG_ARGS("cyc_lockedq_us=%d\r\n", ic.cycle_lockedq_limited_us);

		ic.cycle_rd_cnt = nd_kvlist_get_u32(this->kvlst_, "cyc_rd_cnt", -1);
		ic.cycle_wr_cnt = nd_kvlist_get_u32(this->kvlst_, "cyc_wr_cnt", -1);
		ic.cycle_tq_cnt = nd_kvlist_get_u32(this->kvlst_, "cyc_tq_cnt", -1);
		ic.cycle_lockedq_cnt = nd_kvlist_get_u32(this->kvlst_, "cyc_lockedq_cnt", -1);
		QTP_LOG_ARGS("cyc_rd_cnt=%d\r\n", ic.cycle_rd_cnt);
		QTP_LOG_ARGS("cyc_wr_cnt=%d\r\n", ic.cycle_wr_cnt);
		QTP_LOG_ARGS("cyc_tq_cnt=%d\r\n", ic.cycle_tq_cnt);
		QTP_LOG_ARGS("cyc_lockedq_cnt=%d\r\n", ic.cycle_lockedq_cnt);
		/// 设置@ic.bind = 1, 这样ins将由qtp自动释放
		ic.bind = 1;
		/// 该ins预计定时器大小: == 该ins上预计连接数 * 5
		ic.tq_size = gc.fd_table_init_size * 5;
		/// 启用定时器轮[wheel + minheap]
		ic.use_tq_wheel = this->use_tq_wheel_;

		this->ins_ = qtpapi_ins_create(&ic);

		if (!this->ins_)
			return -1;
		
		/// xpoll
		this->xpoll_ = qtpapi_xpoll_create(EQTP_XPOLL_FLAG_ONESHOT);
		if (!this->xpoll_) {
			printf("qtpapi_xpoll_create failed\r\n");
			return -1;
		}

		/// channel
		qtp_addr_t addr;
		qtpapi_make_ipaddr(&addr, NULL, this->listen_port_, 0);

		qtp_ch_param_t cp;
		memset(&cp, 0, sizeof(cp));
		cp.ipv6 = 0;
		cp.os_socket = -1;

		/// 设置qevent模式channel的读队列长度
		cp.qe_rdq_highwater = nd_kvlist_get_u32(this->kvlst_, "rxq_size", 1024);
		/// 设置qevent模式channel的写队列长度
		cp.qe_wrq_highwater = nd_kvlist_get_u32(this->kvlst_, "txq_size", 1024);
		QTP_LOG_ARGS("txq_size=%d\r\n", cp.qe_wrq_highwater);
		QTP_LOG_ARGS("rxq_size=%d\r\n", cp.qe_rdq_highwater);

		this->ch_ = qtpapi_ch_create(this->ins_, 
			this->use_qevent_ ? EQTP_CH_TYPE_QEUDP : EQTP_CH_TYPE_UDP,
			&addr, &cp);

		if (this->ch_ == QTP_ERR_FD) {
			printf("qtpapi_ch_create failed\r\n");
			return -1;
		}

		set_ch_udp_bufsize(this->ch_);

		/// 增加backlog, 以容纳更多未及时accept的连接
		int backlog = 100000;
		qtpapi_ch_setopt(this->ch_, EQTP_CH_OPT_NAME_BACKLOG, &backlog, sizeof(int));

		/// 对于大并发, 我们限制收发缓冲区大小
		int max_snd_buf_size = 16;
		qtpapi_ch_setopt(this->ch_, EQTP_CH_OPT_NAME_MAX_SND_BUFSIZE, &max_snd_buf_size, sizeof(int));
		int max_rcv_buf_size = 16;
		qtpapi_ch_setopt(this->ch_, EQTP_CH_OPT_NAME_MAX_RCV_BUFSIZE, &max_rcv_buf_size, sizeof(int));

		/// listen fd
		this->listen_fd_ = qtpapi_ep_create(this->ch_, NULL, NULL);
		if (this->listen_fd_ == QTP_ERR_FD) {
			printf("qtpapi_ep_create failed\r\n");
			return -1;
		}

		if (0 != qtpapi_ep_listen(this->listen_fd_)) {
			printf("qtpapi_ep_listen failed\r\n");
			return -1;
		}

		printf("listen at %d\r\n", this->listen_port_);
		/// 启动线程
		active();
		return 0;
	}

	void set_ch_udp_bufsize(QTP_FD ch_fd)
	{
		int os_fd = -1;
		int len = sizeof(os_fd);
		/// 获取channel的OS udp socket
		qtpapi_ch_getopt(ch_fd, EQTP_CH_OPT_NAME_OS_SOCKET, (void*)&os_fd, &len);

		/// 设置udp socket缓冲区大小
		int opt;
		int socket_buf_size = nd_kvlist_get_u32(this->kvlst_, "so_buf", 256);
		QTP_LOG_ARGS("so_buf=%dMB\r\n", socket_buf_size);
		if (socket_buf_size > 0) {
			opt = socket_buf_size * 1000 * 1000;
			setsockopt(os_fd, SOL_SOCKET, SO_RCVBUF, (char*)&opt, sizeof(opt));
			opt = socket_buf_size * 1000 * 1000;
			setsockopt(os_fd, SOL_SOCKET, SO_SNDBUF, (char*)&opt, sizeof(opt));
		}

#ifdef __ND_WIN32__
		int opt_len = sizeof(opt);
#else
		socklen_t opt_len = sizeof(opt);
#endif

		opt = 0;
		getsockopt(os_fd, SOL_SOCKET, SO_SNDBUF, (char*)&opt, &opt_len);
		printf("SO_SNDBUF: %d\r\n", opt);

		opt_len = sizeof(opt);
		opt = 0;
		getsockopt(os_fd, SOL_SOCKET, SO_RCVBUF, (char*)&opt, &opt_len);
		printf("SO_RCVBUF: %d\r\n", opt);
	}

	virtual void svc()
	{
		__svc();
	}

	void __svc()
	{
		qtpapi_xpoll_bind_ep(this->xpoll_, this->listen_fd_);
		qtpapi_xpoll_add_event(this->xpoll_, this->listen_fd_, QTP_IO_READ, NULL);

		const int EV_SIZE = 1024 * 4;
		qtp_xpoll_event_t evlst[EV_SIZE];
		int ev_size = nd_min(EV_SIZE, this->demo_xpoll_ev_cnt_);

		while (!is_shut_down()) {
			int r = qtpapi_xpoll_wait(this->xpoll_, evlst, ev_size, 50);
			if (r == -1) {
				printf("qtpapi_xpoll_wait failed\r\n");
				return;
			}

			if (r > 0) {
				__process_event(evlst, r);
			}
		}
	}
	void __process_event(qtp_xpoll_event_t *evlst, int num)
	{
		int i, j;
		for (i = 0; i < num; i++) {
			/// 处理监听fd IO事件
			if (evlst[i].ep_fd == this->listen_fd_) {
				QTP_FD fd_lst[1024*4];
				/// 非阻塞的accept新连接
				int r = qtpapi_ep_acceptv(this->listen_fd_, fd_lst, sizeof(fd_lst) / sizeof(QTP_FD), 0);
				if (r == -1) {
					printf("qtpapi_ep_accept failed\r\n");
					/// 先解除xpoll绑定
					qtpapi_xpoll_unbind_ep(this->xpoll_, evlst[i].ep_fd);
					qtpapi_ep_close(evlst[i].ep_fd);
					this->listen_fd_ = QTP_ERR_FD;
					continue;
				}

				if (r > 0) {
					for (j = 0; j < r; j++) {
						QTP_FD c = fd_lst[j];
						std::map<QTP_FD, ep_info*>::iterator it = this->clients_.find(c);
						if (it != this->clients_.end()) {
							assert(0);
							continue;
						}

						//if (this->log_enable_ && this->clients_cnt_ == 0) {
						if (this->log_enable_ && this->ep_log_on_) {
							int val = 1;
							qtpapi_ep_setopt(c, EQTP_EP_OPT_NAME_DEBUG_INFO, &val, sizeof(int));
							qtpapi_ep_setopt(c, EQTP_EP_OPT_NAME_DEBUG, &val, sizeof(int));
						}

						ep_info *epinfo = new ep_info(this);
						epinfo->fd_ = c;
						this->clients_.insert(std::make_pair(c, epinfo));
						this->clients_cnt_++;
						qtpapi_xpoll_bind_ep(this->xpoll_, c);
						qtpapi_ep_setopt(c, EQTP_EP_OPT_NAME_UDATA, epinfo, sizeof(void*));
						epinfo->on_connected();
					}
				}
				/// xpoll的事件注册是one shot模式, 所以每次都需重新注册事件 
				/// 我们也可以采用边沿触发模式来编写: 直到qtpapi_ep_accept() 返回-2时, 再注册QTP_IO_READ
				qtpapi_xpoll_add_event(this->xpoll_, this->listen_fd_, QTP_IO_READ, NULL);
			}
			else {
				/// 处理client IO事件
				ep_info *ei = NULL;
				int opt_len = sizeof(void*);
				qtpapi_ep_getopt(evlst[i].ep_fd, EQTP_EP_OPT_NAME_UDATA, &ei, &opt_len);
				if (!ei) {
					assert(0);
					continue;
				}

				if (evlst[i].sig_event & QTP_IO_READ) {		
					ei->recv();
					if (ei->is_error()) {
						std::map<QTP_FD, ep_info*>::iterator it = this->clients_.find(evlst[i].ep_fd);
						if (it == this->clients_.end()) {
							assert(0);
							continue;
						}
						/// 先解除xpoll绑定
						qtpapi_xpoll_unbind_ep(this->xpoll_, evlst[i].ep_fd);
						/// 再关闭该fd
						delete it->second;
						this->clients_.erase(it);
						this->clients_cnt_--;
						this->err_cnt_++;
						continue;
					}
				}

				if (evlst[i].sig_event & QTP_IO_WRITE) {
					ei->send();
					if (ei->is_error()) {
						std::map<QTP_FD, ep_info*>::iterator it = this->clients_.find(evlst[i].ep_fd);
						if (it == this->clients_.end()) {
							assert(0);
							continue;
						}
						/// 先解除xpoll绑定
						qtpapi_xpoll_unbind_ep(this->xpoll_, evlst[i].ep_fd);
						/// 再关闭该fd
						delete it->second;
						this->clients_.erase(it);
						this->clients_cnt_--;
						this->err_cnt_++;
						continue;
					}
				}
			}
		}
	}
public:
	QTP_INS ins_;
	QTP_XPOLL xpoll_;
	QTP_FD ch_;
	QTP_FD listen_fd_;
	std::map<QTP_FD, ep_info*> clients_;
	int clients_cnt_;
	int err_cnt_;
	int use_qevent_;
	int log_enable_;
	int pool_enable_;
	int listen_port_;
	int ep_log_on_;
	int max_client_;
	int use_tq_wheel_;

	int cyc_rd_cnt_;
	int cyc_wr_cnt_;
	int ep_pool_size_;
	int ep_keeplive_sec_;
	int demo_xpoll_ev_cnt_;
	nd_kvlist_t *kvlst_;
	int env_init_;

	char rd_buf_[4 * 1024];
};


#include "protocol/qtp_socket_udp.h"
#include "protocol/qtp_tools.h"

void test_udp(nd_kvlist_t *kvlst)
{
	int port = nd_kvlist_get_u32(kvlst, "port", 5000);
#ifdef __ND_WIN32__
	WSADATA wd;
	WSAStartup(MAKEWORD(2, 2), &wd);
#endif
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s == -1) return;

	struct timeval tv;
	tv.tv_sec = 0;
	tv.tv_usec = 100 * 1000;
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char *)&tv, sizeof(struct timeval));

	struct sockaddr_in sa;
	socklen_t na;
	na = sizeof(sa);
	memset(&sa, 0, sizeof(sa));
	sa.sin_port = htons(port);
	sa.sin_addr.s_addr = htonl(0);
	sa.sin_family = AF_INET;

	if (0 != bind(s, (struct sockaddr *)&sa, na)) {
		printf("bind to %d err: %d\r\n", port, nd_get_socket_err_no());
		return;
	}

	printf("[test_udp] listen at %d\r\n", port);

	struct sockaddr_in peer_addr;
	char buf[2048]; char tmstr[128]; char srate[64];
	nd_uint64_t cnt = 0;
	nd_uint64_t begin_tm = nd_get_ms();
	nd_uint64_t bw = 0;
	while (1) {
		na = sizeof(peer_addr);
		memset(&peer_addr, 0, sizeof(peer_addr));
		peer_addr.sin_family = AF_INET;
		int err = recvfrom(s, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&peer_addr, &na);
		if (err > 0) {
			cnt++;
			bw += err;
		}

		nd_uint64_t curr = nd_get_ms();
		if (curr - begin_tm >= 1000) {
			begin_tm = curr;
			nd_get_time_str(tmstr, sizeof(tmstr) - 1);
			tmstr[sizeof(tmstr) - 1] = 0;
			qtp_rate_to_str(bw, srate);
			srate[sizeof(srate) - 1] = 0;
			printf("%s, recv %llu, rate=%s\r\n", tmstr, cnt, srate);

			bw = 0;	
			cnt = 0;
		}
	}

#ifdef __ND_WIN32__
	WSACleanup();
#endif
}

void printf_help()
{
	static const char* info =
		"port           监听端口\r\n"
		"max_eps        最大连接数(用于初始化fdtable及timer queue)\r\n"
		"so_buf         default:256, OS socket缓冲区大小MB\r\n"
		"use_tq_wheel   default:1, 启用定时器轮[wheel + minheap]\r\n"
		"ep_keeplive    default：30 sec, ep心跳时间间隔(秒)\r\n"
		"txq_size       default:1024, ch发送队列长度, 大并发场景推荐50W-100W, 移动端推荐1024\r\n"
		"rxq_size       default:1024, ch接收队列长度, 大并发场景推荐50W-100W, 移动端推荐1024\r\n"	
		"cyc_rd_cnt     default：-1\r\n"
		"cyc_wr_cnt     default：-1\r\n"
		"cyc_tq_cnt     default：-1\r\n"
		"cyc_lockedq_cnt     default：-1\r\n"
		"cyc_rd_us      default：600000\r\n"
		"cyc_wr_us      default：300000\r\n"
		"cyc_tq_us      default：300000\r\n"
		"cyc_lockedq_us default：300000\r\n"
		"use_qevent     default:1, 是否使用qevent模式\r\n"
		"use_xmmsg      default:1, 是否使用sendmmsg/recvmmsg\r\n"
		"sendmmsg_cnt   default:256, sendmmsg 数组大小\r\n"
		"recvmmsg_cnt   default:256, recvmmsg 数组大小\r\n"
		"mem_uplimit    default:20GB, 内存上限值MB, -1: 无上限\r\n"
		"pool_enable    default:0, 0: 不使用内存池(移动端推荐)  1: 使用内存池\r\n"
		"pool_low       default:0, 内存池低水位MB\r\n"
		"pool_high      default:2048MB, 内存池高水位MB\r\n"
		"ep_pool_size   default:-1, 是否复用ep  <0: 复用，无上限  =0: 不复用  >0: ep池上限size\r\n"
		"log            default:0, 全局日志开关\r\n"
		"log_opt        default:1, 1: 控制台 2:文件 3: 两者都写\r\n"
		"log_ep         default:0, 单个ep的日志开关, 不建议开启\r\n"
		"help           default:0, 打印参数信息\r\n"
		"test_udp       default:0, udp测速模式\r\n"
		"demo_ev_cnt    default:4096, demo xpoll_wait 事件数组大小\r\n"
		"eg: qtp_xpoll_s  port=5000#max_eps=1000000#txq_size=1000000#rxq_size=1000000#pool_enable=1#pool_high=2048#log=0\r\n\r\n";

	static int b = 0;
	if (b) return;

	b = 1;
	printf("%s", info);
}

int main(int argc, char* argv[])
{
	if (argc != 2) {	
		printf_help();
		return 0;
	}

	nd_kvlist_t *kvlst = nd_kvlist_create(0);
	kvlst->eq_chr = '=';
	kvlst->sep_chr = '#';
	kvlst->com_chr = '\0';
	nd_kvlist_parser(kvlst, argv[1], strlen(argv[1]));

	if (1 == nd_kvlist_get_u32(kvlst, "help", 0)) {
		printf_help();
	}

	if (1 == nd_kvlist_get_u32(kvlst, "test_udp", 0)) {
		test_udp(kvlst);
		return 0;
	}

	{
		qtp_server s;
		if (0 != s.open(kvlst)) {
			printf("open failed, app exit...\r\n");
			return 0;
		}

		s.wait();
	}

	return 0;
}

