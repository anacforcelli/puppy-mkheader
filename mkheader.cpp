/* g++ -Wall mkheader.cpp -o mkheader */

#include <cstring>
#include <fstream>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <vector>
#include <string>

#define FLASH_BLOCK_SIZE (0x1000)

#define RAM_BASE_ADDR  (0x1c010000)
#define RAM_ENTRY_ADDR (0x1c010000)
#define RAM_LIMIT_ADDR (0x1c050000)

#define DIV_ROUND_UP(n,d) (((n) + (d) - 1) / (d))
#define ROUND_UP(x,align) (DIV_ROUND_UP(x,align) * (align))

typedef std::vector<uint8_t> ByteArray;
typedef std::string String;

typedef struct {
	uint32_t nextDesc;
	uint32_t nbAreas;
	uint32_t entry;
	uint32_t bootaddr;
} FlashHeader;

typedef struct {
	uint32_t start;
	uint32_t ptr;
	uint32_t size;
	uint32_t blocks;
} FlashMemArea;

static void ShowUsage(const char *name);
static bool ParseArguments(int argc, char *argv[], String& in, String& out);
static bool DumpInfo(const ByteArray& data, bool silent);
static bool DumpFileInfo(const String &filename, bool silent);
static bool MakeBootable(const String& srcFile, const String& dstFile);
static bool LoadBinaryFile(const String &filename, ByteArray &dst);
static bool SaveBinaryFile(const String &filename, const ByteArray &src);
static uint32_t CRC32(const void* src, const size_t num);
static size_t ReadWord(size_t off, const ByteArray& src, uint32_t& dst);
static size_t ReadHeader(size_t off, const ByteArray& src, FlashHeader& dst);
static size_t ReadMemArea(size_t off, const ByteArray& src, FlashMemArea& dst);
static void AppendWord(const uint32_t src, ByteArray& dst);
static bool AppendBinary(const ByteArray& src, ByteArray& dst);
static bool AppendPadding(size_t total, ByteArray& dst);
static bool AppendCRC32(ByteArray& dst);
static bool AppendHeader(const FlashHeader& src, ByteArray& dst);
static bool AppendMemArea(const FlashMemArea& src, ByteArray& dst);

int main(int argc, char *argv[])
{
	String dstFile, srcFile;
	
	if (!ParseArguments(argc, argv, srcFile, dstFile)) {
		ShowUsage(argv[0]);
		return EXIT_FAILURE;
	}
	if (!MakeBootable(srcFile, dstFile)) {
		return EXIT_FAILURE;
	}
	if (!DumpFileInfo(dstFile, false)) {
		return EXIT_FAILURE;
	}
	return EXIT_SUCCESS;
}

static bool DumpInfo(const ByteArray& data, bool silent)
{
	uint32_t total_size = (uint32_t)data.size();
	size_t num, idx = 0;
	
	if (!silent) ::printf("Output Binary Size = 0x%x\n", total_size);
	
	FlashHeader header;
	
	if ((num = ReadHeader(idx, data, header)) == 0UL) {
		if (!silent) ::fprintf(stderr, "Error: Invalid Header.\n");
		return false;
	}
	idx += num;
	
	if (!silent) ::printf("Header.nextDesc = 0x%x\n", header.nextDesc);
	if (!silent) ::printf("Header.nbAreas = %u\n", header.nbAreas);
	if (!silent) ::printf("Header.entry = 0x%x\n", header.entry);
	if (!silent) ::printf("Header.bootaddr = 0x%x\n", header.bootaddr);
	
	for (uint32_t i = 0; i < header.nbAreas; i++)
	{
		FlashMemArea area;
		
		if ((num = ReadMemArea(idx, data, area)) == 0UL) {
			if (!silent) {
				::fprintf(stderr, "Error: Invalid Memory Area (%u).\n", i);
			}
			return false;
		}
		idx += num;
		if (!silent) ::printf("Area(%u).start = 0x%x\n", i, area.start);
		if (!silent) ::printf("Area(%u).ptr = 0x%x\n", i, area.ptr);
		if (!silent) ::printf("Area(%u).size = %u\n", i, area.size);
		if (!silent) ::printf("Area(%u).blocks = %u\n", i, area.blocks);
		if (!silent) ::printf("Area(%u) end = 0x%x\n", i, area.start+area.size);
	}
	
	uint32_t crc_offset = 16 + 64 * header.nbAreas;
	uint32_t crc = 0;
	
	if (crc_offset > data.size()) {
		if (!silent) ::fprintf(stderr, "Error: Invalid CRC32 Offset.\n");
		return false;
	}
	if (ReadWord(crc_offset, data, crc) == 0UL) {
		if (!silent) ::fprintf(stderr, "Error: Invalid CRC32 Value.\n");
		return false;
	}
	
	uint32_t sum = CRC32(data.data(), crc_offset);
	
	if (!silent) ::printf("Header CRC32 = 0x%x\n", crc);
	if (!silent) ::printf("Calculated CRC32 = 0x%x\n", sum);
	
	if (sum != crc) {
		if (!silent) ::fprintf(stderr, "Error: CRC32 Mismatch.\n");
		return false;
	}
	return true;
}

