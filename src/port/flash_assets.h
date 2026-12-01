/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * OpenXcom's read-only pictures, sprite sets and sounds in the flash store
 * (fcache.h): written once, then used in place, so they take no RAM. Keys
 * are at most 39 characters; whoever builds them puts in what the content
 * depends on (the file's size, the active mods).
 */
#pragma once

#include <string>

namespace OpenXcom
{

class Surface;
class SurfaceSet;
class SoundSet;

/// a key: prefix:name:the file's size:extra (hex), cut to fit
std::string frankAssetKey(const char *prefix, const std::string &name, const std::string &file, unsigned extra);

/// the set stored under key, its frames in the flash; 0 if not stored
SurfaceSet *frankSetFromFlash(const std::string &key);
/// writes the set and moves its frames to the flash (the RAM freed); false if it did not fit
bool frankSetToFlash(SurfaceSet *set, const std::string &key);

/// the same for one picture (its pixels only: the palette stays the surface's)
bool frankSurfaceFromFlash(Surface *surface, const std::string &key);
bool frankSurfaceToFlash(Surface *surface, const std::string &key);

/// a sound set's sounds moved to the flash: from there if stored, else written
bool frankSoundsToFlash(SoundSet *sounds, const std::string &key);

}
