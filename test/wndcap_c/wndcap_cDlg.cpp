
// wndcap_cDlg.cpp : 实现文件
//

#include "stdafx.h"
#include "wndcap_c.h"
#include "wndcap_cDlg.h"
#include "afxdialogex.h"
#include "page_draw.h"
#include "nd_core\nd_time.h"

#ifdef _DEBUG
#define new DEBUG_NEW
#endif


Cwndcap_cDlg::Cwndcap_cDlg(CWnd* pParent /*=NULL*/)
	: CDialogEx(Cwndcap_cDlg::IDD, pParent)
	, svr_addr_(_T("127.0.0.1:5555"))
	, ping_value_(20)
	, protocol_idx_(0)
	, ping_data_len_(512)
	, X_nagle_enable_(FALSE)
	, delay_tm_(150)
	, max_lite_pkt_cnt_(16)
	, fec_enable_(FALSE)
{
	m_hIcon = AfxGetApp()->LoadIcon(IDR_MAINFRAME);
	this->page_draw_ = NULL;
	this->fp_ = NULL;
	this->pf_wr_cnt_ = 0;
}

void Cwndcap_cDlg::DoDataExchange(CDataExchange* pDX)
{
	CDialogEx::DoDataExchange(pDX);
	DDX_Control(pDX, IDC_TAB1, tab_);
	DDX_Text(pDX, IDC_EDIT_ADDR, svr_addr_);
	DDX_Control(pDX, IDC_PROTOCOL_COMBO, m_comboProtocol);
	DDX_Text(pDX, IDC_EDIT_PING, ping_value_);
	DDX_Text(pDX, IDC_EDIT_PING_DATA_LEN, ping_data_len_);
	DDX_Control(pDX, IDC_LIST1, list_box_);
	DDX_Check(pDX, IDC_CHK_X_NAGLE, X_nagle_enable_);
	DDX_Text(pDX, IDC_EDIT_MAX_DELAY_TM, delay_tm_);
	DDX_Text(pDX, IDC_EDIT_MAX_LITE_PKT_CNT, max_lite_pkt_cnt_);
	DDX_Check(pDX, IDC_CHK_FEC_ENABLE, fec_enable_);
}

BEGIN_MESSAGE_MAP(Cwndcap_cDlg, CDialogEx)
	ON_WM_PAINT()
	ON_WM_QUERYDRAGICON()
	ON_BN_CLICKED(IDC_BN_CONNECT, &Cwndcap_cDlg::OnBnClickedBnConnect)
	ON_WM_DESTROY()
	ON_CBN_SELCHANGE(IDC_PROTOCOL_COMBO, &Cwndcap_cDlg::OnCbnSelchangeProtocolCombo)
	ON_BN_CLICKED(IDC_BN_DEL_PING_FILE, &Cwndcap_cDlg::OnBnClickedBnDelPingFile)
	ON_NOTIFY(TCN_SELCHANGE, IDC_TAB1, &Cwndcap_cDlg::OnTcnSelchangeTab1)
	ON_BN_CLICKED(IDC_BN_SAVE_PING_FILE, &Cwndcap_cDlg::OnBnClickedBnSavePingFile)
	ON_LBN_SELCHANGE(IDC_LIST1, &Cwndcap_cDlg::OnLbnSelchangeList1)
	ON_LBN_DBLCLK(IDC_LIST1, &Cwndcap_cDlg::OnLbnDblclkList1)
	ON_BN_CLICKED(IDC_CHK_X_NAGLE, &Cwndcap_cDlg::OnBnClickedChkXNagle)
	ON_BN_CLICKED(IDC_CHK_FEC_ENABLE, &Cwndcap_cDlg::OnBnClickedChkFecEnable)
END_MESSAGE_MAP()


// Cwndcap_cDlg 消息处理程序

