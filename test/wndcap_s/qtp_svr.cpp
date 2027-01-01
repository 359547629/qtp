#include "stdafx.h"
#include "qtp_svr.h"
#include "wndcap_sDlg.h"

#ifdef _DEBUG
#pragma comment(lib, "qtp_d.lib")
#pragma comment(lib, "transport_d.lib")
#pragma comment(lib, "openfec_d.lib")
#else
#pragma comment(lib, "qtp.lib")
#pragma comment(lib, "transport.lib")
#pragma comment(lib, "openfec.lib")
#endif

qtp_svr::qtp_svr()
{
	qtp_global_config_t global_config;
	qtp_ins_config_t ins_config;

	std::string ini_fn = aot::tt::utility::get_app_path();
	ini_fn += "wndcap_s.ini";
	this->ini_op_.file_name(ini_fn.c_str());

	int log_level = this->ini_op_.read("log", "level", 0xffff);
	int log_opt = this->ini_op_.read("log", "opt", 0xff);
	std::string log_fn = this->ini_op_.read("log", "fn", "nd_wndcap_s.log");

	std::string log_abs_fn = aot::tt::utility::get_app_path();
	log_abs_fn += log_fn;
	memset(&global_config, 0, sizeof(qtp_global_config_t));
	global_config.log.level = log_level;
	global_config.log.opt = log_opt;
	global_config.log.fn = log_abs_fn.c_str();
	global_config.fec_enable = 1;

	qtpapi_env_init(&global_config, NULL);

	memset(&ins_config, 0, sizeof(qtp_ins_config_t));
	ins_config.protocol = EQTP_PROTOCOL_IP;
	ins_config.bind = 1;
	ins_config.evld_model = EQTP_EVLD_MODEL_SELECT;

	this->ins = qtpapi_ins_create(&ins_config);

	/*DeleteFile(log_fn.c_str());
	ndqtp_init_log(log_level, log_opt, log_fn.c_str());*/

	this->is_valid_ = false;
	this->idx_ = 0;
	this->ch_fd = NULL;
	this->listen_ep_fd = NULL;
	this->tcp_listen_s_ = INVALID_SOCKET;
	this->kcpbuf = NULL;
	this->tp = createTransport(KCP);
}


qtp_svr::~qtp_svr()
{
	stop();
	qtpapi_ch_close(this->ch_fd);
	qtpapi_env_uninit();

	this->tp->close();
}

bool 
qtp_svr::start_qtp_tcp()
{
	qtp_addr_t local_addr;

	/// qtp
	if (this->listen_ep_fd != NULL) {
		qtpapi_ep_close(this->listen_ep_fd);
	}

	qtpapi_make_ipaddr(&local_addr, NULL, this->listen_port_, 0);

	this->ch_fd = qtpapi_ch_create(ins, EQTP_CH_TYPE_UDP, &local_addr, 0);
	if (this->ch_fd == -1)
		return false;

	this->listen_ep_fd = qtpapi_ep_create(this->ch_fd, NULL, NULL);

	if (qtpapi_ep_listen(this->listen_ep_fd) != 0)
		return false;

	/// tcp
	if (this->tcp_listen_s_ != INVALID_SOCKET) {
		closesocket(this->tcp_listen_s_);
		this->tcp_listen_s_ = INVALID_SOCKET;
	}

	this->tcp_listen_s_ = socket(AF_INET, SOCK_STREAM, 0);
	if (this->tcp_listen_s_ == INVALID_SOCKET) {
		return false;
	}

	struct sockaddr_in server_addr;
	server_addr.sin_family = AF_INET;
	server_addr.sin_port = htons(this->listen_port_);
	server_addr.sin_addr.s_addr = htonl(INADDR_ANY);
	int ret;
	ret = bind(this->tcp_listen_s_, (struct sockaddr*)&server_addr, sizeof(server_addr));
	if (ret == SOCKET_ERROR) {
		return false;
	}
	/// 对于客户端，SO_RCNBUF选项必须在connect之前设置，对于服务器，SO_RCVBUF选项必须在listen之前设定
	int opt;
	opt = 512 * 1024;
	setsockopt(this->tcp_listen_s_, SOL_SOCKET, SO_RCVBUF, (char*)&opt, sizeof(opt));
	opt = 512 * 1024;
	setsockopt(this->tcp_listen_s_, SOL_SOCKET, SO_SNDBUF, (char*)&opt, sizeof(opt));

	ret = listen(this->tcp_listen_s_, 10);
	if (ret == SOCKET_ERROR) {
		return false;
	}

	// kcp
	if (this->tp == nullptr)
		return false;

	this->tp->init(1, this->listen_port_ + 1, "", 0);

	return true;
}

