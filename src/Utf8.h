// Utf8.h : text from a file made valid UTF-8
//
// Copyright (C) 2026 Vlad GEORGESCU
// This program is free software; you can redistribute it and/or modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either version 2 of the License, or (at your option) any later
// version. See COPYING.
#pragma once

#include <cstddef>
#include <string>

namespace djvu_worker
{
namespace utf8
{

//! appends a code point; dropped: control characters except tab and line ends, DEL, noncharacters, surrogates
inline void AppendCodePoint(std::string& out, char32_t c)
{
	if ((c < 0x20 && c != '\t' && c != '\n' && c != '\r') || c == 0x7F)
		return;
	if ((c & 0xFFFE) == 0xFFFE || (c >= 0xFDD0 && c <= 0xFDEF) || (c >= 0xD800 && c <= 0xDFFF) || c > 0x10FFFF)
		return;
	if (c < 0x80)
	{
		out += static_cast<char>(c);
	}
	else if (c < 0x800)
	{
		out += static_cast<char>(0xC0 | (c >> 6));
		out += static_cast<char>(0x80 | (c & 0x3F));
	}
	else if (c < 0x10000)
	{
		out += static_cast<char>(0xE0 | (c >> 12));
		out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
		out += static_cast<char>(0x80 | (c & 0x3F));
	}
	else
	{
		out += static_cast<char>(0xF0 | (c >> 18));
		out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
		out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
		out += static_cast<char>(0x80 | (c & 0x3F));
	}
}

//! appends bytes that should be UTF-8 and may not be: a byte that starts no character (shortest form) is left out,
//! and so is what AppendCodePoint drops. A character cut at the end of the bytes is left out too
inline void AppendClean(std::string& out, const char* text, std::size_t size)
{
	for (std::size_t pos = 0; pos < size;)
	{
		const unsigned char lead = static_cast<unsigned char>(text[pos]);
		if (lead < 0x80)
		{
			AppendCodePoint(out, lead);
			++pos;
			continue;
		}
		const std::size_t length = (lead >= 0xC2 && lead <= 0xDF) ? 2 : (lead >= 0xE0 && lead <= 0xEF) ? 3 : (lead >= 0xF0 && lead <= 0xF4) ? 4 : 0;
		char32_t value = 2 == length ? (lead & 0x1F) : 3 == length ? (lead & 0x0F) : (lead & 0x07);
		bool valid = 0 != length && size - pos >= length;
		for (std::size_t i = 1; valid && i < length; ++i)
		{
			const unsigned char next = static_cast<unsigned char>(text[pos + i]);
			valid = (next & 0xC0) == 0x80;
			value = (value << 6) | (next & 0x3F);
		}
		valid = valid && !(3 == length && value < 0x800) && !(4 == length && value < 0x10000);
		if (valid)
			AppendCodePoint(out, value);
		pos += valid ? length : 1;
	}
}

//! cuts valid UTF-8 to at most limit bytes, at a character boundary
inline void Truncate(std::string& text, std::size_t limit)
{
	if (text.size() <= limit)
		return;
	std::size_t cut = limit;
	while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
		--cut;
	text.resize(cut);
}

} // namespace utf8
} // namespace djvu_worker
