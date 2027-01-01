#pragma once

#include "qtp_client.h"
// page_draw 对话框

class Cwndcap_cDlg;
class page_draw : public CDialogEx
{
	DECLARE_DYNAMIC(page_draw)

public:
	page_draw(CWnd* pParent = NULL);   // 标准构造函数
	virtual ~page_draw();

// 对话框数据
	enum { IDD = IDD_PAGE_DRAW };

protected:
	virtual void DoDataExchange(CDataExchange* pDX);    // DDX/DDV 支持

	DECLARE_MESSAGE_MAP()
public:
	CPen pen_;
	Cwndcap_cDlg *Cwndcap_cDlg_;
public:
	afx_msg void OnPaint();
	afx_msg BOOL OnEraseBkgnd(CDC* pDC);
	void draw(wndcap::prot::line_point_t *p);
	void clear_screen();
	afx_msg void OnLButtonDblClk(UINT nFlags, CPoint point);
};
