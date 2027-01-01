
// wndcap_sDlg.cpp : 实现文件
//

#include "stdafx.h"
#include "wndcap_s.h"
#include "wndcap_sDlg.h"
#include "afxdialogex.h"


#include <string>
#include "page_draw.h"

#ifdef _DEBUG
#define new DEBUG_NEW
#endif


// Cwndcap_sDlg 对话框
Cwndcap_sDlg::Cwndcap_sDlg(CWnd* pParent /*=NULL*/)
	: CDialogEx(Cwndcap_sDlg::IDD, pParent)
	, port_(5555)
	, node_(_T("0"))
	, auto_draw_(FALSE)
	, draw_tm_val_(30)
	, delay_tm_(150)
	, max_lite_pkt_cnt_(16)
	, X_nagle_enable_(FALSE)
	, fec_enable_(FALSE)
{
	m_hIcon = AfxGetApp()->LoadIcon(IDR_MAINFRAME);
	this->qtp_ = new qtp_svr;
	this->qtp_->Cwndcap_sDlg_ = this;
	this->flag_qtp_ = true;
	this->page_draw_ = NULL;
	this->run_flag_ = false;
}

void Cwndcap_sDlg::DoDataExchange(CDataExchange* pDX)
{
	CDialogEx::DoDataExchange(pDX);
	DDX_Text(pDX, IDC_EDIT_PORT, port_);
	DDX_Control(pDX, IDC_TAB1, tab_);
	DDX_Control(pDX, IDC_CNT_SELECT, m_comboProtocol);
	DDX_Text(pDX, IDC_EDIT_MODE, node_);
	DDX_Check(pDX, IDC_CHECK_AUTO_DRAW, auto_draw_);
	DDX_Text(pDX, IDC_EDIT_DRAW_TM, draw_tm_val_);
	DDX_Text(pDX, IDC_EDIT_MAX_DELAY_TM, delay_tm_);
	DDX_Text(pDX, IDC_EDIT_MAX_LITE_PKT_CNT, max_lite_pkt_cnt_);
	DDX_Check(pDX, IDC_CHK_X_NAGLE, X_nagle_enable_);
	DDX_Check(pDX, IDC_CHK_FEC_ENABLE, fec_enable_);
}

BEGIN_MESSAGE_MAP(Cwndcap_sDlg, CDialogEx)
	ON_WM_PAINT()
	ON_WM_QUERYDRAGICON()
	ON_BN_CLICKED(IDC_BN_START, &Cwndcap_sDlg::OnBnClickedBnStart)
	ON_WM_DESTROY()
	ON_BN_CLICKED(IDC_BN_STOP, &Cwndcap_sDlg::OnBnClickedBnStop)
	ON_WM_TIMER()
	ON_CBN_SELCHANGE(IDC_CNT_SELECT, &Cwndcap_sDlg::OnCbnSelchangeCntSelect)
	ON_BN_CLICKED(IDC_CHECK_AUTO_DRAW, &Cwndcap_sDlg::OnBnClickedCheckAutoDraw)
	ON_BN_CLICKED(IDC_CHK_X_NAGLE, &Cwndcap_sDlg::OnBnClickedChkXNagle)
	ON_BN_CLICKED(IDC_CHK_FEC_ENABLE, &Cwndcap_sDlg::OnBnClickedChkFecEnable)
END_MESSAGE_MAP()


// Cwndcap_sDlg 消息处理程序