bool 
qtp_svr::start(int listen_port, const char* node_name)
{
	this->listen_port_ = listen_port;
	this->node_name_ = node_name;
	 /// qtp+tcp
	bool b = start_qtp_tcp();
	if (!b)
		return false;

	///  qtp+tcp 建立3个线程
	open(3);

	active();
	this->is_valid_ = true;
	return true;
}

void 
qtp_svr::stop()
{
	shut_down();

	/// qtp
	if (this->listen_ep_fd != NULL) {
		qtpapi_ep_shutdown(this->listen_ep_fd, 0);
	}

	{
		auto_lock_type __mon(this->client_lst_mutex_);
		std::vector<qtp_connection_t*>::iterator it = this->client_lst_.begin();
		for (; it != this->client_lst_.end(); ++it) {
			qtp_connection_t *c = *it;
			qtpapi_ep_shutdown(c->ep_fd, 0);
		}
	}

	/// tcp
	if (this->tcp_listen_s_ != INVALID_SOCKET) {
		closesocket(this->tcp_listen_s_);
		this->tcp_listen_s_ = INVALID_SOCKET;
	}

	/// wait
	wait();

	/// cleanup qtp
	if (this->listen_ep_fd != NULL) {
		qtpapi_ep_close(this->listen_ep_fd);
		this->listen_ep_fd = NULL;
	}

	{
		auto_lock_type __mon(this->client_lst_mutex_);
		std::vector<qtp_connection_t*>::iterator it = this->client_lst_.begin();
		for (; it != this->client_lst_.end();) {
			qtp_connection_t *c = *it;
			qtpapi_ep_close(c->ep_fd);
			delete c;
			it = this->client_lst_.erase(it);
		}

		Sleep(1000);
	}

	/// cleanup tcp
	{
		auto_lock_type __mon(this->tcp_client_lst_mutex_);
		std::vector<tcp_connection_t*>::iterator it2 = this->tcp_client_lst_.begin();
		for (; it2 != this->tcp_client_lst_.end();) {
			tcp_connection_t *c = *it2;
			closesocket(c->s);
			delete c;
			it2 = this->tcp_client_lst_.erase(it2);
		}
	}

	/// 
	aot::tt::ibuffer* pkt = NULL;
	while (xy::err_code::e_ok == this->msg_queue()->dequeue_non_check_status(pkt, 0))
	{
		if (pkt) {
			pkt->destroy();
			pkt = NULL;
		}
	}
}

int 
qtp_svr::svc()
{
	int index = 0;

	{
		auto_lock_type __mon(this->idx_mutex_);
		index = this->idx_++;
	}

	if (index == 0)
		__qtp_listen_svc();
	else if (index == 1)
		__tcp__listen_svc();
	else if (index == 2)
		__broadcast_qtp_tcp_svc();

	return 0;
}

//void
//qtp_svr::set_qtp_X_nagle_opt(nd_qtp_X_nagle_opt_t *opt)
//{
//	auto_lock_type __mon(this->client_lst_mutex_);
//	std::vector<qtp_connection_t*>::iterator it = this->client_lst_.begin();
//	for (; it != this->client_lst_.end(); ++it) {
//		qtp_connection_t *c = *it;
//		ndqtp_set_opt(c->s, ND_QTP_OPT_LV_SO, ND_QTP_OPT_NM_SO_X_NAGLE, opt, sizeof(nd_qtp_X_nagle_opt_t));
//	}
//}

