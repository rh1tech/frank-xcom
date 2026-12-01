/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * flash_assets.h: OpenXcom's surfaces and sounds moved into the flash store.
 * A surface keeps its SDL_Surface, palette and colour key in RAM; only its
 * pixels move (Surface::frankUseBuffer). A sound keeps its Mix_Chunk; only
 * the samples move (FMix_ChunkAt).
 *
 * Entries (all little-endian):
 *   set:     magic "SET2", width, height, pitch, frames; the frames' numbers
 *            (int32 each); their pixels, pitch * height each; their rows'
 *            spans, 2 bytes a row (the first non-transparent pixel, and
 *            after the last one: Surface::_frankSpans, for blitNShade)
 *   picture: magic "PIC1", width, height, pitch; the pixels
 *   sounds:  magic "SND1", count; per sound its number, offset, bytes, rate,
 *            bits, channels; the samples
 */

#include "flash_assets.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <vector>
#include <sys/stat.h>

#include "SDL_mixer.h"
#include "fcache.h"
#include "../../openxcom/src/Engine/Sound.h"
#include "../../openxcom/src/Engine/SoundSet.h"
#include "../../openxcom/src/Engine/Surface.h"
#include "../../openxcom/src/Engine/SurfaceSet.h"

namespace OpenXcom
{

namespace
{
const Uint32 SET_MAGIC = 0x32544553;   // "SET2"
const Uint32 PIC_MAGIC = 0x31434950;   // "PIC1"
const Uint32 SND_MAGIC = 0x31444e53;   // "SND1"

struct SetHeader
{
	Uint32 magic, width, height, pitch, frames;
};
struct PicHeader
{
	Uint32 magic, width, height, pitch;
};
struct SoundEntry
{
	Sint32 number;
	Uint32 offset, bytes, rate;
	Uint8 bits, channels, pad[2];
};
}

std::string frankAssetKey(const char *prefix, const std::string &name, const std::string &file, unsigned extra)
{
	struct stat st;
	unsigned size = (!file.empty() && stat(file.c_str(), &st) == 0) ? (unsigned)st.st_size : 0;
	char key[40];
	snprintf(key, sizeof(key), "%s:%.*s:%x:%x", prefix, (int)(39 - strlen(prefix) - 20), name.c_str(), size, extra);
	return key;
}

SurfaceSet *frankSetFromFlash(const std::string &key)
{
	uint32_t size = 0;
	const Uint8 *blob = (const Uint8 *)fcache_get(key.c_str(), &size);
	if (!blob)
		return 0;
	SetHeader h;
	memcpy(&h, blob, sizeof(h));
	if (h.magic != SET_MAGIC ||
		size < sizeof(h) + 4 * h.frames + (size_t)h.frames * (h.pitch * h.height + 2 * h.height))
		return 0;
	const Uint8 *numbers = blob + sizeof(h);
	const Uint8 *pixels = numbers + 4 * h.frames;
	const Uint8 *spans = pixels + (size_t)h.frames * h.pitch * h.height;
	SurfaceSet *set = new SurfaceSet(h.width, h.height);
	for (Uint32 i = 0; i < h.frames; ++i)
	{
		Sint32 n;
		memcpy(&n, numbers + 4 * i, 4);
		Surface *frame = set->addFrame(n);
		if (frame->getSurface()->pitch != (int)h.pitch)
		{
			delete set;
			return 0;
		}
		frame->frankUseBuffer((void *)(pixels + (size_t)i * h.pitch * h.height));
		frame->_frankSpans = spans + (size_t)i * 2 * h.height;
	}
	return set;
}

bool frankSetToFlash(SurfaceSet *set, const std::string &key)
{
	std::map<int, Surface*> *frames = set->getFrames();
	if (frames->empty())
		return false;
	SetHeader h;
	h.magic = SET_MAGIC;
	h.width = set->getWidth();
	h.height = set->getHeight();
	h.pitch = frames->begin()->second->getSurface()->pitch;
	h.frames = frames->size();
	const size_t bytes = (size_t)h.pitch * h.height;
	if (!fcache_begin(key.c_str(), sizeof(h) + 4 * h.frames + h.frames * (bytes + 2 * h.height)))
		return false;
	bool ok = fcache_write(&h, sizeof(h));
	for (std::map<int, Surface*>::const_iterator i = frames->begin(); ok && i != frames->end(); ++i)
	{
		Sint32 n = i->first;
		ok = fcache_write(&n, 4);
	}
	for (std::map<int, Surface*>::const_iterator i = frames->begin(); ok && i != frames->end(); ++i)
	{
		const SDL_Surface *s = i->second->getSurface();
		ok = s->pitch == (int)h.pitch && s->h == (int)h.height && fcache_write(s->pixels, bytes);
	}
	// each row's non-transparent span (0 0: none)
	std::vector<Uint8> rowSpans(2 * h.height);
	for (std::map<int, Surface*>::const_iterator i = frames->begin(); ok && i != frames->end(); ++i)
	{
		const SDL_Surface *s = i->second->getSurface();
		for (Uint32 y = 0; y < h.height; ++y)
		{
			const Uint8 *row = (const Uint8 *)s->pixels + y * s->pitch;
			int a = 0, b = (int)h.width;
			while (a < b && !row[a]) ++a;
			while (b > a && !row[b - 1]) --b;
			rowSpans[2 * y] = (Uint8)(a < b ? a : 0);
			rowSpans[2 * y + 1] = (Uint8)(a < b ? b : 0);
		}
		ok = h.width <= 255 && fcache_write(&rowSpans[0], rowSpans.size());
	}
	if (!ok)
	{
		fcache_abort();
		return false;
	}
	const Uint8 *blob = (const Uint8 *)fcache_finish(0);
	if (!blob)
		return false;
	const Uint8 *pixels = blob + sizeof(h) + 4 * h.frames;
	const Uint8 *spans = pixels + h.frames * bytes;
	size_t k = 0;
	for (std::map<int, Surface*>::const_iterator i = frames->begin(); i != frames->end(); ++i, ++k)
	{
		i->second->frankUseBuffer((void *)(pixels + k * bytes));
		i->second->_frankSpans = spans + k * 2 * h.height;
	}
	return true;
}

bool frankSurfaceFromFlash(Surface *surface, const std::string &key)
{
	uint32_t size = 0;
	const Uint8 *blob = (const Uint8 *)fcache_get(key.c_str(), &size);
	if (!blob)
		return false;
	PicHeader h;
	memcpy(&h, blob, sizeof(h));
	const SDL_Surface *s = surface->getSurface();
	if (h.magic != PIC_MAGIC || (int)h.width != s->w || (int)h.height != s->h || (int)h.pitch != s->pitch ||
		size < sizeof(h) + (size_t)h.pitch * h.height)
		return false;
	surface->frankUseBuffer((void *)(blob + sizeof(h)));
	return true;
}

bool frankSurfaceToFlash(Surface *surface, const std::string &key)
{
	const SDL_Surface *s = surface->getSurface();
	PicHeader h;
	h.magic = PIC_MAGIC;
	h.width = s->w;
	h.height = s->h;
	h.pitch = s->pitch;
	const size_t bytes = (size_t)h.pitch * h.height;
	if (!fcache_begin(key.c_str(), sizeof(h) + bytes))
		return false;
	if (!fcache_write(&h, sizeof(h)) || !fcache_write(s->pixels, bytes))
	{
		fcache_abort();
		return false;
	}
	const Uint8 *blob = (const Uint8 *)fcache_finish(0);
	if (!blob)
		return false;
	surface->frankUseBuffer((void *)(blob + sizeof(h)));
	return true;
}

bool frankSoundsToFlash(SoundSet *sounds, const std::string &key)
{
	std::map<int, Sound*> *all = sounds->frankSounds();
	// what the set holds: a stored copy must be of the same sounds
	Uint32 count = 0, total = 0, hash = 2166136261u;
	for (std::map<int, Sound*>::const_iterator i = all->begin(); i != all->end(); ++i)
	{
		const Mix_Chunk *c = i->second ? i->second->frankChunk() : 0;
		if (!c || c->allocated == 0)
			continue; // no samples, or in the flash already
		count++;
		total += (c->alen + 3) & ~3u;
		hash = (hash ^ (Uint32)i->first) * 16777619u;
		hash = (hash ^ c->alen) * 16777619u;
	}
	if (!count)
		return false;
	char full[48];
	snprintf(full, sizeof(full), "%.30s:%x", key.c_str(), hash);
	const Uint32 head = 8 + count * sizeof(SoundEntry);

	uint32_t size = 0;
	const Uint8 *blob = (const Uint8 *)fcache_get(full, &size);
	if (!blob)
	{
		// not stored yet: write it
		if (!fcache_begin(full, head + total))
			return false;
		Uint32 magic = SND_MAGIC, offset = head;
		bool ok = fcache_write(&magic, 4) && fcache_write(&count, 4);
		for (std::map<int, Sound*>::const_iterator i = all->begin(); ok && i != all->end(); ++i)
		{
			const Mix_Chunk *c = i->second ? i->second->frankChunk() : 0;
			if (!c || c->allocated == 0)
				continue;
			SoundEntry e;
			memset(&e, 0, sizeof(e));
			e.number = i->first;
			e.offset = offset;
			e.bytes = c->alen;
			e.rate = c->rate;
			e.bits = c->bits;
			e.channels = c->channels;
			offset += (c->alen + 3) & ~3u;
			ok = fcache_write(&e, sizeof(e));
		}
		static const Uint8 zero[4] = {0, 0, 0, 0};
		for (std::map<int, Sound*>::const_iterator i = all->begin(); ok && i != all->end(); ++i)
		{
			const Mix_Chunk *c = i->second ? i->second->frankChunk() : 0;
			if (!c || c->allocated == 0)
				continue;
			ok = fcache_write(c->abuf, c->alen) && fcache_write(zero, ((c->alen + 3) & ~3u) - c->alen);
		}
		if (!ok)
		{
			fcache_abort();
			return false;
		}
		blob = (const Uint8 *)fcache_finish(&size);
		if (!blob)
			return false;
	}
	Uint32 magic, n;
	memcpy(&magic, blob, 4);
	memcpy(&n, blob + 4, 4);
	if (magic != SND_MAGIC || n != count || size < head)
		return false;
	for (Uint32 k = 0; k < n; ++k)
	{
		SoundEntry e;
		memcpy(&e, blob + 8 + k * sizeof(SoundEntry), sizeof(e));
		std::map<int, Sound*>::iterator i = all->find(e.number);
		if (i == all->end() || !i->second || e.offset + e.bytes > size)
			continue;
		Mix_Chunk *c = FMix_ChunkAt(blob + e.offset, e.bytes, e.bits, e.channels, e.rate);
		if (c)
			i->second->frankSetChunk(c);
	}
	return true;
}

}
