#include "nd_core/nd_core.h"
#include "protocol/qtp_api.h"
#include <map>
#include <string>

#define QTP_LOG		//printf
#define QTP_LOG_ARGS		printf

#define ONE_CYCLE_SEND		(8*1024)
#define ONE_CYCLE_RECV		(8*1024)
#define HDR_LEN				4
#define BUSI_TMO			(20*1000*1000)

void test_udp(nd_kvlist_t *kvlst);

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

static void __handle_epinfo_busi_timer_out(nd_tq_node_t *node, nd_uint64_t tm);
static void __handle_epinfo_send_timer_out(nd_tq_node_t *node, nd_uint64_t tm);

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

class qtp_client : public thread_base
{
public:
	struct ep_info
	{
		ep_info(qtp_client *qc){
			this->qtp_ = qc;
			this->fd_ = QTP_ERR_FD;
			this->err_ = 0;
			this->tmo_err_ = 0;
			this->epid_str_[0] = 0;
			this->begin_tm_ = this->end_tm_ = 0;
			this->last_poll_rd_tm_ = this->last_poll_wr_tm_ = this->connected_tm_ = 0;
			this->rtt_ = 0;
			this->snd_cnt_ = this->rcv_cnt_ = 0;
			this->curr_snd_pkt_ = NULL;
			this->curr_rcv_pkt_ = NULL;
			this->rcv_hdr_len_ = 0;
			this->finished_ = 0;

			nd_tq_node_init(&this->busi_tmo_timer_node_);
			this->busi_tmo_timer_node_.handle_timer_out = &__handle_epinfo_busi_timer_out;

			nd_tq_node_init(&this->send_timer_node_);
			this->send_timer_node_.handle_timer_out = &__handle_epinfo_send_timer_out;
		}
		~ep_info(){
			if (this->qtp_->tq_) {
				nd_timer_que_remove(this->qtp_->tq_, &this->busi_tmo_timer_node_);
				nd_timer_que_remove(this->qtp_->tq_, &this->send_timer_node_);
			}
			if (fd_ != QTP_ERR_FD)
				qtpapi_ep_close(fd_);
			if (this->curr_snd_pkt_)
				delete this->curr_snd_pkt_;
			if (this->curr_rcv_pkt_)
				delete this->curr_rcv_pkt_;
		}
		void __remove()
		{
			std::map<QTP_FD, ep_info*>::iterator it = this->qtp_->clients_.find(this->fd_);
			if (it == this->qtp_->clients_.end()) {
				nd_assert(0);
				return;
			}
			this->qtp_->remove_client(it);
		}
		void on_busi_tmo_timer_out(nd_uint64_t tm)
		{
			this->tmo_err_ = 1;
			QTP_LOG("fd=%d(%s), check timeout\r\n", this->fd_, this->epid_str_);
			__remove();
		}
		void on_send_timer_out(nd_uint64_t tm)
		{
			if (is_error()) {
				__remove();
				return;
			}
			if (can_send(0)) {
				send();
			}
		}
		void on_connected()
		{
			if (this->fd_ == QTP_ERR_FD) {
				nd_assert(0);
				this->err_ = 1;
				return;
			}
			this->connected_tm_ = nd_get_ts();
			this->end_tm_ = this->connected_tm_;
			get_epid();
			qtpapi_xpoll_add_event(this->qtp_->xpoll_, this->fd_, QTP_IO_READ, NULL);
			nd_timer_que_schedule(this->qtp_->tq_, &this->send_timer_node_, this->connected_tm_ + 1000 * this->qtp_->ping_inter_ms_);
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

		qtp_packet* get_next_snd_packet()
		{
			qtp_packet *pkt = new qtp_packet;
			if (!pkt ||
				0 != pkt->create(this->qtp_->ping_data_len_ + HDR_LEN)) {
				this->err_ = 1;
				if (pkt) {
					delete pkt;
				}
				return NULL;
			}
			*(nd_uint32_t*)pkt->buf_ = htonl(this->qtp_->ping_data_len_);
			return pkt;
		}
		void on_send_packet(qtp_packet *pkt)
		{
			this->snd_cnt_++;
			delete pkt;
		}
		int is_error(){ return (this->err_ || this->tmo_err_) ? 1 : 0; }

		int can_send(int snd_left)
		{
			if (is_error())
				return 0;

			if (this->curr_snd_pkt_)
				return 1;

			if (snd_left)
				return 0;

			if (this->qtp_->ping_cnt_ > 0 && this->snd_cnt_ >= this->qtp_->ping_cnt_)
				return 0;

			if (this->snd_cnt_ != this->rcv_cnt_) {
				/// wait recv
				return 0;
			}
			return 1;
		}
		void send()
		{
			int total_snd = 0;
			int r = 0;

			if (!this->curr_snd_pkt_) {
				if (this->snd_cnt_ != this->rcv_cnt_)
					return;

				this->curr_snd_pkt_ = get_next_snd_packet();
				if (!this->curr_snd_pkt_) {
					this->err_ = 1;
					QTP_LOG("send failed: no bufs, ep=%d(%s)\r\n", this->fd_, this->epid_str_);
					return;
				}
				this->begin_tm_ = nd_get_ts();
				nd_timer_que_update_schedule(this->qtp_->tq_, &this->busi_tmo_timer_node_, this->begin_tm_ + this->qtp_->busi_tmo_);
			}

			int snd = nd_min(this->curr_snd_pkt_->len_ - this->curr_snd_pkt_->rd_pos_, ONE_CYCLE_SEND);

			r = qtpapi_ep_send(this->fd_, this->curr_snd_pkt_->buf_ + this->curr_snd_pkt_->rd_pos_, snd, 0, 0);
			if (r == -1) {
				this->err_ = 1;
				QTP_LOG("qtpapi_ep_send failed, ep=%d(%s), r=%d, err_code=%d\r\n", this->fd_, this->epid_str_, r, qtpapi_ep_geterr(this->fd_));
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

			if (this->begin_tm_ == 0) {
				nd_assert(0);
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
					on_recv_packet(this->curr_rcv_pkt_);
					this->curr_rcv_pkt_ = NULL;
				}
			}	

			qtpapi_xpoll_add_event(this->qtp_->xpoll_, this->fd_, QTP_IO_READ, NULL);
		}
		void on_recv_packet(qtp_packet *pkt)
		{
			nd_uint64_t curr_ts = nd_get_ts();
			this->rcv_cnt_++;
			this->end_tm_ = curr_ts;
			this->rtt_ = (this->end_tm_ - this->begin_tm_) / 1000;
			
			this->qtp_->update_rtt(this->rtt_);
			if (this->rcv_cnt_ >= this->qtp_->ping_cnt_ && this->qtp_->ping_cnt_ > 0) {
				this->finished_ = 1;
			}

			if (pkt) delete pkt;

			this->begin_tm_ = 0;

			nd_timer_que_remove(this->qtp_->tq_, &this->busi_tmo_timer_node_);
			nd_timer_que_update_schedule(this->qtp_->tq_, &this->send_timer_node_, curr_ts + this->qtp_->ping_inter_ms_ * 1000);
		}

		int err_;
		int tmo_err_;
		QTP_FD fd_;
		qtp_client	*qtp_;
		char		epid_str_[33];
		nd_uint64_t	begin_tm_, end_tm_, rtt_;
		nd_int_t	snd_cnt_, rcv_cnt_;
		qtp_packet	*curr_snd_pkt_;
		qtp_packet	*curr_rcv_pkt_;
		nd_uint64_t	last_poll_rd_tm_, last_poll_wr_tm_, connected_tm_;
		char		rcv_hdr_[HDR_LEN];
		int			rcv_hdr_len_;
		int			finished_;
		nd_tq_node_t	busi_tmo_timer_node_;
		nd_tq_node_t	send_timer_node_;
	};
public:
	qtp_client()
	{
		this->ch_ = QTP_ERR_FD;
		this->xpoll_ = NULL;
		this->clients_cnt_ = 0;
		this->try_cnt_ = 0;
		this->err_cnt_ = 0;
		this->tmo_cnt_ = 0;
		this->ok_cnt_ = 0;
		this->min_rtt_ = this->max_rtt_ = 0;
		this->total_try_cnt_ = 0;
		this->rtt_update_ = 0;
		
		this->use_qevent_ = 1;
		this->log_enable_ = 0;
		this->ep_log_on_ = 0;
		this->tick_cnt_ = 0;
		this->tq_ = NULL;
		this->reconnect_ = 0;
		this->env_init_ = 0;
	}
	~qtp_client()
	{
		if (!this->env_init_)
			return;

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

		std::map<QTP_FD, ep_info*>::iterator it2 = this->unconnet_clients_.begin();
		for (; it2 != this->unconnet_clients_.end();) {
			ep_info *ep = it2->second;
			this->unconnet_clients_.erase(it2++);
			delete ep;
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

		if (this->tq_) {
			nd_timer_que_destroy(this->tq_);
		}
		/// env
		qtpapi_env_uninit();
	}
	int parse_argv()
	{
		const char * s = nd_kvlist_get(this->kvlst_, "addr", NULL);
		if (!s) {
			printf("invalid [addr]\r\n");
			return -1;
		}
		this->addr_ = s;
		printf("addr=%s\r\n", s);

		this->max_client_ = nd_kvlist_get_u32(this->kvlst_, "max_eps", 0);
		printf("max_eps=%d\r\n", this->max_client_);
		if (this->max_client_ < 1) {
			printf("invalid [max_eps]\r\n");
			return -1;
		}	

		this->ep_keeplive_sec_ = nd_kvlist_get_u32(this->kvlst_, "ep_keeplive", 30);
		QTP_LOG_ARGS("ep_keeplive=%d\r\n", this->ep_keeplive_sec_);
		if (this->ep_keeplive_sec_ < 5) {
			printf("invalid [ep_keeplive]\r\n");
			return -1;
		}

		this->use_qevent_ = nd_kvlist_get_u32(this->kvlst_, "use_qevent", 1);
		QTP_LOG_ARGS("use_qevent=%d\r\n", this->use_qevent_);

		this->ping_inter_ms_ = nd_kvlist_get_u32(this->kvlst_, "ping_ms", 1000);
		QTP_LOG_ARGS("ping_ms=%d\r\n", (int)this->ping_inter_ms_);

		this->ping_data_len_ = nd_kvlist_get_u32(this->kvlst_, "ping_len", 256);
		QTP_LOG_ARGS("ping_len=%d\r\n", this->ping_data_len_);

		this->ping_cnt_ = nd_kvlist_get_u32(this->kvlst_, "ping_cnt", -1);
		QTP_LOG_ARGS("ping_cnt=%d\r\n", this->ping_cnt_);

		this->reconnect_ = nd_kvlist_get_u32(this->kvlst_, "reconnect", 1);
		QTP_LOG_ARGS("reconnect=%d\r\n", this->reconnect_);

		this->busi_tmo_ = nd_kvlist_get_u32(this->kvlst_, "tmo", 60);
		QTP_LOG_ARGS("tmo=%llu sec\r\n", this->busi_tmo_);
		this->busi_tmo_ *= 1000 * 1000;

		if (this->ping_inter_ms_ > this->busi_tmo_ * 1000 / 2) {
			printf("invalid [ping_ms]: ping_ms < tmo/2\r\n");
			return -1;
		}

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

		this->ep_printf_info_ = nd_kvlist_get_u32(this->kvlst_, "log_ep_info", 0);
		QTP_LOG_ARGS("log_ep_info=%d\r\n", this->ep_printf_info_);

		this->show_test_log_ = nd_kvlist_get_u32(this->kvlst_, "log_test", 0);
		QTP_LOG_ARGS("log_test=%d\r\n", this->show_test_log_);

		/// demo
		this->demo_xpoll_ev_cnt_ = nd_kvlist_get_u32(this->kvlst_, "demo_ev_cnt", 4096);
		QTP_LOG_ARGS("demo_ev_cnt=%d\r\n", this->demo_xpoll_ev_cnt_);
		if (this->demo_xpoll_ev_cnt_ < 1) {
			printf("invalid [demo_ev_cnt]\r\n");
			return -1;
		}

		this->demo_cyc_tq_us_ = nd_kvlist_get_u32(this->kvlst_, "demo_cyc_tq_us", 10000);
		QTP_LOG_ARGS("demo_cyc_tq_us=%d\r\n", this->demo_cyc_tq_us_);

		this->demo_cyc_tq_cnt_ = nd_kvlist_get_u32(this->kvlst_, "demo_cyc_tq_cnt", 16);
		QTP_LOG_ARGS("demo_cyc_tq_cnt=%d\r\n", this->demo_cyc_tq_cnt_);

		this->stat_info.printf_inter_sec = nd_kvlist_get_u32(this->kvlst_, "demo_stat_log_sec", 10);
		QTP_LOG_ARGS("demo_stat_log_sec=%llu\r\n", this->stat_info.printf_inter_sec);
		if (this->stat_info.printf_inter_sec < 1) {
			printf("invalid [demo_stat_log_sec]\r\n");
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

		nd_timer_que_param_t tp;
		memset(&tp, 0, sizeof(nd_timer_que_param_t));
		tp.heap_size = this->max_client_ + 2;
		tp.has_wheel = this->use_tq_wheel_;
		if (tp.has_wheel) {
			/// 1000 us
			tp.wheel_param.grid_width = 1000;
			/// 60 sec
			tp.wheel_param.grid_size = 1000 * 100;
		}

		this->tq_ = nd_timer_que_create(&tp);

		/// 初始化env
		qtp_global_config_t gc;
		memset(&gc, 0, sizeof(gc));

		if (this->log_enable_ || this->ep_printf_info_) {
			if (this->ep_printf_info_) gc.log.level = ND_LOG_LV_PRINT;
			if (this->log_enable_) gc.log.level = 0xffff;
			
			gc.log.opt = nd_kvlist_get_u32(this->kvlst_, "log_opt", 1);
			QTP_LOG_ARGS("log_ep=%d\r\n", gc.log.opt);
			gc.log.max_file_len = 1024 * 1024 * 5;
			gc.log.fn = "./qtp_xpoll_c.log";
		}

		/// 设置线程回调, 用于线程绑定
		gc.thread_start_cb = &qtp_thread_start_cb;

		/// 预估当前进程的最大连接数
		gc.fd_table_init_size = this->max_client_ * 1.5;

		/// 启用内存池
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
		/// @ep_pool_size: <0: 复用，无上限, ep曾经创建过多少就复用多少
		///                =0: 不复用 
		///                >0: ep池上限size
		///                对于服务端，建议该值设为 最大连接数 或者 最大连接数/2
		gc.ep_pool_size = this->ep_pool_size_;

		qtpapi_env_init(&gc, NULL);
		this->env_init_ = 1;

		/// 创建ins
		qtp_ins_config_t ic;
		memset(&ic, 0, sizeof(ic));
		ic.protocol = EQTP_PROTOCOL_IP;

		/// EQTP_EVLD_MODEL_QEVENT适用于大并发模式
		ic.evld_model = this->use_qevent_ ? EQTP_EVLD_MODEL_QEVENT : EQTP_EVLD_MODEL_SELECT;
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
		ic.tq_size = gc.fd_table_init_size * 5;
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

		/// channel, 客户端可不指定channel绑定地址, 由系统自动分配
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
			NULL, &cp);
		if (this->ch_ == QTP_ERR_FD) {
			printf("qtpapi_ch_create failed\r\n");
			return -1;
		}

		set_ch_udp_bufsize(this->ch_);

		/// 对于大并发, 我们限制收发缓冲区大小
		int max_snd_buf_size = 16;
		qtpapi_ch_setopt(this->ch_, EQTP_CH_OPT_NAME_MAX_SND_BUFSIZE, &max_snd_buf_size, sizeof(int));
		int max_rcv_buf_size = 16;
		qtpapi_ch_setopt(this->ch_, EQTP_CH_OPT_NAME_MAX_RCV_BUFSIZE, &max_rcv_buf_size, sizeof(int));

		std::string::size_type pos = this->addr_.find(':');
		if (std::string::npos == pos || pos < 5) {
			printf("invalid addr\r\n");
			return -1;
		}
		std::string ip = this->addr_.substr(0, pos);
		std::string port = this->addr_.substr(pos + 1).c_str();
		int nport = atoi(port.c_str());
		qtpapi_make_ipaddr(&this->saddr_, ip.c_str(), nport, 0);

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
		const int EV_SIZE = 1024 * 4;
		qtp_xpoll_event_t evlst[EV_SIZE];
		int ev_size = nd_min(EV_SIZE, this->demo_xpoll_ev_cnt_);

		__connect();

		nd_uint64_t svc_start_tm_ms = nd_get_ms();
		this->stat_info.begin_tm_ms = 0;
		this->stat_info.last_tm_ms = 0;
		this->stat_info.init_ok_cnt = 0;

		nd_uint64_t ms = nd_get_ms();
		nd_uint64_t ms3 = nd_get_ms();
		nd_uint64_t tq_disp_tm = 0;
		nd_uint64_t xpoll_wait_tm = 0;
		nd_uint64_t xpoll_wait_tmo = 0;
		nd_uint64_t xpoll_tmo_zero_cyc_cnt = 0;
		nd_uint64_t proc_event_tm = 0;
		nd_uint64_t begin_tm = 0;
		nd_uint64_t tmp_tm = 0;
		nd_uint64_t proc_event_cnt = 0;
		nd_uint64_t cycle_cnt = 0;
		nd_uint64_t got_ev_cyc_cnt = 0;
		nd_uint64_t last_log_tm = 0;

		while (!is_shut_down()) {
			cycle_cnt++;
			int tmo = 10;

			nd_uint64_t curr_ts = nd_get_ts();
			begin_tm = curr_ts;

			nd_timer_que_dispatch(this->tq_, curr_ts/* + 2000*/, this->demo_cyc_tq_us_, this->demo_cyc_tq_cnt_);
			tmo = (int)nd_timer_que_cal_next_expire_tv(this->tq_, nd_get_ts(), tmo * 1000);
			tmo /= 1000;
			
			tmp_tm = nd_get_ts();
			tq_disp_tm += tmp_tm - begin_tm;
			begin_tm = tmp_tm;

			xpoll_wait_tmo += tmo;
			if (tmo == 0) xpoll_tmo_zero_cyc_cnt++;

			int r = qtpapi_xpoll_wait(this->xpoll_, evlst, ev_size, tmo);

			tmp_tm = nd_get_ts();
			xpoll_wait_tm += tmp_tm - begin_tm;
			begin_tm = tmp_tm;

			if (r == -1) {
				printf("qtpapi_xpoll_wait failed\r\n");
				return;
			}

			if (r > 0) {
				__process_event(evlst, r);
				proc_event_cnt += r;
				got_ev_cyc_cnt++;
			}

			tmp_tm = nd_get_ts();
			proc_event_tm += tmp_tm - begin_tm;
			begin_tm = tmp_tm;

			nd_uint64_t curr = nd_get_ms();

			if (this->try_cnt_ < this->max_client_) {
				if (curr - ms >= 500) {
					__connect();
					ms = nd_get_ms();
				}
			}

			if (curr - ms3 >= 1000 /*&& this->rtt_update_*/) {
				this->rtt_update_ = 0;
				ms3 = nd_get_ms();
				char tmstr[128];
				nd_get_time_str(tmstr, sizeof(tmstr) - 1);
				tmstr[sizeof(tmstr) - 1] = 0;

				printf("%s clients=%d(try=%d), ok=%llu, err=%llu, tmo=%llu, min_rtt=%d, max_rtt=%d, ev_cnt=%llu\r\n",
					tmstr, this->clients_cnt_, this->total_try_cnt_, this->ok_cnt_, this->err_cnt_,
					this->tmo_cnt_, this->min_rtt_, this->max_rtt_, proc_event_cnt);
#if 1
				if (this->show_test_log_) {
					printf("   tq=%llu, xpoll=%llu(tmo=%llu, zero=%llu), proc(tm=%llu, cnt=%llu), cyc=%llu, got_ev_cyc_cnt=%llu, wheel_pos=%u, log=%llu\r\n",
						tq_disp_tm, xpoll_wait_tm, xpoll_wait_tmo, xpoll_tmo_zero_cyc_cnt, proc_event_tm, proc_event_cnt, cycle_cnt, got_ev_cyc_cnt, this->tq_->wheel->curr_pos, last_log_tm);
				}
#endif
				if (this->stat_info.begin_tm_ms == 0 && ms3 - svc_start_tm_ms > 10*1000) {
					this->stat_info.begin_tm_ms = ms3;
					this->stat_info.last_tm_ms = ms3;
					this->stat_info.init_ok_cnt = this->ok_cnt_;
				}

				if (this->stat_info.begin_tm_ms &&
					ms3 - this->stat_info.last_tm_ms >= this->stat_info.printf_inter_sec * 1000) {
					this->stat_info.last_tm_ms = ms3;
					nd_uint64_t sec = (ms3 - this->stat_info.begin_tm_ms) / 1000;
					nd_uint64_t h = sec / (60 * 60);
					nd_uint_t m = (sec % (60 * 60)) / 60;
					nd_uint_t s = sec % 60;
					nd_uint64_t ok_cnt = this->ok_cnt_ - this->stat_info.init_ok_cnt;

					printf("%s total: run_tm=%llu:%02d:%02d, ok=%llu(tps=%llu), err=%llu, tmo=%llu\r\n",
						tmstr, h, (nd_uint_t)m, (nd_uint_t)s, ok_cnt, ok_cnt / sec, this->err_cnt_, this->tmo_cnt_);
				}
				this->min_rtt_ = this->max_rtt_ = 0;
				tq_disp_tm = 0;
				xpoll_wait_tm = 0;
				proc_event_tm = 0;
				proc_event_cnt = 0;
				cycle_cnt = 0;
				last_log_tm = nd_get_ts() - begin_tm;
				xpoll_wait_tmo = 0;
				got_ev_cyc_cnt = 0;
				xpoll_tmo_zero_cyc_cnt = 0;
			}
		}
	}

	void __connect()
	{
		if (!this->reconnect_ && this->total_try_cnt_ >= this->max_client_)
			return;

		int i = 0;
		for (; i < 100000 && this->try_cnt_ < this->max_client_; i++, this->try_cnt_++) {
			QTP_FD c = qtpapi_ep_create(this->ch_, NULL, NULL);
			if (c == QTP_ERR_FD)
				continue;
			if (this->log_enable_) {
				//if (this->total_try_cnt_ == 0) {
				if (this->max_client_ == 1 && this->ep_log_on_) {
					int val = 1;
					qtpapi_ep_setopt(c, EQTP_EP_OPT_NAME_DEBUG_INFO, &val, sizeof(int));
					qtpapi_ep_setopt(c, EQTP_EP_OPT_NAME_DEBUG, &val, sizeof(int));
				}
			}
			int fec = 0;
			qtpapi_ep_setopt(c, EQTP_EP_OPT_NAME_FEC_ENABLE, &fec, sizeof(int));

			qtpapi_ep_setopt(c, EQTP_EP_OPT_NAME_KEEPALIVE_TMO, &this->ep_keeplive_sec_, sizeof(int));

			/// 将新的fd绑定到xpoll
			qtpapi_xpoll_bind_ep(this->xpoll_, c);
			/// 注册QTP_IO_WRITE事件等待连接完成
			qtpapi_xpoll_add_event(this->xpoll_, c, QTP_IO_WRITE, (void*)&this->unconnet_token_);

			if (-1 == qtpapi_ep_connect(c, &this->saddr_, 0)) {
				qtpapi_xpoll_unbind_ep(this->xpoll_, c);
				qtpapi_ep_close(c);
				continue;
			}

			ep_info *epinfo = new ep_info(this);
			epinfo->fd_ = c;

			this->unconnet_clients_.insert(std::make_pair(c, epinfo));
			this->total_try_cnt_++;
		}
		if (this->try_cnt_ == this->max_client_)
			printf("__connect complited\r\n");
	}

	void __process_event(qtp_xpoll_event_t *evlst, int num)
	{
		int i;
		nd_uint64_t ts = nd_get_ts();
		for (i = 0; i < num; i++) {
			/// 处理client IO事件
			ep_info *ei = NULL;
			int opt_len = sizeof(void*);
			qtpapi_ep_getopt(evlst[i].ep_fd, EQTP_EP_OPT_NAME_UDATA, &ei, &opt_len);

			if (evlst[i].sig_event & QTP_IO_READ) {
				nd_assert(ei);
				int r = 0, x = 0, nr = 0;
				
				ei->last_poll_rd_tm_ = nd_get_ts();
				ei->recv();
				if (ei->is_error() || ei->finished_ /*|| ((rand() % 10031) == 52)*/) {
					std::map<QTP_FD, ep_info*>::iterator it = this->clients_.find(evlst[i].ep_fd);
					if (it == this->clients_.end()) {
						assert(0);
						continue;
					}
					remove_client(it);
					continue;
				}
			}

			if (evlst[i].sig_event & QTP_IO_WRITE) {
				if (evlst[i].udata == (void*)&this->unconnet_token_) {
					/// 连接完成, 但可能会失败
					/// 1. 先从unconnet_clients_移除
					std::map<QTP_FD, ep_info*>::iterator it = this->unconnet_clients_.find(evlst[i].ep_fd);
					ep_info *epinfo = NULL;
					if (it != this->unconnet_clients_.end()) {
						epinfo = it->second;
						this->unconnet_clients_.erase(it);
					}
					else {
						assert(0);
						continue;
					}

					/// 2. 再加入clients_
					this->clients_.insert(std::make_pair(evlst[i].ep_fd, epinfo));
					this->clients_cnt_++;

					/// 3. 
					qtpapi_ep_setopt(evlst[i].ep_fd, EQTP_EP_OPT_NAME_UDATA, epinfo, sizeof(void*));
					epinfo->on_connected();
				}
				else {
					
					ei->last_poll_wr_tm_ = nd_get_ts();
					if (ei->can_send(1))
						ei->send();
					if (ei->is_error()) {
						std::map<QTP_FD, ep_info*>::iterator it = this->clients_.find(evlst[i].ep_fd);
						if (it == this->clients_.end()) {
							assert(0);
							continue;
						}
						remove_client(it);
						continue;
					}
				}
			}
		}
	}
	void remove_client(std::map<QTP_FD, ep_info*>::iterator it)
	{
		/// 解除xpoll绑定
		ep_info *epinfo = it->second;

		qtpapi_xpoll_unbind_ep(this->xpoll_, it->first);
		this->clients_.erase(it);

		this->clients_cnt_--;
		this->try_cnt_--;
		if (epinfo->tmo_err_)
			this->tmo_cnt_++;
		else if (epinfo->err_)
			this->err_cnt_++;

		delete epinfo;
	}
	void update_rtt(nd_uint64_t rtt_smp)
	{
		int rtt = (int)rtt_smp;
		if (rtt < 0) {
			nd_assert(0);
			return;
		}

		this->ok_cnt_++;
		this->rtt_update_ = 1;

		if (this->min_rtt_ == 0 && this->max_rtt_ == 0) {
			this->min_rtt_ = rtt;
			this->max_rtt_ = rtt;
			return;
		}
		if (this->min_rtt_ > rtt)
			this->min_rtt_ = rtt;
		if (this->max_rtt_ < rtt)
			this->max_rtt_ = rtt;
	}

public:
	QTP_INS ins_;
	QTP_XPOLL xpoll_;
	QTP_FD ch_;

	std::map<QTP_FD, ep_info*> clients_;
	std::map<QTP_FD, ep_info*> unconnet_clients_;
	int clients_cnt_;
	nd_uint64_t err_cnt_, tmo_cnt_, ok_cnt_;
	int use_qevent_;
	int min_rtt_, max_rtt_;
	int rtt_update_;

	struct {
		nd_uint64_t begin_tm_ms;
		nd_uint64_t last_tm_ms;
		nd_uint64_t init_ok_cnt;
		nd_uint64_t printf_inter_sec;
	}stat_info;

	std::string addr_;
	int max_client_;
	int try_cnt_;
	int total_try_cnt_;
	int ep_keeplive_sec_;
	nd_uint64_t ping_inter_ms_;
	int ping_data_len_;
	int ping_cnt_;
	int log_enable_;
	int log_opt_;
	int ep_printf_info_;
	int ep_log_on_;
	int pool_enable_;
	int pool_low_;
	int pool_high_;
	int reconnect_;
	int use_tq_wheel_;
	qtp_addr_t saddr_;
	void *unconnet_token_;
	nd_uint_t tick_cnt_;
	nd_timer_que_t *tq_;
	int demo_xpoll_ev_cnt_;
	int demo_cyc_tq_us_;
	int demo_cyc_tq_cnt_;

	int	env_init_;

	nd_int64_t busi_tmo_;
	int ep_pool_size_;
	int show_test_log_;
	nd_kvlist_t *kvlst_;
};

#ifdef __cplusplus
extern "C" {
#endif

static void
__handle_epinfo_busi_timer_out(nd_tq_node_t *node, nd_uint64_t tm)
{
	qtp_client::ep_info *ep;
	ep = nd_container_of(node, qtp_client::ep_info, busi_tmo_timer_node_);

	ep->on_busi_tmo_timer_out(tm);
}

static void __handle_epinfo_send_timer_out(nd_tq_node_t *node, nd_uint64_t tm)
{
	qtp_client::ep_info *ep;
	ep = nd_container_of(node, qtp_client::ep_info, send_timer_node_);

	ep->on_send_timer_out(tm);
}

#ifdef __cplusplus
}
#endif

#include "protocol/qtp_tools.h"

void test_udp(nd_kvlist_t *kvlst)
{
	const char * str = nd_kvlist_get(kvlst, "addr", NULL);
	if (!str) {
		printf("test_udp: invalid [addr]\r\n");
		return;
	}

#ifdef __ND_WIN32__
	WSADATA wd;
	WSAStartup(MAKEWORD(2, 2), &wd);
#endif
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s == -1) return;

