// main.cpp : djvu_worker [options] <file | ->   (PROTOCOL.md)
//
// Copyright (C) 2026 Vlad GEORGESCU
// This program is free software; you can redistribute it and/or modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either version 2 of the License, or (at your option) any later
// version. See COPYING.
#include "Worker.h"

#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#endif

#ifndef DJVU_WORKER_VERSION
#define DJVU_WORKER_VERSION "1.0.0"
#endif

namespace
{

const char* const kUsage =
	"usage: djvu_worker [--attribs] [--text N] [--pages N] [--box WxH] [--max-size N] [--timeout S] <file | ->\n"
	"       djvu_worker --version\n"
	"Writes the records of PROTOCOL.md to stdout; the exit code is the result.\n";

int Finish(int result, const djvu_worker::Output& output)
{
	const std::string records = djvu_worker::Records(result, output);
	std::fwrite(records.data(), 1, records.size(), stdout);
	std::fflush(stdout);
	return result;
}

int Run(const std::vector<std::string>& options, const std::filesystem::path* path)
{
	djvu_worker::Options parsed;
	std::string error;
	djvu_worker::Output output;
	if (!djvu_worker::ParseArguments(options, parsed, error))
	{
		std::cerr << "djvu_worker: " << error << std::endl << kUsage;
		return Finish(djvu_worker::kInvalidParameter, output);
	}
	if (path)
		return Finish(djvu_worker::DescribeFile(*path, parsed, output), output);

	// stdin: read up to one byte past the limit
	std::string data;
	char buffer[65536];
	for (;;)
	{
		const std::size_t count = std::fread(buffer, 1, sizeof(buffer), stdin);
		if (0 == count)
			break;
		data.append(buffer, count);
		if (data.size() > parsed.size_max)
			return Finish(djvu_worker::kDiscarded, output);
	}
	return Finish(djvu_worker::DescribeBuffer(data.data(), data.size(), parsed, output), output);
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
{
	_setmode(_fileno(stdout), _O_BINARY);
	_setmode(_fileno(stdin), _O_BINARY);
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);		// a crash ends the process, no dialog
	const auto narrow = [](const wchar_t* text)
	{
		std::string out;
		for (; *text; ++text)
			out += (*text < 0x80) ? static_cast<char>(*text) : '?';		// options are ASCII
		return out;
	};
	if (2 == argc && narrow(argv[1]) == "--version")
	{
		std::cout << "djvu_worker " DJVU_WORKER_VERSION " protocol " << djvu_worker::kProtocolVersion << std::endl;
		return 0;
	}
	if (argc < 2)
	{
		std::cerr << kUsage;
		return Finish(djvu_worker::kInvalidParameter, djvu_worker::Output());
	}
	std::vector<std::string> options;
	for (int i = 1; i + 1 < argc; ++i)
		options.push_back(narrow(argv[i]));
	const std::wstring input = argv[argc - 1];
	if (L"-" == input)
		return Run(options, nullptr);
	const std::filesystem::path path(input);
	return Run(options, &path);
}
#else
int main(int argc, char** argv)
{
	if (2 == argc && std::string(argv[1]) == "--version")
	{
		std::cout << "djvu_worker " DJVU_WORKER_VERSION " protocol " << djvu_worker::kProtocolVersion << std::endl;
		return 0;
	}
	if (argc < 2)
	{
		std::cerr << kUsage;
		return Finish(djvu_worker::kInvalidParameter, djvu_worker::Output());
	}
	std::vector<std::string> options(argv + 1, argv + argc - 1);
	const std::string input = argv[argc - 1];
	if ("-" == input)
		return Run(options, nullptr);
	const std::filesystem::path path(input);		// file names are bytes here
	return Run(options, &path);
}
#endif
