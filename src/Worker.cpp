// Worker.cpp : a DjVu document read through DjVuLibre's ddjvuapi
//
// Copyright (C) 2026 Vlad GEORGESCU
// This program is free software; you can redistribute it and/or modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either version 2 of the License, or (at your option) any later
// version. See COPYING.
#include "Worker.h"
#include "Utf8.h"

#include <libdjvu/ddjvuapi.h>
#include <libdjvu/miniexp.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <thread>

namespace djvu_worker
{
namespace
{

//! where the document's bytes come from
class Source
{
public:
	virtual ~Source() = default;
	virtual std::uint64_t Size() const = 0;
	virtual bool Read(std::uint64_t offset, char* buffer, std::size_t count) = 0;
};

class MemorySource final : public Source
{
public:
	MemorySource(const void* data, std::size_t size) : m_data(static_cast<const char*>(data)), m_size(size) {}
	std::uint64_t Size() const override { return m_size; }
	bool Read(std::uint64_t offset, char* buffer, std::size_t count) override
	{
		if (offset > m_size || count > m_size - offset)
			return false;
		std::memcpy(buffer, m_data + offset, count);
		return true;
	}

private:
	const char* m_data;
	std::size_t m_size;
};

class FileSource final : public Source
{
public:
	FileSource(const std::filesystem::path& path, std::uint64_t size) : m_file(path, std::ios::binary), m_size(size) {}
	bool IsOpen() const { return m_file.is_open(); }
	std::uint64_t Size() const override { return m_size; }
	bool Read(std::uint64_t offset, char* buffer, std::size_t count) override
	{
		m_file.seekg(static_cast<std::streamoff>(offset));
		m_file.read(buffer, static_cast<std::streamsize>(count));
		return m_file.good() || static_cast<std::size_t>(m_file.gcount()) == count;
	}

private:
	std::ifstream m_file;
	std::uint64_t m_size;
};

//! "AT&TFORM", or "FORM" with a DjVu form type: anything else is not a DjVu document
int CheckSignature(Source& source)
{
	char head[12] = {};
	const std::size_t count = static_cast<std::size_t>(std::min<std::uint64_t>(sizeof(head), source.Size()));
	if (!source.Read(0, head, count))
		return kOpenFailed;
	if (count >= 8 && 0 == std::memcmp(head, "AT&TFORM", 8))
		return kSuccess;
	if (count >= 12 && 0 == std::memcmp(head, "FORM", 4))
	{
		for (const char* type : {"DJVU", "DJVM", "DJVI", "BM44", "PM44"})
		{
			if (0 == std::memcmp(head + 8, type, 4))
				return kSuccess;
		}
	}
	return kBadFormat;
}

//! a ddjvu context and document, fed through the stream API: the library opens no file and no URL itself, and a
//! component of an indirect document comes from the document's own folder only
class Document
{
public:
	Document(const Options& options, std::filesystem::path directory)
		: m_size_limit(options.size_max), m_directory(std::move(directory)),
		m_deadline(std::chrono::steady_clock::now() + std::chrono::seconds(options.timeout_seconds))
	{
		m_context = ddjvu_context_create("djvu_worker");
	}

	~Document()
	{
		if (m_document)
		{
			ddjvu_job_stop(ddjvu_document_job(m_document));
			ddjvu_document_release(m_document);
		}
		if (m_context)
			ddjvu_context_release(m_context);
	}

	Document(const Document&) = delete;
	Document& operator=(const Document&) = delete;

	ddjvu_document_t* get() const { return m_document; }

	int Open(Source& source)
	{
		if (!m_context)
			return kNotEnoughMemory;
		m_document = ddjvu_document_create(m_context, nullptr, 0);
		if (!m_document)
			return kNotEnoughMemory;
		Feed(source, 0);
		if (const int error = Wait([&] { return ddjvu_document_decoding_status(m_document); }))
			return error;
		const ddjvu_document_type_t type = ddjvu_document_get_type(m_document);
		if (DDJVU_DOCTYPE_UNKNOWN == type)
			return kInvalidData;
		if ((DDJVU_DOCTYPE_INDIRECT == type || DDJVU_DOCTYPE_OLD_INDEXED == type) && m_directory.empty())
			return kNotSupported;
		const int pages = ddjvu_document_get_pagenum(m_document);
		if (pages < 1)
			return kInvalidData;
		if (pages > 100000)
			return kDiscarded;
		return kSuccess;
	}

