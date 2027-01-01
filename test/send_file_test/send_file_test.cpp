// send_file_test.cpp : 定义控制台应用程序的入口点。
//

#include "stdafx.h"
#include "tpfactory.h"
#include <sys/sys_asy.h>
#include <sys/sys_thread.h>
#include <utility/ini_op.h>
#include <utility/api_tools.h>
#include <string.h>

class snd_file : public xy::thread_base
{
	enum { MAX_BUF_SIZE = 8 * 1024, HDR_LEN = 2 + 2 };
public:
	snd_file()
	{
		this->buf_ = (char*)malloc(MAX_BUF_SIZE);
		this->file_ = INVALID_HANDLE_VALUE;

		std::string ini_fn = aot::tt::utility::get_app_path();
		ini_fn += "send_file_test.ini";
		this->ini_op_.file_name(ini_fn.c_str());
	}
	~snd_file()
	{
		if (this->file_ != INVALID_HANDLE_VALUE) {
			CloseHandle(this->file_);
			this->file_ = INVALID_HANDLE_VALUE;
		}

		shut_down();
		wait();
		free(this->buf_);
	}
	bool open(const char* node_name, int protocolType)
	{
		printf("node_name = %s\r\n", node_name);

		this->tp = createTransport(protocolType);
		if (this->tp == nullptr)
			return false;

		this->addr_ = this->ini_op_.read(node_name, "addr", "");
		std::string::size_type pos = this->addr_.find(':');
		if (std::string::npos == pos || pos < 5) {
			printf("invalid addr\r\n");
			return false;
		}

		std::string ip = this->addr_.substr(0, pos);
		std::string port = this->addr_.substr(pos + 1).c_str();
		this->port_ = atoi(port.c_str());
		
		this->tp->init(0, 0, ip, this->port_);

		this->fn_ = this->ini_op_.read(node_name, "file_name", "");
		if (this->fn_.size() < 1) {
			printf("invalid send file_name\r\n");
			return false;
		}

		this->file_ = CreateFile(this->fn_.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
		if (INVALID_HANDLE_VALUE == this->file_) {
			printf("open file[%s] error, code=%d\r\n", this->fn_.c_str(), GetLastError());
			return false;
		}

		LARGE_INTEGER lg;
		if (!GetFileSizeEx(this->file_, &lg)) {
			return false;
		}

		this->fsize_ = lg.QuadPart;

		printf("connect to %s...\n", this->addr_.c_str());

		if (this->tp->open() == -1)
			return false;

		if (protocolType == 0){
			// qtp
			int cc_mode = this->ini_op_.read(node_name, "cc_mode", 0);
			if (cc_mode == 1) {
				qtp_opt_ccmode_t ccm;
				//ccm.fixrate_snd_inter_us = this->ini_op_.read(node_name, "fixed_inter_usec", 10000);
				ccm.fixrate_snd_rate = this->ini_op_.read(node_name, "fixrate_snd_rate", 1024 * 1024 * 100);
				ccm.mode = EQTP_CC_MODE_FIXRATE;
				this->tp->setOpt(EQTP_EP_OPT_NAME_CCMODE, &ccm, sizeof(ccm));
			}
			else if (cc_mode == 2) {
				qtp_opt_ccmode_t ccm;
				ccm.mode = EQTP_CC_MODE_BBR2;
				this->tp->setOpt(EQTP_EP_OPT_NAME_CCMODE, &ccm, sizeof(ccm));
			}

			int val = this->ini_op_.read(node_name, "debug_on", 0);
			if (val == 1){
				this->tp->setOpt(EQTP_EP_OPT_NAME_DEBUG_INFO, &val, sizeof(val));
				this->tp->setOpt(EQTP_EP_OPT_NAME_DEBUG, &val, sizeof(val));
			}

			val = this->ini_op_.read(node_name, "min_rto", 0);
			if (val == EQTP_RTO_RETANS_MODE1)
				this->tp->setOpt(EQTP_EP_OPT_NAME_RTO_RETRANS_MODE, &val, sizeof(val));

			val = this->ini_op_.read(node_name, "fast_retrans", 0);
			if (val == EQTP_FAST_RETRANS_MODE1 || val == EQTP_FAST_RETRANS_MODE2)
				this->tp->setOpt(EQTP_EP_OPT_NAME_FAST_RETRANS_MODE, &val, sizeof(val));

			val = this->ini_op_.read(node_name, "fec_enable", 0);
			this->tp->setOpt(EQTP_EP_OPT_NAME_FEC_ENABLE, &val, sizeof(val));
		}

		active();
		return true;
	}
public:
	int svc()
	{
		bool b = __svc();

		Sleep(1000);

		this->tp->close();

		delete this->tp;

		return 0;
	}
	bool __svc()
	{
		int len = 0;
		char *buf = this->buf_;

		std::string short_fn = "";
		char *c = &this->fn_[this->fn_.size() - 1];
		int i = 0;
		for (; i != this->fn_.size(); i++) {
			if (*c == '/' || *c == '\\') {
				short_fn = c + 1;
				break;
			}
			c--;
		}

		if (short_fn.size() == 0) {
			printf("invalid fn: %s\r\n", this->fn_.c_str());
			return false;
		}

		*((UINT16*)buf) = htons(8 + 2 + short_fn.size());
		buf[2] = 1;
		buf[3] = 0;
		*((UINT64*)(buf + HDR_LEN)) = nd_htonll(this->fsize_);
		*((UINT16*)(buf + HDR_LEN + 8)) = htons(short_fn.size());

		memcpy(buf + HDR_LEN + 8 + 2, short_fn.c_str(), short_fn.size());
		len = HDR_LEN + 8 + 2 + short_fn.size();

		if (this->tp->sendData(buf, len, -1) != len) {
			printf("send error\r\n");
			return false;
		}

		DWORD tm = GetTickCount();

		while (!is_shut_down()) {
			DWORD rd_len = 0;
			BOOL b = ::ReadFile(this->file_, buf + HDR_LEN, MAX_BUF_SIZE - HDR_LEN, &rd_len, NULL);
			if (!b) {
				return false;
			}

			if (rd_len <= 0)
				break;
			//rd_len = MAX_BUF_SIZE - HDR_LEN;

			*((UINT16*)buf) = htons(rd_len);
			buf[2] = 2;
			buf[3] = 0;

			int snd_len = this->tp->sendData(buf, rd_len + HDR_LEN, -1);
			if (snd_len != rd_len + HDR_LEN) {
				printf("send data error\r\n");
				return false;
			}
		}

		//printf("file send finished, rate=%.2fMB\r\n", ((double)this->fsize_) / (double(GetTickCount() - tm) / 1000.0f + 0.1) / (double)(1024 * 1024));
		if (HDR_LEN != this->tp->recvData(buf, HDR_LEN, -1) || buf[2] != 3) {
			printf("send finished, but recv bye error\r\n");
			return true;
		}

		printf("file send finished, rate=%.2fMB\r\n", ((double)this->fsize_) / (double(GetTickCount() - tm) / 1000.0f + 0.1) / (double)(1024 * 1024));

		return true;
	}
public:
	std::string fn_;
	UINT64 fsize_;
	std::string addr_;
	long ip_;
	int port_;
	char *buf_;
	HANDLE file_;
	aot::tt::utility::ini_op ini_op_;
	Transport *tp;
};

int _tmain(int argc, _TCHAR* argv[])
{
	if (argc != 3) {
		printf("invalid args, app exit...: node protocol_type\r\n");
		return 0;
	}

	snd_file sf;
	if (!sf.open(argv[1], atoi(argv[2]))) {
		printf("open error, app exit...\r\n");
		return 0;
	}

	sf.wait();

	//system("pause");
	return 0;
}