BOOL Cwndcap_cDlg::OnInitDialog()
{
	CDialogEx::OnInitDialog();

	// 设置此对话框的图标。  当应用程序主窗口不是对话框时，框架将自动
	//  执行此操作
	SetIcon(m_hIcon, TRUE);			// 设置大图标
	SetIcon(m_hIcon, FALSE);		// 设置小图标

	this->qtp_.main_wnd_ = m_hWnd;
	this->qtp_.Cwndcap_cDlg_ = this;

	m_comboProtocol.AddString(_T("qtp"));
	m_comboProtocol.AddString(_T("tcp"));
	m_comboProtocol.AddString(_T("kcp"));

	m_comboProtocol.SetCurSel(0);
	SetDlgItemText(IDC_PROTOCOL_COMBO, _T("qtp"));
	this->protocol_idx_ = 0;

	if (!init_tab())
	{
		AfxMessageBox("init_tab failed");
		return FALSE;
	}

	GetDlgItem(IDC_EDIT_MAX_DELAY_TM)->EnableWindow(!this->X_nagle_enable_);
	GetDlgItem(IDC_EDIT_MAX_LITE_PKT_CNT)->EnableWindow(!this->X_nagle_enable_);

	return TRUE;  // 除非将焦点设置到控件，否则返回 TRUE
}

// 如果向对话框添加最小化按钮，则需要下面的代码
//  来绘制该图标。  对于使用文档/视图模型的 MFC 应用程序，
//  这将由框架自动完成。

void Cwndcap_cDlg::OnPaint()
{
	if (IsIconic())
	{
		CPaintDC dc(this); // 用于绘制的设备上下文

		SendMessage(WM_ICONERASEBKGND, reinterpret_cast<WPARAM>(dc.GetSafeHdc()), 0);

		// 使图标在工作区矩形中居中
		int cxIcon = GetSystemMetrics(SM_CXICON);
		int cyIcon = GetSystemMetrics(SM_CYICON);
		CRect rect;
		GetClientRect(&rect);
		int x = (rect.Width() - cxIcon + 1) / 2;
		int y = (rect.Height() - cyIcon + 1) / 2;

		// 绘制图标
		dc.DrawIcon(x, y, m_hIcon);
	}
	else
	{
		CDialogEx::OnPaint();
	}
}

//当用户拖动最小化窗口时系统调用此函数取得光标
//显示。
HCURSOR Cwndcap_cDlg::OnQueryDragIcon()
{
	return static_cast<HCURSOR>(m_hIcon);
}

FILE* __open_ping_file(int protocol_idx)
{
	FILE *fp = NULL;
	if (protocol_idx == 0) {
		std::string s = aot::tt::utility::get_app_path();
		s += "qtp_ping.log";
		fp = fopen(s.c_str(), "wb+");
	}
	else if (protocol_idx == 1){
		std::string s = aot::tt::utility::get_app_path();
		s += "tcp_ping.log";
		fp = fopen(s.c_str(), "wb+");
	}
	else
	{
		std::string s = aot::tt::utility::get_app_path();
		s += "kcp_ping.log";
		fp = fopen(s.c_str(), "wb+");
	}
	return fp;
}


void Cwndcap_cDlg::OnBnClickedBnConnect()
{
	UpdateData(TRUE);
	if (this->svr_addr_.GetLength() < 5) {
		AfxMessageBox("无效的服务器地址");
		return;
	}
	this->fp_ = __open_ping_file(this->protocol_idx_);
	if (!this->fp_) {
		AfxMessageBox("d:/qtp_ping.log open error!");
		return;
	}
		
	this->qtp_.ping_data_len_ = this->ping_data_len_;
	if (!this->qtp_.open(this->svr_addr_, this->ping_value_, this->protocol_idx_, this->delay_idx_)) {
		AfxMessageBox("qtp open error!");
		return;
	}

	GetDlgItem(IDC_BN_CONNECT)->EnableWindow(FALSE);
	GetDlgItem(IDC_EDIT_ADDR)->EnableWindow(FALSE);
	GetDlgItem(IDC_PROTOCOL_COMBO)->EnableWindow(FALSE);
	GetDlgItem(IDC_EDIT_PING)->EnableWindow(FALSE);
	GetDlgItem(IDC_EDIT_PING_DATA_LEN)->EnableWindow(FALSE);

	OnBnClickedChkXNagle();
	OnBnClickedChkFecEnable();
}


