#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run the ECN input-processing block of TCPEndpoint::_Receive() from
TCPEndpoint.cpp: a received CE mark echoes back until CWR, an echoed ECE
reduces the congestion window at most once per window of data, and a CWR
stops the echo."""
from pathlib import Path
import os
import subprocess
import tempfile

root = (Path(os.environ['SOURCE_ROOT']) if 'SOURCE_ROOT' in os.environ
        else Path(__file__).resolve().parents[7])
source = (root / 'src/add-ons/kernel/network/protocols/tcp/'
        'TCPEndpoint.cpp').read_text()
receive = source.index('\nTCPEndpoint::_Receive(')
start = source.index('\tif ((fFlags & FLAG_ECN_NEGOTIATED) != 0) {', receive)
end = source.index('\n\t// First, handle the most common case', start)
part = source[start:end]

fixture = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

typedef uint8_t uint8;
typedef uint16_t uint16;
typedef uint32_t uint32;
typedef int32_t int32;

#define TRACE(...) do {} while (false)
#define B_PRIu32 "u"

#define TCP_FLAG_CONGESTION_NOTIFICATION_ECHO 0x40
#define TCP_FLAG_CONGESTION_WINDOW_REDUCED 0x80
#define NET_BUFFER_CONGESTION_EXPERIENCED (1 << 2)

#define FLAG_ECN_NEGOTIATED 0x20000
#define FLAG_ECN_ECHO 0x40000
#define FLAG_ECN_CWR 0x80000

template<typename T>
static inline T max_c(T a, T b) { return a > b ? a : b; }

class tcp_sequence {
public:
	tcp_sequence() : fNumber(0) {}
	tcp_sequence(uint32 number) : fNumber(number) {}
	tcp_sequence operator-(const tcp_sequence& other) const {
		return tcp_sequence(fNumber - other.fNumber);
	}
	bool operator>=(const tcp_sequence& other) const {
		return (int32)(fNumber - other.fNumber) >= 0;
	}
	uint32 Number() const { return fNumber; }
private:
	uint32 fNumber;
};

struct tcp_segment_header {
	uint8 flags = 0;
};

struct net_buffer {
	uint16 buffer_flags = 0;
};

struct Endpoint {
	uint32 fFlags = FLAG_ECN_NEGOTIATED;
	uint32 fCongestionWindow = 16000;
	uint32 fSlowStartThreshold = 65535;
	uint32 fSendMaxSegmentSize = 1000;
	tcp_sequence fSendUnacknowledged;
	tcp_sequence fSendMax;
	tcp_sequence fEcnReactionSequence;

	void run(tcp_segment_header& segment, net_buffer* buffer) {
''' + part.replace('if ((fFlags', 'if ((this->fFlags').replace('\n\t\tf', '\n\t\tthis->f').replace('\n\t\t\tf', '\n\t\t\tthis->f').replace('\n\t\t\t\tf', '\n\t\t\t\tthis->f').replace('(fSendMax', '(this->fSendMax').replace('= fSendMax', '= this->fSendMax') + r'''
	}
};
'''

main = r'''
int
main()
{
	tcp_segment_header segment;
	net_buffer buffer;
	Endpoint ep;
	ep.fSendUnacknowledged = tcp_sequence(1000);
	ep.fSendMax = tcp_sequence(20000);

	// a CWR stops the echo and nothing else happens
	ep.fFlags |= FLAG_ECN_ECHO;
	segment.flags = TCP_FLAG_CONGESTION_WINDOW_REDUCED;
	ep.run(segment, &buffer);
	assert((ep.fFlags & FLAG_ECN_ECHO) == 0);
	assert(ep.fCongestionWindow == 16000);

	// a CE mark on received data arms the echo but does not reduce
	buffer.buffer_flags = NET_BUFFER_CONGESTION_EXPERIENCED;
	segment.flags = 0;
	ep.run(segment, &buffer);
	assert((ep.fFlags & FLAG_ECN_ECHO) != 0);
	assert(ep.fCongestionWindow == 16000);

	// an echoed ECE reduces the window once: flightSize is 19000,
	// ssthresh becomes 9500, cwnd follows down from 16000
	segment.flags = TCP_FLAG_CONGESTION_NOTIFICATION_ECHO;
	ep.fFlags &= ~FLAG_ECN_CWR;
	ep.run(segment, &buffer);
	assert(ep.fSlowStartThreshold == 9500);
	assert(ep.fCongestionWindow == 9500);
	assert((ep.fFlags & FLAG_ECN_CWR) != 0);
	assert(ep.fEcnReactionSequence.Number() == 20000);

	// further echoes within the same window do not reduce again
	uint32 before = ep.fCongestionWindow;
	ep.run(segment, &buffer);
	assert(ep.fCongestionWindow == before);

	// once the reaction window is acknowledged, a new echo reacts again:
	// flight is now 2000, ssthresh bottoms out at 2 MSS
	ep.fSendUnacknowledged = tcp_sequence(20000);
	ep.fSendMax = tcp_sequence(22000);
	ep.run(segment, &buffer);
	assert(ep.fSlowStartThreshold == 2000);
	assert(ep.fCongestionWindow == 2000);

	// without negotiation nothing happens at all
	Endpoint plain;
	plain.fFlags = 0;
	plain.fSendUnacknowledged = tcp_sequence(1000);
	plain.fSendMax = tcp_sequence(20000);
	plain.run(segment, &buffer);
	assert(plain.fCongestionWindow == 16000);

	// a small window is not increased by the reduction
	Endpoint small;
	small.fCongestionWindow = 4000;
	small.fSendUnacknowledged = tcp_sequence(1000);
	small.fSendMax = tcp_sequence(30000);
	small.run(segment, &buffer);
	assert(small.fCongestionWindow == 4000);
	assert(small.fSlowStartThreshold == 14500);

	printf("all ECN input-processing checks passed\n");
	return 0;
}
'''

with tempfile.TemporaryDirectory() as directory:
    test = Path(directory) / 'test.cpp'
    test.write_text(fixture + main)
    binary = Path(directory) / 'test'
    subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-Wall',
        '-Werror', '-fsanitize=address,undefined', '-o', str(binary),
        str(test)], check=True)
    subprocess.run([str(binary)], check=True)