void
qtp_svr::set_qtp_fec_opt(int fec)
{
	auto_lock_type __mon(this->client_lst_mutex_);
	std::vector<qtp_connection_t*>::iterator it = this->client_lst_.begin();
	for (; it != this->client_lst_.end(); ++it) {
		qtp_connection_t *c = *it;
		qtpapi_ep_setopt(c->ep_fd, EQTP_EP_OPT_NAME_FEC_ENABLE, &fec, sizeof(fec));
	}
}

void
qtp_svr::__qtp_listen_svc()
{
	while (!is_shut_down()) {
		QTP_FD ep_fd = NULL;
		int val;
		int r = qtpapi_ep_accept(this->listen_ep_fd, &ep_fd, 1 * 1000);
		if (r == 0) {
			int cc_mode = this->ini_op_.read(this->node_name_.c_str(), "cc_mode", 0);
			if (cc_mode == 1) {
				qtp_opt_ccmode_t ccm;
				//ccm.fixrate_snd_inter_us = this->ini_op_.read(this->node_name_.c_str(), "fixed_inter_usec", 10000);
				ccm.fixrate_snd_rate = this->ini_op_.read(this->node_name_.c_str(), "fixrate_snd_rate", 1024 * 1024 * 100);
				ccm.mode = EQTP_CC_MODE_FIXRATE;
				qtpapi_ep_setopt(ep_fd, EQTP_EP_OPT_NAME_CCMODE, &ccm, sizeof(ccm));

			}
			else if (cc_mode == 2){
				qtp_opt_ccmode_t ccm;
				ccm.mode = EQTP_CC_MODE_BBR2;
				qtpapi_ep_setopt(ep_fd, EQTP_EP_OPT_NAME_CCMODE, &ccm, sizeof(ccm));
			}

			val = 1;
			qtpapi_ep_setopt(ep_fd, EQTP_EP_OPT_NAME_DEBUG_INFO, &val, sizeof(val));
			qtpapi_ep_setopt(ep_fd, EQTP_EP_OPT_NAME_DEBUG, &val, sizeof(val));

			val = this->ini_op_.read(this->node_name_.c_str(), "min_rto", 0);
			if (val == EQTP_RTO_RETANS_MODE1)
				qtpapi_ep_setopt(ep_fd, EQTP_EP_OPT_NAME_RTO_RETRANS_MODE, &val, sizeof(val));

			val = this->ini_op_.read(this->node_name_.c_str(), "fast_retrans", 0);
			if (val == EQTP_FAST_RETRANS_MODE1 || val == EQTP_FAST_RETRANS_MODE2)
				qtpapi_ep_setopt(ep_fd, EQTP_EP_OPT_NAME_FAST_RETRANS_MODE, &val, sizeof(val));

			val = this->ini_op_.read(this->node_name_.c_str(), "merge", 1);
			if (val == 0)
				qtpapi_ep_setopt(ep_fd, EQTP_EP_OPT_NAME_MERGE_ENABLE, &val, sizeof(val));

			qtp_connection_t *c = new qtp_connection_t;
			c->init(ep_fd);

			/*if (1) {
				nd_qtp_X_nagle_opt_t opt;
				opt.enable = this->Cwndcap_sDlg_->X_nagle_enable_;
				opt.delay_tm = this->Cwndcap_sDlg_->delay_tm_;
				opt.max_inflight_lite_pkt_cnt = this->Cwndcap_sDlg_->max_lite_pkt_cnt_;
				set_qtp_X_nagle_opt(&opt);

				int fec = this->Cwndcap_sDlg_->fec_enable_;
				r = ndqtp_set_opt(s, ND_QTP_OPT_LV_SO, ND_QTP_OPT_NM_FEC_ENABLE, &fec, sizeof(fec));
			}*/

			auto_lock_type __mon(this->client_lst_mutex_);
			this->client_lst_.push_back(c);
		}
		else if (r == -2)
			;  /// time out do nothing
		else
			break;
	}

}

