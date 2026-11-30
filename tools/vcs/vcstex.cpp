// vcstex: build the 3DS texture image (models/txd.img + txd.dir) on the host.
//
// On first boot the 3DS build converts every TXD in models/gta3.img to its
// native format (ETC1, or ETC1A4 with alpha) and writes models/txd.img. That
// takes a long time on the console and uses its low-quality ETC1 setting.
// This tool writes the same file on the host instead:
//
//   vcstex <models dir> [--quality low|medium|high] [--keep-txds] [--jobs N]
//          [--extra REGEX]
//
// It reads gta3.img/.dir, converts each TXD to PLATFORM_3DS textures exactly
// as librw's c3d backend lays them out (texCompress/etc1_common in
// common/librw/src/3ds), and writes txd.img/txd.dir next to it, plus
// ../DATA/CAPS.DAT so the game accepts the image instead of regenerating it.
// Unless --keep-txds is given, gta3.img/.dir are then rewritten without the
// converted TXDs (the game reads txd.img first, so they are never used).
//
// --extra REGEX moves the TXDs whose name (without .txd) matches, ignoring
// case, into txdx.img/txdx.dir instead. reVCS mounts txdx.img after txd.img,
// so texture sets that still change between test builds go there and
// txd.img stays byte-identical. txdx.img is written even when empty, so an
// old one on the SD card never shadows a newer txd.img.
//
// Build: c++ -O2 -std=c++17 -pthread tools/vcs/vcstex.cpp \
//            common/librw/src/3ds/tex/rg_etc1.cpp -o vcstex

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include <regex>

#include "../../common/librw/src/3ds/tex/rg_etc1.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;

static const u32 SECTOR = 2048;
static const u32 ID_STRUCT = 1, ID_EXTENSION = 3, ID_TEXTURENATIVE = 0x15, ID_TEXDICTIONARY = 0x16;
static const u32 PLATFORM_D3D8 = 8, PLATFORM_D3D9 = 9, PLATFORM_3DS = 13;
// rw::version 0x36003, build 0xFFFF, packed the way librw's writeChunkHeader does
static const u32 RW_LIBRARY_ID = ((0x36003 - 0x30000 & 0x3FF00) << 14) | ((0x36003 & 0x3F) << 16) | 0xFFFF;
// Raster format bits
static const u32 C1555 = 0x100, C565 = 0x200, C4444 = 0x300, LUM8 = 0x400, C8888 = 0x500, C888 = 0x600,
	C555 = 0xA00, PAL8 = 0x2000, PAL4 = 0x4000;

static rg_etc1::etc1_pack_params gParams;

struct DirEntry { u32 offset, size; char name[24]; };

struct Image {
	int w = 0, h = 0;
	std::vector<u8> rgba;	// top row first, R,G,B,A
};

static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u16 rd16(const u8 *p) { return p[0] | p[1] << 8; }
static void put32(std::vector<u8> &v, u32 x) { for (int i = 0; i < 4; i++) v.push_back(x >> (8 * i)); }
static void put16(std::vector<u8> &v, u16 x) { v.push_back(x); v.push_back(x >> 8); }
static void chunk(std::vector<u8> &v, u32 id, u32 size) { put32(v, id); put32(v, size); put32(v, RW_LIBRARY_ID); }

static u8 x5(u32 v) { return (v << 3) | (v >> 2); }
static u8 x6(u32 v) { return (v << 2) | (v >> 4); }
static u8 x4(u32 v) { return v * 17; }

static void decode565(u16 c, u8 *o) { o[0] = x5(c >> 11 & 31); o[1] = x6(c >> 5 & 63); o[2] = x5(c & 31); }

