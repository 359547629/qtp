#pragma once

#include "nd_core/nd_typedef.h"
#include "protocol/qtp_api.h"

#include <sys/sys_asy.h>
#include <sys/sys_thread.h>
#include <utility/ini_op.h>
#include <utility/api_tools.h>
#include "interface\buffer_interface.h"
#include "wndcap_prot\wndcap_prot.h"
#include <vector>
#include "tpfactory.h"

enum {
	__EQTP_MSG__ = WM_USER + 100,
};

struct qtp_connection_t
{
	bool init(QTP_FD qtp_ep_fd)
	{
		ep_fd = qtp_ep_fd;
		buf = NULL;
		return true;
	}
	QTP_FD ep_fd;
	aot::tt::buffer_impl *buf;
};

struct tcp_connection_t
{
	bool tcp_init(SOCKET tcp_s)
	{
		s = tcp_s;
		buf = NULL;
		return true;
	}
	SOCKET s;
	aot::tt::buffer_impl *buf;
};

class Cwndcap_sDlg;

class qtp_svr : public xy::thread_svc<xy::MT_SYN_TRAITS, aot::tt::ibuffer*>
{
public:
	qtp_svr();
	~qtp_svr();
public:
	bool start(int listen_port, const char* name);
	bool start_qtp_tcp();
	void stop();
	bool valid(){ return this->is_valid_; }
	//void set_qtp_X_nagle_opt(nd_qtp_X_nagle_opt_t *opt);
	void set_qtp_fec_opt(int fec);
private:
	int svc();
	void __broadcast_qtp_tcp_svc();
	void __qtp_send_svc(aot::tt::ibuffer *pkt, bool have_data);
	void __tcp_send_svc(aot::tt::ibuffer *pkt, bool have_data);
	void __kcp_send_svc(aot::tt::ibuffer *pkt, bool have_data);
	void __qtp_recv_svc();
	void __tcp_recv_svc();
	void __kcp_recv_svc();
	void __qtp_listen_svc();
	void __tcp__listen_svc();
public:
	typedef xy::auto_lock<xy::thread_mutex> auto_lock_type;

	QTP_INS ins;
	QTP_FD ch_fd;
	QTP_FD listen_ep_fd;
	SOCKET tcp_listen_s_;
	std::vector<qtp_connection_t*> client_lst_;
	std::vector<tcp_connection_t*> tcp_client_lst_;
	xy::thread_mutex client_lst_mutex_;
	xy::thread_mutex tcp_client_lst_mutex_;
	//ndqtp_poll_t poll_in_, poll_out_;
	fd_set fd_read_;
	int listen_port_;
	std::string node_name_;
	xy::thread_mutex idx_mutex_;
	volatile int idx_;
	bool is_valid_;
	aot::tt::utility::ini_op ini_op_;
	Transport *tp;
	aot::tt::buffer_impl *kcpbuf;

	Cwndcap_sDlg *Cwndcap_sDlg_;
};