void
qtp_svr::__tcp__listen_svc()
{
	while (!is_shut_down()) {
		SOCKET s = INVALID_SOCKET;
		struct sockaddr_in client_addr;
		int sSize = sizeof(client_addr);
		s = accept(this->tcp_listen_s_, (struct sockaddr*)&client_addr, &sSize);
		if (s == INVALID_SOCKET) {
			break;
		}

		unsigned long val;
		val = 1;
		ioctlsocket(s, FIONBIO, &val);

		int opt = 1;
		setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char*)&opt, sizeof(opt));

		tcp_connection_t *c = new tcp_connection_t;
		c->tcp_init(s);
		auto_lock_type __mon(this->tcp_client_lst_mutex_);
		this->tcp_client_lst_.push_back(c);
	}
}


void
qtp_svr::__qtp_send_svc(aot::tt::ibuffer *pkt, bool have_data)
{
	auto_lock_type __mon(this->client_lst_mutex_);
	/// qtp
	std::vector<qtp_connection_t*>::iterator it = this->client_lst_.begin();
	for (; it != this->client_lst_.end();) {
		qtp_connection_t *c = *it;
		if (have_data) {
			int snd_len = qtpapi_ep_send(c->ep_fd, pkt->rd_ptr(), pkt->length(), 0, 0);

			/// 1. 作为演示一对多通讯的demo, 这里仅简单测试qtp实时性, 仅仅简单通过
			///    qtp_socket协议栈的发送缓冲区(可设置)来缓存一定量的数据,当出现短
			///    写情况时(发送缓冲区满), 这里直接断开连接, 不做续发或者其它严密的
			///    逻辑考虑.
			/// 2. 如果应用于实际业务场景中, 需要考虑短写后的处理方式, 会比较复杂
			if (snd_len != pkt->length()) {
				/// 因为我们确定在这里@c->s没有挂起的其它qtp_xxx调用, 所以无需
				/// ndqtp_shutdown唤醒其它调用,直接ndqtp_close
				qtpapi_ep_close(c->ep_fd);
				delete c;
				it = this->client_lst_.erase(it);
				continue;
			}
		}

		++it;
	}
}

void
qtp_svr::__tcp_send_svc(aot::tt::ibuffer *pkt, bool have_data)
{
	// tcp
	FD_ZERO(&this->fd_read_);
	auto_lock_type __mon(this->tcp_client_lst_mutex_);
	std::vector<tcp_connection_t*>::iterator it2 = this->tcp_client_lst_.begin();
	for (; it2 != this->tcp_client_lst_.end();) {
		tcp_connection_t *c = *it2;
		if (have_data) {
			int snd_len = send(c->s, pkt->rd_ptr(), pkt->length(), 0);

			if (snd_len != pkt->length() || snd_len == 0) {
				closesocket(c->s);
				delete c;
				it2 = this->tcp_client_lst_.erase(it2);
				continue;
			}
		}
		FD_SET(c->s, &this->fd_read_);
		++it2;	
	}
}

void
qtp_svr::__kcp_send_svc(aot::tt::ibuffer *pkt, bool have_data)
{
	if (have_data) {
		this->tp->sendData(pkt->rd_ptr(), pkt->length(), 0);
	}
}

