// vcsdump: write GTA Vice City Stories (PS2) game tables in reVC text formats.
//
// Uses aap's storiesconv (librwgta/tools/storiesconv, built with -DVCS and its
// own main() renamed to storiesconv_main) to parse the relocatable GAME.DTZ
// resource image.  storiesconv only runs as a 32-bit program, so this is
// built for wasm32-wasip1 by scripts/tools/build-vcs-converter.sh.
//
// usage: vcsdump game.dat <what>
//   what: ide | ipl | 2dfx | zones | cull | pedstats | paths | txd | vehicles
//         | waterpro | markers
// Output goes to stdout (txd writes the embedded *.txd files to the cwd).
//
//        vcsdump game.dat img GTA3PS2.IMG <first id>
// converts every streamed resource from <first id> on into the cwd: models
// to <name>.dff, texture lists to <name>.txd, collision and animation
// resources to raw <name>.col.lvz / <name>.ifp.lvz.  storiesconv's panic()
// exits on a bad resource, so the id being converted is written to
// img.progress first; the caller restarts after it.
#include "storiesconv.h"
#include "leedsgta.h"
#include "streamworld.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace rw;

extern ResourceImage *gamedata;
extern int32 atmOffset;
extern char *argv0;

void assignModelNames(void);
void writeAllModelInfo(void);
void dump2dfx(void);
void dumpInstances(CPool_entity *pool);
void dumpZones(void);
void dumpCullZones(void);
void dumpPedStats(void);
void dumpPathNodeCoors(void);
void dumpTxdStore(void);
void dumpVehicleData(void);
void writeWaterpro(void);
void extractMarkers(void);
Clump *LoadAny(sChunkHeader &header, uint8 *data, const char *name);
TexDictionary *convertTXD(RslTexList *txd);

static int fail(const char *msg, const char *arg);

static void
safeName(char *dst, const char *src, const char *fallback, int id)
{
	int n = 0;
	if(src)
		for(; src[n] && n < 40; n++){
			char c = src[n];
			dst[n] = (c == '/' || c == '\\' || c == ':' || c < ' ') ? '_' : c;
		}
	if(n == 0 || (src && strcmp(src, "null") == 0))
		n = sprintf(dst, "%s_%d", fallback, id);
	dst[n] = 0;
}

static int
convertImage(const char *imgPath, int firstId)
{
	CStreaming *st = gamedata->streaming_Inst;
	FILE *img = fopen(imgPath, "rb");
	if(img == nil)
		return fail("can't open", imgPath);
	const int txdOffset = st->GetTxdOffset(), colOffset = st->GetColOffset();
	const int ifpOffset = st->GetIfpOffset(), num = st->GetNumStreamInfo();
	fprintf(stderr, "vcsdump: %d stream infos (txd %d col %d ifp %d), %d model infos\n",
		num, txdOffset, colOffset, ifpOffset, gamedata->numModelInfos);
	uint8 *buf = nil;
	int bufSize = 0, converted = 0, skipped = 0;
	for(int id = firstId; id < num; id++){
		CStreamingInfo *si = &st->ms_aInfoForModel[id];
		if(si->cdSize <= 0)
			continue;
		FILE *prog = fopen("img.progress", "w");
		if(prog){ fprintf(prog, "%d\n", id); fclose(prog); }
		const int size = si->cdSize * 2048;
		if(size > bufSize){
			free(buf);
			buf = (uint8*)malloc(size);
			bufSize = size;
		}
		fseek(img, (long)si->cdPosn * 2048, SEEK_SET);
		if(fread(buf, 1, size, img) != (size_t)size){
			fprintf(stderr, "vcsdump: short read for id %d\n", id);
			skipped++;
			continue;
		}
		sChunkHeader header;
		memcpy(&header, buf, sizeof(header));
		uint8 *data = (uint8*)malloc(header.fileSize);
		memcpy(data, buf + sizeof(header), header.fileSize - sizeof(header));
		cRelocatableChunk(header.ident, header.shrink).Fixup(header, data);

		char name[64], path[96];
		StreamFile out;
		if(id < txdOffset){
			CBaseModelInfo *mi = id < gamedata->numModelInfos ? gamedata->modelInfoPtrs[id] : nil;
			safeName(name, mi ? mi->name : nil, "model", id);
			if(header.ident != MDL_IDENT){ skipped++; free(data); continue; }
			Clump *c = LoadAny(header, data, name);
			if(c == nil){ skipped++; free(data); continue; }
			sprintf(path, "%s.dff", name);
			if(out.open(path, "wb")){ c->streamWrite(&out); out.close(); converted++; }
		}else if(id < colOffset){
			int slot = id - txdOffset;
			const char *txdName = slot < gamedata->texlistPool->size ?
				gamedata->texlistPool->items[slot].name : nil;
			safeName(name, txdName, "txd", slot);
			if(header.ident != TEX_IDENT){ skipped++; free(data); continue; }
			TexDictionary *t = convertTXD((RslTexList*)data);
			sprintf(path, "%s.txd", name);
			if(t && out.open(path, "wb")){ t->streamWrite(&out); out.close(); converted++; }
		}else{
			// Collision / animation: kept as raw Leeds chunks for later converters.
			int slot = id < ifpOffset ? id - colOffset : id - ifpOffset;
			const char *n = nil;
			if(id < ifpOffset && slot < gamedata->colPool->size)
				n = gamedata->colPool->items[slot].name;
			safeName(name, n, id < ifpOffset ? "col" : "ifp", slot);
			sprintf(path, "%s.%s.lvz", name, id < ifpOffset ? "col" : "ifp");
			FILE *raw = fopen(path, "wb");
			if(raw){ fwrite(buf, 1, size, raw); fclose(raw); converted++; }
		}
		free(data);
	}
	fclose(img);
	fprintf(stderr, "vcsdump: converted %d, skipped %d\n", converted, skipped);
	remove("img.progress");
	return 0;
}

