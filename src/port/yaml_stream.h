/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A save written as it is made: each key's value and each element of a list
 * becomes a YAML::Node just long enough to be emitted (upstream builds the
 * whole game as one tree first: some 280 bytes a node, 3 MB at a battle's
 * start). The values are converted to nodes as upstream's node["key"] = value
 * does, so the file says the same.
 */
#pragma once

#include <yaml-cpp/yaml.h>

namespace OpenXcom
{

/// key: value, the value as node["key"] = value would have it
template <class T>
inline void frankEmit(YAML::Emitter &out, const char *key, const T &value)
{
	out << YAML::Key << key << YAML::Value << YAML::Node(value);
}

/// key: the elements, each made by make(element) as node["key"].push_back(make(element))
/// would; no key at all for none (as upstream, which never makes the list then)
template <class C, class F>
inline void frankEmitSeq(YAML::Emitter &out, const char *key, const C &elements, F make)
{
	if (elements.empty())
		return;
	out << YAML::Key << key << YAML::Value << YAML::BeginSeq;
	for (typename C::const_iterator i = elements.begin(); i != elements.end(); ++i)
		out << YAML::Node(make(*i));
	out << YAML::EndSeq;
}

}
