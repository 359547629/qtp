// recv_file_test.cpp : 定义控制台应用程序的入口点。
//

#include "stdafx.h"
#include "tpfactory.h"
#include <sys/sys_asy.h>
#include <sys/sys_thread.h>
#include <string.h>


size_t
safe_strncpy(char* dest, const char* src, size_t n)
{
	size_t i = 0;
	char* ret = dest;

	if (n == 0 || NULL == src){
		dest[0] = 0; return 0;
	}

	for (i = 0; i < n; ++i){
		if (0 == (ret[i] = src[i])) return (i);
	}

	dest[n] = 0;
	return n;
}

bool
dir_exist(const char *path)
{
	bool b = false;
	char tmp[MAX_PATH];

	size_t n = safe_strncpy(tmp, path, sizeof(tmp) - 2);

	for (int i = 0; i< (int)n; ++i){
		if (tmp[i] == '/') tmp[i] = '\\';
	}

	if (tmp[n - 1] == '\\') {
		tmp[n - 1] = 0;
	}

	WIN32_FIND_DATA fd;
	HANDLE hFind = FindFirstFile(tmp, &fd);

	if (hFind != INVALID_HANDLE_VALUE) {

		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			b = true;
	}

	FindClose(hFind);
	return b;
}

bool
dir_create(const char * path)
{
	if (dir_exist(path))
		return true;

	int i, n;
	char szPath[MAX_PATH] = { 0 };
	char szTmp[MAX_PATH] = { 0 };

	n = (int)safe_strncpy(szTmp, path, sizeof(szTmp) - 1);

	for (i = 0; i<n; i++) {

		if (szTmp[i] == '\\' || szTmp[i] == '/') {

			safe_strncpy(szPath, szTmp, i);
			::CreateDirectory(szPath, NULL);
		}
	}

	return dir_exist(path);
}

class rcv_file : public xy::thread_base
{
	enum{ MAX_BUF_SIZE = 1024 * 8, HDR_LEN = 4 };
public:
	rcv_file()
	{
		this->buf_ = new char[MAX_BUF_SIZE];
		this->file_ = INVALID_HANDLE_VALUE;
		this->debug_on = 0;
	}

	~rcv_file()
	{
		if (this->file_ != INVALID_HANDLE_VALUE) {
			CloseHandle(this->file_);
			this->file_ = INVALID_HANDLE_VALUE;
		}

		shut_down();
		wait();
		delete[]this->buf_;
	}

	bool open(const char* dir, int listen_port, int protocolType, int debug_on)
	{
		this->dir_ = dir;
		if (protocolType == 0) // qtp
			this->debug_on = debug_on;

		if (this->dir_.size() < 3) {
			return false;
		}
		char c = this->dir_[this->dir_.size() - 1];
		if (c != '/' && c != '\\') {
			this->dir_ += "/";
		}

		dir_create(this->dir_.c_str());

		this->listen_port_ = listen_port;

		this->tp = createTransport(protocolType);
		if (this->tp == nullptr)
			return false;

		this->tp->init(1, this->listen_port_, "", 0);

		printf("listen at %d\n", this->listen_port_);
		active();
		return true;
	}
public:
	int svc()
	{
		bool b = __svc();

		Sleep(1000);

		this->tp->close();

		return 0;
	}
	bool __svc()
	{
		if (this->tp->open() != 0)
			return false;

		if (this->debug_on == 1){
			int val = 1;
			this->tp->setOpt(EQTP_EP_OPT_NAME_DEBUG_INFO, &val, sizeof(val));
			this->tp->setOpt(EQTP_EP_OPT_NAME_DEBUG, &val, sizeof(val));
		}

		char *buf = this->buf_;

		if (HDR_LEN != this->tp->recvData(buf, HDR_LEN, -1) || buf[2] != 1) {
			printf("ndqtp_recv head error\r\n");
			return false;
		}

		UINT16 nbody = ntohs(*(UINT16*)buf);

		if (nbody != this->tp->recvData(buf, nbody, -1)) {
			printf("ndqtp_recv body error\r\n");
			return false;
		}
		buf[nbody] = 0;

		UINT64 fsize = nd_ntohll(*(UINT64*)buf);
		UINT16 fn_len = ntohs(*((UINT16*)(buf + 8)));

		if (fn_len > 1024) {
			printf("ndqtp_recv body error, invalid file_size\r\n");
			return false;
		}

		this->fn_ = this->dir_ + (buf + 8 + 2);

		this->file_ = CreateFile(this->fn_.c_str(), GENERIC_WRITE, FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
		if (INVALID_HANDLE_VALUE == this->file_)
			return false;

		printf("start recv file: %s...\r\n", this->fn_.c_str());
		DWORD tm = GetTickCount();
		int sum = 0;
		DWORD tm1 = tm;
		DWORD tm2;

		UINT64 total_size = 0;
		while (!is_shut_down()) {
			if (total_size == fsize) {
				tm2 = GetTickCount();
				printf("file recv finished, rate=%.2fMB, time=%.2fs\r\n", ((double)fsize) / (double(tm2 - tm) / 1000.0f + 0.1) / (double)(1024. * 1024), double(tm2 - tm) / 1000.0f);
				break;
			}

			if (HDR_LEN != this->tp->recvData(buf, HDR_LEN, -1) || buf[2] != 2) {
				printf("ndqtp_recv head error\r\n");
				return false;
			}

			nbody = ntohs(*(UINT16*)buf);
			if (nbody > MAX_BUF_SIZE) {
				printf("invalid body lenght\r\n");
				assert(0);
				return false;
			}

			int rcv_len = this->tp->recvData(buf, nbody, -1);
			if (rcv_len != nbody) {
				printf("recv body error\r\n");
				return false;
			}

			total_size += rcv_len;

			DWORD wt_len = 0;
			BOOL ret = WriteFile(this->file_, buf, rcv_len, &wt_len, NULL);
			if (!ret || wt_len != rcv_len) {
				printf("WriteFile error\r\n");
				return false;
			}

			sum += rcv_len;
			tm2 = GetTickCount();
			if (tm2 - tm1 >= 1000){
				printf("recv_speed: %10d Bytes/s\r\n", sum);
				tm1 = tm2;
				sum = 0;
			}
		}

		*((UINT16*)buf) = htons(0);
		buf[2] = 3;
		buf[3] = 0;
		if (HDR_LEN != this->tp->sendData(buf, HDR_LEN, -1)) {
			printf("recv finished, but send bye error, rate=%.2fMB\r\n", ((double)fsize) / (double(GetTickCount() - tm) / 1000.0f + 0.1) / (double)(1024. * 1024));
			return false;
		}

		return true;
	}
public:
	std::string dir_;
	std::string fn_;
	int listen_port_;
	HANDLE file_;
	char *buf_;
	Transport *tp;
	int debug_on;
};

int _tmain(int argc, _TCHAR* argv[])
{
	if (argc != 5) {
		printf("invalid args, app exit...: recv_dir, listen_port, protocol_type, debug_on\r\n");
		return 0;
	}

	rcv_file rf;
	if (!rf.open(argv[1], atoi(argv[2]), atoi(argv[3]), atoi(argv[4]))) {
		printf("open error, app exit...\r\n");
		return 0;
	}

	rf.wait();

	//system("pause");
	return 0;
}


