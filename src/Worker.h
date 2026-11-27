// Worker.h : what djvu_worker reads from a DjVu document, and the records it writes (PROTOCOL.md)
//
// Copyright (C) 2026 Vlad GEORGESCU
// This program is free software; you can redistribute it and/or modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either version 2 of the License, or (at your option) any later
// version. See COPYING.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace djvu_worker
{

//! the protocol version written in the first record (PROTOCOL.md)
constexpr std::uint32_t kProtocolVersion = 1;

//! result codes: the exit code and the last record's value (the numbers of the Windows error codes of the same name)
enum Result : int
{
	kSuccess = 0,
	kFileNotFound = 2,		//!< the file, or a component an indirect document names, does not exist
	kNotEnoughMemory = 8,
	kBadFormat = 11,		//!< not a DjVu document (no AT&TFORM / FORM:DJVx at its start)
	kInvalidData = 13,		//!< a DjVu document that does not decode: damaged, truncated, or a component outside its folder
	kNotSupported = 50,		//!< an indirect document read from stdin (its components are files next to it)
	kInvalidParameter = 87,	//!< bad command line
	kOpenFailed = 110,		//!< the file exists and cannot be read
	kDiscarded = 157,		//!< over a limit: --max-size, the page count, the page size, the deadline
};

struct Options
{
	std::uint64_t	text_max = 0;			//!< --text N: at most N bytes of the text layer, 0 = no text
	bool			attributes = false;		//!< --attribs
	std::uint32_t	pages = 0;				//!< --pages N: render the first N pages
	std::uint32_t	box_width = 256;		//!< --box WxH: a page is fitted into it, never enlarged (0 = no limit on that side)
	std::uint32_t	box_height = 256;
	std::uint64_t	size_max = std::uint64_t(256) * 1024 * 1024;	//!< --max-size N: the document and its components
	std::uint32_t	timeout_seconds = 30;	//!< --timeout S: the decoding deadline
};

//! one rendered page: RGB, 3 bytes a pixel, rows from the top, no padding
struct Page
{
	std::uint32_t				index = 0;		//!< 0-based
	std::uint32_t				width = 0;
	std::uint32_t				height = 0;
	std::vector<std::uint8_t>	rgb;
};

//! what a request produced; filled only when the result is kSuccess (no partial output)
struct Output
{
	std::vector<std::pair<std::string, std::string>>	attributes;		//!< in a fixed order, values UTF-8
	std::string											text;			//!< valid UTF-8, pages ended by '\n'
	std::vector<Page>									pages;
};

//! a document that is a file: an indirect one reads its components from the file's folder (and none outside it)
int DescribeFile(const std::filesystem::path& path, const Options& options, Output& output);

//! a document in memory (stdin): an indirect one is kNotSupported
int DescribeBuffer(const void* data, std::size_t size, const Options& options, Output& output);

//! the records of PROTOCOL.md for that result (the version record, the output when kSuccess, the end record)
std::string Records(int result, const Output& output);

//! the options of the command line (the arguments before the input, which is the last one): false = kInvalidParameter,
//! with the reason in error
bool ParseArguments(const std::vector<std::string>& arguments, Options& options, std::string& error);

} // namespace djvu_worker