// DXT1/3/5 block decode into the image at (bx, by)
static void decodeDxt(const u8 *src, int type, Image &img)
{
	int bw = (img.w + 3) / 4, bh = (img.h + 3) / 4;
	int bsize = type == 1 ? 8 : 16;
	for (int by = 0; by < bh; by++)
		for (int bx = 0; bx < bw; bx++) {
			const u8 *b = src + (by * bw + bx) * bsize;
			u8 alpha[16];
			for (int i = 0; i < 16; i++) alpha[i] = 255;
			if (type == 3) {
				for (int i = 0; i < 16; i++) alpha[i] = x4(b[i / 2] >> (4 * (i & 1)) & 15);
				b += 8;
			} else if (type == 5) {
				u8 a[8]; a[0] = b[0]; a[1] = b[1];
				if (a[0] > a[1]) for (int i = 1; i < 7; i++) a[i + 1] = ((7 - i) * a[0] + i * a[1]) / 7;
				else { for (int i = 1; i < 5; i++) a[i + 1] = ((5 - i) * a[0] + i * a[1]) / 5; a[6] = 0; a[7] = 255; }
				uint64_t bits = 0; for (int i = 0; i < 6; i++) bits |= (uint64_t)b[2 + i] << (8 * i);
				for (int i = 0; i < 16; i++) alpha[i] = a[bits >> (3 * i) & 7];
				b += 8;
			}
			u16 c0 = rd16(b), c1 = rd16(b + 2);
			u8 pal[4][4];
			decode565(c0, pal[0]); decode565(c1, pal[1]);
			pal[0][3] = pal[1][3] = pal[2][3] = 255; pal[3][3] = 255;
			if (c0 > c1 || type != 1) {
				for (int k = 0; k < 3; k++) {
					pal[2][k] = (2 * pal[0][k] + pal[1][k]) / 3;
					pal[3][k] = (pal[0][k] + 2 * pal[1][k]) / 3;
				}
			} else {
				for (int k = 0; k < 3; k++) { pal[2][k] = (pal[0][k] + pal[1][k]) / 2; pal[3][k] = 0; }
				pal[3][3] = 0;
			}
			u32 idx = rd32(b + 4);
			for (int i = 0; i < 16; i++) {
				int x = bx * 4 + (i & 3), y = by * 4 + i / 4;
				if (x >= img.w || y >= img.h) continue;
				u8 *o = &img.rgba[(y * img.w + x) * 4];
				const u8 *c = pal[idx >> (2 * i) & 3];
				o[0] = c[0]; o[1] = c[1]; o[2] = c[2];
				o[3] = type == 1 ? c[3] : alpha[i];
			}
		}
}

struct SrcTex {
	u32 filterAddressing;
	u8 name[32], mask[32];
	Image img;
};

// Parse one D3D8/D3D9 texture native struct (top mip level only).
static bool readD3dTexture(const u8 *s, u32 len, SrcTex &t, std::string &err)
{
	if (len < 92) { err = "short texture"; return false; }
	u32 platform = rd32(s);
	if (platform != PLATFORM_D3D8 && platform != PLATFORM_D3D9) { err = "platform " + std::to_string(platform); return false; }
	t.filterAddressing = rd32(s + 4);
	memcpy(t.name, s + 8, 32);
	memcpy(t.mask, s + 40, 32);
	u32 format = rd32(s + 72);
	u32 d3dfmt = rd32(s + 76);	// d3d8: hasAlpha, d3d9: D3DFORMAT
	int w = rd16(s + 80), h = rd16(s + 82);
	int depth = s[84];
	int dxt = 0;
	if (platform == PLATFORM_D3D8) dxt = s[87];
	else if (s[87] & 8) {
		if (d3dfmt == 0x31545844) dxt = 1;
		else if (d3dfmt == 0x33545844) dxt = 3;
		else if (d3dfmt == 0x35545844) dxt = 5;
		else { err = "d3d9 compressed format"; return false; }
	}
	const u8 *p = s + 88;
	const u8 *end = s + len;
	u8 palette[256 * 4];
	// librw's d3d rasters keep PAL4 as 32 palette entries and 8-bit indices
	int palSize = format & PAL8 ? 256 : format & PAL4 ? 32 : 0;
	if (palSize) {
		if (p + palSize * 4 > end) { err = "short palette"; return false; }
		memcpy(palette, p, palSize * 4);	// stored R,G,B,A
		p += palSize * 4;
	}
	if (p + 4 > end) { err = "short level"; return false; }
	u32 size = rd32(p); p += 4;
	if (p + size > end) { err = "short pixels"; return false; }
	t.img.w = w; t.img.h = h;
	t.img.rgba.assign((size_t)w * h * 4, 255);
	if (dxt) {
		if (dxt != 1 && dxt != 3 && dxt != 5) { err = "dxt" + std::to_string(dxt); return false; }
		decodeDxt(p, dxt, t.img);
		return true;
	}
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			u8 *o = &t.img.rgba[(y * w + x) * 4];
			int i = y * w + x;
			if (palSize) {
				memcpy(o, &palette[(p[i] & (palSize - 1)) * 4], 4);
				continue;
			}
			switch (format & 0xF00) {
			case C8888: case C888: {
				const u8 *q = p + i * 4;	// B,G,R,A (X for C888)
				o[0] = q[2]; o[1] = q[1]; o[2] = q[0];
				o[3] = (format & 0xF00) == C8888 ? q[3] : 255;
				break;
			}
			case C1555: { u16 c = rd16(p + i * 2); o[0] = x5(c >> 10 & 31); o[1] = x5(c >> 5 & 31); o[2] = x5(c & 31); o[3] = c & 0x8000 ? 255 : 0; break; }
			case C555: { u16 c = rd16(p + i * 2); o[0] = x5(c >> 10 & 31); o[1] = x5(c >> 5 & 31); o[2] = x5(c & 31); break; }
			case C565: decode565(rd16(p + i * 2), o); break;
			case C4444: { u16 c = rd16(p + i * 2); o[0] = x4(c >> 8 & 15); o[1] = x4(c >> 4 & 15); o[2] = x4(c & 15); o[3] = x4(c >> 12); break; }
			case LUM8: o[0] = o[1] = o[2] = p[i]; break;
			default: err = "raster format " + std::to_string(format); return false;
			}
		}
	(void)depth;
	return true;
}

