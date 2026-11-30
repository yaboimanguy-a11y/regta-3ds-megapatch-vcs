// vcsdump: write GTA Vice City Stories (PS2) game tables in reVC text formats.
//
// Uses aap's storiesconv (librwgta/tools/storiesconv, built with -DVCS and its
// own main() renamed to storiesconv_main) to parse the relocatable GAME.DTZ
// resource image.  storiesconv only runs as a 32-bit program, so this is
// built for wasm32-wasip1 by scripts/tools/build-vcs-converter.sh.
//
// usage: vcsdump game.dat <what>
//   what: ide | ipl | 2dfx | zones | cull | pedstats | paths | txd | vehicles
//         | waterpro | markers | timecyc
// timecyc prints DATA/TIMECYC.DAT rows in the reLCS layout (8 weathers x 24
// hours, 52 columns); columns VCS has no data for (bottom clouds, blur,
// water) are -1 and are filled in from the LCS file by pack_vcs.py.
// Output goes to stdout (txd writes the embedded *.txd files to the cwd).
//
//        vcsdump game.dat col GTA3PS2.IMG
// writes every collision area as <area>.col (COL1) into the cwd;
//        vcsdump game.dat colinst GTA3PS2.IMG [first id] > vcscol.ide
// also prints the collision-only IDE objs and IPL inst for the world.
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
#include <vector>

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


/* ---- collision (Leeds COL2 chunks in GTA3PS2.IMG) -> COL1 ---- */
struct ColChkEntry { int32 id; CColModel *colmodel; };

static void
colModelName(char *dst, int id)
{
	CBaseModelInfo *mi = id >= 0 && id < gamedata->numModelInfos ? gamedata->modelInfoPtrs[id] : nil;
	safeName(dst, mi ? mi->name : nil, "vcol", id);
	dst[21] = 0;	// COL1 names are 22 bytes including the terminator
}

static void
put32(std::vector<uint8> &b, uint32 v) { for(int i = 0; i < 4; i++) b.push_back((uint8)(v >> (8*i))); }
static void
putf(std::vector<uint8> &b, float f) { uint32 v; memcpy(&v, &f, 4); put32(b, v); }

// One COL1 record: "COLL", size, name[22], model id, then the VC v1 body.
static void
writeCol1(FILE *f, const char *name, CColModel *cm)
{
	int numVerts = -1;
	for(int i = 0; i < cm->numTriangles; i++){
		CColTriangle &t = cm->triangles[i];
		int hi = t.a/6;
		if(t.b/6 > hi) hi = t.b/6;
		if(t.c/6 > hi) hi = t.c/6;
		if(hi > numVerts) numVerts = hi;
	}
	numVerts++;
	std::vector<uint8> b;
	putf(b, cm->boundingSphere.radius);
	putf(b, cm->boundingSphere.center.x); putf(b, cm->boundingSphere.center.y); putf(b, cm->boundingSphere.center.z);
	putf(b, cm->boundingBox.min.x); putf(b, cm->boundingBox.min.y); putf(b, cm->boundingBox.min.z);
	putf(b, cm->boundingBox.max.x); putf(b, cm->boundingBox.max.y); putf(b, cm->boundingBox.max.z);
	put32(b, cm->numSpheres);
	for(int i = 0; i < cm->numSpheres; i++){
		CColSphere &sp = cm->spheres[i];
		putf(b, sp.sph.radius);
		putf(b, sp.sph.center.x); putf(b, sp.sph.center.y); putf(b, sp.sph.center.z);
		b.push_back(sp.surface); b.push_back(sp.piece); b.push_back(0); b.push_back(0);
	}
	put32(b, 0);	// lines
	put32(b, cm->numBoxes);
	for(int i = 0; i < cm->numBoxes; i++){
		CColBox &bx = cm->boxes[i];
		putf(b, bx.box.min.x); putf(b, bx.box.min.y); putf(b, bx.box.min.z);
		putf(b, bx.box.max.x); putf(b, bx.box.max.y); putf(b, bx.box.max.z);
		b.push_back(bx.surface); b.push_back(bx.piece); b.push_back(0); b.push_back(0);
	}
	put32(b, numVerts);
	for(int i = 0; i < numVerts; i++){
		CVector v = cm->vertices[i].Uncompress();
		putf(b, v.x); putf(b, v.y); putf(b, v.z);
	}
	put32(b, cm->numTriangles);
	for(int i = 0; i < cm->numTriangles; i++){
		CColTriangle &t = cm->triangles[i];
		put32(b, t.a/6); put32(b, t.b/6); put32(b, t.c/6);
		b.push_back(t.surface); b.push_back(0); b.push_back(0); b.push_back(0);
	}
	char nm[22];
	memset(nm, 0, sizeof(nm));
	strncpy(nm, name, 21);
	fwrite("COLL", 1, 4, f);
	uint32 size = 22 + 2 + (uint32)b.size();
	fwrite(&size, 4, 1, f);
	fwrite(nm, 1, 22, f);
	uint16 id = 0;
	fwrite(&id, 2, 1, f);
	fwrite(b.data(), 1, b.size(), f);
}

