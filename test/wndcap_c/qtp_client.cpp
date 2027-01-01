#include "stdafx.h"
#include "qtp_client.h"
#include "wndcap_cDlg.h"
#include "nd_core\nd_time.h"

#ifdef _DEBUG
#pragma comment(lib, "qtp_d.lib")
#pragma comment(lib, "transport_d.lib")
#pragma comment(lib, "openfec_d.lib")
#else
#pragma comment(lib, "qtp.lib")
#pragma comment(lib, "transport.lib")
#pragma comment(lib, "openfec.lib")
#endif

qtp_client::qtp_client()
{
	qtp_global_config_t global_config;
	qtp_ins_config_t ins_config;

	this->client_ep_fd = NULL;
	this->ch_fd = NULL;
	this->tcp_s_ = INVALID_SOCKET;
	this->main_wnd_ = NULL;
	this->ping_data_len_ = 0;

	std::string ini_fn = aot::tt::utility::get_app_path();
	ini_fn += "wndcap_c.ini";
	this->ini_op_.file_name(ini_fn.c_str());

	int log_level = this->ini_op_.read("log", "level", 0xffff);
	int log_opt = this->ini_op_.read("log", "opt", 0xff);
	std::string log_fn = this->ini_op_.read("log", "fn", "nd_wndcap_c.log");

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

	//WSADATA wsaDate;
	//int err = WSAStartup(MAKEWORD(2, 2), &wsaDate);
	
	this->tp = createTransport(KCP);
}


qtp_client::~qtp_client()
{
	stop_and_wait();
	qtpapi_ch_close(this->ch_fd);
	qtpapi_env_uninit();

	this->tp->close();
}

void 
qtp_client::stop_and_wait()
{
	shut_down();

	if (this->client_ep_fd != NULL) {
		qtpapi_ep_shutdown(this->client_ep_fd, 0);
	}

	if (this->tcp_s_ != INVALID_SOCKET) {
		closesocket(this->tcp_s_);
		this->tcp_s_ = INVALID_SOCKET;
	}
	wait();

	if (this->client_ep_fd != NULL) {
		qtpapi_ep_close(this->client_ep_fd);
		this->client_ep_fd = NULL;
	}

}

bool
qtp_client::open_tcp()
{
	struct sockaddr_in client_addr;
	memset(&client_addr, 0, sizeof(client_addr));
	client_addr.sin_family = AF_INET;
	client_addr.sin_port = htons(this->port_);
	client_addr.sin_addr.s_addr = this->tcp_ip_; //("127.0.0.1"); //this->ip_;

	this->tcp_s_ = socket(AF_INET, SOCK_STREAM, 0);

	if (this->tcp_s_ == INVALID_SOCKET) {
		return false;
	}
	int opt;
	opt = 512 * 1024;
	setsockopt(this->tcp_s_, SOL_SOCKET, SO_RCVBUF, (char*)&opt, sizeof(opt));
	opt = 512 * 1024;
	setsockopt(this->tcp_s_, SOL_SOCKET, SO_SNDBUF, (char*)&opt, sizeof(opt));

	opt = 1;
	setsockopt(this->tcp_s_, IPPROTO_TCP, TCP_NODELAY, (char*)&opt, sizeof(opt));

	int ret;
	ret = connect(this->tcp_s_, (struct sockaddr *)&client_addr, sizeof(client_addr));

	if (ret == SOCKET_ERROR) {
		DWORD w = GetLastError();
		char buf[256];
		sprintf(buf, "err = %u", w);
		AfxMessageBox(buf);
		return false;
	}

	unsigned long val;
	val = 1;
	ioctlsocket(this->tcp_s_, FIONBIO, &val);
	return true;
}