// Same block packing as rw::c3d::etc1_common: one 8x8 tile, four 4x4
// sub-blocks, rows taken bottom-up, optional 4-bit alpha block first.
static void etcTile(const u8 *src, u8 *&dst, int stride, bool alpha, uint64_t &sqErr)
{
	for (int j = 0; j < 8; j += 4)
		for (int i = 0; i < 8; i += 4) {
			u8 in_block[64];
			u8 out_block[8];
			u8 out_alpha[8] = {0, 0, 0, 0, 0, 0, 0, 0};
			for (int y = 0; y < 4; ++y)
				for (int x = 0; x < 4; ++x) {
					const u8 *pix = src + ((7 - (j + y)) * stride) + ((i + x) * 4);
					in_block[y * 16 + x * 4 + 0] = pix[0];
					in_block[y * 16 + x * 4 + 1] = pix[1];
					in_block[y * 16 + x * 4 + 2] = pix[2];
					in_block[y * 16 + x * 4 + 3] = 0xFF;
					if (alpha) {
						u32 a4 = (1 << 4) * pix[3] / 256;
						if (y & 1) out_alpha[2 * x + y / 2] |= (a4 << 4);
						else out_alpha[2 * x + y / 2] |= (a4 << 0);
					}
				}
			rg_etc1::etc1_pack_params params = gParams;
			sqErr += rg_etc1::pack_etc1_block(out_block, reinterpret_cast<unsigned int *>(in_block), params);
			if (alpha) for (int k = 0; k < 8; ++k) *dst++ = out_alpha[k];
			for (int k = 0; k < 8; k++) *dst++ = out_block[8 - k - 1];
		}
}

static bool hasAlpha(const Image &img)
{
	for (size_t i = 3; i < img.rgba.size(); i += 4)
		if (img.rgba[i] != 255) return true;
	return false;
}

// Image::upscale(8) equivalent for tiny textures: repeat pixels up to 8.
static void upscaleTo8(Image &img)
{
	if (img.w >= 8 && img.h >= 8) return;
	int nw = img.w < 8 ? 8 : img.w, nh = img.h < 8 ? 8 : img.h;
	std::vector<u8> n((size_t)nw * nh * 4);
	for (int y = 0; y < nh; y++)
		for (int x = 0; x < nw; x++)
			memcpy(&n[(y * nw + x) * 4], &img.rgba[((y % img.h) * img.w + (x % img.w)) * 4], 4);
	img.w = nw; img.h = nh; img.rgba.swap(n);
}

static bool isPow2(int v) { return v && !(v & (v - 1)); }

