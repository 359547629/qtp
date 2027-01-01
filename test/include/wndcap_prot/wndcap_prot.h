#ifndef __WNDCAP_PROT_H__
#define __WNDCAP_PROT_H__

#include "../commondef/aot_typedef.h"
#include "../interface/aot_inet_cdr.h"
#include <assert.h>

namespace wndcap { namespace prot{

enum{
	CMD_DRAW_LINE = 1,
	CMD_CLEAR_SCREEN,
	CMD_PING,
};

struct header_t
{
	enum{size = 4};
	aot_uint16_t		len;
	aot_uint16_t		cmd;
	aot_uint32_t cdr_read(char* buf, aot_uint32_t len)
	{
		if (len < header_t::size) {
			assert(0); return 0;
		}
		aot::inet::cdr_reader cdr;
		cdr.set_buf(buf, len);

		this->len = cdr.read_2();
		this->cmd = cdr.read_2();
		return header_t::size;
	}
	aot_uint32_t cdr_write(char* buf, aot_uint32_t len)
	{
		if (len < size) {
			assert(0); return 0;
		}
		aot::inet::cdr_writer cdr;
		if (len < header_t::size)
			return 0;

		cdr.set_buf(buf, len);
		cdr.write_2(this->len);
		cdr.write_2(this->cmd);
		return header_t::size;
	}
};

struct line_point_t
{
	enum {size = 16};
	aot_uint32_t begin_x;
	aot_uint32_t begin_y;
	aot_uint32_t end_x;
	aot_uint32_t end_y;

	aot_uint32_t cdr_read(char* buf, aot_uint32_t len)
	{
		if (len < size) {
			assert(0); return 0;
		}
		aot::inet::cdr_reader cdr;
		cdr.set_buf(buf, len);

		this->begin_x = cdr.read_4();
		this->begin_y = cdr.read_4();
		this->end_x = cdr.read_4();
		this->end_y = cdr.read_4();
		return cdr.get_curr_pos();
	}
	aot_uint32_t cdr_write(char* buf, aot_uint32_t len)
	{
		if (len < size) {
			assert(0); return 0;
		}
		aot::inet::cdr_writer cdr;
		if (len < line_point_t::size)
			return 0;

		cdr.set_buf(buf, len);
		cdr.write_4(this->begin_x);
		cdr.write_4(this->begin_y);
		cdr.write_4(this->end_x);
		cdr.write_4(this->end_y);
		return cdr.get_curr_pos();
	}
};

struct ping_t
{
	enum { size = 4 };
	aot_uint32_t begin_tm;

	aot_uint32_t cdr_read(char* buf, aot_uint32_t len)
	{
		if (len < size) {
			assert(0); return 0;
		}
		aot::inet::cdr_reader cdr;
		cdr.set_buf(buf, len);

		this->begin_tm = cdr.read_4();

		return cdr.get_curr_pos();
	}
	aot_uint32_t cdr_write(char* buf, aot_uint32_t len)
	{
		if (len < size) {
			assert(0); return 0;
		}
		aot::inet::cdr_writer cdr;
		if (len < ping_t::size)
			return 0;

		cdr.set_buf(buf, len);
		cdr.write_4(this->begin_tm);

		return cdr.get_curr_pos();
	}
};
}}

#endif /// __WNDCAP_PROT_H__