void
qtp_svr::__qtp_recv_svc()
{
	wndcap::prot::header_t hdr;
	const int buf_size = 32 * 1024;
	qtp_connection_t *c = NULL;
	aot::tt::buffer_impl *buf;
	int rd = 0;

	auto_lock_type __mon(this->client_lst_mutex_);
	std::vector<qtp_connection_t*>::iterator it = this->client_lst_.begin();
	for (; it != this->client_lst_.end(); ) {
		c = *it;
		if (!c->buf) {
			c->buf = new aot::tt::buffer_impl;
			(c->buf)->create(buf_size);
		}
		buf = c->buf;

		rd = qtpapi_ep_recv(c->ep_fd, buf->wr_ptr(), buf_size - buf->length(), 0, 0);
		/// 读到了rd长度的数据，最大是buf_size
		/// 对rd长度的数据进行处理，可能存在多个ping包
		if (rd > 0) {
			buf->wr_ptr(rd);
			while (!is_shut_down()) {
				if (buf->length() >= wndcap::prot::header_t::size) {
					if (wndcap::prot::header_t::size != hdr.cdr_read(buf->rd_ptr(), wndcap::prot::header_t::size)) {
						return;
					}

					if (buf->length() >= hdr.len) {  /// 至少存在一个完整的包

						switch (hdr.cmd)
						{
						case wndcap::prot::CMD_PING:
						{
							int snd_len = qtpapi_ep_send(c->ep_fd, buf->rd_ptr(), hdr.len, 0, 0);
							if (snd_len != hdr.len) {
								goto do_error;
							}
							else {
								buf->rd_ptr(hdr.len);
							}
							break;
						}
						default:
						{
							break;
						}
						}
					}
					else {  /// length > header::size && length < hdr.len
						goto do_remain;
					}
				}
				else {
				do_remain:
				{
					aot::tt::buffer_impl *buf2 = new aot::tt::buffer_impl;
					buf2->create(buf_size);
					if (buf->length())
						buf2->copy_from(buf->rd_ptr(), buf->length());

					buf->destroy();
					buf = NULL;
					c->buf = buf2;
					break;
				}
				}
			}  // end while
		}
		else if (rd == -2) {  /// ndqtp_recv timeout
			
		}
		else if (rd == -1) {  /// error
		do_error:
			{
				delete c;
				it = this->client_lst_.erase(it);
				continue;
			}
		}

		it++;
	}
}

void
qtp_svr::__tcp_recv_svc()
{
	wndcap::prot::header_t hdr;
	const int buf_size = 32*1024;
	tcp_connection_t *c = NULL;
	struct timeval tv, *tp;
	tv.tv_sec = 0;
	tv.tv_usec = 0;  /// 微妙
	tp = &tv;

	// tcp recv ping
	int ready = select(0, &this->fd_read_, NULL, NULL, tp);
	if (ready == SOCKET_ERROR || ready == 0) {  /// -1 :error; 0 :timeout
		return;
	}

	for (int i = 0; i < (int)this->fd_read_.fd_count; i++) {
		if (FD_ISSET(this->fd_read_.fd_array[i], &this->fd_read_)) {
			int rd = 0;

			{
				auto_lock_type __mon(this->tcp_client_lst_mutex_);
				std::vector<tcp_connection_t*>::iterator it = this->tcp_client_lst_.begin();
				for (; it != this->tcp_client_lst_.end(); it++) {
					c = *it;
					if (c->s == this->fd_read_.fd_array[i])
						break;
				}
				if (it == this->tcp_client_lst_.end())  /// 未找到本socket
					return;
			}

			if (!c->buf) {
				c->buf = new aot::tt::buffer_impl;
				(c->buf)->create(buf_size);
			}

			aot::tt::buffer_impl *buf = c->buf;
			rd = recv(this->fd_read_.fd_array[i], buf->wr_ptr(), buf_size - buf->length(), 0);
			/// 读到了rd长度的数据，最大是buf_size
			/// 对rd长度的数据进行处理，可能存在多个ping包
			if (rd > 0) {
				buf->wr_ptr(rd);
				while (!is_shut_down()) {
					if (buf->length() >= wndcap::prot::header_t::size) {
						if (wndcap::prot::header_t::size != hdr.cdr_read(buf->rd_ptr(), wndcap::prot::header_t::size)) {
							return;
						}

						if (buf->length() >= hdr.len) {  /// 至少存在一个完整的包

							switch (hdr.cmd)
							{
								case wndcap::prot::CMD_PING:
								{
									int snd_len = send(this->fd_read_.fd_array[i], buf->rd_ptr(), hdr.len, 0);
									if (snd_len != hdr.len) {
										goto do_error;
									}
									else {
										buf->rd_ptr(hdr.len);
									}
									break;
								}
								default:
								{
									break;
								}
							}
						}
						else {  /// length > header::size && length < hdr.len
							goto do_remain;
						}
					}
					else {
						do_remain:
						{
							aot::tt::buffer_impl *buf2 = new aot::tt::buffer_impl;
							buf2->create(buf_size);
							if (buf->length())
								buf2->copy_from(buf->rd_ptr(), buf->length());

							buf->destroy();
							buf = NULL;
							c->buf = buf2;
							break;
						}
					}
				}  // end while
			}
			else if (rd == SOCKET_ERROR || rd == 0) {  /// error
				do_error:
				{
					auto_lock_type __mon(this->tcp_client_lst_mutex_);
					std::vector<tcp_connection_t*>::iterator it = this->tcp_client_lst_.begin();
					for (; it != this->tcp_client_lst_.end(); it++) {
						tcp_connection_t *c = *it;
						if (c->s == this->fd_read_.fd_array[i]) {
							closesocket(this->fd_read_.fd_array[i]);
							delete c;
							this->tcp_client_lst_.erase(it);
							break;
						}
					}
				}
			}
		}  // end read
	} // end for

}

