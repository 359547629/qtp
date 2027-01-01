#pragma once

#include "nd_core/nd_typedef.h"
#include "protocol/qtp_api.h"

#include <sys/sys_asy.h>
#include <sys/sys_thread.h>
#include <utility/ini_op.h>
#include <utility/api_tools.h>
#include "interface\buffer_interface.h"
#include "wndcap_prot\wndcap_prot.h"
#include "tpfactory.h"

enum {
	__EQTP_MSG__ = WM_USER + 100,
	WM_QTP_RCV_PKT,
	WM_QTP_DISCONNECTED,
};

class Cwndcap_cDlg;
class qtp_client : public xy::thread_base
{
public:
	qtp_client();
	~qtp_client();
public:
	bool open(const char* addr, const UINT ping_value,const int protocol_idx, const int delay_idx);
	void stop_and_wait();
	//void set_qtp_X_nagle_opt(nd_qtp_X_nagle_opt_t *opt);
	void set_qtp_fec_opt(int fec);
private:
	bool open_tcp();
	bool open_qtp();
	int send_qtp_tcp_ping();
	int recv_qtp_svc(aot::tt::buffer_impl* &buf, const int buf_size);
	int recv_tcp_svc(aot::tt::buffer_impl* &buf, const int buf_size);
	int recv_kcp_svc(aot::tt::buffer_impl* &buf, const int buf_size);
	int svc();
	bool notify_event(HWND wnd, int msg, WPARAM w, LPARAM l);
	
public:
	QTP_INS ins;
	QTP_FD ch_fd;
	QTP_FD client_ep_fd;
	SOCKET tcp_s_;
	std::string addr_;
	int protocol_idx_;
	int delay_idx_;
	nd_uint32_t ping_inter_usec_;
	int ping_data_len_;
	//int ip_;
	std::string ip_;
	long tcp_ip_;
	int port_;
	Cwndcap_cDlg *Cwndcap_cDlg_;
	Transport *tp;

	HWND main_wnd_;
	aot::tt::utility::ini_op ini_op_;
};