BOOL Cwndcap_sDlg::OnInitDialog()
{
	CDialogEx::OnInitDialog();

	// 设置此对话框的图标。  当应用程序主窗口不是对话框时，框架将自动
	//  执行此操作
	SetIcon(m_hIcon, TRUE);			// 设置大图标
	SetIcon(m_hIcon, FALSE);		// 设置小图标

	/// 为组合框控件的列表添加列表项qtp，tcp
	m_comboProtocol.AddString(_T("qtp+tcp"));

	/// 默认选择第一项
	m_comboProtocol.SetCurSel(0);
	/// 默认显示第一项qtp
	SetDlgItemText(IDC_CNT_SELECT, _T("qtp+tcp"));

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

void Cwndcap_sDlg::OnPaint()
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
HCURSOR Cwndcap_sDlg::OnQueryDragIcon()
{
	return static_cast<HCURSOR>(m_hIcon);
}



void Cwndcap_sDlg::OnBnClickedBnStart()
{
	UpdateData(TRUE);
	std::string node_name = (const char*)this->node_;
	if (!this->flag_qtp_) {
		this->qtp_ = new qtp_svr;
		this->qtp_->Cwndcap_sDlg_ = this;
		this->flag_qtp_ = true;
		this->page_draw_->qtp_ = this->qtp_;  /// page_draw 中qtp和cwndcap中qtp是一个
	}
	if (this->port_ < 1024) {
		AfxMessageBox("监听端口必须大于1024");
		return;
	}
	if (!this->qtp_->start(this->port_, node_name.c_str())) {
		AfxMessageBox("qtp open error!");
		return;
	}
	this->run_flag_ = true;
	/// 启动ID为1的定时器，定时时间为1秒
	SetTimer(1, 1000, NULL);

	GetDlgItem(IDC_BN_START)->EnableWindow(FALSE); 
	GetDlgItem(IDC_EDIT_PORT)->EnableWindow(FALSE);
	GetDlgItem(IDC_EDIT_MODE)->EnableWindow(FALSE);
	GetDlgItem(IDC_CNT_SELECT)->EnableWindow(FALSE);
}

bool 
Cwndcap_sDlg::init_tab()
{
	if (NULL == this->page_draw_)
	{
		this->page_draw_ = new page_draw;
		if (NULL == this->page_draw_)
			return false;

		this->page_draw_->qtp_ = this->qtp_;
		this->page_draw_->Create(page_draw::IDD, &this->tab_);
		this->tab_.AddTab(this->page_draw_, "激光笔", 0);
	}

	return true;
}

void Cwndcap_sDlg::OnDestroy()
{
	CDialogEx::OnDestroy();

	if (this->page_draw_)
	{
		this->page_draw_->DestroyWindow();
		delete this->page_draw_;
		this->page_draw_ = NULL;
	}

	if (this->flag_qtp_) {
		delete this->qtp_;
		this->qtp_ = NULL;
		this->page_draw_->qtp_ = NULL;
	}
}


void Cwndcap_sDlg::OnBnClickedBnStop()
{
	if (this->run_flag_) {
		this->qtp_->stop();

		delete this->qtp_;
		this->qtp_ = NULL;
		this->page_draw_->qtp_ = NULL;
		this->flag_qtp_ = false;

		KillTimer(1);
		UpdateData(FALSE);
		GetDlgItem(IDC_BN_START)->EnableWindow(TRUE);
		GetDlgItem(IDC_BN_STOP)->EnableWindow(TRUE);
		GetDlgItem(IDC_EDIT_PORT)->EnableWindow(TRUE);
		GetDlgItem(IDC_EDIT_MODE)->EnableWindow(TRUE);
		GetDlgItem(IDC_CNT_SELECT)->EnableWindow(TRUE);
		this->run_flag_ = false;
	}
	
}

void Cwndcap_sDlg::OnTimer(UINT_PTR nIDEvent)
{
	int n = this->qtp_->client_lst_.size() + this->qtp_->tcp_client_lst_.size();
	CString text = "";
	text.Format("当前连接数: %d", n);
	GetDlgItem(IDC_STATIC_CLIENTS)->SetWindowText(text);

	CDialogEx::OnTimer(nIDEvent);
}


void Cwndcap_sDlg::OnCbnSelchangeCntSelect()
{
	// TODO: Add your control notification handler code here
	CString str_protocol;
	int n;
	/// 获取组合框的列表框中选中项的索引
	n = m_comboProtocol.GetCurSel();
	/// idx : 0---qtp; 1---tcp
	/// 根据选中项索引获取该项字符串
	m_comboProtocol.GetLBText(n, str_protocol);
	/// 将组合框中选中的字符串显示在编辑框中
	SetDlgItemText(IDC_CNT_SELECT, str_protocol);

	//GetDlgItem(IDC_CNT_SELECT)->EnableWindow(FALSE);
}



void Cwndcap_sDlg::OnBnClickedCheckAutoDraw()
{
	UpdateData(TRUE);
	if (this->draw_tm_val_ < 10) this->draw_tm_val_ = 10;
	if (this->draw_tm_val_ > 1000) this->draw_tm_val_ = 1000;
	UpdateData(FALSE);

	if (this->auto_draw_) {
		GetDlgItem(IDC_EDIT_DRAW_TM)->EnableWindow(FALSE);
	}
	else {
		GetDlgItem(IDC_EDIT_DRAW_TM)->EnableWindow(TRUE);
	}
	this->page_draw_->on_bn_auto_draw(this->auto_draw_, this->draw_tm_val_);
}


void Cwndcap_sDlg::OnBnClickedChkXNagle()
{
	if (!this->flag_qtp_ || !this->qtp_)
		return;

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
	this->qtp_->set_qtp_X_nagle_opt(&opt);*/
}


void Cwndcap_sDlg::OnBnClickedChkFecEnable()
{
	UpdateData(TRUE);
	if (this->qtp_) {
		this->qtp_->set_qtp_fec_opt(this->fec_enable_);
	}
}
