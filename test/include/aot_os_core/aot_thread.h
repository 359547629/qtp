/** Copyright (c) 2013-2014
 * All rights reserved.
 * 
 * 文件名称:	aot_thread.h 
 * 摘	 要:	线程/同步原语
 * 
 * 当前版本:	1.0
 * 作	 者:	范涛涛
 * 操	 作:	新建
 * 完成日期:	2013年2月21日
 */

#ifndef __AOT_THREAD_20130221_H__
#define __AOT_THREAD_20130221_H__

#include "aot_core_def.h"
#include "aot_auto_ptr.h"
#include "aot_timer.h"
#include "list"
#include "aot_thread_mutex.h"

#ifdef __AOT_WIN32
#include "aot_win32_thread.h"
#else
#include "aot_posix_thread.h"
#endif

namespace aot{ namespace core {

class thread_base
{
public:
	thread_base(){this->shut_down_ = 0; this->thread_count_ = 0;this->cond_exit_.open(&this->mutex_exit_);}
	virtual ~thread_base(){this->cond_exit_.close();}
public:
	virtual void svc() = 0;
	virtual void shut_down() { this->shut_down_ = 1; }
	bool is_shut_down() { return (this->shut_down_ != 0); }
	virtual aot_err_t wait(aot_time_t* tm = NULL)
	{
		int ret = AOT_ERR_OK;

		auto_lock<thread_mutex> __mon(this->mutex_exit_);

		if( this->thread_count_ != 0 )
		{
			ret = this->cond_exit_.wait(tm);
		}

		if( this->thread_count_ == 0 )
		{
			return AOT_ERR_OK;
		}
		return ret;
	}
	virtual bool active()
	{
		aot_assert(this->thread_count_ == 0);
		this->shut_down_ = 0;
		if( aot::core::thread_op::create_thread(thread_base::__thread_fun, this) )
		{
			this->thread_count_ = 1;
			return true;
		}
		return false;
	}
protected:
	thread_base& operator= (const thread_base &);
	thread_base (const thread_base &);
public:
	aot_thread_volatile aot_int_t shut_down_;
	aot_thread_volatile aot_int_t thread_count_;

	thread_mutex mutex_exit_;
	condition cond_exit_;
private:
	static void AOT_CALL_PRO __thread_fun(void* arg)
	{
		thread_base* p = (thread_base*)arg;
		p->svc();

		auto_lock<thread_mutex> __mon(p->mutex_exit_);

		p->thread_count_ = 0;
		p->shut_down();
		/// 注意: 可能外部在多个线程中进行wait, 所以这里要广播,唤醒所有等待的线程
		p->cond_exit_.broadcast();
	}
};

template<class T>
class sys_queue
{
	enum{ e_active = 0, e_shut_down};
public:
	sys_queue(aot_int_t high_water = 0x7fffffff, aot_int_t low_water = 0)
	{
		this->qstatus_ = e_active;
		this->high_water_ = high_water;
		this->low_water_ = low_water;
		this->queue_size_ = 0;
		this->cond_customer_.open(&this->mutex_);
		this->cond_producer_.open(&this->mutex_);
	}
	~sys_queue()
	{
		this->cond_customer_.close();
		this->cond_producer_.close();
	}
public:
	aot_int_t size(){return this->queue_size_;}
	bool is_shut_down(){return this->qstatus_ == e_shut_down;}
	void active(){this->qstatus_ = e_active;}
	void shut_down()
	{
		auto_lock<thread_mutex> __mon(this->mutex_);

		if( this->qstatus_ != e_shut_down )
		{
			this->qstatus_ = e_shut_down;
			this->cond_customer_.broadcast();
			this->cond_producer_.broadcast();
		}
	}

	aot_err_t enqueue_tail(T& p, aot_time_t* tm = NULL, bool chk_status = true)
	{
		if( chk_status && this->qstatus_ == e_shut_down )
		{
			return AOT_ERR_FAILED;
		}

		aot_int_t ret = AOT_ERR_OK;
		auto_lock<thread_mutex> __mon(this->mutex_);
		while( this->queue_size_ >= this->high_water_ && AOT_ERR_OK == ret )
		{
			if( chk_status && this->qstatus_ == e_shut_down )
			{
				return AOT_ERR_FAILED;
			}
			ret = this->cond_producer_.wait(tm);
		}

		if( chk_status && this->qstatus_ == e_shut_down )
		{
			return AOT_ERR_FAILED;
		}

		if( AOT_ERR_OK != ret )
			return ret;

		this->queue_.push_back(p);
		this->queue_size_++;

		//if( this->queue_.size() > this->low_water_ )
		this->cond_customer_.signal();

		return AOT_ERR_OK;
	}

	aot_err_t dequeue_head(T& out, aot_time_t* tm = NULL, bool chk_status = true)
	{
		if( chk_status && this->qstatus_ == e_shut_down )
		{
			return AOT_ERR_FAILED;
		}

		int ret = AOT_ERR_OK;
		auto_lock<thread_mutex> __mon(this->mutex_);
		while( this->queue_size_ <= this->low_water_ && AOT_ERR_OK == ret )
		{
			if( chk_status && this->qstatus_ == e_shut_down )
			{
				return AOT_ERR_FAILED;
			}
			ret = this->cond_customer_.wait(tm);
		}

		if( chk_status && this->qstatus_ == e_shut_down )
		{
			return AOT_ERR_FAILED;
		}

		if( AOT_ERR_OK != ret )
			return ret;

		out = this->queue_.front();
		this->queue_.pop_front();
		this->queue_size_--;

		//if( this->queue_size_ < this->high_water_ )
		this->cond_producer_.signal();

		return AOT_ERR_OK;
	}

