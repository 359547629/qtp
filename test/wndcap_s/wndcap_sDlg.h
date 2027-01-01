
// wndcap_sDlg.h : 头文件
//

#pragma once

#include "qtp_svr.h"
#include "afxcmn.h"
#include "resource.h"
#include "ui\resizablelayout.h"
#include "ui\XTabCtrl.h"
#include "afxwin.h"

class page_draw;
// Cwndcap_sDlg 对话框
class Cwndcap_sDlg : public CDialogEx
{
// 构造
public:
	Cwndcap_sDlg(CWnd* pParent = NULL);	// 标准构造函数

// 对话框数据
	enum { IDD = IDD_WNDCAP_S_DIALOG };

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
	afx_msg void OnBnClickedBnStart();
	bool init_tab();
	
	int port_;
	qtp_svr *qtp_;
	bool flag_qtp_;  /// 重新启动qtp设置的标志
	bool run_flag_;  /// 解决点关闭按钮崩溃的问题
	CXTabCtrl tab_;
	page_draw *page_draw_;
	afx_msg void OnDestroy();
	afx_msg void OnBnClickedBnStop();
	afx_msg void OnTimer(UINT_PTR nIDEvent);
	CComboBox m_comboProtocol;
	afx_msg void OnCbnSelchangeCntSelect();
	CString node_;
	afx_msg void OnCbnSelchangeComboDelay();
	afx_msg void OnBnClickedCheckAutoDraw();
	BOOL auto_draw_;
	int draw_tm_val_;
	int delay_tm_;
	int max_lite_pkt_cnt_;
	afx_msg void OnBnClickedChkXNagle();
	BOOL X_nagle_enable_;
	BOOL fec_enable_;
	afx_msg void OnBnClickedChkFecEnable();
};
