#pragma once


#include "qtp_svr.h"

#define D_LEN		(50)
#define STEP_ONCE		(5)
#define BLANK_LEN		(6)

class page_draw : public CDialogEx
{
	DECLARE_DYNAMIC(page_draw)
	enum {
		TMID_AUTO_DRAW = 1
	};
public:
	page_draw(CWnd* pParent = NULL);   // 标准构造函数
	virtual ~page_draw();

// 对话框数据
	enum { IDD = IDD_DLG_DRAW };

protected:
	virtual void DoDataExchange(CDataExchange* pDX);    // DDX/DDV 支持

	DECLARE_MESSAGE_MAP()
public:
	BOOL lbn_down_;
	CPoint pt_last_;
	CPen pen_;

	qtp_svr *qtp_;
	BOOL auto_draw_;
	struct {
		CPoint xyz;
	}auto_draw_info;
public:
	void __do_moving(long x, long y);
	void __auto_draw();
	void __reset_auto_draw_pos();
	void on_bn_auto_draw(BOOL b, int tm);
	void __clr_scr();
	afx_msg void OnPaint();
	afx_msg void OnLButtonDown(UINT nFlags, CPoint point);
	afx_msg void OnMouseMove(UINT nFlags, CPoint point);
	afx_msg void OnLButtonUp(UINT nFlags, CPoint point);

	void draw(CDC *dc);
	afx_msg BOOL OnEraseBkgnd(CDC* pDC);
	afx_msg void OnLButtonDblClk(UINT nFlags, CPoint point);
	afx_msg void OnTimer(UINT_PTR nIDEvent);
	afx_msg int OnCreate(LPCREATESTRUCT lpCreateStruct);
};