// Write one PLATFORM_3DS TEXTURENATIVE chunk (see c3d::writeNativeTexture).
static bool writeC3dTexture(SrcTex &t, std::vector<u8> &out, std::string &err, uint64_t &sqErr, uint64_t &pixels)
{
	upscaleTo8(t.img);
	int w = t.img.w, h = t.img.h;
	if (!isPow2(w) || !isPow2(h) || w > 1024 || h > 1024) { err = "size " + std::to_string(w) + "x" + std::to_string(h); return false; }
	bool alpha = hasAlpha(t.img);
	u32 total = (u32)w * h * (alpha ? 8 : 4) / 8;
	std::vector<u8> data(total);
	u8 *dst = data.data();
	int stride = w * 4;
	for (int y = h - 8; y >= 0; y -= 8)
		for (int x = 0; x < w; x += 8)
			etcTile(&t.img.rgba[(size_t)y * stride + x * 4], dst, stride, alpha, sqErr);
	pixels += (uint64_t)w * h;
	if (dst != data.data() + total) { err = "etc size"; return false; }

	u32 structSize = 100 + total;
	chunk(out, ID_TEXTURENATIVE, 12 + structSize + 12);
	chunk(out, ID_STRUCT, structSize);
	put32(out, PLATFORM_3DS);
	put32(out, t.filterAddressing);
	out.insert(out.end(), t.name, t.name + 32);
	out.insert(out.end(), t.mask, t.mask + 32);
	put32(out, alpha ? C8888 : C888);	// raster->format (type bits are not stored)
	put32(out, w);
	put32(out, h);
	put32(out, 32);	// allocateETC sets depth 32
	put32(out, 1);	// numLevels
	put32(out, (alpha ? 1 : 0) | 2);	// hasAlpha | isCompressed
	put32(out, total);
	out.insert(out.end(), data.begin(), data.end());
	chunk(out, ID_EXTENSION, 0);
	return true;
}

struct Job {
	DirEntry entry;
	std::vector<u8> src;
	std::vector<u8> out;
	std::string err;
	int textures = 0;
	bool ok = false, native = false;
	uint64_t sqErr = 0, pixels = 0;
};

static void convertTxd(Job &job)
{
	const std::vector<u8> &b = job.src;
	if (b.size() < 28 || rd32(&b[0]) != ID_TEXDICTIONARY || rd32(&b[12]) != ID_STRUCT) { job.err = "not a TXD"; return; }
	u32 count = rd16(&b[24]);
	size_t p = 28;
	// Already PLATFORM_3DS (for example from a console-built txd.img): copy as is.
	if (count && p + 28 <= b.size() && rd32(&b[p + 24]) == PLATFORM_3DS) {
		size_t len = 12 + (size_t)rd32(&b[4]);
		if (len > b.size()) { job.err = "truncated TXD"; return; }
		job.out.assign(b.begin(), b.begin() + len);
		job.out.resize((len + SECTOR - 1) / SECTOR * SECTOR, 0);
		job.textures = count;
		job.native = job.ok = true;
		return;
	}
	std::vector<u8> body;
	for (u32 i = 0; i < count; i++) {
		if (p + 24 > b.size() || rd32(&b[p]) != ID_TEXTURENATIVE) { job.err = "missing TEXTURENATIVE"; return; }
		u32 csz = rd32(&b[p + 4]);
		if (p + 12 + csz > b.size() || rd32(&b[p + 12]) != ID_STRUCT) { job.err = "bad texture chunk"; return; }
		u32 ssz = rd32(&b[p + 16]);
		SrcTex t;
		if (!readD3dTexture(&b[p + 24], ssz, t, job.err)) return;
		if (!writeC3dTexture(t, body, job.err, job.sqErr, job.pixels)) {
			job.err = std::string((char *)t.name, strnlen((char *)t.name, 32)) + ": " + job.err;
			return;
		}
		p += 12 + csz;
	}
	std::vector<u8> &o = job.out;
	chunk(o, ID_TEXDICTIONARY, 12 + 4 + body.size() + 12);
	chunk(o, ID_STRUCT, 4);
	put16(o, count);
	put16(o, 0);
	o.insert(o.end(), body.begin(), body.end());
	chunk(o, ID_EXTENSION, 0);
	o.resize((o.size() + SECTOR - 1) / SECTOR * SECTOR, 0);
	job.textures = count;
	job.ok = true;
}