bool 
qtp_client::open_qtp()
{
	qtp_addr_t remote_addr;
	int val;

	this->ch_fd = qtpapi_ch_create(ins, EQTP_CH_TYPE_UDP, NULL, 0);
	if (this->ch_fd == -1)
		return false;

	this->client_ep_fd = qtpapi_ep_create(ch_fd, NULL, NULL);
	if (this->client_ep_fd == QTP_ERR_FD)
		return false;

	int cc_mode = this->ini_op_.read("qtp_opt", "cc_mode", 0);
	if (cc_mode == 1) {
		qtp_opt_ccmode_t ccm;
		//ccm.fixrate_snd_inter_us = this->ini_op_.read("qtp_opt", "fixed_inter_usec", 10000);
		ccm.fixrate_snd_rate = this->ini_op_.read("qtp_opt", "fixrate_snd_rate", 1024 * 1024 * 100);
		ccm.mode = EQTP_CC_MODE_FIXRATE;
		qtpapi_ep_setopt(this->client_ep_fd, EQTP_EP_OPT_NAME_CCMODE, &ccm, sizeof(ccm));
	}
	else if (cc_mode == 2){
		qtp_opt_ccmode_t ccm;
		ccm.mode = EQTP_CC_MODE_BBR2;
		qtpapi_ep_setopt(this->client_ep_fd, EQTP_EP_OPT_NAME_CCMODE, &ccm, sizeof(ccm));
	}

	val = 1;
	qtpapi_ep_setopt(this->client_ep_fd, EQTP_EP_OPT_NAME_DEBUG_INFO, &val, sizeof(val));
	qtpapi_ep_setopt(this->client_ep_fd, EQTP_EP_OPT_NAME_DEBUG, &val, sizeof(val));

	val = this->ini_op_.read("qtp_opt", "min_rto", 0);
	if (val == EQTP_RTO_RETANS_MODE1)
		qtpapi_ep_setopt(this->client_ep_fd, EQTP_EP_OPT_NAME_RTO_RETRANS_MODE, &val, sizeof(val));

	val = this->ini_op_.read("qtp_opt", "fast_retrans", 0);
	if (val == EQTP_FAST_RETRANS_MODE1 || val == EQTP_FAST_RETRANS_MODE2)
		qtpapi_ep_setopt(this->client_ep_fd, EQTP_EP_OPT_NAME_FAST_RETRANS_MODE, &val, sizeof(val));

	val = this->ini_op_.read("qtp_opt", "merge", 1);
	if (val == 0)
		qtpapi_ep_setopt(this->client_ep_fd, EQTP_EP_OPT_NAME_MERGE_ENABLE, &val, sizeof(val));

	/*int fec = this->ini_op_.read("qtp_opt", "fec_enable", 0);
	qtpapi_ep_setopt(this->client_ep_fd, EQTP_EP_OPT_NAME_FEC_ENABLE, &fec, sizeof(fec));*/

	qtpapi_make_ipaddr(&remote_addr, this->ip_.c_str(), this->port_, 0);

	if (0 != qtpapi_ep_connect(client_ep_fd, &remote_addr, 10000)) {
		return false;
	}
	return true;
}
bool 
qtp_client::open(const char* addr, const UINT ping_value, const int protocol_idx, const int delay_idx)
{
	stop_and_wait();

	this->addr_ = addr;
	this->protocol_idx_ = protocol_idx;
	this->ping_inter_usec_ = ping_value; 
	this->delay_idx_ = delay_idx;
	std::string::size_type pos = this->addr_.find(':');
	if (std::string::npos == pos || pos < 5) {
		return false;
	}

	this->ip_ = this->addr_.substr(0, pos);
	this->port_ = atoi(this->addr_.substr(pos + 1).c_str());
	
	if (this->protocol_idx_ == 0) { // qtp	
		//this->ip_ = ntohl(inet_addr(ip.c_str()));
		bool b = open_qtp();
		if (!b)
			return false;
	}
	else if (this->protocol_idx_ == 1){ //tcp
		this->tcp_ip_ = inet_addr(this->ip_.c_str());
		bool b = open_tcp();
		if (!b)
			return false;
	}
	else{
		if (this->tp == nullptr)
			return false;
		this->tp->init(0, 0, this->ip_.c_str(), this->port_ + 1);
		this->tp->open();
	}

	active();
	return true;
}

//void
//qtp_client::set_qtp_X_nagle_opt(nd_qtp_X_nagle_opt_t *opt)
//{
//	if (ND_QTP_INVALID_SOCKET != this->s_) {
//		ndqtp_set_opt(this->s_, ND_QTP_OPT_LV_SO, ND_QTP_OPT_NM_SO_X_NAGLE, opt, sizeof(nd_qtp_X_nagle_opt_t));
//	}
//}