	struct timeval tv;
	tv.tv_sec = 0;
	tv.tv_usec = 100 * 1000;
	setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (char *)&tv, sizeof(struct timeval));


	std::string addr = str;
	int data_len = nd_kvlist_get_u32(kvlst, "ping_len", 0);

	std::string::size_type pos = addr.find(':');
	if (std::string::npos == pos || pos < 5) {
		printf("invalid addr\r\n");
		return;
	}

	std::string ip = addr.substr(0, pos);
	std::string port = addr.substr(pos + 1).c_str();
	int nport = atoi(port.c_str());

	qtp_addr_t saddr_;
	qtpapi_make_ipaddr(&saddr_, ip.c_str(), nport, 0);

	printf("send to %s, data_len=%d\r\n", addr.c_str(), data_len);

	char buf[2048]; char tmstr[128]; char srate[64];
	nd_uint64_t cnt = 0;
	nd_uint64_t begin_tm = nd_get_ms();
	nd_uint64_t bw = 0;

	while (1) {
		socklen_t na;
		na = sizeof(struct sockaddr_in);
		int err = sendto(s, buf, data_len, 0, (struct sockaddr *)&saddr_, na);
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
			printf("%s, send %llu, rate=%s\r\n", tmstr, cnt, srate);

			cnt = 0;
			bw = 0;
		}
	}