	//! pumps the messages until status() is final; an error message, a failed component or the deadline end it
	int Wait(const std::function<ddjvu_status_t()>& status)
	{
		for (;;)
		{
			Pump();
			if (m_error)
				return m_error;
			const ddjvu_status_t value = status();
			if (value >= DDJVU_JOB_OK)
			{
				Pump();
				return m_error ? m_error : DDJVU_JOB_OK == value ? kSuccess : kInvalidData;
			}
			if (Expired())
				return kDiscarded;
			ddjvu_message_wait(m_context);		// returns at once when a message is there
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	}

	//! an annotation / text expression (miniexp_dummy while it decodes, a symbol when it failed)
	int Expression(const std::function<miniexp_t()>& getter, miniexp_t& expression)
	{
		return Wait([&]
		{
			expression = getter();
			if (miniexp_dummy == expression)
				return DDJVU_JOB_STARTED;
			return miniexp_symbolp(expression) ? DDJVU_JOB_FAILED : DDJVU_JOB_OK;
		});
	}

private:
	bool Expired() const { return std::chrono::steady_clock::now() >= m_deadline; }

	void Feed(Source& source, int stream)
	{
		if (source.Size() > m_size_limit - m_bytes)
		{
			m_error = kDiscarded;
		}
		else
		{
			m_bytes += source.Size();
			std::array<char, 65536> buffer;
			for (std::uint64_t offset = 0; offset < source.Size() && !m_error;)
			{
				if (Expired())
				{
					m_error = kDiscarded;
					break;
				}
				const std::size_t count = static_cast<std::size_t>(std::min<std::uint64_t>(buffer.size(), source.Size() - offset));
				if (!source.Read(offset, buffer.data(), count))
				{
					m_error = kOpenFailed;
					break;
				}
				ddjvu_stream_write(m_document, stream, buffer.data(), static_cast<unsigned long>(count));
				offset += count;
			}
		}
		ddjvu_stream_close(m_document, stream, 0 != m_error);
	}

	//! a component an indirect document names: a file below the document's folder, after resolving links
	void Component(const char* name, int stream)
	{
		if (m_directory.empty())
		{
			m_error = kNotSupported;
		}
		else if (!name || !*name)
		{
			m_error = kInvalidData;
		}
		else
		{
			const std::filesystem::path relative = std::filesystem::u8path(name);
			std::error_code ec;
			const std::filesystem::path path = std::filesystem::weakly_canonical(m_directory / relative, ec);
			const std::filesystem::path child = path.lexically_relative(m_directory);
			if (ec || relative.is_absolute() || relative.has_root_name() || child.empty() || *child.begin() == "..")
			{
				m_error = kInvalidData;
			}
			else
			{
				const std::uintmax_t size = std::filesystem::file_size(path, ec);
				if (ec)
				{
					m_error = std::errc::no_such_file_or_directory == ec ? kFileNotFound : kOpenFailed;
				}
				else
				{
					FileSource source(path, size);
					if (source.IsOpen())
					{
						Feed(source, stream);
						return;
					}
					m_error = kOpenFailed;
				}
			}
		}
		ddjvu_stream_close(m_document, stream, 1);
	}

	void Pump()
	{
		while (const ddjvu_message_t* message = ddjvu_message_peek(m_context))
		{
			if (DDJVU_ERROR == message->m_any.tag && !m_error)
				m_error = kInvalidData;
			if (DDJVU_NEWSTREAM == message->m_any.tag && 0 != message->m_newstream.streamid)
			{
				if (m_error)
					ddjvu_stream_close(m_document, message->m_newstream.streamid, 1);
				else
					Component(message->m_newstream.name, message->m_newstream.streamid);
			}
			ddjvu_message_pop(m_context);
		}
	}

	ddjvu_context_t*						m_context = nullptr;
	ddjvu_document_t*						m_document = nullptr;
	std::uint64_t							m_size_limit;
	std::uint64_t							m_bytes = 0;
	std::filesystem::path					m_directory;
	std::chrono::steady_clock::time_point	m_deadline;
	int										m_error = 0;
};

//! an expression the document owns, released with it
struct Expression
{
	explicit Expression(ddjvu_document_t* d) : document(d) {}
	~Expression()
	{
		if (miniexp_dummy != value && miniexp_nil != value)
			ddjvu_miniexp_release(document, value);
	}
	ddjvu_document_t*	document;
	miniexp_t			value = miniexp_nil;
};

const char* DocumentType(ddjvu_document_t* document)
{
	switch (ddjvu_document_get_type(document))
	{
	case DDJVU_DOCTYPE_SINGLEPAGE:	return "SinglePage";
	case DDJVU_DOCTYPE_BUNDLED:		return "Bundled";
	case DDJVU_DOCTYPE_INDIRECT:	return "Indirect";
	case DDJVU_DOCTYPE_OLD_BUNDLED:	return "OldBundled";
	case DDJVU_DOCTYPE_OLD_INDEXED:	return "OldIndexed";
	default:						return "Unknown";
	}
}

void Add(std::vector<std::pair<std::string, std::string>>& attributes, const char* key, std::string value)
{
	for (const auto& entry : attributes)
	{
		if (entry.first == key)
			return;		// the first one wins: the shared annotations come before the page's
	}
	attributes.emplace_back(key, std::move(value));
}

//! the metadata keys of the annotations (DjVuLibre's "(metadata (Title "...") ...)"), in either case
void Metadata(miniexp_t expression, std::vector<std::pair<std::string, std::string>>& attributes)
{
	for (const char* key : {"Title", "Author", "Subject", "Keywords", "Creator", "Producer", "CreationDate", "ModDate"})
	{
		const char* value = ddjvu_anno_get_metadata(expression, miniexp_symbol(key));
		if (!value)
		{
			std::string lower(key);
			for (char& c : lower)
			{
				if (c >= 'A' && c <= 'Z')
					c = static_cast<char>(c + 'a' - 'A');
			}
			value = ddjvu_anno_get_metadata(expression, miniexp_symbol(lower.c_str()));
		}
		if (value && *value)
		{
			std::string text;
			utf8::AppendClean(text, value, std::min<std::size_t>(std::strlen(value), 65540));
			utf8::Truncate(text, 65536);
			if (!text.empty())
				Add(attributes, key, std::move(text));
		}
	}
}

int PageInfo(Document& document, int index, ddjvu_pageinfo_t& info)
{
	if (const int error = document.Wait([&] { return ddjvu_document_get_pageinfo(document.get(), index, &info); }))
		return error;
	if (info.width < 1 || info.height < 1)
		return kInvalidData;
	if (static_cast<std::uint64_t>(info.width) * static_cast<std::uint64_t>(info.height) > 400000000u)
		return kDiscarded;
	return kSuccess;
}

void ReleasePage(ddjvu_page_t* page)
{
	ddjvu_job_stop(ddjvu_page_job(page));
	ddjvu_page_release(page);
}

//! the page rendered into the box (its rotation applied: width and height are the rotated ones)
int Render(Document& document, int index, const Options& options, Page& out)
{
	ddjvu_pageinfo_t info{};
	if (const int error = PageInfo(document, index, info))
		return error;
	const std::unique_ptr<ddjvu_page_t, decltype(&ReleasePage)> page(ddjvu_page_create_by_pageno(document.get(), index), &ReleasePage);
	if (!page)
		return kInvalidData;
	if (const int error = document.Wait([&] { return ddjvu_page_decoding_status(page.get()); }))
		return error;
	const int width = ddjvu_page_get_width(page.get());
	const int height = ddjvu_page_get_height(page.get());
	if (width < 1 || height < 1)
		return kInvalidData;
	double scale = 1.0;
	if (options.box_width)
		scale = std::min(scale, static_cast<double>(options.box_width) / width);
	if (options.box_height)
		scale = std::min(scale, static_cast<double>(options.box_height) / height);
	const unsigned int w = static_cast<unsigned int>(std::max(1L, std::lround(width * scale)));
	const unsigned int h = static_cast<unsigned int>(std::max(1L, std::lround(height * scale)));
	if (static_cast<std::uint64_t>(w) * h > 64u * 1024u * 1024u)
		return kDiscarded;		// an unbounded box on a huge page
	const ddjvu_rect_t rectangle{0, 0, w, h};
	const std::unique_ptr<ddjvu_format_t, decltype(&ddjvu_format_release)> format(
		ddjvu_format_create(DDJVU_FORMAT_RGB24, 0, nullptr), &ddjvu_format_release);
	if (!format)
		return kNotEnoughMemory;
	ddjvu_format_set_row_order(format.get(), 1);
	ddjvu_format_set_y_direction(format.get(), 1);
	out.index = static_cast<std::uint32_t>(index);
	out.width = w;
	out.height = h;
	out.rgb.assign(static_cast<std::size_t>(w) * h * 3, 0xFF);
	if (!ddjvu_page_render(page.get(), DDJVU_RENDER_COLOR, &rectangle, &rectangle, format.get(), w * 3,
		reinterpret_cast<char*>(out.rgb.data())))
	{
		return kInvalidData;
	}
	return kSuccess;
}

int Describe(Source& source, const std::filesystem::path& directory, const Options& options, Output& output)
{
	output = Output();
	if (const int error = CheckSignature(source))
		return error;
	Document document(options, directory);
	if (const int error = document.Open(source))
		return error;
	const int pages = ddjvu_document_get_pagenum(document.get());
	Output staged;		// a failure later on leaves no output behind

	if (options.attributes)
	{
		ddjvu_pageinfo_t info{};
		if (const int error = PageInfo(document, 0, info))
			return error;
		staged.attributes = {{"Format", "DjVu"}, {"DocumentType", DocumentType(document.get())},
			{"Pages", std::to_string(pages)}, {"Components", std::to_string(ddjvu_document_get_filenum(document.get()))},
			{"Width", std::to_string(info.width)}, {"Height", std::to_string(info.height)},
			{"Dpi", std::to_string(info.dpi)}, {"DjVuVersion", std::to_string(info.version)}};
		Expression documentAnno(document.get());
		Expression pageAnno(document.get());
		if (const int error = document.Expression([&] { return ddjvu_document_get_anno(document.get(), 1); }, documentAnno.value))
			return error;
		Metadata(documentAnno.value, staged.attributes);
		if (const int error = document.Expression([&] { return ddjvu_document_get_pageanno(document.get(), 0); }, pageAnno.value))
			return error;
		Metadata(pageAnno.value, staged.attributes);
	}

	if (options.text_max)
	{
		const std::size_t limit = static_cast<std::size_t>(std::min<std::uint64_t>(options.text_max, std::numeric_limits<std::size_t>::max() - 8));
		std::string& content = staged.text;
		for (int index = 0; index < pages && content.size() < limit; ++index)
		{
			Expression pageText(document.get());
			if (const int error = document.Expression([&] { return ddjvu_document_get_pagetext(document.get(), index, "page"); }, pageText.value))
				return error;
			if (miniexp_nil == pageText.value)
				continue;
			const miniexp_t string = miniexp_nth(5, pageText.value);
			if (!miniexp_stringp(string))
				return kInvalidData;
			const char* value = nullptr;
			const std::size_t length = miniexp_to_lstr(string, &value);
			// the layer is the file's bytes: what is not UTF-8 is left out, as are control characters. A few bytes past
			// the limit are enough to end the last character that fits
			const std::size_t room = limit - content.size();
			utf8::AppendClean(content, value, std::min<std::size_t>(length, room + 4));
			if (content.size() >= limit)
			{
				utf8::Truncate(content, limit);
				break;
			}
			if (!content.empty() && '\n' != content.back())
				content += '\n';
		}
		if (content.size() > limit)
			utf8::Truncate(content, limit);
	}

	const int count = static_cast<int>(std::min<std::uint64_t>(static_cast<std::uint64_t>(pages), options.pages));
	for (int index = 0; index < count; ++index)
	{
		staged.pages.emplace_back();
		if (const int error = Render(document, index, options, staged.pages.back()))
			return error;
	}
	output = std::move(staged);
	return kSuccess;
}

void PutU32(std::string& out, std::uint32_t value)
{
	for (int i = 0; i < 4; ++i)
		out += static_cast<char>((value >> (8 * i)) & 0xFF);
}

void PutRecord(std::string& out, const char tag[4], const std::string& payload)
{
	out.append(tag, 4);
	PutU32(out, static_cast<std::uint32_t>(payload.size()));
	out += payload;
}

bool ParseNumber(const std::string& text, std::uint64_t maximum, std::uint64_t& value)
{
	if (text.empty() || text.size() > 20)
		return false;
	value = 0;
	for (const char c : text)
	{
		if (c < '0' || c > '9')
			return false;
		const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
		if (value > (maximum - digit) / 10)
			return false;
		value = value * 10 + digit;
	}
	return true;
}

} // namespace

int DescribeFile(const std::filesystem::path& path, const Options& options, Output& output)
{
	output = Output();
	std::error_code ec;
	const std::uintmax_t size = std::filesystem::file_size(path, ec);
	if (ec)
		return std::errc::no_such_file_or_directory == ec ? kFileNotFound : kOpenFailed;
	if (size > options.size_max)
		return kDiscarded;
	FileSource source(path, size);
	if (!source.IsOpen())
		return kOpenFailed;
	std::filesystem::path directory = std::filesystem::weakly_canonical(std::filesystem::absolute(path, ec).parent_path(), ec);
	if (ec || directory.empty())
		return kOpenFailed;
	return Describe(source, directory, options, output);
}

int DescribeBuffer(const void* data, std::size_t size, const Options& options, Output& output)
{
	output = Output();
	if (!data && size)
		return kInvalidParameter;
	if (size > options.size_max)
		return kDiscarded;
	MemorySource source(data, size);
	return Describe(source, std::filesystem::path(), options, output);
}

std::string Records(int result, const Output& output)
{
	std::string out;
	std::string version;
	PutU32(version, kProtocolVersion);
	PutRecord(out, "DJVW", version);
	if (kSuccess == result)
	{
		for (const auto& entry : output.attributes)
			PutRecord(out, "ATTR", entry.first + std::string(1, '\0') + entry.second);
		if (!output.text.empty())
			PutRecord(out, "TEXT", output.text);
		for (const Page& page : output.pages)
		{
			std::string payload;
			payload.reserve(12 + page.rgb.size());
			PutU32(payload, page.index);
			PutU32(payload, page.width);
			PutU32(payload, page.height);
			payload.append(reinterpret_cast<const char*>(page.rgb.data()), page.rgb.size());
			PutRecord(out, "PAGE", payload);
		}
	}
	std::string end;
	PutU32(end, static_cast<std::uint32_t>(result));
	PutRecord(out, "DONE", end);
	return out;
}

bool ParseArguments(const std::vector<std::string>& arguments, Options& options, std::string& error)
{
	options = Options();
	for (std::size_t i = 0; i < arguments.size(); ++i)
	{
		const std::string& name = arguments[i];
		const auto value = [&](std::string& text) -> bool
		{
			if (i + 1 >= arguments.size())
			{
				error = name + " needs a value";
				return false;
			}
			text = arguments[++i];
			return true;
		};
		std::string text;
		std::uint64_t number = 0;
		if ("--attribs" == name)
		{
			options.attributes = true;
		}
		else if ("--text" == name)
		{
			if (!value(text) || !ParseNumber(text, std::numeric_limits<std::uint32_t>::max(), number))
				return error.empty() ? (error = "--text takes a byte count", false) : false;
			options.text_max = number;
		}
		else if ("--pages" == name)
		{
			if (!value(text) || !ParseNumber(text, 10000, number))
				return error.empty() ? (error = "--pages takes a count up to 10000", false) : false;
			options.pages = static_cast<std::uint32_t>(number);
		}
		else if ("--box" == name)
		{
			if (!value(text))
				return false;
			const std::size_t x = text.find('x');
			std::uint64_t w = 0, h = 0;
			if (std::string::npos == x || !ParseNumber(text.substr(0, x), 16384, w) || !ParseNumber(text.substr(x + 1), 16384, h))
			{
				error = "--box takes WxH, each up to 16384 (0 = no limit)";
				return false;
			}
			options.box_width = static_cast<std::uint32_t>(w);
			options.box_height = static_cast<std::uint32_t>(h);
		}
		else if ("--max-size" == name)
		{
			if (!value(text) || !ParseNumber(text, std::numeric_limits<std::uint64_t>::max(), number))
				return error.empty() ? (error = "--max-size takes a byte count", false) : false;
			options.size_max = number;
		}
		else if ("--timeout" == name)
		{
			if (!value(text) || !ParseNumber(text, 86400, number) || 0 == number)
				return error.empty() ? (error = "--timeout takes seconds, 1 to 86400", false) : false;
			options.timeout_seconds = static_cast<std::uint32_t>(number);
		}
		else
		{
			error = "unknown option " + name;
			return false;
		}
	}
	return true;
}

} // namespace djvu_worker
