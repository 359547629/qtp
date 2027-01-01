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
#ifndef __AOT_TIMER_20130221_H__
#define __AOT_TIMER_20130221_H__

#include "aot_core_def.h"
#include "list"

namespace aot{ namespace core {


aot_sys_time_t* get_sys_time(aot_sys_time_t* t);

class time_value
{
public:
	time_value();
	time_value(const time_value& tv);
	time_value(const aot_time_t& tm);
	time_value(aot_seconds_t sec, aot_seconds_t usec);
	time_value &operator = (const time_value &tv);
	time_value &operator = (const aot_time_t &tm);
	void set(aot_seconds_t sec, aot_microseconds_t usec);
	void get_time_of_day();

	aot_seconds_t get_sec();
	void set_sec(aot_seconds_t s);

	aot_microseconds_t get_usec();
	void set_usec(aot_microseconds_t us);

	time_value &operator += (const time_value &tv);
	time_value &operator -= (const time_value &tv);

	time_value &operator += (const aot_time_t &tv);
	time_value &operator -= (const aot_time_t &tv);

	friend time_value operator + (const time_value &tv1, 
		const time_value &tv2);

	friend time_value operator - (const time_value &tv1, 
		const time_value &tv2);

	friend bool operator < (const time_value &tv1,
		const time_value &tv2);

	friend bool operator > (const time_value &tv1,
		const time_value &tv2);

	friend bool operator <= (const time_value &tv1,
		const time_value &tv2);

	friend bool operator >= (const time_value &tv1,
		const time_value &tv2);

	friend bool operator == (const time_value &tv1,
		const time_value &tv2);

	friend bool operator != (const time_value &tv1,
		const time_value &tv2);
protected:
	void __normalize();
private:
	aot_time_t tm_;
};

class timer_event_handler
{
public:
	virtual void handle_time_out(aot_long_t id, void* act) = 0;
};

class timer_queue
{
	struct timer_node_t
	{
		timer_node_t()
		{
			act = NULL;
			ev = NULL;
			id = 0;
			loop = AOT_FALSE;
		}
		void* act;
		timer_event_handler* ev;
		/// 绝对到期时间
		time_value tv;
		/// 间隔时间
		time_value interval;
		/// 定时器id
		aot_long_t id;
		/// 是否循环到期
		aot_bool_t loop;
	};
public:
	timer_queue();
	~timer_queue();
public:
	aot_long_t schedule_timer(timer_event_handler* ev, aot_time_t* tm, aot_bool_t loop, void* act);
	void cancel_timer(aot_long_t id);
	void cancel_all_timer();
	void cancel_all_timer_at_event_handler(timer_event_handler* ev);
	void calculate_timeout(aot_time_t* the_timeout, aot_time_t* max_wait_time);
	void expire();
private:
	void __insert(timer_node_t* tn);
	aot_long_t __next_index();
	timer_node_t* __alloc_node();
	void __free_node(timer_node_t* tn);
	timer_node_t* __earliest_timer();
	timer_node_t* __next_expired_timer(time_value* curr_time);
	aot_long_t __reschedule(timer_node_t* tn);
private:
	typedef std::list<timer_node_t*> list_type;
	list_type lst_;
	aot_long_t index_;
};


}}

#endif /// __AOT_TIMER_20130221_H__