/* Converts every collision area to <area>.col (COL1) in the cwd and records
 * which models have collision.  Returns the number of models. */
static int
convertCollision(const char *imgPath, std::vector<int> *modelsWithCol)
{
	CStreaming *st = gamedata->streaming_Inst;
	FILE *img = fopen(imgPath, "rb");
	if(img == nil)
		return -fail("can't open", imgPath);
	int models = 0;
	for(int id = st->GetColOffset(); id < st->GetIfpOffset(); id++){
		CStreamingInfo *si = &st->ms_aInfoForModel[id];
		if(si->cdSize <= 0) continue;
		const int size = si->cdSize * 2048;
		uint8 *chunk = (uint8*)malloc(size);
		fseek(img, (long)si->cdPosn * 2048, SEEK_SET);
		if(fread(chunk, 1, size, img) != (size_t)size){ free(chunk); continue; }
		sChunkHeader *header = (sChunkHeader*)chunk;
		if(header->ident != COL2_IDENT){ free(chunk); continue; }
		cRelocatableChunk(header->ident, header->shrink).Fixup(chunk);
		int slot = id - st->GetColOffset();
		char area[64], path[96];
		safeName(area, slot < gamedata->colPool->size ? gamedata->colPool->items[slot].name : nil, "colarea", slot);
		sprintf(path, "%s.col", area);
		FILE *out = fopen(path, "wb");
		if(out == nil){ free(chunk); continue; }
		for(ColChkEntry *e = (ColChkEntry*)(chunk + sizeof(sChunkHeader)); e->id >= 0; e++){
			char name[32];
			colModelName(name, e->id);
			writeCol1(out, name, e->colmodel);
			if(modelsWithCol) modelsWithCol->push_back(e->id);
			models++;
		}
		fclose(out);
		// chunk stays allocated: model collision pointers refer into it
	}
	fclose(img);
	return models;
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

static void
writeTimecyc(void)
{
	CTimeCycle *tc = gamedata->timecycle;
	if(tc == nil){
		fprintf(stderr, "no timecycle in game.dat\n");
		return;
	}
	printf("// Vice City Stories timecycle (vcsdump timecyc), reLCS column layout\n");
	for(int w = 0; w < 8; w++){
		printf("// WEATHER %d\n", w);
		for(int h = 0; h < 24; h++){
			printf("%d %d %d  %d %d %d  %d %d %d  %d %d %d  %d %d %d  "
			       "%d %d %d  %d %d %d  %d %d %d  %d %d %d  "
			       "%.1f %.1f %.1f  %d %d %d  %d %d %.1f  "
			       "%d %d %d  %d %d %d  -1 -1 -1  -1 -1 -1  -1 -1 -1 -1\n",
				tc->m_nAmbientRed[h][w], tc->m_nAmbientGreen[h][w], tc->m_nAmbientBlue[h][w],
				tc->m_nAmbientRed_Obj[h][w], tc->m_nAmbientGreen_Obj[h][w], tc->m_nAmbientBlue_Obj[h][w],
				tc->m_nAmbientRed_Bl[h][w], tc->m_nAmbientGreen_Bl[h][w], tc->m_nAmbientBlue_Bl[h][w],
				tc->m_nAmbientRed_Obj_Bl[h][w], tc->m_nAmbientGreen_Obj_Bl[h][w], tc->m_nAmbientBlue_Obj_Bl[h][w],
				tc->m_nDirectionalRed[h][w], tc->m_nDirectionalGreen[h][w], tc->m_nDirectionalBlue[h][w],
				tc->m_nSkyTopRed[h][w], tc->m_nSkyTopGreen[h][w], tc->m_nSkyTopBlue[h][w],
				tc->m_nSkyBottomRed[h][w], tc->m_nSkyBottomGreen[h][w], tc->m_nSkyBottomBlue[h][w],
				tc->m_nSunCoreRed[h][w], tc->m_nSunCoreGreen[h][w], tc->m_nSunCoreBlue[h][w],
				tc->m_nSunCoronaRed[h][w], tc->m_nSunCoronaGreen[h][w], tc->m_nSunCoronaBlue[h][w],
				tc->m_fSunSize[h][w] / 10.0f, tc->m_fSpriteSize[h][w] / 10.0f, tc->m_fSpriteBrightness[h][w] / 10.0f,
				tc->m_nShadowStrength[h][w], tc->m_nLightShadowStrength[h][w], tc->m_nPoleShadowStrength[h][w],
				tc->m_fFarClip[h][w], tc->m_fFogStart[h][w], tc->m_fLightsOnGroundBrightness[h][w] / 10.0f,
				tc->m_nLowCloudsRed[h][w], tc->m_nLowCloudsGreen[h][w], tc->m_nLowCloudsBlue[h][w],
				tc->m_nFluffyCloudsTopRed[h][w], tc->m_nFluffyCloudsTopGreen[h][w], tc->m_nFluffyCloudsTopBlue[h][w]);
		}
	}
}

int
main(int argc, char *argv[])
{
	argv0 = argv[0];
	if(argc < 3)
		return fail("usage: vcsdump game.dat ide|ipl|2dfx|zones|cull|pedstats|paths|txd|vehicles|waterpro|markers|timecyc|streaminfo|objcol|pathgraph", nil);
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
	}else if(strcmp(what, "streaminfo") == 0){
		// id, name, cdPosn, cdSize (sectors) for every model slot
		CStreaming *st = gamedata->streaming_Inst;
		const int txdOffset = st->GetTxdOffset();
		for(int id = 0; id < txdOffset; id++){
			CBaseModelInfo *mi = id < gamedata->numModelInfos ? gamedata->modelInfoPtrs[id] : nil;
			if(mi == nil) continue;
			CStreamingInfo *si = &st->ms_aInfoForModel[id];
			printf("%d, %s, %d, %d\n", id, mi->name ? mi->name : "null", si->cdPosn, si->cdSize);
		}
	}else if(strcmp(what, "objcol") == 0){
		/* Collision of the dummy-pool (prop) models, kept in game.dat itself
		 * rather than in the area collision files: written as objcol.col. */
		FILE *f = fopen("objcol.col", "wb");
		if(f == nil) return fail("can't write", "objcol.col");
		uint8 *lo = (uint8*)gamedata, *hi = lo + header.fileSize;
		std::vector<bool> done(gamedata->numModelInfos, false);
		int written = 0, none = 0;
		CPool_entity *pool = gamedata->dummyPool;
		for(int i = 0; i < pool->size; i++){
			if(pool->flags[i] & 0x80) continue;
			int id = pool->items[i].modelIndex;
			if(id < 0 || id >= gamedata->numModelInfos || done[id]) continue;
			done[id] = true;
			CBaseModelInfo *mi = gamedata->modelInfoPtrs[id];
			CColModel *cm = mi ? mi->colModel : nil;
			if(cm == nil || (uint8*)cm < lo || (uint8*)cm >= hi){ none++; continue; }
			char name[32];
			colModelName(name, id);
			writeCol1(f, name, cm);
			written++;
		}
		fclose(f);
		fprintf(stderr, "vcsdump: objcol: %d prop collision models, %d props without\n", written, none);
	}else if(strcmp(what, "pathgraph") == 0){
		/* The compiled VCS path graph, raw, for the reVCS loader
		 * (CPathFind::LoadPathFindData): "VPTH", version 1, then the counts
		 * numNodes, numCarNodes, numPedNodes, numConnections,
		 * numCarPathConnections, numCarPathLinks (int32 each), then
		 * nodes (x, y int16 in 1/8 units; z int8 in units; group uint8;
		 * firstLink int16; numLinks:4 + flags:12 uint16), connections
		 * (uint16), distances (uint8), car path connections (uint16) and the
		 * 4-byte car path links. */
		CPathFind *pf = gamedata->paths;
		FILE *f = fopen("paths.bin", "wb");
		if(f == nil) return fail("can't write", "paths.bin");
		int32 hdr[8] = { 0x48545056, 1, pf->m_numPathNodes, pf->m_numCarPathNodes, pf->m_numPedPathNodes,
			pf->m_numConnections, pf->m_numCarPathConnections, pf->m_numCarPathLinks };
		fwrite(hdr, 4, 8, f);
		fwrite(pf->m_pathNodes, sizeof(CPathNode), pf->m_numPathNodes, f);
		fwrite(pf->m_connections, sizeof(CPathConnection), pf->m_numConnections, f);
		fwrite(pf->m_distances, 1, pf->m_numConnections, f);
		fwrite(pf->m_carPathConnections, 2, pf->m_numCarPathConnections, f);
		fwrite(pf->m_carPathLinks, sizeof(CCarPathLink), pf->m_numCarPathLinks, f);
		fclose(f);
		fprintf(stderr, "vcsdump: pathgraph: %d nodes (%d car, %d ped), %d connections, %d car connections, %d car links; node %d bytes\n",
			pf->m_numPathNodes, pf->m_numCarPathNodes, pf->m_numPedPathNodes, pf->m_numConnections,
			pf->m_numCarPathConnections, pf->m_numCarPathLinks, (int)sizeof(CPathNode));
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
	else if(strcmp(what, "timecyc") == 0)
		writeTimecyc();
	else if(strcmp(what, "pools") == 0){
		// slot index, pool, model id, model name, position (free slots skipped)
		CPool_entity *pools[3] = { gamedata->buildingPool, gamedata->treadablePool, gamedata->dummyPool };
		const char *names[3] = { "building", "treadable", "dummy" };
		for(int p = 0; p < 3; p++)
			for(int i = 0; i < pools[p]->size; i++){
				if(pools[p]->flags[i] & 0x80) continue;
				CEntity *e = &pools[p]->items[i];
				CBaseModelInfo *mi = gamedata->modelInfoPtrs[e->modelIndex];
				rw::Matrix m = *(rw::Matrix*)&e->placeable.matrix.matrix;
				printf("%s %d %d %s %f %f %f\n", names[p], i, e->modelIndex, mi ? mi->name : "null",
					m.pos.x, m.pos.y, m.pos.z);
			}
	}
	else if(strcmp(what, "col") == 0 || strcmp(what, "colinst") == 0){
		if(argc < 4)
			return fail("usage: vcsdump game.dat col GTA3PS2.IMG | colinst GTA3PS2.IMG <first id>", nil);
		std::vector<int> withCol;
		int n = convertCollision(argv[3], &withCol);
		if(n < 0) return 1;
		if(strcmp(what, "col") == 0){
			fprintf(stderr, "vcsdump: %d collision models\n", n);
			return 0;
		}
		/* Collision-only layer: every building/treadable entity whose model has
		 * collision, placed with its own matrix.  Draw distance 1 keeps them
		 * invisible (the engine hides models under 2) while colliding. */
		int base = argc > 4 ? atoi(argv[4]) : 20000;
		std::vector<int> newId(gamedata->numModelInfos, -1);
		int next = base;
		printf("# VCS world collision (vcsdump colinst)\nobjs\n");
		for(int id : withCol){
			if(id >= gamedata->numModelInfos || newId[id] >= 0) continue;
			newId[id] = next++;
			char name[32];
			colModelName(name, id);
			printf("%d, %s, null, 1, 1, 0\n", newId[id], name);
		}
		printf("end\ninst\n");
		CPool_entity *pools[2] = { gamedata->buildingPool, gamedata->treadablePool };
		int placed = 0;
		for(int p = 0; p < 2; p++)
			for(int i = 0; i < pools[p]->size; i++){
				if(pools[p]->flags[i] & 0x80) continue;
				CEntity *e = &pools[p]->items[i];
				if(e->modelIndex < 0 || e->modelIndex >= gamedata->numModelInfos || newId[e->modelIndex] < 0) continue;
				rw::Matrix m = *(rw::Matrix*)&e->placeable.matrix.matrix;
				rw::Quat q = conj(m.getRotation());
				char name[32];
				colModelName(name, e->modelIndex);
				printf("%d, %s, 0, %f, %f, %f, 1, 1, 1, %g, %g, %g, %g\n", newId[e->modelIndex], name,
					m.pos.x, m.pos.y, m.pos.z, q.x, q.y, q.z, q.w);
				placed++;
			}
		printf("end\n");
		fprintf(stderr, "vcsdump: %d collision models (ids %d..%d), %d placed entities\n", next - base, base, next - 1, placed);
		return 0;
	}
	else if(strcmp(what, "img") == 0){
		if(argc < 4)
			return fail("usage: vcsdump game.dat img GTA3PS2.IMG [first id]", nil);
		return convertImage(argv[3], argc > 4 ? atoi(argv[4]) : 0);
	}
	else
		return fail("unknown dump:", what);
	return 0;
}