void
qtp_client::set_qtp_fec_opt(int fec)
{
	if (this->client_ep_fd != QTP_ERR_FD) {
		qtpapi_ep_setopt(this->client_ep_fd, EQTP_EP_OPT_NAME_FEC_ENABLE, &fec, sizeof(fec));
	}
}

int
qtp_client::send_qtp_tcp_ping()
{
	wndcap::prot::header_t hdr;
	wndcap::prot::ping_t ln_ping;
	hdr.cmd = wndcap::prot::CMD_PING;
	hdr.len = wndcap::prot::header_t::size + wndcap::prot::ping_t::size + this->ping_data_len_;

	//ln_ping.begin_tm = (aot_uint32_t)GetTickCount();
	ln_ping.begin_tm = (aot_uint32_t)nd_get_ms();

	aot::tt::buffer_impl *pkt = new aot::tt::buffer_impl;
	pkt->create(hdr.len);

	hdr.cdr_write(pkt->wr_ptr(), pkt->space());
	pkt->wr_ptr(wndcap::prot::header_t::size);

	ln_ping.cdr_write(pkt->wr_ptr(), pkt->space());
	pkt->wr_ptr(wndcap::prot::ping_t::size + this->ping_data_len_);

	if (this->protocol_idx_ == 0) {
		int snd_len = qtpapi_ep_send(this->client_ep_fd, pkt->rd_ptr(), pkt->length(), 0, 0);
		if (snd_len != pkt->length()) {
			return -1;
		}
	}
	else if (this->protocol_idx_ == 1){
		int snd_len2 = send(this->tcp_s_, pkt->rd_ptr(), pkt->length(), 0);
		if (snd_len2 != pkt->length()) {
			return -1;
		}
	}
	else{
		int snd_len3 = this->tp->sendData(pkt->rd_ptr(), pkt->length(), 0);
		if (snd_len3 != pkt->length()) {
			return -1;
		}
	}

	pkt->destroy();
	return 0;
}

int
qtp_client::recv_qtp_svc(aot::tt::buffer_impl* &buf, const int buf_size)
{
	wndcap::prot::header_t hdr;
	int rd = 0;

	if (!buf) {
		buf = new aot::tt::buffer_impl;
		buf->create(buf_size);
	}

	if (buf->length() < wndcap::prot::header_t::size) {
		rd = qtpapi_ep_recv(this->client_ep_fd, buf->wr_ptr(), wndcap::prot::header_t::size - buf->length(), 1, 0);
	}
	else {
		hdr.cdr_read(buf->rd_ptr(), wndcap::prot::header_t::size);
		if (hdr.len < 0) {
			goto do_end;
		}

		if (hdr.len - buf->length() > buf->space()) {
			buf->enlarge_space(hdr.len - buf->length());
		}
		rd = qtpapi_ep_recv(this->client_ep_fd, buf->wr_ptr(), hdr.len - buf->length(), 1, 0);

	}

	if (rd > 0) {
		buf->wr_ptr(rd);
		if (buf->length() >= wndcap::prot::header_t::size) {
			hdr.cdr_read(buf->rd_ptr(), wndcap::prot::header_t::size);
			if (hdr.len < 0) {
				goto do_end;
			}
			if (hdr.len == buf->length()) {
				if (!notify_event(this->main_wnd_, WM_QTP_RCV_PKT, (WPARAM)buf, 0)) {
					buf->destroy();
				}
				/// set to null for new packet
				buf = NULL;
			}
		}
	}
	else if (rd == -2) {
		
	}
	else {
		goto do_end;
	}
	return 0;

do_end:
	return -1;
}