static std::vector<DirEntry> readDir(const std::string &path)
{
	std::vector<DirEntry> v;
	FILE *f = fopen(path.c_str(), "rb");
	if (!f) { perror(path.c_str()); exit(1); }
	DirEntry e;
	while (fread(&e, 32, 1, f) == 1) { e.name[23] = 0; v.push_back(e); }
	fclose(f);
	return v;
}

static bool endsWithTxd(const char *n)
{
	size_t l = strlen(n);
	return l > 4 && strcasecmp(n + l - 4, ".txd") == 0;
}

static void readEntry(FILE *f, const DirEntry &e, std::vector<u8> &buf)
{
	buf.resize((size_t)e.size * SECTOR);
	fseeko(f, (off_t)e.offset * SECTOR, SEEK_SET);
	if (fread(buf.data(), 1, buf.size(), f) != buf.size()) { fprintf(stderr, "short read %s\n", e.name); exit(1); }
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: vcstex <models dir> [--quality low|medium|high] [--keep-txds] [--jobs N] [--extra REGEX]\n");
		return 1;
	}
	std::string dir = argv[1];
	bool keep = false, haveExtra = false;
	std::regex extraRe;
	int jobs = (int)std::thread::hardware_concurrency();
	gParams.clear();
	gParams.m_quality = rg_etc1::cMediumQuality;
	for (int i = 2; i < argc; i++) {
		std::string a = argv[i];
		if (a == "--keep-txds") keep = true;
		else if (a == "--extra" && i + 1 < argc) { extraRe = std::regex(argv[++i], std::regex::icase); haveExtra = true; }
		else if (a == "--jobs" && i + 1 < argc) jobs = atoi(argv[++i]);
		else if (a == "--quality" && i + 1 < argc) {
			std::string q = argv[++i];
			gParams.m_quality = q == "low" ? rg_etc1::cLowQuality : q == "high" ? rg_etc1::cHighQuality : rg_etc1::cMediumQuality;
		} else { fprintf(stderr, "unknown option %s\n", a.c_str()); return 1; }
	}
	if (jobs < 1) jobs = 1;
	rg_etc1::pack_etc1_block_init();

	std::vector<DirEntry> entries = readDir(dir + "/gta3.dir");
	FILE *img = fopen((dir + "/gta3.img").c_str(), "rb");
	if (!img) { perror("gta3.img"); return 1; }

	// generic.txd is skipped by CreateTxdImageForVideoCard and stays in gta3.img.
	std::vector<Job> work;
	for (const DirEntry &e : entries)
		if (endsWithTxd(e.name) && strcasecmp(e.name, "generic.txd") != 0) {
			work.emplace_back();
			work.back().entry = e;
			readEntry(img, e, work.back().src);
		}

	std::atomic<size_t> next(0), done(0);
	std::vector<std::thread> threads;
	for (int t = 0; t < jobs; t++)
		threads.emplace_back([&]() {
			for (size_t i; (i = next++) < work.size();) {
				convertTxd(work[i]);
				std::vector<u8>().swap(work[i].src);
				size_t d = ++done;
				if (d % 200 == 0) fprintf(stderr, "  %zu/%zu TXDs\n", d, work.size());
			}
		});
	for (auto &t : threads) t.join();

	size_t failed = 0, textures = 0, native = 0;
	uint64_t sqErr = 0, pixels = 0;
	for (Job &j : work)
		if (!j.ok) { fprintf(stderr, "FAIL %s: %s\n", j.entry.name, j.err.c_str()); failed++; }
		else { textures += j.textures; native += j.native; sqErr += j.sqErr; pixels += j.pixels; }
	if (failed) { fprintf(stderr, "%zu TXDs failed; nothing written\n", failed); return 1; }

	// txd.img / txd.dir (and txdx.img / txdx.dir with --extra), in the order
	// the TXDs appear in gta3.dir
	struct ImgOut { std::string base; FILE *img, *dir; u32 sector; uint64_t bytes; size_t count; };
	ImgOut outs[2] = { { "txd", nullptr, nullptr, 0, 0, 0 }, { "txdx", nullptr, nullptr, 0, 0, 0 } };
	int numOuts = haveExtra ? 2 : 1;
	for (int k = 0; k < numOuts; k++) {
		outs[k].img = fopen((dir + "/" + outs[k].base + ".img.tmp").c_str(), "wb");
		outs[k].dir = fopen((dir + "/" + outs[k].base + ".dir.tmp").c_str(), "wb");
		if (!outs[k].img || !outs[k].dir) { perror(outs[k].base.c_str()); return 1; }
	}
	uint64_t srcBytes = 0, outBytes = 0;
	for (Job &j : work) {
		std::string base(j.entry.name, strlen(j.entry.name) - 4);
		ImgOut &o = outs[haveExtra && std::regex_search(base, extraRe) ? 1 : 0];
		DirEntry e;
		memset(&e, 0, sizeof(e));
		e.offset = o.sector;
		e.size = (u32)(j.out.size() / SECTOR);
		strncpy(e.name, j.entry.name, sizeof(e.name) - 1);
		fwrite(j.out.data(), 1, j.out.size(), o.img);
		fwrite(&e, 32, 1, o.dir);
		o.sector += e.size;
		o.bytes += j.out.size();
		o.count++;
		srcBytes += (uint64_t)j.entry.size * SECTOR;
		outBytes += j.out.size();
	}
	if (haveExtra && outs[1].count == 0) {
		// keep an empty txdx.img a valid one-sector image
		static const u8 zero[SECTOR] = {0};
		fwrite(zero, 1, SECTOR, outs[1].img);
	}
	for (int k = 0; k < numOuts; k++) { fclose(outs[k].img); fclose(outs[k].dir); }

	if (!keep) {
		// gta3.img without the converted TXDs
		std::string ni = dir + "/gta3.img.tmp", nd = dir + "/gta3.dir.tmp";
		FILE *gi = fopen(ni.c_str(), "wb"), *gd = fopen(nd.c_str(), "wb");
		if (!gi || !gd) { perror("gta3.img.tmp"); return 1; }
		u32 s = 0;
		std::vector<u8> buf;
		for (const DirEntry &e : entries) {
			if (endsWithTxd(e.name) && strcasecmp(e.name, "generic.txd") != 0) continue;
			readEntry(img, e, buf);
			DirEntry n = e;
			n.offset = s;
			fwrite(buf.data(), 1, buf.size(), gi);
			fwrite(&n, 32, 1, gd);
			s += e.size;
		}
		fclose(gi); fclose(gd);
		fclose(img);
		rename(ni.c_str(), (dir + "/gta3.img").c_str());
		rename(nd.c_str(), (dir + "/gta3.dir").c_str());
		fprintf(stderr, "gta3.img now %.1f MB\n", s * (double)SECTOR / 1e6);
	} else fclose(img);
	for (int k = 0; k < numOuts; k++) {
		rename((dir + "/" + outs[k].base + ".img.tmp").c_str(), (dir + "/" + outs[k].base + ".img").c_str());
		rename((dir + "/" + outs[k].base + ".dir.tmp").c_str(), (dir + "/" + outs[k].base + ".dir").c_str());
	}

	// DATA/CAPS.DAT: CAPSVERSION 0, rw::platform PLATFORM_3DS, subplatform 0, no DXT
	std::string caps = dir + "/../DATA/CAPS.DAT";
	FILE *cf = fopen(caps.c_str(), "wb");
	if (!cf) { perror(caps.c_str()); return 1; }
	u32 c[4] = {0, PLATFORM_3DS, 0, 0};
	fwrite(c, 4, 4, cf);
	fclose(cf);

	fprintf(stderr, "%zu TXDs (%zu already 3DS format), %zu textures: %.1f MB -> %.1f MB\n",
	        work.size(), native, textures, srcBytes / 1e6, outBytes / 1e6);
	for (int k = 0; k < numOuts; k++)
		fprintf(stderr, "%s.img: %zu TXDs, %.1f MB\n", outs[k].base.c_str(), outs[k].count, outs[k].bytes / 1e6);
	if (pixels) {
		double mse = (double)sqErr / (pixels * 3.0);
		fprintf(stderr, "ETC1 colour error: RMSE %.2f, PSNR %.1f dB\n", sqrt(mse), mse > 0 ? 10 * log10(255.0 * 255.0 / mse) : 99.0);
	}
	return 0;
}
