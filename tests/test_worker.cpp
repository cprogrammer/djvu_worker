// test_worker.cpp : djvu_worker's tests, without a test framework (ctest runs it; a failure prints and exits 1)
//
// Copyright (C) 2026 Vlad GEORGESCU
// This program is free software; you can redistribute it and/or modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either version 2 of the License, or (at your option) any later
// version. See COPYING.
//
// The fixtures in data/ are synthetic (data/generate.py, DjVuLibre's own tools): each page is a black upper half and
// a white lower half, 64x32 and 32x64, with a text layer.
#include "../src/Worker.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#ifdef DJVU_WORKER_HAS_JPEG
#include <cstdio>
#include <jpeglib.h>
#endif

namespace fs = std::filesystem;
using namespace djvu_worker;

namespace
{

int g_failures = 0;

#define CHECK(condition) do { if (!(condition)) { ++g_failures; std::cerr << __FILE__ << "(" << __LINE__ << "): CHECK(" #condition ") failed" << std::endl; } } while (0)
#define CHECK_EQ(expected, actual) do { const auto e_ = (expected); const auto a_ = (actual); if (!(e_ == a_)) { ++g_failures; std::cerr << __FILE__ << "(" << __LINE__ << "): expected " << e_ << ", got " << a_ << " (" #actual ")" << std::endl; } } while (0)

const std::string kFirstText = "First page: caf\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC\n";
const std::string kAllText = kFirstText + "Second page: final line\n";

fs::path Data(const char* name)
{
	return fs::path(DJVU_WORKER_TEST_DATA) / fs::u8path(name);
}

std::string Fixture(const char* name)
{
	std::ifstream input(Data(name), std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(input), {});
}

Options All()
{
	Options options;
	options.attributes = true;
	options.text_max = 1u << 20;
	options.pages = 2;
	return options;
}

std::string Value(const Output& output, const char* key)
{
	for (const auto& entry : output.attributes)
	{
		if (entry.first == key)
			return entry.second;
	}
	return std::string();
}

bool Empty(const Output& output)
{
	return output.attributes.empty() && output.text.empty() && output.pages.empty();
}

//! black upper half, white lower half: the page decoded, the right way up
void CheckPage(const Page& page, std::uint32_t width, std::uint32_t height)
{
	CHECK_EQ(width, page.width);
	CHECK_EQ(height, page.height);
	CHECK_EQ(static_cast<std::size_t>(width) * height * 3, page.rgb.size());
	if (page.rgb.size() != static_cast<std::size_t>(width) * height * 3 || height < 4)
		return;
	CHECK(page.rgb[3 * (width + width / 2)] < 10);
	CHECK(page.rgb[3 * ((height - 2) * width + width / 2)] > 245);
}

fs::path TempDir()
{
	const fs::path directory = fs::temp_directory_path() / ("djvu_worker_test_" + std::to_string(std::random_device{}()));
	fs::create_directories(directory);
	return directory;
}

void BundledDocumentByPathAndMemory(const fs::path& temp)
{
	const std::string data = Fixture("sample.djvm");
	CHECK(!data.empty());
	const fs::path path = temp / fs::u8path("document \xE6\x97\xA5\xE6\x9C\xAC.DJVM");
	std::ofstream(path, std::ios::binary).write(data.data(), static_cast<std::streamsize>(data.size()));
	for (const bool byPath : {false, true})
	{
		Output out;
		CHECK_EQ(kSuccess, byPath ? DescribeFile(path, All(), out) : DescribeBuffer(data.data(), data.size(), All(), out));
		CHECK_EQ(kAllText, out.text);
		CHECK_EQ(std::string("Bundled"), Value(out, "DocumentType"));
		CHECK_EQ(std::string("DjVu"), Value(out, "Format"));
		CHECK_EQ(std::string("2"), Value(out, "Pages"));
		CHECK_EQ(std::string("2"), Value(out, "Components"));
		CHECK_EQ(std::string("64"), Value(out, "Width"));
		CHECK_EQ(std::string("32"), Value(out, "Height"));
		CHECK_EQ(std::string("300"), Value(out, "Dpi"));
		CHECK_EQ(std::string("24"), Value(out, "DjVuVersion"));
		CHECK_EQ(std::string("Test document"), Value(out, "Title"));
		CHECK_EQ(std::string("Zo\xC3\xAB"), Value(out, "Author"));
		CHECK_EQ(std::string("DjVu fixture"), Value(out, "Subject"));
		CHECK_EQ(std::size_t(2), out.pages.size());
		if (2 == out.pages.size())
		{
			CHECK_EQ(0u, out.pages[0].index);
			CHECK_EQ(1u, out.pages[1].index);
			CheckPage(out.pages[0], 64, 32);
			CheckPage(out.pages[1], 32, 64);
		}
	}
}

void TextAndMetadataThatAreNotUtf8AreCleaned()
{
	const std::string data = Fixture("bad-utf8.djvu");
	Output out;
	CHECK_EQ(kSuccess, DescribeBuffer(data.data(), data.size(), All(), out));
	CHECK_EQ(std::string("bad byte caf\xC3\xA9\n"), out.text);
	CHECK_EQ(std::string("Bad title \xC3\xA9"), Value(out, "Title"));
}

void SinglePageAndNoText()
{
	const std::string page = Fixture("page1.djvu");
	Output out;
	CHECK_EQ(kSuccess, DescribeBuffer(page.data(), page.size(), All(), out));
	CHECK_EQ(std::string("SinglePage"), Value(out, "DocumentType"));
	CHECK_EQ(std::string("1"), Value(out, "Pages"));
	CHECK_EQ(kFirstText, out.text);
	CHECK_EQ(std::size_t(1), out.pages.size());
	const std::string none = Fixture("no-text.djvu");
	Output plain;
	CHECK_EQ(kSuccess, DescribeBuffer(none.data(), none.size(), All(), plain));
	CHECK(plain.text.empty());
	CHECK(Value(plain, "Title").empty());
	CHECK_EQ(std::size_t(1), plain.pages.size());
}

void IndirectDocumentAndMissingComponents(const fs::path& temp)
{
	fs::copy(Data("indirect"), temp / "indirect", fs::copy_options::recursive);
	const fs::path index = temp / "indirect" / "index.djvm";
	Output out;
	CHECK_EQ(kSuccess, DescribeFile(index, All(), out));
	CHECK_EQ(std::string("Indirect"), Value(out, "DocumentType"));
	CHECK_EQ(kAllText, out.text);
	CHECK_EQ(std::size_t(2), out.pages.size());

	const std::string bytes = Fixture("indirect/index.djvm");
	Output memory;
	CHECK_EQ(kNotSupported, DescribeBuffer(bytes.data(), bytes.size(), All(), memory));
	CHECK(Empty(memory));

	Options limited = All();
	limited.size_max = bytes.size();		// the index fits, its components do not
	Output tooLarge;
	CHECK_EQ(kDiscarded, DescribeFile(index, limited, tooLarge));
	CHECK(Empty(tooLarge));

	fs::remove(temp / "indirect" / "page2.djvu");
	Output missing;
	CHECK_EQ(kFileNotFound, DescribeFile(index, All(), missing));
	CHECK(Empty(missing));
}

void ComponentsStayInTheDocumentsFolder(const fs::path& temp)
{
	fs::copy(Data("indirect"), temp / "linked", fs::copy_options::recursive);
	const fs::path component = temp / "linked" / "page1.djvu";
	fs::remove(component);
	std::error_code ec;
	fs::create_symlink(Data("page1.djvu"), component, ec);
	if (ec)
	{
		std::cout << "ComponentsStayInTheDocumentsFolder skipped: no symbolic links (" << ec.message() << ")" << std::endl;
		return;
	}
	Output out;
	CHECK_EQ(kInvalidData, DescribeFile(temp / "linked" / "index.djvm", All(), out));
	CHECK(Empty(out));
}

void SharedMetadataPrecedesPageMetadata()
{
	const std::string data = Fixture("shared.djvm");
	Output out;
	CHECK_EQ(kSuccess, DescribeBuffer(data.data(), data.size(), All(), out));
	CHECK_EQ(std::string("Shared title"), Value(out, "Title"));
	CHECK_EQ(std::string("Zo\xC3\xAB"), Value(out, "Author"));
	CHECK_EQ(std::string("3"), Value(out, "Components"));
	CHECK_EQ(kAllText, out.text);
}

void RenderHonorsPageRotation()
{
	const std::string data = Fixture("rotated.djvu");
	Output out;
	CHECK_EQ(kSuccess, DescribeBuffer(data.data(), data.size(), All(), out));
	CHECK_EQ(std::size_t(1), out.pages.size());
	if (1 != out.pages.size())
		return;
	const Page& page = out.pages[0];
	CHECK_EQ(32u, page.width);
	CHECK_EQ(64u, page.height);
	if (page.rgb.size() == 32u * 64u * 3u)
	{
		CHECK(page.rgb[3 * (32 * 32 + 2)] < 10);
		CHECK(page.rgb[3 * (32 * 32 + 32 - 3)] > 245);
	}
}

#ifdef DJVU_WORKER_HAS_JPEG
//! a JPEG of a w x h grey page, black upper half, white lower half (libjpeg, in memory)
std::string BlackOverWhiteJpeg(unsigned int width, unsigned int height)
{
	jpeg_compress_struct compress{};
	jpeg_error_mgr errors{};
	compress.err = jpeg_std_error(&errors);
	jpeg_create_compress(&compress);
	unsigned char* buffer = nullptr;
	unsigned long size = 0;
	jpeg_mem_dest(&compress, &buffer, &size);
	compress.image_width = width;
	compress.image_height = height;
	compress.input_components = 1;
	compress.in_color_space = JCS_GRAYSCALE;
	jpeg_set_defaults(&compress);
	jpeg_set_quality(&compress, 95, TRUE);
	jpeg_start_compress(&compress, TRUE);
	std::vector<unsigned char> row(width);
	while (compress.next_scanline < height)
	{
		std::memset(row.data(), compress.next_scanline < height / 2 ? 0 : 255, row.size());
		JSAMPROW rows[1] = { row.data() };
		jpeg_write_scanlines(&compress, rows, 1);
	}
	jpeg_finish_compress(&compress);
	std::string jpeg(reinterpret_cast<const char*>(buffer), size);
	jpeg_destroy_compress(&compress);
	std::free(buffer);
	return jpeg;
}

std::string Be32(std::size_t value)
{
	return { char(value >> 24 & 0xFF), char(value >> 16 & 0xFF), char(value >> 8 & 0xFF), char(value & 0xFF) };
}

//! an IFF chunk: id, big-endian size, data, padded to an even length
std::string Chunk(const char* id, const std::string& data)
{
	return id + Be32(data.size()) + data + (data.size() % 2 ? std::string(1, '\0') : std::string());
}

// a page whose image is a JPEG background (BGjp, as some scanners write): DjVuLibre's JPEG decoder (NEED_JPEG_DECODER,
// libjpeg-turbo) renders it; without the decoder the page came out blank
void JpegBackgroundDecodes()
{
	const unsigned int width = 64, height = 32;
	std::string info;
	info += char(width >> 8); info += char(width & 0xFF);
	info += char(height >> 8); info += char(height & 0xFF);
	info += char(26); info += char(0);		// version 0.26
	info += char(300 & 0xFF); info += char(300 >> 8);		// 300 dpi, little-endian
	info += char(22); info += char(1);		// gamma 2.2, upright
	const std::string form = "DJVU" + Chunk("INFO", info) + Chunk("BGjp", BlackOverWhiteJpeg(width, height));
	const std::string document = "AT&TFORM" + Be32(form.size()) + form;
	Options options;
	options.pages = 1;
	Output out;
	CHECK_EQ(kSuccess, DescribeBuffer(document.data(), document.size(), options, out));
	CHECK_EQ(std::size_t(1), out.pages.size());
	if (1 == out.pages.size())
		CheckPage(out.pages[0], width, height);
}
#endif

void TextLimitKeepsUtf8AndPagesFitTheBox()
{
	const std::string data = Fixture("sample.djvm");
	for (const std::size_t limit : {1u, 15u, 16u, 17u, 18u, 19u, 20u, 21u, 22u, 100u})
	{
		Options options;
		options.text_max = limit;
		Output out;
		CHECK_EQ(kSuccess, DescribeBuffer(data.data(), data.size(), options, out));
		std::size_t cut = std::min(limit, kAllText.size());
		while (cut < kAllText.size() && cut > 0 && (static_cast<unsigned char>(kAllText[cut]) & 0xC0) == 0x80)
			--cut;
		CHECK_EQ(kAllText.substr(0, cut), out.text);
	}
	Options box;
	box.pages = 2;
	box.box_width = 20;
	box.box_height = 16;
	Output fitted;
	CHECK_EQ(kSuccess, DescribeBuffer(data.data(), data.size(), box, fitted));
	CHECK_EQ(std::size_t(2), fitted.pages.size());
	if (2 == fitted.pages.size())
	{
		CheckPage(fitted.pages[0], 20, 10);
		CheckPage(fitted.pages[1], 8, 16);
	}
	box.box_width = 0;		// no limit on the width: the height decides
	box.box_height = 0;
	Output natural;
	CHECK_EQ(kSuccess, DescribeBuffer(data.data(), data.size(), box, natural));
	if (2 == natural.pages.size())
		CheckPage(natural.pages[0], 64, 32);		// never enlarged
	box.pages = 1;
	Output one;
	CHECK_EQ(kSuccess, DescribeBuffer(data.data(), data.size(), box, one));
	CHECK_EQ(std::size_t(1), one.pages.size());
	Options nothing;
	Output none;
	CHECK_EQ(kSuccess, DescribeBuffer(data.data(), data.size(), nothing, none));
	CHECK(Empty(none));
}

void SizeLimit(const fs::path& temp)
{
	const std::string data = Fixture("sample.djvm");
	const fs::path path = temp / "sized.djvm";
	std::ofstream(path, std::ios::binary).write(data.data(), static_cast<std::streamsize>(data.size()));
	Options options = All();
	options.size_max = data.size() - 1;
	Output out;
	CHECK_EQ(kDiscarded, DescribeBuffer(data.data(), data.size(), options, out));
	CHECK_EQ(kDiscarded, DescribeFile(path, options, out));
	CHECK(Empty(out));
	options.size_max = data.size();
	CHECK_EQ(kSuccess, DescribeFile(path, options, out));
}

void RejectsOtherFormatsAndDamagedDocuments(const fs::path& temp)
{
	const std::string data = Fixture("sample.djvm");
	for (const std::string& other : {std::string(), std::string("not a DjVu document"), std::string("%PDF-1.7\n"),
		data.substr(0, 1), data.substr(0, 4)})
	{
		Output out;
		CHECK_EQ(kBadFormat, DescribeBuffer(other.data(), other.size(), All(), out));
		CHECK(Empty(out));
	}
	std::vector<std::string> damaged = {"AT&TFORM", data.substr(0, 12), data.substr(0, 24), data.substr(0, 100),
		data.substr(0, data.size() / 2), data.substr(0, data.size() - 10)};
	for (const std::string& bytes : damaged)
	{
		Output out;
		const int memory = DescribeBuffer(bytes.data(), bytes.size(), All(), out);
		CHECK_EQ(kInvalidData, memory);
		CHECK(Empty(out));
		const fs::path path = temp / "damaged.djvm";
		std::ofstream(path, std::ios::binary | std::ios::trunc).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
		CHECK_EQ(kInvalidData, DescribeFile(path, All(), out));
		CHECK(Empty(out));
	}
	Output missing;
	CHECK_EQ(kFileNotFound, DescribeFile(temp / "missing.djvm", All(), missing));
}

void Arguments()
{
	Options options;
	std::string error;
	CHECK(ParseArguments({"--attribs", "--text", "100", "--pages", "3", "--box", "200x0", "--max-size", "1000", "--timeout", "5"}, options, error));
	CHECK(options.attributes);
	CHECK_EQ(std::uint64_t(100), options.text_max);
	CHECK_EQ(3u, options.pages);
	CHECK_EQ(200u, options.box_width);
	CHECK_EQ(0u, options.box_height);
	CHECK_EQ(std::uint64_t(1000), options.size_max);
	CHECK_EQ(5u, options.timeout_seconds);
	for (const std::vector<std::string>& bad : std::vector<std::vector<std::string>>{{"--text"}, {"--text", "-1"},
		{"--text", "12 "}, {"--pages", "many"}, {"--pages", "10001"}, {"--box", "200"}, {"--box", "100000x1"},
		{"--timeout", "0"}, {"--unknown"}})
	{
		error.clear();
		CHECK(!ParseArguments(bad, options, error));
		CHECK(!error.empty());
	}
}

std::uint32_t U32(const std::string& s, std::size_t at)
{
	std::uint32_t value = 0;
	for (int i = 3; i >= 0; --i)
		value = (value << 8) | static_cast<unsigned char>(s[at + i]);
	return value;
}

void RecordsFollowTheProtocol()
{
	const std::string data = Fixture("sample.djvm");
	Output out;
	CHECK_EQ(kSuccess, DescribeBuffer(data.data(), data.size(), All(), out));
	const std::string records = Records(kSuccess, out);
	std::vector<std::string> tags;
	std::size_t pages = 0;
	std::string text;
	for (std::size_t at = 0; at + 8 <= records.size();)
	{
		const std::string tag = records.substr(at, 4);
		const std::uint32_t size = U32(records, at + 4);
		CHECK(at + 8 + size <= records.size());
		tags.push_back(tag);
		if ("PAGE" == tag)
		{
			++pages;
			CHECK_EQ(std::size_t(12) + std::size_t(U32(records, at + 12)) * U32(records, at + 16) * 3, std::size_t(size));
		}
		if ("TEXT" == tag)
			text = records.substr(at + 8, size);
		at += 8 + size;
	}
	CHECK(!tags.empty() && "DJVW" == tags.front());
	CHECK(!tags.empty() && "DONE" == tags.back());
	CHECK_EQ(kProtocolVersion, U32(records, 8));
	CHECK_EQ(std::size_t(2), pages);
	CHECK_EQ(kAllText, text);
	const std::string failed = Records(kInvalidData, out);
	CHECK_EQ(std::size_t(24), failed.size());		// version and end only: no partial output
	CHECK_EQ(std::uint32_t(kInvalidData), U32(failed, 20));
}

void ConcurrentRequests()
{
	const std::string data = Fixture("sample.djvm");
	std::vector<std::future<bool>> workers;
	for (int i = 0; i < 4; ++i)
	{
		workers.push_back(std::async(std::launch::async, [&]
		{
			for (int n = 0; n < 5; ++n)
			{
				Output out;
				if (kSuccess != DescribeBuffer(data.data(), data.size(), All(), out) || out.text != kAllText || out.pages.size() != 2)
					return false;
			}
			return true;
		}));
	}
	for (auto& worker : workers)
		CHECK(worker.get());
}

} // namespace

int main()
{
	const fs::path temp = TempDir();
	BundledDocumentByPathAndMemory(temp);
	TextAndMetadataThatAreNotUtf8AreCleaned();
	SinglePageAndNoText();
	IndirectDocumentAndMissingComponents(temp);
	ComponentsStayInTheDocumentsFolder(temp);
	SharedMetadataPrecedesPageMetadata();
	RenderHonorsPageRotation();
#ifdef DJVU_WORKER_HAS_JPEG
	JpegBackgroundDecodes();
#else
	std::cout << "no JPEG decoder: JpegBackgroundDecodes skipped" << std::endl;
#endif
	TextLimitKeepsUtf8AndPagesFitTheBox();
	SizeLimit(temp);
	RejectsOtherFormatsAndDamagedDocuments(temp);
	Arguments();
	RecordsFollowTheProtocol();
	ConcurrentRequests();
	std::error_code ec;
	fs::remove_all(temp, ec);
	std::cout << (g_failures ? "FAILED: " : "passed, ") << g_failures << " failed checks" << std::endl;
	return g_failures ? 1 : 0;
}