static int
fail(const char *msg, const char *arg)
{
	fprintf(stderr, "vcsdump: %s %s\n", msg, arg ? arg : "");
	return 1;
}

int
main(int argc, char *argv[])
{
	argv0 = argv[0];
	if(argc < 3)
		return fail("usage: vcsdump game.dat ide|ipl|2dfx|zones|cull|pedstats|paths|txd|vehicles|waterpro|markers", nil);
	if(sizeof(void*) != 4)
		return fail("must be built as a 32-bit program", nil);

	rw::Engine::init();
	gta::attachPlugins();
	rw::Engine::open(nil);
	rw::Engine::start();
	rw::Texture::setCreateDummies(1);
	atmOffset = Atomic::registerPlugin(sizeof(void*), 0x1000000, NULL, NULL, NULL);
	rw::version = 0x34003;
	rw::platform = PLATFORM_D3D8;

	StreamFile stream;
	if(stream.open(argv[1], "rb") == nil)
		return fail("can't open", argv[1]);
	sChunkHeader header;
	stream.read8(&header, sizeof(sChunkHeader));
	uint8 *data = (uint8*)malloc(header.fileSize - sizeof(sChunkHeader));
	stream.read8(data, header.fileSize - sizeof(sChunkHeader));
	stream.close();
	cRelocatableChunk(header.ident, header.shrink).Fixup(header, data);
	if(header.ident != GTAG_IDENT)
		return fail("not an uncompressed GAME.DTZ (GTAG) image:", argv[1]);
	gamedata = (ResourceImage*)data;
	assignModelNames();

	const char *what = argv[2];
	if(strcmp(what, "ide") == 0)
		writeAllModelInfo();
	else if(strcmp(what, "2dfx") == 0)
		dump2dfx();
	else if(strcmp(what, "ipl") == 0){
		printf("inst\n");
		dumpInstances(gamedata->buildingPool);
		dumpInstances(gamedata->treadablePool);
		dumpInstances(gamedata->dummyPool);
		printf("end\n");
	}else if(strcmp(what, "zones") == 0){
		printf("zone\n");
		dumpZones();
		printf("end\n");
	}else if(strcmp(what, "cull") == 0){
		printf("cull\n");
		dumpCullZones();
		printf("end\n");
	}else if(strcmp(what, "pedstats") == 0)
		dumpPedStats();
	else if(strcmp(what, "paths") == 0)
		dumpPathNodeCoors();
	else if(strcmp(what, "txd") == 0)
		dumpTxdStore();
	else if(strcmp(what, "vehicles") == 0)
		dumpVehicleData();
	else if(strcmp(what, "waterpro") == 0)
		writeWaterpro();
	else if(strcmp(what, "markers") == 0)
		extractMarkers();
	else if(strcmp(what, "img") == 0){
		if(argc < 4)
			return fail("usage: vcsdump game.dat img GTA3PS2.IMG [first id]", nil);
		return convertImage(argv[3], argc > 4 ? atoi(argv[4]) : 0);
	}
	else
		return fail("unknown dump:", what);
	return 0;
}