void Cwndcap_cDlg::OnDestroy()
{
	CDialogEx::OnDestroy();

	if (this->page_draw_)
	{
		this->page_draw_->DestroyWindow();
		delete this->page_draw_;
		this->page_draw_ = NULL;
	}
	if (this->fp_) {
		fclose(this->fp_);
		this->fp_ = NULL;
	}
}

bool
Cwndcap_cDlg::init_tab()
{
	if (NULL == this->page_draw_)
	{
		this->page_draw_ = new page_draw;
		if (NULL == this->page_draw_)
			return false;

		this->page_draw_->Cwndcap_cDlg_ = this;
		this->page_draw_->Create(page_draw::IDD, &this->tab_);
		this->tab_.AddTab(this->page_draw_, "激光笔", 0);
	}

	return true;
}

LRESULT Cwndcap_cDlg::WindowProc(UINT message, WPARAM wParam, LPARAM lParam)
{
	if (message == WM_QTP_DISCONNECTED) {
		//AfxMessageBox("与服务器连接已断开");
		GetDlgItem(IDC_BN_CONNECT)->EnableWindow(TRUE);
		GetDlgItem(IDC_EDIT_ADDR)->EnableWindow(TRUE);
		GetDlgItem(IDC_PROTOCOL_COMBO)->EnableWindow(TRUE);
		GetDlgItem(IDC_EDIT_PING)->EnableWindow(TRUE);
		GetDlgItem(IDC_EDIT_PING_DATA_LEN)->EnableWindow(TRUE);
		return 1L;
	}
	else if (message == WM_QTP_RCV_PKT) {
		aot::tt::iobj_auto_ptr<aot::tt::ibuffer> buf;
		buf.reset((aot::tt::ibuffer*)wParam);

		if (!buf.get())
			return 1L;

		wndcap::prot::header_t hdr;
		if (wndcap::prot::header_t::size != hdr.cdr_read(buf->rd_ptr(), wndcap::prot::header_t::size)) {
			return 1L;
		}
		switch (hdr.cmd)
		{
		case wndcap::prot::CMD_DRAW_LINE:
			{
				if (hdr.len != wndcap::prot::header_t::size + wndcap::prot::line_point_t::size) {
					return 1L;
				}
				wndcap::prot::line_point_t ln_pt;
				ln_pt.cdr_read(buf->rd_ptr() + wndcap::prot::header_t::size, buf->length() - wndcap::prot::header_t::size);
				this->page_draw_->draw(&ln_pt);
			}
			break;
		case wndcap::prot::CMD_CLEAR_SCREEN:
			{
				this->page_draw_->clear_screen();
				/*if (this->protocol_idx_ == 0)*/ {
					if (this->fp_) {
						SYSTEMTIME tm;
						GetLocalTime(&tm);
						char buf[256];
						_snprintf(buf, sizeof(buf) - 1, "<%02d-%02d %02d:%02d:%02d.%03d>",
							tm.wMonth, tm.wDay, tm.wHour, tm.wMinute, tm.wSecond, tm.wMilliseconds);

						//fprintf(this->fp_, "\r\n%s-------------------------\r\n", buf);
						flush_ping_file();
					}
				}
				
			}
			break;
		case wndcap::prot::CMD_PING:
			{
				if (hdr.len < wndcap::prot::header_t::size + wndcap::prot::ping_t::size) {
					return 1L;
				}
				wndcap::prot::ping_t ln_ping;
				ln_ping.cdr_read(buf->rd_ptr() + wndcap::prot::header_t::size, buf->length() - wndcap::prot::header_t::size);
				uint32_t send_tm = ln_ping.begin_tm;
				//uint32_t recv_tm = (uint32_t)GetTickCount();
				uint32_t recv_tm = (uint32_t)nd_get_ms();
				uint32_t interval = recv_tm - send_tm;
				CString text = "";
				text.Format("ping delay: %d", interval);
				this->list_box_.AddString(text);
				if (this->list_box_.GetCount() >= 256) {
					this->list_box_.DeleteString(0);				
				}
				this->list_box_.SetTopIndex(this->list_box_.GetCount() - 1);

				if (this->fp_) {
					fprintf(this->fp_, "%d\r\n", interval);
					this->pf_wr_cnt_++;
					if (this->pf_wr_cnt_ > 100000) {
						OnBnClickedBnDelPingFile();
						this->pf_wr_cnt_ = 0;
					}
				}	
			}
			break;
		default:
			{
			}
			break;
		}
	}

	return CDialogEx::WindowProc(message, wParam, lParam);
}


