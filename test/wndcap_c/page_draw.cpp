// page_draw.cpp : 实现文件
//

#include "stdafx.h"
#include "wndcap_c.h"
#include "page_draw.h"
#include "afxdialogex.h"
#include "wndcap_cDlg.h"

// page_draw 对话框

IMPLEMENT_DYNAMIC(page_draw, CDialogEx)

page_draw::page_draw(CWnd* pParent /*=NULL*/)
	: CDialogEx(page_draw::IDD, pParent)
{
	this->pen_.CreatePen(PS_SOLID, 1, RGB(255, 0, 0));
}

page_draw::~page_draw()
{
}

void page_draw::DoDataExchange(CDataExchange* pDX)
{
	CDialogEx::DoDataExchange(pDX);
}


BEGIN_MESSAGE_MAP(page_draw, CDialogEx)
	ON_WM_PAINT()
	ON_WM_ERASEBKGND()
	ON_WM_LBUTTONDBLCLK()
END_MESSAGE_MAP()


// page_draw 消息处理程序


void page_draw::OnPaint()
{
	CPaintDC dc(this); // device context for painting
	// TODO:  在此处添加消息处理程序代码
	// 不为绘图消息调用 CDialogEx::OnPaint()
}


BOOL page_draw::OnEraseBkgnd(CDC* pDC)
{
	CMemDC dc(*pDC, this);

	return CDialogEx::OnEraseBkgnd(pDC);
}

void 
page_draw::draw(wndcap::prot::line_point_t *p)
{
	CDC *pcdc = GetDC();
	if (!pcdc) {
		return;
	}

	{
		CMemDC dc(*pcdc, this);
		if (dc.GetDC()) {
			CPen* old = (CPen*)dc.GetDC().SelectObject(&this->pen_);

			dc.GetDC().MoveTo(p->begin_x, p->begin_y);
			dc.GetDC().LineTo(p->end_x, p->end_y);

			dc.GetDC().SelectObject(old);
		}
	}

	ReleaseDC(pcdc);

	//InvalidateRect(NULL);
}

void 
page_draw::clear_screen()
{
	CDC *pcdc = GetDC();
	if (!pcdc) {
		return;
	}

	{
		CMemDC dc(*pcdc, this);
		if (dc.GetDC()) {
			CRect r;
			GetClientRect(r);
			dc.GetDC().FillSolidRect(r, RGB(0, 0, 0));
		}
	}

	ReleaseDC(pcdc);
}

void page_draw::OnLButtonDblClk(UINT nFlags, CPoint point)
{
	this->Cwndcap_cDlg_->flush_ping_file();

	CDialogEx::OnLButtonDblClk(nFlags, point);
}
