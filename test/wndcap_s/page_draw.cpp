// page_draw.cpp : 实现文件
//

#include "stdafx.h"
#include "wndcap_s.h"
#include "page_draw.h"
#include "afxdialogex.h"

// page_draw 对话框

IMPLEMENT_DYNAMIC(page_draw, CDialogEx)

page_draw::page_draw(CWnd* pParent /*=NULL*/)
	: CDialogEx(page_draw::IDD, pParent)
{
	this->lbn_down_ = FALSE;
	this->pen_.CreatePen(PS_SOLID, 1, RGB(255,0,0));
	this->qtp_ = NULL;
	this->auto_draw_ = FALSE;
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
	ON_WM_LBUTTONDOWN()
	ON_WM_MOUSEMOVE()
	ON_WM_LBUTTONUP()
	ON_WM_ERASEBKGND()
	ON_WM_LBUTTONDBLCLK()
	ON_WM_TIMER()
	ON_WM_CREATE()
END_MESSAGE_MAP()


// page_draw 消息处理程序


void page_draw::OnPaint()
{
	CPaintDC dc(this); // device context for painting
}

void 
page_draw::draw(CDC *dc)
{
	;
}

void page_draw::__do_moving(long x, long y)
{
	CRect r;
	GetClientRect(r);

	if (r.PtInRect(CPoint(x, y))) {
		CDC *pcdc = GetDC();
		if (pcdc) {
			CMemDC dc(*pcdc, this);
			if (!dc.GetDC()) {
				DWORD w = GetLastError();
				char buf[256];
				sprintf(buf, "err = %u", w);
				AfxMessageBox(buf);
			}

			CPen* old = (CPen*)dc.GetDC().SelectObject(&this->pen_);

			dc.GetDC().MoveTo(this->pt_last_);
			dc.GetDC().LineTo(x, y);

			dc.GetDC().SelectObject(old);
		}
		ReleaseDC(pcdc);
	}

	if (this->qtp_ && this->qtp_->valid()) {
		/// build packet
		wndcap::prot::header_t hdr;
		wndcap::prot::line_point_t ln_pt;
		hdr.cmd = wndcap::prot::CMD_DRAW_LINE;
		hdr.len = wndcap::prot::header_t::size + wndcap::prot::line_point_t::size;
		ln_pt.begin_x = this->pt_last_.x;
		ln_pt.begin_y = this->pt_last_.y;
		ln_pt.end_x = x;
		ln_pt.end_y = y;
		aot::tt::ibuffer *pkt = new aot::tt::buffer_impl;
		pkt->create(hdr.len);

		hdr.cdr_write(pkt->wr_ptr(), pkt->space());
		pkt->wr_ptr(wndcap::prot::header_t::size);

		ln_pt.cdr_write(pkt->wr_ptr(), pkt->space());
		pkt->wr_ptr(wndcap::prot::line_point_t::size);

		/// enqueue to qtp_svr msgque
		this->qtp_->putq(pkt, -1);
	}

	this->pt_last_ = CPoint(x, y);
}

void page_draw::OnMouseMove(UINT nFlags, CPoint point)
{
	if (this->lbn_down_) {
		__do_moving(point.x, point.y);
	}

	CDialogEx::OnMouseMove(nFlags, point);
}

void page_draw::__auto_draw()
{
	CRect r;
	GetClientRect(r);
	CPoint new_pt;
	int x_go = 0;

	if (this->pt_last_.x % D_LEN == 0) {
		new_pt.x = this->pt_last_.x;
		if ((this->pt_last_.x / D_LEN) % 2 == 1) {
			new_pt.y = this->pt_last_.y - STEP_ONCE;
			if (new_pt.y <= this->auto_draw_info.xyz.y - D_LEN) {
				new_pt.y = this->auto_draw_info.xyz.y - D_LEN;
				x_go = 1;
			}
		}
		else {
			new_pt.y = this->pt_last_.y + STEP_ONCE;
			if (new_pt.y >= this->auto_draw_info.xyz.y) {
				new_pt.y = this->auto_draw_info.xyz.y;
				x_go = 1;
			}
		}
	}
	else {
		new_pt.x = this->pt_last_.x + STEP_ONCE;
		new_pt.y = this->pt_last_.y;
		if (new_pt.x >= r.right - BLANK_LEN)
			new_pt.x = r.right - BLANK_LEN;
	}

	__do_moving(new_pt.x, new_pt.y);

	if (x_go) {
		new_pt.x = this->pt_last_.x + STEP_ONCE;
		__do_moving(new_pt.x, new_pt.y);
		this->pt_last_.x = new_pt.x;
	}
	else
		this->pt_last_.x = new_pt.x;

	this->pt_last_.y = new_pt.y;

	if (this->pt_last_.x + BLANK_LEN >= r.right) {
		this->auto_draw_info.xyz.x = BLANK_LEN;
		this->auto_draw_info.xyz.y += BLANK_LEN + D_LEN;
		this->pt_last_.x = 0;
		this->pt_last_.y = this->auto_draw_info.xyz.y;
		if (this->auto_draw_info.xyz.y + D_LEN + BLANK_LEN >= r.bottom) {
			__reset_auto_draw_pos();
			return;
		}
	}
}

void page_draw::__reset_auto_draw_pos()
{
	__clr_scr();
	this->auto_draw_info.xyz.x = BLANK_LEN;
	this->auto_draw_info.xyz.y = D_LEN + BLANK_LEN;
	this->pt_last_.x = 0;
	this->pt_last_.y = this->auto_draw_info.xyz.y;
}

void page_draw::OnLButtonDown(UINT nFlags, CPoint point)
{
	if (!this->auto_draw_) {
		this->lbn_down_ = TRUE;
		SetCapture();
		this->pt_last_ = point;
	}

	CDialogEx::OnLButtonDown(nFlags, point);
}

void page_draw::OnLButtonUp(UINT nFlags, CPoint point)
{
	if (!this->auto_draw_) {
		if (this->lbn_down_) {
			this->lbn_down_ = FALSE;
			ReleaseCapture();
		}
	}

	CDialogEx::OnLButtonUp(nFlags, point);
}


BOOL page_draw::OnEraseBkgnd(CDC* pDC)
{
	CMemDC dc(*pDC, this);

	return CDialogEx::OnEraseBkgnd(pDC);
}

void page_draw::on_bn_auto_draw(BOOL b, int tm)
{
	this->auto_draw_ = b;
	__reset_auto_draw_pos();
	if (b) {
		SetTimer(TMID_AUTO_DRAW, tm, NULL);
	}
	else {
		KillTimer(TMID_AUTO_DRAW);
	}
}


void page_draw::OnLButtonDblClk(UINT nFlags, CPoint point)
{
	if (this->auto_draw_)
		__reset_auto_draw_pos();
	else
		__clr_scr();
	CDialogEx::OnLButtonDblClk(nFlags, point);
}

void page_draw::__clr_scr()
{
	CRect r;
	GetClientRect(r);

	CDC *pcdc = GetDC();
	if (pcdc) {
		if (1) {
			CMemDC dc(*pcdc, this);
			if (dc.GetDC()) {
				dc.GetDC().FillSolidRect(r, RGB(0, 0, 0));
			}
		}
		ReleaseDC(pcdc);
	}

	if (this->qtp_ && this->qtp_->valid()) {
		/// build packet
		wndcap::prot::header_t hdr;
		hdr.cmd = wndcap::prot::CMD_CLEAR_SCREEN;
		hdr.len = wndcap::prot::header_t::size;
		aot::tt::ibuffer *pkt = new aot::tt::buffer_impl;
		pkt->create(hdr.len);

		hdr.cdr_write(pkt->wr_ptr(), pkt->space());
		pkt->wr_ptr(wndcap::prot::header_t::size);

		/// enqueue to qtp_svr msgque
		this->qtp_->putq(pkt, -1);
	}
}


void page_draw::OnTimer(UINT_PTR nIDEvent)
{
	if (nIDEvent == TMID_AUTO_DRAW) {
		if (this->auto_draw_) {
			__auto_draw();
		}
	}

	CDialogEx::OnTimer(nIDEvent);
}


int page_draw::OnCreate(LPCREATESTRUCT lpCreateStruct)
{
	if (CDialogEx::OnCreate(lpCreateStruct) == -1)
		return -1;

	// TODO:  在此添加您专用的创建代码
	return 0;
}