static bool DumpFileInfo(const String &filename, bool silent)
{
	ByteArray data;
	if (!LoadBinaryFile(filename, data)) {
		return false;
	}
	return DumpInfo(data, silent);
}

static void ShowUsage(const char *name)
{
	::printf("Usage:\n");
	::printf("%s <input file> -o <output file>\n", name);
	::printf("%s -o <output file> <input file>\n", name);
}

static bool ParseArguments(int argc, char *argv[], String& in, String& out)
{
	bool outNext = false;
	
	for (int i = 1; i < argc; i++)
	{
		if (::strcmp(argv[i], "-o") == 0) {
			outNext = true;
		}
		else if (outNext)
		{
			if (out.empty()) {
				out = argv[i];
			}
			else {
				::fprintf(stderr, "Error: Duplicate Output File.\n");
				return false;
			}
			outNext = false;
		}
		else if (in.empty()) {
			in = argv[i];
		}
		else {
			::fprintf(stderr, "Error: Duplicate Input File.\n");
			return false;
		}
	}
	if (in.empty()) {
		::fprintf(stderr, "Error: Missing Input File.\n");
		return false;
	}
	if (out.empty()) {
		::fprintf(stderr, "Error: Missing Output File.\n");
		return false;
	}
	return true;
}

static bool MakeBootable(const String &srcFile, const String& dstFile)
{
	ByteArray src;
	if (!LoadBinaryFile(srcFile, src)) {
		return false;
	}
	FlashHeader header = {
		.nextDesc = 0x0, .nbAreas = 0x1,
		.entry = RAM_ENTRY_ADDR,
		.bootaddr = RAM_BASE_ADDR,
	};
	if (!src.size()) {
		::fprintf(stderr, "Error: Input File Empty.\n");
		return false;
	}
	if ((RAM_BASE_ADDR + src.size()) > RAM_LIMIT_ADDR) {
		::fprintf(stderr, "Error: Input File Too Big.\n");
		return false;
	}
	if (header.entry < RAM_BASE_ADDR || header.entry >= RAM_LIMIT_ADDR) {
		::fprintf(stderr, "Error: Invalid Entry Point Address.\n");
		return false;
	}
	if (DumpInfo(src, true)) {
		::fprintf(stderr, "Error: Input File Already Has Header.\n");
		return false;
	}
	
	uint32_t flashOffset = 16U + 64U * header.nbAreas;
	uint32_t crcOffset = flashOffset;
	flashOffset += 4U;
	flashOffset = ROUND_UP(flashOffset, FLASH_BLOCK_SIZE);
	
	FlashMemArea area = {
		.start = flashOffset,
		.ptr = header.bootaddr,
		.size = (uint32_t)(src.size()),
		.blocks = DIV_ROUND_UP(area.size, FLASH_BLOCK_SIZE),
	};
	
	::printf("Input Binary Size = 0x%x\n", area.size);
	
	flashOffset += area.blocks * FLASH_BLOCK_SIZE;
	header.nextDesc = flashOffset;
	
	ByteArray dst;
	if (!AppendHeader(header, dst)) {
		return false;
	}
	if (!AppendMemArea(area, dst)) {
		return false;
	}
	if (!AppendPadding(crcOffset, dst)) {
		return false;
	}
	if (!AppendCRC32(dst)) {
		return false;
	}
	if (!AppendPadding(area.start, dst)) {
		return false;
	}
	if (!AppendBinary(src, dst)) {
		return false;
	}
	if (!AppendPadding(flashOffset, dst)) {
		return false;
	}
	if (!SaveBinaryFile(dstFile, dst)) {
		return false;
	}
	return true;
}

static size_t ReadWord(size_t off, const ByteArray& src, uint32_t& dst)
{
	if ((off + 4UL) > src.size()) {
		return 0UL;
	}
	dst  = ((uint32_t)(src[off++]));
	dst |= ((uint32_t)(src[off++])) << 8;
	dst |= ((uint32_t)(src[off++])) << 16;
	dst |= ((uint32_t)(src[off++])) << 24;
	return 4UL;
}

static size_t ReadHeader(size_t off, const ByteArray& src, FlashHeader& dst)
{
	if ((off + 16UL) > src.size()) {
		return 0UL;
	}
	off += ReadWord(off, src, dst.nextDesc);
	off += ReadWord(off, src, dst.nbAreas);
	off += ReadWord(off, src, dst.entry);
	off += ReadWord(off, src, dst.bootaddr);
	return 16UL;
}

