/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Debugging (FRANK_XCOM_TRACE builds): C++'s operator new counts the bytes
 * each caller (the address new returns to) asks for; when the heap is out,
 * the callers that asked most are printed before std::bad_alloc. Also
 * "~C allocs~": the table so far.
 */

#ifdef FRANK_XCOM_TRACE

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

extern "C" void frank_heap_report(void);
extern "C" void port_allocs_report(const char *args);

namespace
{
struct Caller
{
	void *at;
	unsigned bytes, count;
};
const int CALLERS = 128;
Caller callers[CALLERS];

void note(void *at, size_t n)
{
	unsigned h = ((unsigned)(uintptr_t)at >> 1) % CALLERS;
	for (int k = 0; k < CALLERS; ++k, h = (h + 1) % CALLERS)
	{
		if (callers[h].at == at || !callers[h].at)
		{
			callers[h].at = at;
			callers[h].bytes += n;
			callers[h].count++;
			return;
		}
	}
}

void *traced_new(size_t n, void *at)
{
	void *p = malloc(n ? n : 1);
	note(at, n);
	if (!p)
	{
		printf("OOM: new %u from %p\n", (unsigned)n, at);
		port_allocs_report(0);
		throw std::bad_alloc();
	}
	return p;
}
}

extern "C" void port_allocs_report(const char *args)
{
	if (args && !strcmp(args, "reset"))
	{
		memset(callers, 0, sizeof(callers));
		printf("allocs: counting from now\n");
		return;
	}
	frank_heap_report();
	// the 16 callers that asked most, biggest first
	bool shown[CALLERS] = {};
	for (int r = 0; r < 16; ++r)
	{
		int best = -1;
		for (int i = 0; i < CALLERS; ++i)
			if (callers[i].at && !shown[i] && (best < 0 || callers[i].bytes > callers[best].bytes))
				best = i;
		if (best < 0)
			break;
		shown[best] = true;
		printf("ALLOC %p %u bytes in %u\n", callers[best].at, callers[best].bytes, callers[best].count);
	}
}

void *operator new(size_t n) { return traced_new(n, __builtin_return_address(0)); }
void *operator new[](size_t n) { return traced_new(n, __builtin_return_address(0)); }
void operator delete(void *p) noexcept { free(p); }
void operator delete[](void *p) noexcept { free(p); }
void operator delete(void *p, size_t) noexcept { free(p); }
void operator delete[](void *p, size_t) noexcept { free(p); }

#endif
