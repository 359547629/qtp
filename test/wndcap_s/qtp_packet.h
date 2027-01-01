#pragma once
class qtp_packet
{
public:
	struct header_t
	{
		UINT32 pkt_len;
		UINT16 busi_code;
		UINT16 unused;
	};
public:
	qtp_packet();
	~qtp_packet();
public:
	UINT16 busi_code_;
};

