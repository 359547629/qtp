
// wndcap_cDlg.h : 头文件
//

#pragma once
#include "afxcmn.h"
#include "resource.h"
#include "ui\resizablelayout.h"
#include "ui\XTabCtrl.h"
#include "qtp_client.h"
#include "afxwin.h"
class page_draw;
// Cwndcap_cDlg 对话框
class Cwndcap_cDlg : public CDialogEx
{
// 构造
public:
	Cwndcap_cDlg(CWnd* pParent = NULL);	// 标准构造函数

// 对话框数据
	enum { IDD = IDD_WNDCAP_C_DIALOG };

	protected:
	virtual void DoDataExchange(CDataExchange* pDX);	// DDX/DDV 支持


// 实现
protected:
	HICON m_hIcon;

	// 生成的消息映射函数
	virtual BOOL OnInitDialog();
	afx_msg void OnPaint();
	afx_msg HCURSOR OnQueryDragIcon();
	DECLARE_MESSAGE_MAP()
public:
	CString svr_addr_;
	CXTabCtrl tab_;
	page_draw *page_draw_;
	qtp_client qtp_;
	FILE *fp_;
	long pf_wr_cnt_;
	int protocol_idx_;
	int delay_idx_;
	bool init_tab();
	void flush_ping_file();
	
public:
	afx_msg void OnBnClickedBnConnect();
	afx_msg void OnDestroy();
	virtual LRESULT WindowProc(UINT message, WPARAM wParam, LPARAM lParam);
	CComboBox m_comboProtocol;
	afx_msg void OnCbnSelchangeProtocolCombo();
	UINT ping_value_;
	afx_msg void OnCbnSelchangeComboDelay();
	afx_msg void OnBnClickedBnDelPingFile();
	int ping_data_len_;
	afx_msg void OnTcnSelchangeTab1(NMHDR *pNMHDR, LRESULT *pResult);
	afx_msg void OnBnClickedBnSavePingFile();
	CListBox list_box_;
	afx_msg void OnLbnSelchangeList1();
	afx_msg void OnLbnDblclkList1();
	BOOL X_nagle_enable_;
	int delay_tm_;
	int max_lite_pkt_cnt_;
	afx_msg void OnBnClickedChkXNagle();
	BOOL fec_enable_;
	afx_msg void OnBnClickedChkFecEnable();
};
