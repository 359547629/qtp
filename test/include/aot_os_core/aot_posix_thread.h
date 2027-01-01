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
#ifndef __AOT_POSIX_THREAD_20130221_H__
#define __AOT_POSIX_THREAD_20130221_H__
#include "aot_core_def.h"
#include "aot_timer.h"

namespace aot{ namespace core {
    
struct thread_handle_t
{
public:
    thread_handle_t() : th_(0), tid_(0)
    {
    }

    pthread_t th_;
    pthread_t tid_;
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
    static void yield()
    {
        ::sched_yield();
    }
    static bool create_thread(AOT_THREAD_FUN ptr_fun, void* arg, thread_handle_t* pth = NULL)
    {
        thread_handle_t th;
        if( pth == NULL ) pth = &th;
        
        __thread_arg* th_arg = new __thread_arg(ptr_fun, arg);
        
        bool ret_val = true;
        
        pthread_attr_t attr;
        
        if( ::pthread_attr_init(&attr) != 0 ) return false;
        
        if ( ::pthread_create(&pth->tid_, &attr, thread_op::__thread_fun, th_arg) == 0 )
        {
            pth->th_ = pth->tid_;
            ::pthread_detach (pth->tid_);
        }else
        {
            ret_val = false;
        }
        ::pthread_attr_destroy (&attr);
        
        return ret_val;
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
        if( 0 != ::pthread_join(th->tid_, NULL) ) return AOT_ERR_FAILED;
        else return AOT_ERR_OK;
    }
    
    static void kill(thread_handle_t* th, aot_int_t flag = 0)
    {
        ::pthread_kill (th->tid_, flag);
    }
private:
    //所有线程统一的入口函数
    static void* AOT_CALL_PRO __thread_fun(void* arg)
    {
        __thread_arg* p = (__thread_arg*)arg;
        p->thread_entry_point(p->arg);
        delete p;
        return 0;
    }
};

class semaphore
{
public:
	semaphore(aot_int_t init_num = 0)
	{
		::sem_init (&this->sema_, 0, init_num);
	}
	~semaphore()
	{
		size_t retry = 0;
		while ( (::sem_destroy (&this->sema_) == -1) && retry < 3 )
		{
			if (errno == EBUSY)
			{
				retry ++;
				post ();
				thread_op::yield ();
			}
			else
			{
				break;
			}
		}
	}
public:
	aot_err_t wait(aot_time_t* tm)
	{
		int ret = -1;

		//if( tm == NULL )
		{
			do{
				ret = ::sem_wait(&this->sema_);
			}while( ret == -1 && errno == EINTR );
			return ret == -1 ? AOT_ERR_FAILED : AOT_ERR_OK;
		}
        /*
		else
		{
			struct timespec ts;
			time_value tmp;
			tmp.get_time_of_day();
			tmp += *tm;

			ts.tv_sec = tmp.get_sec();
			ts.tv_nsec = tmp.get_usec() * 1000;
			int ret = -1;
			do{
				ret = ::sem_timewait (&this->sema_, &ts);
			}while ( ret == -1 && errno == EINTR );
			
			if( ret == 0 ) return AOT_ERR_OK;
			else if( ret == -1 && errno == ETIMEDOUT ) return AOT_ERR_AGAIN;
			else return AOT_ERR_FAILED;
		}*/
	}
	void post(){ ::sem_post (&this->sema_); }
	void post_n(aot_int_t n)
	{ 
		int post_count = n;
		while( post_count-- > 0 )
		{
			::sem_post (&this->sema_);
		}
	}
public:
	sem_t sema_;
};

class condition
{
public:
	condition(){this->is_closed_ = 0;}
	~condition(){}
public:
	void open(thread_mutex* mutex)
	{
		this->is_closed_ = 0;
		this->mutex_ = mutex;
		::pthread_cond_init (&this->cond_, NULL);
	}
	void close()
	{
		this->is_closed_ = 1;
		int retry = 0;
		while( (::pthread_cond_destroy (&this->cond_) == EBUSY ) && retry++ < 3 )
		{
			broadcast();
			thread_op::yield();
		}
	}
	aot_err_t wait(aot_time_t* tm)
	{
		if( this->is_closed_ )
		{
			return AOT_ERR_FAILED;
		}

		int r;
		if( NULL == tm )
		{
			r = ::pthread_cond_wait( &this->cond_, &this->mutex_->mutex_ );
			return (r == 0 ? AOT_ERR_OK : AOT_ERR_FAILED);
		}
		else
		{
			struct timespec ts;
			time_value tmp;
			tmp.get_time_of_day();
			tmp += *tm;

			ts.tv_sec = tmp.get_sec();
			ts.tv_nsec = tmp.get_usec() * 1000;

			r = ::pthread_cond_timedwait(&this->cond_, &this->mutex_->mutex_, &ts);
			if( r == 0 ) return AOT_ERR_OK;
			else if( r == ETIMEDOUT || ( r == -1 && errno == ETIMEDOUT ) ) return AOT_ERR_AGAIN;
			else return AOT_ERR_FAILED;
		}
	}
	void signal()
	{
		::pthread_cond_signal(&this->cond_);
	}
	void broadcast()
	{
		::pthread_cond_broadcast(&this->cond_);
	}
public:
	thread_mutex* mutex_;
	pthread_cond_t cond_;
	aot_thread_volatile aot_int_t is_closed_;
};



}}

#endif /// __AOT_POSIX_THREAD_20130221_H__