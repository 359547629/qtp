#include "aot_timer.h"

namespace aot{ namespace core {

aot_sys_time_t* 
get_sys_time(aot_sys_time_t* t)
{
	return t;
}

time_value::time_value()
{
	set(0, 0);
}

time_value::time_value(const time_value& tv)
{
	set(tv.tm_.sec, tv.tm_.usec);
}

time_value::time_value(const aot_time_t& tm)
{
	set(tm_.sec, tm_.usec);
}

time_value::time_value(aot_seconds_t sec, aot_seconds_t usec)
{
	set(sec, usec);
}

void 
time_value::set(aot_seconds_t sec, aot_microseconds_t usec)
{
	this->tm_.sec = sec;
	this->tm_.usec = usec;

	__normalize();
}

void 
time_value::__normalize()
{
	if( this->tm_.usec >= 1000000 )
	{
		this->tm_.sec += this->tm_.usec / 1000000;
		this->tm_.usec = (this->tm_.usec % 1000000);
	}
	else if( this->tm_.usec <= -1000000 )
	{
		this->tm_.sec -= (this->tm_.usec / (-1000000));
		this->tm_.usec = (this->tm_.usec % 1000000);
	}

	if( this->tm_.sec >= 1 && this->tm_.usec < 0 )
	{
		--this->tm_.sec;
		this->tm_.usec += 1000000;
	}
}

void 
time_value::get_time_of_day()
{
#ifdef _WIN32
	ULONGLONG   usec;
	FILETIME    ft;
	SYSTEMTIME  st;

	GetSystemTime(&st);
	SystemTimeToFileTime(&st, &ft);

	usec = ft.dwHighDateTime;
	usec <<= 32;
	usec |= ft.dwLowDateTime;
	usec /= 10;
	usec -= 11644473600000000LL;

	set((long) (usec / 1000000), (long) (usec % 1000000) );
#else
	struct timeval tv;
	::gettimeofday(&tv, 0);
	set(tv.tv_sec, tv.tv_usec);
#endif
}

aot_seconds_t 
time_value::get_sec()
{
	return this->tm_.sec;
}

void 
time_value::set_sec(aot_seconds_t s)
{
	this->tm_.sec = s;
}

aot_microseconds_t 
time_value::get_usec()
{
	return this->tm_.usec;
}

void 
time_value::set_usec(aot_microseconds_t us)
{
	this->tm_.usec = us;
}

time_value&
time_value::operator = (const time_value &tv)
{
	this->tm_.sec = tv.tm_.sec;
	this->tm_.usec = tv.tm_.usec;
	return *this;
}

time_value&
time_value::operator = (const aot_time_t &tm)
{
	this->tm_.sec = tm.sec;
	this->tm_.usec = tm.usec;
	__normalize();
	return *this;
}

time_value& 
time_value::operator += (const time_value &tv)
{
	this->tm_.sec += tv.tm_.sec;
	this->tm_.usec += tv.tm_.usec;
	__normalize();
	return *this;
}

time_value&
time_value::operator -= (const time_value &tv)
{
	this->tm_.sec -= tv.tm_.sec;
	this->tm_.usec -= tv.tm_.usec;
	__normalize();
	return *this;
}

time_value& 
time_value::operator += (const aot_time_t &tm)
{
	this->tm_.sec += tm.sec;
	this->tm_.usec += tm.usec;
	__normalize();
	return *this;
}

time_value&
time_value::operator -= (const aot_time_t &tv)
{
	this->tm_.sec -= tv.sec;
	this->tm_.usec -= tv.usec;
	__normalize();
	return *this;
}

time_value operator + (const time_value &tv1, const time_value &tv2)
{
	time_value s;
	s.set(tv1.tm_.sec + tv2.tm_.sec, tv1.tm_.usec + tv2.tm_.usec);
	return s;
}

time_value operator - (const time_value &tv1, const time_value &tv2)
{
	time_value s;
	s.set(tv1.tm_.sec - tv2.tm_.sec, tv1.tm_.usec - tv2.tm_.usec);
	return s;
}

bool operator > (const time_value &tv1, const time_value &tv2)
{
	if( tv1.tm_.sec > tv2.tm_.sec )
		return true;
	else if( tv1.tm_.sec == tv2.tm_.sec && tv1.tm_.sec > tv2.tm_.sec )
		return true;
	return false;
}

bool operator < (const time_value &tv1, const time_value &tv2)
{
	return tv2 > tv1;
}

bool operator <= (const time_value &tv1, const time_value &tv2)
{
	return tv2 >= tv1;
}

bool operator >= (const time_value &tv1, const time_value &tv2)
{
	if( tv1.tm_.sec > tv2.tm_.sec )
		return true;
	else if( tv1.tm_.sec == tv2.tm_.sec && tv1.tm_.sec >= tv2.tm_.sec )
		return true;
	return false;
}

bool operator == (const time_value &tv1, const time_value &tv2)
{
	return tv1.tm_.sec == tv2.tm_.sec && tv1.tm_.sec == tv2.tm_.sec;
}

bool operator != (const time_value &tv1, const time_value &tv2)
{
	return !(tv1 == tv2);
}


////////////////////

timer_queue::timer_queue()
{
	this->index_ = 100;
}

timer_queue::~timer_queue()
{

}

void 
timer_queue::__insert(timer_node_t* tn)
{
	int i = 0;
	tn->id = __next_index();
	list_type::iterator it = this->lst_.begin();

	for( ; it != this->lst_.end(); ++it )
	{	
		if( (*it)->tv > tn->tv )
		{
			if( i > 0 )
			{
				this->lst_.insert(--it, tn);
				return;
			}
			break;
		}
		++i;
	}

	if( i == 0 )
	{
		this->lst_.push_front(tn);
	}
	else
	{
		this->lst_.push_back(tn);
	}
}

aot_long_t 
timer_queue::__next_index()
{
	return ++this->index_;
}

timer_queue::timer_node_t* 
timer_queue::__alloc_node()
{
	return new timer_node_t();
}

void 
timer_queue::__free_node(timer_queue::timer_node_t* tn)
{
	if( tn ) delete tn;
}

timer_queue::timer_node_t* 
timer_queue::__earliest_timer()
{
	if( this->lst_.empty() )
	{
		return NULL;
	}

	list_type::iterator it = this->lst_.begin();
	return (*it);
}

timer_queue::timer_node_t* 
timer_queue::__next_expired_timer(time_value* curr_time)
{
	if( this->lst_.empty() )
	{
		return NULL;
	}

	timer_node_t* tn = this->lst_.front();

	if( tn->tv <= *curr_time )
	{
		this->lst_.pop_front();
		return tn;
	}
	return NULL;
}

aot_long_t 
timer_queue::__reschedule(timer_queue::timer_node_t* tn)
{
	tn->id = 0;
	tn->tv.get_time_of_day();
	tn->tv += tn->interval;

	__insert(tn);
	return tn->id;
}

aot_long_t 
timer_queue::schedule_timer(timer_event_handler* ev, aot_time_t* tm, aot_bool_t loop, void* act)
{
	timer_node_t* tn = __alloc_node();
	if( NULL == tn ) return 0;

	tn->act = act;
	tn->ev = ev;

	tn->tv.get_time_of_day();
	tn->tv += *tm;

	tn->interval = *tm;

	tn->loop = loop;

	__insert(tn);

	return tn->id;
}

void 
timer_queue::cancel_timer(aot_long_t id)
{
	list_type::iterator it = this->lst_.begin();

	for( ; it != this->lst_.end(); ++it )
	{
		timer_node_t* tn = (*it);
		if( tn->id == id )
		{
			this->lst_.erase(it);
			__free_node(tn);
			return;
		}
	}
}

void 
timer_queue::cancel_all_timer_at_event_handler(timer_event_handler* ev)
{
	list_type::iterator it = this->lst_.begin();

	for( ; it != this->lst_.end();  )
	{
		timer_node_t* tn = (*it);
		if( tn->ev == ev )
		{
			this->lst_.erase(it++);
			__free_node(tn);
		}
		else
		{
			++it;
		}
	}
}

void 
timer_queue::cancel_all_timer()
{
	list_type::iterator it = this->lst_.begin();

	for( ; it != this->lst_.end(); ++it )
	{
		timer_node_t* tn = (*it);
		__free_node(tn);
	}

	this->lst_.clear();
}

void 
timer_queue::calculate_timeout(aot_time_t* the_timeout, aot_time_t* max_wait_time)
{
	timer_node_t* tn = __earliest_timer();
	if( NULL == tn )
	{
		*the_timeout = *max_wait_time;
		return;
	}

	time_value curr;
	curr.get_time_of_day();

	if( tn->tv > curr )
	{
		time_value t = tn->tv - curr;
		time_value max_tv = *max_wait_time;
		if( max_tv < t )
		{
			*the_timeout = *max_wait_time;
		}
		else
		{
			the_timeout->sec = t.get_sec();
			the_timeout->usec = t.get_usec();
		}
	}
	else
	{
		the_timeout->sec = 0;
		the_timeout->usec = 0;
	}
}

void 
timer_queue::expire()
{
	list_type loop_lst;
	timer_node_t* tn;

	time_value curr;
	curr.get_time_of_day();

	while( tn = __next_expired_timer(&curr) )
	{
		tn->ev->handle_time_out(tn->id, tn->act);
		if( tn->loop == AOT_TRUE )
		{
			/// 这里不马上重新安装定时器的目的在于:
			/// 1. 避免定时器间隔太短,而响应处理时间过长(可能外部阻塞),导致该定时器在一次分派期间反复到期
			/// 2. 如果因为某种原因(外部阻塞), 使得定时器被超时几倍的时间还没有来得及派发, 那么本次分派时,该定时器仅应该被派发一次
			loop_lst.push_back(tn);
		}
		else
		{
			__free_node(tn);
		}
	}

	list_type::iterator it = loop_lst.begin();

	for( ; it != loop_lst.end(); ++it )
	{
		timer_node_t* tn = (*it);
		__reschedule(tn);
	}
}

}}