#ifdef __ND_WIN32__
	WSACleanup();
#endif
}

void test_condition(nd_kvlist_t *kvlst)
{
	nd_mutex_t mutex;
	nd_cond_t cdt;
	char buf[256];
	int tmo;

	nd_mutex_init(&mutex);
	nd_cond_init(&cdt, &mutex);

	while (1) {
		tmo = (rand() % 10000) + 200;
		nd_get_time_str(buf, sizeof(buf) - 1);
		printf("[%s] cond_time_wait tmo=%dmsec\r\n", buf, tmo);
		nd_mutex_lock(&mutex);
		nd_cond_time_wait(&cdt, tmo);
		nd_mutex_unlock(&mutex);
	}

	nd_cond_destroy(&cdt);
	nd_mutex_destroy(&mutex);
}

void printf_help()
{
	static const char* info =
		"addr           ip:port\r\n"
		"max_eps        最大连接数(用于初始化fdtable及timer queue)\r\n"
		"ping_ms        default: 1000,  ping间隔时间(毫秒)\r\n"
		"ping_len       default: 256, ping包的长度\r\n"
		"ping_cnt       default：-1, ping次数  -1: 无限制\r\n"
		"reconnect      default: 1, 是否断线重连\r\n"
		"tmo            default: 60sec, echo超时时间(秒)\r\n"
		"so_buf         default:256MB, OS socket缓冲区大小MB\r\n"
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
		"log_ep_info    default:0, ep超时时打印ep相关信息\r\n"
		"log_test       default:0, demo日志信息\r\n"
		"help           default:0, 打印参数信息\r\n"
		"test_udp       default:0, udp测速模式\r\n"
		"demo_ev_cnt    default:4096, demo xpoll_wait 事件数组大小\r\n"
		"demo_cyc_tq_cnt   default:16, demo cycle定时器最大分派次数\r\n"
		"demo_cyc_tq_us    default:10000(us), demo cycle定时器最大分派时间(微秒)\r\n"
		"demo_stat_log_sec default:10(sec),   demo statinfo 打印间隔时间(秒)\r\n"
		"eg: ./qtp_xpoll_c addr=127.0.0.1:5000#max_eps=500000#ping_ms=1000#ping_len=256#ping_cnt=-1#"
		"txq_size=1000000#rxq_size=1000000#pool_enable=1#pool_high=2048#log=0#log_test=0 \r\n\r\n";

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

	if (1 == nd_kvlist_get_u32(kvlst, "test_cond", 0)) {
		test_condition(kvlst);
		return 0;
	}

	qtp_client c;
	if (0 != c.open(kvlst)) {
		printf_help();
		printf("open failed, app exit...\r\n");
		return 0;
	}

	c.wait();

	return 0;
}