void
qtp_svr::__kcp_recv_svc()
{
	wndcap::prot::header_t hdr;
	const int buf_size = 32 * 1024;
	aot::tt::buffer_impl *buf;
	int rd = 0;

		if (!this->kcpbuf) {
			this->kcpbuf = new aot::tt::buffer_impl;
			this->kcpbuf->create(buf_size);
		}
		buf = this->kcpbuf;

		rd = this->tp->recvData(buf->wr_ptr(), buf_size - buf->length(), 0);
		/// 读到了rd长度的数据，最大是buf_size
		/// 对rd长度的数据进行处理，可能存在多个ping包
		if (rd > 0) {
			buf->wr_ptr(rd);
			while (!is_shut_down()) {
				if (buf->length() >= wndcap::prot::header_t::size) {
					if (wndcap::prot::header_t::size != hdr.cdr_read(buf->rd_ptr(), wndcap::prot::header_t::size)) {
						return;
					}

					if (buf->length() >= hdr.len) {  /// 至少存在一个完整的包

						switch (hdr.cmd)
						{
						case wndcap::prot::CMD_PING:
						{
							int snd_len = this->tp->sendData(buf->rd_ptr(), hdr.len, 0);
							if (snd_len != hdr.len) {
								goto do_error;
							}
							else {
								buf->rd_ptr(hdr.len);
							}
							break;
						}
						default:
						{
							break;
						}
						}
					}
					else {  /// length > header::size && length < hdr.len
						goto do_remain;
					}
				}
				else {
				do_remain:
				{
					aot::tt::buffer_impl *buf2 = new aot::tt::buffer_impl;
					buf2->create(buf_size);
					if (buf->length())
						buf2->copy_from(buf->rd_ptr(), buf->length());

					buf->destroy();
					buf = NULL;
					this->kcpbuf = buf2;
					break;
				}
				}
			}  // end while
		}
		else if (rd == -2) {  /// ndqtp_recv timeout

		}
		else if (rd == -1) {  /// error
		do_error:
		{
			//
		}
		}

}

void
qtp_svr::__broadcast_qtp_tcp_svc()
{
	bool have_data = true;

	this->tp->open();

	while (!is_shut_down()) {
		have_data = true;
		aot::tt::ibuffer *pkt = NULL;
		timeBeginPeriod(1);
		int r = getq(pkt, 1);
		timeEndPeriod(1);
		if (xy::err_code::e_ok != r)
			have_data = false;

		if (!pkt) {
			have_data = false;
		}

		__qtp_send_svc(pkt, have_data);
		__tcp_send_svc(pkt, have_data);
		__kcp_send_svc(pkt, have_data);
		
		if (have_data) {
			pkt->destroy();
		}

		__qtp_recv_svc();
		__tcp_recv_svc();
		__kcp_recv_svc();
	} // end while
}