int 
qtp_client::recv_tcp_svc(aot::tt::buffer_impl* &buf, const int buf_size)
{
	wndcap::prot::header_t hdr;
	int rd = 0;

	if (!buf) {
		buf = new aot::tt::buffer_impl;
		buf->create(buf_size);
	}

	if (buf->length() < wndcap::prot::header_t::size) {
		rd = recv(this->tcp_s_, buf->wr_ptr(), wndcap::prot::header_t::size - buf->length(), 0);
	}
	else {
		hdr.cdr_read(buf->rd_ptr(), wndcap::prot::header_t::size);
		if (hdr.len < 0) {
			goto do_end;
		}

		if (hdr.len - buf->length() > buf->space()) {
			buf->enlarge_space(hdr.len - buf->length());
		}
		rd = recv(this->tcp_s_, buf->wr_ptr(), hdr.len - buf->length(), 0);
	}

	if (rd > 0) {
		buf->wr_ptr(rd);
		if (buf->length() >= wndcap::prot::header_t::size) {
			hdr.cdr_read(buf->rd_ptr(), wndcap::prot::header_t::size);
			if (hdr.len < 0) {
				goto do_end;
			}
			if (hdr.len == buf->length()) {
				if (!notify_event(this->main_wnd_, WM_QTP_RCV_PKT, (WPARAM)buf, 0)) {
					buf->destroy();
				}
				/// set to null for new packet
				buf = NULL;
			}
		}
	}
	else {
		if (rd == SOCKET_ERROR) {
			if (GetLastError() != WSAEWOULDBLOCK) {
				goto do_end;
			}
			else {
				timeBeginPeriod(1);
				Sleep(1);
				timeEndPeriod(1);
			}
		}
		if (rd == 0) {
			goto do_end;
		}
	}
	return 0;

do_end:
	/// error
	return -1;
}

int
qtp_client::recv_kcp_svc(aot::tt::buffer_impl* &buf, const int buf_size)
{
	wndcap::prot::header_t hdr;
	int rd = 0;

	if (!buf) {
		buf = new aot::tt::buffer_impl;
		buf->create(buf_size);
	}

	if (buf->length() < wndcap::prot::header_t::size) {
		rd = this->tp->recvData(buf->wr_ptr(), wndcap::prot::header_t::size - buf->length(), 0);
	}
	else {
		hdr.cdr_read(buf->rd_ptr(), wndcap::prot::header_t::size);
		if (hdr.len < 0) {
			goto do_end;
		}

		if (hdr.len - buf->length() > buf->space()) {
			buf->enlarge_space(hdr.len - buf->length());
		}
		rd = this->tp->recvData(buf->wr_ptr(), hdr.len - buf->length(), 0);
	}

	if (rd > 0) {
		buf->wr_ptr(rd);
		if (buf->length() >= wndcap::prot::header_t::size) {
			hdr.cdr_read(buf->rd_ptr(), wndcap::prot::header_t::size);
			if (hdr.len < 0) {
				goto do_end;
			}
			if (hdr.len == buf->length()) {
				if (!notify_event(this->main_wnd_, WM_QTP_RCV_PKT, (WPARAM)buf, 0)) {
					buf->destroy();
				}
				/// set to null for new packet
				buf = NULL;
			}
		}
	}
	else {
		timeBeginPeriod(1);
		Sleep(1);
		timeEndPeriod(1);
	}
	return 0;

do_end:
	/// error
	return -1;
}


int 
qtp_client::svc()
{
	wndcap::prot::header_t hdr;
	const int buf_size = 1024;
	aot::tt::buffer_impl *buf = NULL;
	DWORD tm_begin = GetTickCount();
	while (!is_shut_down()) {
		int rd = 0;
		bool is_rd_hdr = true;

		/// add ping
		if (GetTickCount() - tm_begin > this->ping_inter_usec_) {
			int r = send_qtp_tcp_ping();
			if (r == -1)
				goto do_end;
			tm_begin = GetTickCount();
		}

		if (this->protocol_idx_ == 0) {
			int r = recv_qtp_svc(buf, buf_size);
			if (r == -1) // error
				goto do_end;
		}
		else if (this->protocol_idx_ == 1){
			int r = recv_tcp_svc(buf, buf_size);
			if (r == -1)
				goto do_end;
		}
		else{
			int r = recv_kcp_svc(buf, buf_size);
			if (r == -1)
				goto do_end;
		}

	}
do_end:
	notify_event(this->main_wnd_, WM_QTP_DISCONNECTED, 0, 0);
	if (buf) {
		buf->destroy();
	}
	return -1;
}

bool
qtp_client::notify_event(HWND wnd, int msg, WPARAM w, LPARAM l)
{
	if (!wnd || !PostMessage(wnd, msg, w, l)) {
		return false;
	}

	return true;
}
