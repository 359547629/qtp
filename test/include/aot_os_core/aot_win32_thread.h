/** Copyright (c) 2013-2014
 * All rights reserved.
 * 
 * 文件名称:	aot_timer.h 
 * 摘	 要:	定时器队列
 * 
 * 当前版本:	1.0
 * 作	 者:	范涛涛
 * 操	 作:	新建
 * 完成日期:	2013年2月21日
 */
#ifndef __AOT_WIN_THREAD_20130221_H__
#define __AOT_WIN_THREAD_20130221_H__

#include "aot_core_def.h"
#include "aot_timer.h"

namespace aot{ namespace core {

class semaphore
{
public:
	semaphore(aot_int_t init_num = 0)
	{
		this->sema_ = ::CreateSemaphore(NULL, init_num, 0x7fffffff, NULL);
	}
	~semaphore(){::CloseHandle(this->sema_);}
public:
	aot_err_t wait(aot_time_t* tm)
	{
		DWORD tv = INFINITE;
		if( tm )
		{
			tv = tm->sec * 1000 + tm->usec / 1000;
		}

		switch( ::WaitForSingleObject(this->sema_, tv) )
		{
		case WAIT_OBJECT_0:
		case WAIT_ABANDONED:
			return AOT_ERR_OK;
		case WAIT_TIMEOUT:
			return AOT_ERR_AGAIN;
		default:
			return AOT_ERR_FAILED;
		}
	}
	void post(){ ::ReleaseSemaphore(this->sema_, 1, NULL); }
	void post_n(aot_int_t n){ ::ReleaseSemaphore(this->sema_, n, NULL); }
public:
	HANDLE sema_;
};

class condition
{
	struct cond_t
	{
	public:
		void open()
		{
			this->waiters_ = 0; 
			this->was_broadcast_ = 0;
			this->waiters_done_ = ::CreateEvent(NULL, FALSE, FALSE, NULL);
		}
		void close()
		{
			if( this->waiters_done_ )
			{
				::CloseHandle(this->waiters_done_);
				this->waiters_done_ = NULL;
			}
		}
	public:
		long waiters_;
		thread_mutex waiters_lock_;
		semaphore sema_;
		HANDLE waiters_done_;
		size_t was_broadcast_;
	};
public:
	condition(){this->is_closed_ = 0;}
	~condition(){}
public:
	void open(thread_mutex* mutex)
	{
		this->is_closed_ = 0;
		this->mutex_ = mutex;
		this->cond_.open();
	}
	void close()
	{
		this->is_closed_ = 1;
		broadcast();
		this->cond_.close();	
	}
	aot_err_t wait(aot_time_t* tm)
	{
		if( this->is_closed_ )
		{
			return AOT_ERR_FAILED;
		}

		this->cond_.waiters_lock_.acquire();
		this->cond_.waiters_++;
		this->cond_.waiters_lock_.release();

		this->mutex_->release();

		aot_err_t ret = this->cond_.sema_.wait(tm);
		this->cond_.waiters_lock_.acquire();
		this->cond_.waiters_--;
		bool last_waiter = (this->cond_.was_broadcast_ && this->cond_.waiters_ == 0);
		this->cond_.waiters_lock_.release();

		if(/*ret == AOT_ERR_OK && */last_waiter) /// by FTT 2011-11-15这里不判断ret
		{	
			//判断是否是最后一个等待者, 如果是,则设置事件,
			//这样调用broadcast的线程将被唤醒
			::SetEvent(this->cond_.waiters_done_);	
		}

		this->mutex_->acquire();
		return ret;
	}
	void signal()
	{
		this->cond_.waiters_lock_.acquire();
		int waiters = this->cond_.waiters_;
		this->cond_.waiters_lock_.release();

		if( waiters > 0 )
		{
			this->cond_.sema_.post();
		}
	}
	void broadcast()
	{
		this->cond_.waiters_lock_.acquire();
		int have_waiters = 0;

		if( this->cond_.waiters_ > 0 )
		{
			this->cond_.was_broadcast_ = 1;
			have_waiters = 1;
		}
		this->cond_.waiters_lock_.release();

		if( have_waiters )
		{
			this->cond_.sema_.post_n(this->cond_.waiters_);
			::WaitForSingleObject (this->cond_.waiters_done_, INFINITE);
			this->cond_.was_broadcast_ = 0;
		}
	}
public:
	thread_mutex* mutex_;
	cond_t cond_;
	aot_thread_volatile aot_int_t is_closed_;
};

struct thread_handle_t
{
	thread_handle_t() : th_(0), tid_(0)
	{
	}
	HANDLE th_;
	DWORD tid_;
};

class thread_op
{
	struct __thread_arg
	{
		AOT_THREAD_FUN thread_entry_point;
		void* arg;

		__thread_arg(AOT_THREAD_FUN f, void* a)
			: thread_entry_point(f), arg(a)
		{	
		}
	};
public:
	static void yeild()
	{
		::Sleep(0);
	}
	static bool create_thread(AOT_THREAD_FUN ptr_fun, void* arg, thread_handle_t* pth = NULL)
	{
		thread_handle_t th;

		th.th_ = ::CreateThread(NULL, 0, thread_op::__thread_fun, (LPVOID)(new __thread_arg(ptr_fun, arg)), 0, &th.tid_);

		if( NULL == th.th_ ) return false;

		if( pth )
		{
			pth->th_ = th.th_;
			pth->tid_ = th.tid_;
		}
		else
		{
			::CloseHandle(th.th_);
		}
		return true;
	}
	static aot_int_t create_thread_n(aot_int_t th_num, AOT_THREAD_FUN ptr_fun, void* arg, thread_handle_t* v_th = NULL)
	{
		aot_int_t n = 0; int i = 0;
		for( ; i < th_num; ++i )
		{
			if( create_thread(ptr_fun, arg, v_th ? &v_th[n] : NULL) )
			{
				++n;
			}
		}
		return n;
	}
	static aot_err_t wait(thread_handle_t* th)
	{
		if( th && th->th_ != NULL )
		{
			if( ::WaitForSingleObject(th->th_, INFINITE) != WAIT_OBJECT_0 ) 
				return AOT_ERR_FAILED;
		}
		return AOT_ERR_OK;
	}

	static void kill(thread_handle_t* th, aot_int_t flag = 0)
	{
		::TerminateThread(th->th_, flag);
	}
private:
	//所有线程统一的入口函数
	static DWORD AOT_CALL_PRO  __thread_fun(void* arg)
	{
		__thread_arg* p = (__thread_arg*)arg;
		p->thread_entry_point(p->arg);
		delete p;
		return 0;
	}
};

}}

#endif /// __AOT_WIN_THREAD_20130221_H__