	aot_err_t enqueue_head(T& p, aot_time_t* tm = NULL, bool chk_status = true)
	{
		if( chk_status && this->qstatus_ == e_shut_down )
		{
			return AOT_ERR_FAILED;
		}

		aot_int_t ret = AOT_ERR_OK;
		auto_lock<thread_mutex> __mon(this->mutex_);
		while( this->queue_size_ >= this->high_water_ && AOT_ERR_OK == ret )
		{
			if( chk_status && this->qstatus_ == e_shut_down )
			{
				return AOT_ERR_FAILED;
			}
			ret = this->cond_producer_.wait(tm);
		}

		if( chk_status && this->qstatus_ == e_shut_down )
		{
			return AOT_ERR_FAILED;
		}

		if( AOT_ERR_OK != ret )
			return ret;

		this->queue_.push_front(p);
		this->queue_size_++;

		//if( this->queue_size_ > this->low_water_ )
		this->cond_customer_.signal();

		return AOT_ERR_OK;
	}

	aot_err_t dequeue_tail(T& out, aot_time_t* tm = NULL, bool chk_status = true)
	{
		if( chk_status && this->qstatus_ == e_shut_down )
		{
			return AOT_ERR_FAILED;
		}

		int ret = AOT_ERR_OK;
		auto_lock<thread_mutex> __mon(this->mutex_);
		while( (aot_int_t)this->queue_.size() <= this->low_water_ && AOT_ERR_OK == ret )
		{
			if( chk_status && this->qstatus_ == e_shut_down )
			{
				return AOT_ERR_FAILED;
			}
			ret = this->cond_customer_.wait(tm);
		}

		if( chk_status && this->qstatus_ == e_shut_down )
		{
			return AOT_ERR_FAILED;
		}

		if( AOT_ERR_OK != ret )
			return ret;

		out = this->queue_.back();
		this->queue_.pop_back();
		this->queue_size_--;

		//if( this->queue_size_ < this->high_water_ )
		this->cond_producer_.signal();

		return AOT_ERR_OK;
	}

public:
	thread_mutex mutex_;

	aot_int_t high_water_;
	aot_int_t low_water_;

	condition cond_producer_;
	condition cond_customer_;
private:
	std::list<T> queue_;
	aot_thread_volatile aot_int_t queue_size_;
	aot_thread_volatile aot_int_t qstatus_;
};

template<class T>
class thread_svc
{
	typedef thread_svc<T> this_type;
	typedef sys_queue<T> queue_type;
public:
	thread_svc()
	{
		this->thread_count_ = 0;
		this->shut_down_ = 0;
		this->cond_exit_.open(&this->mutex_exit_);
	}
	~thread_svc(){this->cond_exit_.close();}
public:
	virtual void svc() = 0;
public:
	/// 返回实际启动的线程数
	aot_int_t active(aot_int_t thread_count)
	{
		aot_assert(this->thread_count_ == 0);
		this->queue_.active();
		this->shut_down_ = 0;
		this->thread_count_ = thread_op::create_thread_n(thread_count, thread_svc::__thread_fun, this);
		return this->thread_count_;
	}

	virtual void shut_down() { this->shut_down_ = 1; this->queue_.shut_down();}
	bool is_shut_down() { return (this->shut_down_ != 0); }

	aot_err_t wait(aot_time_t* tm = NULL)
	{
		int ret = AOT_ERR_OK;

		auto_lock<thread_mutex> __mon(this->mutex_exit_);

		if( this->thread_count_ > 0 )
		{
			ret = this->cond_exit_.wait(tm);
		}

		if( this->thread_count_ == 0 )
		{
			return AOT_ERR_OK;
		}
		return ret;
	}

	aot_err_t putq(T& val, aot_time_t* tm = NULL, bool chk_status = true) { return this->queue_.enqueue_tail(val, tm, chk_status); }
	aot_err_t getq(T& out, aot_time_t* tm = NULL, bool chk_status = true) { return this->queue_.dequeue_head(out, tm, chk_status); }
private:
	static void AOT_CALL_PRO __thread_fun(void* arg)
	{
		this_type* p = (this_type*)arg;
		p->svc();

		auto_lock<thread_mutex> __mon(p->mutex_exit_);

		--p->thread_count_;
		if( p->thread_count_ == 0 )
		{
			p->shut_down();
			/// 注意: 可能外部在多个线程中进行wait, 所以这里要广播,唤醒所有等待的线程
			p->cond_exit_.broadcast();
		}
	}
public:
	queue_type queue_;
	aot_thread_volatile aot_int_t thread_count_;
	aot_thread_volatile aot_int_t shut_down_;
	
	thread_mutex mutex_exit_;
	condition cond_exit_;
};

}}

#endif /// __AOT_THREAD_20130221_H__