static size_t ReadMemArea(size_t off, const ByteArray& src, FlashMemArea& dst)
{
	if ((off + 16UL) > src.size()) {
		return 0UL;
	}
	off += ReadWord(off, src, dst.start);
	off += ReadWord(off, src, dst.ptr);
	off += ReadWord(off, src, dst.size);
	off += ReadWord(off, src, dst.blocks);
	return 16UL;
}

static uint32_t CRC32(const void* src, const size_t num)
{
	uint8_t *buffer = (uint8_t*)(src);
	uint32_t dst = 0xFFFFFFFF;
	
	for (size_t i = 0U; i < num; i++)
	{
		dst = dst ^ buffer[i];
		for (int bit = 0; bit < 8; bit++)
		{
			if (dst & 0x1 == 0x1) {
				dst = (dst >> 1) ^ 0xEDB88320;
			}
			else {
				dst = (dst >> 1);
			}
		}
	}
	return ~dst;
}

static void AppendWord(const uint32_t src, ByteArray& dst)
{
	uint8_t tmp[4];
	tmp[0] = (uint8_t)(src);
	tmp[1] = (uint8_t)(src >> 8);
	tmp[2] = (uint8_t)(src >> 16);
	tmp[3] = (uint8_t)(src >> 24);
	dst.insert(dst.end(), tmp, tmp + 4UL);
}

static bool AppendCRC32(ByteArray& dst)
{
	try {
		uint32_t sum = CRC32(dst.data(), dst.size());
		AppendWord(sum, dst);
		return true;
	}
	catch (const std::exception& ex) {
		::fprintf(stderr, "Error: AppendCRC32() %s\n", ex.what());
		return false;
	}
}

static bool AppendBinary(const ByteArray& src, ByteArray& dst)
{
	try {
		dst.insert(dst.end(), src.begin(), src.end());
		return true;
	}
	catch (const std::exception& ex) {
		::fprintf(stderr, "Error: AppendBinary() %s\n", ex.what());
		return false;
	}
}

static bool AppendPadding(size_t total, ByteArray& dst)
{
	try {
		if (total > dst.size()) {
			dst.insert(dst.end(), total - dst.size(), 0x0);
		}
		return true;
	}
	catch (const std::exception& ex) {
		::fprintf(stderr, "Error: AppendPadding() %s\n", ex.what());
		return false;
	}
}

static bool AppendHeader(const FlashHeader& src, ByteArray& dst)
{
	try {
		ByteArray tmp;
		AppendWord(src.nextDesc, tmp);
		AppendWord(src.nbAreas, tmp);
		AppendWord(src.entry, tmp);
		AppendWord(src.bootaddr, tmp);
		dst.insert(dst.end(), tmp.begin(), tmp.end());
		return true;
	}
	catch (const std::exception& ex) {
		::fprintf(stderr, "Error: AppendHeader() %s\n", ex.what());
		return false;
	}
}

static bool AppendMemArea(const FlashMemArea& src, ByteArray& dst)
{
	try {
		ByteArray tmp;
		AppendWord(src.start, tmp);
		AppendWord(src.ptr, tmp);
		AppendWord(src.size, tmp);
		AppendWord(src.blocks, tmp);
		dst.insert(dst.end(), tmp.begin(), tmp.end());
		return true;
	}
	catch (const std::exception& ex) {
		::fprintf(stderr, "Error: AppendMemArea() %s\n", ex.what());
		return false;
	}
}

static bool LoadBinaryFile(const String &filename, ByteArray &dst)
{
	try {
		std::ifstream file;
		file.exceptions(std::ifstream::failbit | std::ifstream::badbit);
		file.open(filename, std::ios::binary | std::ios::ate);
		auto size = file.tellg();
		if (size) {
			dst.resize(size);
			file.seekg(0, std::ios::beg);
			file.read((char*)(dst.data()), size);
		}
		else {
			dst.clear();
		}
		file.close();
		return true;
	}
	catch (const std::exception& ex) {
		::fprintf(stderr, "Error: LoadBinaryFile() %s\n", ex.what());
		dst.clear();
		return false;
	}
}

static bool SaveBinaryFile(const String &filename, const ByteArray &src)
{
	try {
		std::ofstream file;
		file.exceptions(std::ofstream::failbit | std::ofstream::badbit);
		file.open(filename, std::ios::binary);
		file.write((char*)(src.data()), src.size());
		file.close();
		return true;
	}
	catch (const std::exception& ex) {
		::fprintf(stderr, "Error: SaveBinaryFile() %s\n", ex.what());
		return false;
	}
}