void Cwndcap_cDlg::OnCbnSelchangeProtocolCombo()
{
	// TODO: Add your control notification handler code here
	CString str;
	int n;
	n = m_comboProtocol.GetCurSel();
	this->protocol_idx_ = n;
	m_comboProtocol.GetLBText(n, str);
	SetDlgItemText(IDC_PROTOCOL_COMBO, str);
}


void Cwndcap_cDlg::OnBnClickedBnDelPingFile()
{
	if (this->fp_) {
		fclose(this->fp_);
		this->fp_ = NULL;
	}

	this->fp_ = __open_ping_file(this->protocol_idx_);
	if (!this->fp_) {
		return;
	}
}


void Cwndcap_cDlg::OnTcnSelchangeTab1(NMHDR *pNMHDR, LRESULT *pResult)
{
	// TODO:  在此添加控件通知处理程序代码
	*pResult = 0;
}

void Cwndcap_cDlg::flush_ping_file()
{
	if (this->fp_)
		fflush(this->fp_);
}


void Cwndcap_cDlg::OnBnClickedBnSavePingFile()
{
	flush_ping_file();
}


void Cwndcap_cDlg::OnLbnSelchangeList1()
{
	// TODO:  在此添加控件通知处理程序代码
}


void Cwndcap_cDlg::OnLbnDblclkList1()
{
	while (this->list_box_.GetCount())
		this->list_box_.DeleteString(0);
}


void Cwndcap_cDlg::OnBnClickedChkXNagle()
{
	UpdateData(TRUE);

	if (this->delay_tm_ < 0 || this->delay_tm_ > 1000) {
		AfxMessageBox("delay_tm: value in [0 - 1000]ms");
		return;
	}
	if (this->max_lite_pkt_cnt_ < 0 || this->max_lite_pkt_cnt_ > 1000) {
		AfxMessageBox("max_lite_pkt_cnt: value in [0 - 1000]");
		return;
	}

	GetDlgItem(IDC_EDIT_MAX_DELAY_TM)->EnableWindow(!this->X_nagle_enable_);
	GetDlgItem(IDC_EDIT_MAX_LITE_PKT_CNT)->EnableWindow(!this->X_nagle_enable_);

	/*nd_qtp_X_nagle_opt_t opt;
	opt.enable = this->X_nagle_enable_; 
	opt.delay_tm = this->delay_tm_;
	opt.max_inflight_lite_pkt_cnt = this->max_lite_pkt_cnt_;
	this->qtp_.set_qtp_X_nagle_opt(&opt);*/
}


void Cwndcap_cDlg::OnBnClickedChkFecEnable()
{
	UpdateData(TRUE);
	this->qtp_.set_qtp_fec_opt(this->fec_enable_);
}
