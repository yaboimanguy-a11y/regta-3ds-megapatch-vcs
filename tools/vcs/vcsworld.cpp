// vcsworld: convert GTA Vice City Stories (PS2) world sectors for reVCS.
//
// A level (BEACH, MAINLA, MALL) is an inflated X.LVZ (relocatable 'WRLD'
// level chunk with the shared resource table and one chunk header per
// sector) plus X.IMG holding the sector chunks.  Each sector lists the
// resources it streams in (building geometry, PS2 rasters) and its building
// instances by render pass.
//
// Built for wasm32-wasip1 together with aap's storiesconv sources (relocation
// fixup, PS2 raster conversion), like vcsdump; see
// scripts/tools/build-vcs-converter.sh.
//
// usage: vcsworld level.lvl level.img stats
//        vcsworld level.lvl level.img convert <prefix> <first model id>
//   writes <prefix>_NNNN.dff per building, <prefix>_sNNN.txd per world
//   sector, <prefix>.ide / <prefix>.ipl, <prefix>_bounds.col (bounds-only
//   COL1 per building) and a <prefix>_top.pgm check image
//   into the current directory.
#include "storiesconv.h"
#include "leedsgta.h"
#include "streamworld.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <math.h>

using namespace rw;

rw::Raster *convertRasterPS2(RslRasterPS2 *ras);

namespace {

const char *kPassNames[SECLIST_END] = {
	"superlod", "underwater", "lod", "roads", "normal", "nozwrite", "lights", "transparent"
};

struct Level
{
	sLevelChunk *chunk;
	FILE *img;
	int numSectors;		// world + interior/swap sectors
	int numWorldSectors;
	std::vector<Sector*> sectors;	// nil until loaded (or not a valid sector)
	std::vector<uint32> sectorSize;
	int invalidSectors;
	std::vector<int> owner;		// resource id -> sector that streams it (-1 level/none)
};

int
fail(const char *msg, const char *arg)
{
	fprintf(stderr, "vcsworld: %s %s\n", msg, arg ? arg : "");
	return 1;
}

bool
loadLevel(Level &lev, const char *lvlPath, const char *imgPath)
{
	FILE *f = fopen(lvlPath, "rb");
	if(f == nil){ fail("can't open", lvlPath); return false; }
	sChunkHeader header;
	if(fread(&header, sizeof(header), 1, f) != 1){ fclose(f); return false; }
	uint8 *data = (uint8*)malloc(header.fileSize);
	size_t n = fread(data, 1, header.fileSize - sizeof(header), f);
	fclose(f);
	if(header.ident != WRLD_IDENT || n != header.fileSize - sizeof(header)){
		fail("not an inflated level (WRLD) chunk:", lvlPath);
		return false;
	}
	cRelocatableChunk(header.ident, header.shrink).Fixup(header, data);
	lev.chunk = (sLevelChunk*)data;
	/* Only pointers into the level chunk itself are resident; the other table
	 * entries are filled in when sectors and areas stream their resources. */
	for(int i = 0; i < lev.chunk->numResources; i++){
		uint8 *p = lev.chunk->resourceTable[i].raw;
		if(p < data || p >= data + header.fileSize)
			lev.chunk->resourceTable[i].raw = nil;
	}
	lev.img = fopen(imgPath, "rb");
	if(lev.img == nil){ fail("can't open", imgPath); return false; }

	sChunkHeader *h = lev.chunk->sectorRows[0].header;
	lev.numSectors = lev.numWorldSectors = 0;
	for(; h->ident == WRLD_IDENT; h++){
		if(h < lev.chunk->sectorEnd.header)
			lev.numWorldSectors++;
		lev.numSectors++;
	}
	lev.sectors.assign(lev.numSectors, nil);
	lev.sectorSize.assign(lev.numSectors, 0);
	lev.invalidSectors = 0;
	lev.owner.assign(lev.chunk->numResources, -1);
	return true;
}

// VCS areas: extra resource blocks in the level image (cf. storiesview LoadArea).
int
loadAreas(Level &lev)
{
	int loaded = 0;
	for(int n = 0; n < lev.chunk->numAreas; n++){
		AreaInfo *ai = &lev.chunk->areas[n];
		uint8 *data = (uint8*)malloc(ai->fileSize);
		fseek(lev.img, ai->fileOffset, SEEK_SET);
		if(fread(data, 1, ai->fileSize, lev.img) != ai->fileSize){
			free(data);
			continue;
		}
		sChunkHeader *header = (sChunkHeader*)data;
		cRelocatableChunk(header->ident, header->shrink).Fixup(data);
		Area *a = (Area*)(header+1);
		for(int i = 0; i < a->numResources; i++){
			AreaResource *ar = &a->resources[i];
			if(ar->id1 >= 0 && ar->id1 < lev.chunk->numResources)
				lev.chunk->resourceTable[ar->id1].raw = (uint8*)ar->data;
		}
		loaded++;
	}
	return loaded;
}

Sector*
loadSector(Level &lev, int n)
{
	if(n < 0 || n >= lev.numSectors)
		return nil;
	if(lev.sectors[n])
		return lev.sectors[n];
	sChunkHeader *h = lev.chunk->sectorRows[0].header + n;
	const uint32 size = h->fileSize - sizeof(sChunkHeader);
	uint8 *s = (uint8*)malloc(size);
	fseek(lev.img, h->globalTab, SEEK_SET);	// globalTab holds the image offset here
	if(fread(s, 1, size, lev.img) != size){
		free(s);
		return nil;
	}
	cRelocatableChunk(h->ident, h->shrink).Fixup(*h, s);
	Sector *sect = (Sector*)s;
	/* Not every chunk in the level image is laid out as a building sector.
	 * Accept sectors whose pass lists are ordered and lie inside the chunk,
	 * and resource-only chunks whose pass lists are all empty (nil). */
	bool noPasses = true;
	for(int p = 0; p <= SECLIST_END; p++)
		if(sect->passes[p] != nil) noPasses = false;
	for(int p = 0; !noPasses && p <= SECLIST_END; p++){
		uint8 *ptr = (uint8*)sect->passes[p];
		bool inside = ptr >= s && ptr <= s + size;
		bool ordered = p == 0 || sect->passes[p] >= sect->passes[p-1];
		if(!inside || !ordered){
			lev.invalidSectors++;
			free(s);
			return nil;
		}
	}
	if((uint8*)sect->resources < s || (uint8*)(sect->resources + sect->numResources) > s + size){
		lev.invalidSectors++;
		free(s);
		return nil;
	}
	lev.sectorSize[n] = size;
	for(int i = 0; i < sect->numResources; i++){
		OverlayResource *r = &sect->resources[i];
		if(r->id >= 0 && r->id < lev.chunk->numResources){
			lev.chunk->resourceTable[r->id].raw = r->raw;
			if(lev.owner[r->id] < 0)
				lev.owner[r->id] = n;
		}
	}
	lev.sectors[n] = sect;
	return sect;
}

int
stats(Level &lev)
{
	printf("sectors %d (world %d), resources %d, swaps %d, interiors %d, dynamics %d, areas %d\n",
		lev.numSectors, lev.numWorldSectors, lev.chunk->numResources,
		lev.chunk->numSwapInfos, lev.chunk->numInteriors, lev.chunk->numDynamics,
		lev.chunk->numAreas);
	int residentAtLoad = 0;
	for(int i = 0; i < lev.chunk->numResources; i++)
		if(lev.chunk->resourceTable[i].raw)
			residentAtLoad++;
	printf("resources resident with the level chunk: %d\n", residentAtLoad);
	printf("areas loaded: %d\n", loadAreas(lev));
	fflush(stdout);

	for(int n = 0; n < lev.numSectors; n++){
		if(getenv("VCSWORLD_TRACE")) fprintf(stderr, "load %d\n", n);
		loadSector(lev, n);
	}
	int loaded = 0;
	for(int n = 0; n < lev.numSectors; n++)
		if(lev.sectors[n]) loaded++;
	int resourceOnly = 0;
	for(int n = 0; n < lev.numSectors; n++)
		if(lev.sectors[n] && lev.sectors[n]->passes[0] == nil) resourceOnly++;
	printf("resource-only chunks: %d\n", resourceOnly);

	long passCount[SECLIST_END] = {0}, passMissing[SECLIST_END] = {0};
	struct BInfo { int resId; int pass; int count; int conflicts; float pos[3]; uint32 passMask; int resIds[4]; int numRes; };
	std::vector<BInfo> bld(0x8000, BInfo{-1, -1, 0, 0, {0, 0, 0}, 0, {0}, 0});
	std::vector<int> geomRefs(lev.chunk->numResources, 0), texRefs(lev.chunk->numResources, 0);
	long instances = 0, missingGeom = 0, crossSector = 0, flagged = 0;
	int maxBuildingId = 0;
	for(int n = 0; n < lev.numSectors; n++){
		Sector *s = lev.sectors[n];
		if(s == nil) continue;
		if(getenv("VCSWORLD_TRACE")){
			fprintf(stderr, "sector %d res %d passes", n, s->numResources);
			for(int p = 0; p <= SECLIST_END; p++)
				fprintf(stderr, " %d", (int)(s->passes[p] - s->passes[0]));
			fprintf(stderr, "\n");
		}
		for(int p = 0; p < SECLIST_END; p++)
			for(sGeomInstance *inst = s->passes[p]; inst != s->passes[p+1]; inst++){
				passCount[p]++;
				instances++;
				if(inst->IsFlagged()) flagged++;
				if(inst->GetId() > maxBuildingId) maxBuildingId = inst->GetId();
				int rid = inst->resId;
				BInfo &b = bld[inst->GetId()];
				b.passMask |= 1u << p;
				{
					bool seen = false;
					for(int k = 0; k < b.numRes; k++) if(b.resIds[k] == rid) seen = true;
					if(!seen && b.numRes < 4) b.resIds[b.numRes++] = rid;
				}
				if(b.count++ == 0){
					b.resId = rid; b.pass = p;
					b.pos[0] = inst->matrix.pos.x; b.pos[1] = inst->matrix.pos.y; b.pos[2] = inst->matrix.pos.z;
				}else if(b.resId != rid)
					b.conflicts++;
				if(rid >= lev.chunk->numResources || lev.chunk->resourceTable[rid].raw == nil){
					missingGeom++;
					passMissing[p]++;
					continue;
				}
				if(geomRefs[rid]++ == 0){
					sBuildingGeometry *g = lev.chunk->resourceTable[rid].geometry;
					sClippableBuildingMesh *m = (sClippableBuildingMesh*)(g+1);
					for(int k = 0; k < g->numMeshes; k++)
						if(m[k].texID < lev.chunk->numResources)
							texRefs[m[k].texID]++;
				}
				if(lev.owner[rid] >= 0 && lev.owner[rid] != n)
					crossSector++;
			}
	}
	int uniqueGeom = 0, uniqueTex = 0, texMissing = 0;
	for(int i = 0; i < lev.chunk->numResources; i++){
		if(geomRefs[i]) uniqueGeom++;
		if(texRefs[i]){
			uniqueTex++;
			if(lev.chunk->resourceTable[i].raw == nil) texMissing++;
		}
	}
	printf("loaded sectors %d (invalid %d), instances %ld (flagged %ld), max building id %d\n",
		loaded, lev.invalidSectors, instances, flagged, maxBuildingId);
	for(int p = 0; p < SECLIST_END; p++)
		printf("  pass %-11s %7ld  (no geometry %ld)\n", kPassNames[p], passCount[p], passMissing[p]);
	int buildings = 0, conflicting = 0, byPass[SECLIST_END] = {0};
	for(size_t i = 0; i < bld.size(); i++)
		if(bld[i].count){
			buildings++;
			if(bld[i].conflicts) conflicting++;
			byPass[bld[i].pass]++;
		}
	printf("unique building ids %d (with more than one geometry %d)\n", buildings, conflicting);
	{
		// pass combinations of multi-geometry buildings
		std::vector<std::pair<uint32,int>> combos;
		for(size_t i = 0; i < bld.size(); i++){
			if(!bld[i].count || bld[i].numRes < 2) continue;
			bool found = false;
			for(auto &c : combos) if(c.first == bld[i].passMask){ c.second++; found = true; }
			if(!found) combos.push_back({bld[i].passMask, 1});
		}
		for(auto &c : combos){
			printf("  multi-geometry passes:");
			for(int p = 0; p < SECLIST_END; p++) if(c.first & (1u << p)) printf(" %s", kPassNames[p]);
			printf("  x%d\n", c.second);
		}
	}
	for(int p = 0; p < SECLIST_END; p++)
		printf("  first seen in %-11s %d\n", kPassNames[p], byPass[p]);
	// what are the chunks that are not building sectors?
	int sizes[4] = {0};
	for(int n = 0; n < lev.numSectors; n++)
		if(lev.sectors[n] == nil){
			sChunkHeader *h = lev.chunk->sectorRows[0].header + n;
			uint32 sz = h->fileSize;
			sizes[sz < 0x400 ? 0 : sz < 0x4000 ? 1 : sz < 0x40000 ? 2 : 3]++;
		}
	printf("non-sector chunk sizes: <1K %d, <16K %d, <256K %d, larger %d\n", sizes[0], sizes[1], sizes[2], sizes[3]);
	printf("unique geometry resources %d, textures %d (missing %d)\n", uniqueGeom, uniqueTex, texMissing);
	printf("instances without geometry %ld, instances using another sector's geometry %ld\n",
		missingGeom, crossSector);
	return 0;
}


/* ---------------- conversion ---------------- */

// VCS world sector grid (cf. storiesview): rows of hexagon-like cells.
const float kXInc = 125.0f, kYInc = 108.25f, kXStart = -2400.0f, kYStart = -2000.0f;

V3d
sectorOrigin(int secx, int secy)
{
	V3d o;
	o.x = kXStart + kXInc/2 + kXInc*secx - (secy & 1)*kXInc/2;
	o.y = kYStart + kYInc/2 + kYInc*secy;
	o.z = 0.0f;
	return o;
}

// World sector n -> grid cell.
bool
worldSectorCell(Level &lev, int n, int &secx, int &secy)
{
	sChunkHeader *h = lev.chunk->sectorRows[0].header + n;
	for(int i = 0; i < NUMSECTORSY; i++){
		sChunkHeader *a = lev.chunk->sectorRows[i].header, *b = lev.chunk->sectorRows[i+1].header;
		if(h >= a && h < b){
			secx = lev.chunk->sectorRows[i].startOff + (int)(h - a);
			secy = i;
			return true;
		}
	}
	return false;
}

uint32
unpackBytes(uint32 unpack)
{
	if((unpack & 0x6F000000) == 0x6F000000)	// V4-5: 16 bits per element
		return 2;
	static const uint32 bits[] = { 32, 16, 8, 16 };
	return ((unpack >> 26 & 3) + 1) * bits[unpack >> 24 & 3] / 8;
}

uint32*
skipUnpack(uint32 *p)
{
	int32 n = (p[0] >> 16) & 0xFF;
	return p + ((n*unpackBytes(p[0]) + 3) >> 2) + 1;
}

struct Building
{
	int id;
	int sector;		// world sector it is exported with (-1 none yet)
	bool hasRef;
	Matrix ref;		// model frame: orthonormal rotation + world position
	bool transparent;
	std::vector<int> resIds;
	std::vector<V3d> pos;
	std::vector<TexCoords> uv;
	std::vector<RGBA> col;
	struct Tri { uint16 v[3]; uint16 mat; };
	std::vector<Tri> tris;
	std::vector<int> texIds;	// material index -> texture resource id
};

V3d
transformPoint(const Matrix &m, const V3d &v)
{
	V3d r;
	r.x = m.right.x*v.x + m.up.x*v.y + m.at.x*v.z + m.pos.x;
	r.y = m.right.y*v.x + m.up.y*v.y + m.at.y*v.z + m.pos.y;
	r.z = m.right.z*v.x + m.up.z*v.y + m.at.z*v.z + m.pos.z;
	return r;
}

// Inverse of an orthonormal frame applied to a point.
V3d
toModel(const Matrix &ref, const V3d &w)
{
	V3d d = sub(w, ref.pos), r;
	r.x = dot(d, ref.right);
	r.y = dot(d, ref.up);
	r.z = dot(d, ref.at);
	return r;
}

Matrix
orthonormalFrame(const Matrix &m)
{
	Matrix r;
	r.setIdentity();
	V3d x = m.right, y = m.up;
	float lx = length(x);
	x = lx > 0.0f ? scale(x, 1.0f/lx) : makeV3d(1.0f, 0.0f, 0.0f);
	y = sub(y, scale(x, dot(x, y)));
	float ly = length(y);
	y = ly > 0.0f ? scale(y, 1.0f/ly) : makeV3d(0.0f, 1.0f, 0.0f);
	V3d z = cross(x, y);
	r.right = x; r.up = y; r.at = z; r.pos = m.pos;
	r.flags = 0;
	return r;
}

int
materialFor(Building &b, int texId)
{
	for(size_t i = 0; i < b.texIds.size(); i++)
		if(b.texIds[i] == texId) return (int)i;
	b.texIds.push_back(texId);
	return (int)b.texIds.size() - 1;
}

/* One clippable building mesh: VIF batches of a triangle strip
 * (UNPACK V3-16 positions normalised to +-1, V2-8 UVs scaled by uvScale,
 * V4-5 prelight).  Batches after the first repeat the last two vertices. */
bool
decodeMesh(Building &b, sClippableBuildingMesh *mesh, uint32 *data, int32 size, const Matrix &world)
{
	const float us = halfFloatToFloat(mesh->uvScale[0]);
	const float vs = halfFloatToFloat(mesh->uvScale[1]);
	const int mat = materialFor(b, mesh->texID);
	uint32 *w = data, *end = data + size/4;
	std::vector<int> strip;
	bool firstBatch = true;
	while(w < end){
		if(w[0] != 0x6C018000) return false;		// UNPACK of the batch header
		uint32 nvert = w[4] & 0x7FFF;
		if(!firstBatch){
			if(nvert < 2) return false;
			nvert -= 2;
		}
		w += 5;
		if(w[0] != 0x20000000 || w[2] != 0x30000000) return false;	// STMASK, STROW
		w += 7;
		if((w[0] & 0xFF004000) != 0x79000000) return false;
		int16 *vp = (int16*)(w+1) + (firstBatch ? 0 : 2*3);
		w = skipUnpack(w);
		if(w[0] != 0x20000000 || w[2] != 0x30000000) return false;
		w += 7;
		if((w[0] & 0xFF004000) != 0x76004000) return false;
		uint8 *vt = (uint8*)(w+1) + (firstBatch ? 0 : 2*2);
		w = skipUnpack(w);
		if((w[0] & 0xFF004000) != 0x6F000000) return false;
		uint16 *vc = (uint16*)(w+1) + (firstBatch ? 0 : 2);
		w = skipUnpack(w);
		if(w[0] != 0x14000006) return false;		// MSCAL
		w++;
		while(w < end && w[0] == 0) w++;

		for(uint32 i = 0; i < nvert; i++){
			V3d n = { vp[0]/32767.0f, vp[1]/32767.0f, vp[2]/32767.0f };
			V3d wp = transformPoint(world, n);
			TexCoords t = { vt[0]/128.0f*us, vt[1]/128.0f*vs };
			RGBA c;
			c.red   = (vc[0] & 0x1F) * 255 / 0x1F;
			c.green = (vc[0] >> 5 & 0x1F) * 255 / 0x1F;
			c.blue  = (vc[0] >> 10 & 0x1F) * 255 / 0x1F;
			c.alpha = (vc[0] & 0x8000) ? 0xFF : 0;
			strip.push_back((int)b.pos.size());
			b.pos.push_back(toModel(b.ref, wp));
			b.uv.push_back(t);
			b.col.push_back(c);
			vp += 3; vt += 2; vc++;
		}
		firstBatch = false;
	}
	for(size_t i = 2; i < strip.size(); i++){
		int a = strip[i-2], c = strip[i-1], d = strip[i];
		if(i & 1){ int t = a; a = c; c = t; }
		V3d e1 = sub(b.pos[c], b.pos[a]), e2 = sub(b.pos[d], b.pos[a]);
		if(length(cross(e1, e2)) < 1e-7f) continue;	// degenerate join
		Building::Tri tri = { { (uint16)a, (uint16)c, (uint16)d }, (uint16)mat };
		b.tris.push_back(tri);
	}
	return true;
}

bool
addPart(Level &lev, Building &b, sGeomInstance *inst, const V3d &origin)
{
	Resource *res = &lev.chunk->resourceTable[inst->resId];
	if(res->raw == nil)
		return false;
	Matrix world = *(Matrix*)&inst->matrix;
	world.pos = add(world.pos, origin);
	if(!b.hasRef){
		b.ref = orthonormalFrame(world);
		b.hasRef = true;
	}
	sBuildingGeometry *g = res->geometry;
	sClippableBuildingMesh *mesh = (sClippableBuildingMesh*)(g+1);
	uint8 *dma = (uint8*)mesh + g->size;
	bool ok = true;
	for(int i = 0; i < g->numMeshes; i++){
		int size = mesh[i].GetPacketSize();
		if(!decodeMesh(b, &mesh[i], (uint32*)dma, size, world))
			ok = false;
		dma += size;
	}
	return ok;
}

void
texName(char *dst, const char *prefix, int texId)
{
	sprintf(dst, "%s_t%04X", prefix, texId);
}

bool
writeDff(Building &b, const char *prefix, const char *name)
{
	if(b.tris.empty() || b.pos.size() > 0xFFFF)
		return false;
	Geometry *geo = Geometry::create((int32)b.pos.size(), (int32)b.tris.size(),
		Geometry::POSITIONS | Geometry::TEXTURED | Geometry::PRELIT | Geometry::MODULATE);
	for(size_t i = 0; i < b.texIds.size(); i++){
		Material *m = Material::create();
		char tn[32];
		texName(tn, prefix, b.texIds[i]);
		Texture *t = Texture::create(nil);
		strncpy(t->name, tn, 32);
		m->setTexture(t);
		geo->matList.appendMaterial(m);
	}
	MorphTarget *mt = &geo->morphTargets[0];
	for(size_t i = 0; i < b.pos.size(); i++){
		mt->vertices[i] = b.pos[i];
		geo->texCoords[0][i] = b.uv[i];
		geo->colors[i] = b.col[i];
	}
	for(size_t i = 0; i < b.tris.size(); i++){
		geo->triangles[i].v[0] = b.tris[i].v[0];
		geo->triangles[i].v[1] = b.tris[i].v[1];
		geo->triangles[i].v[2] = b.tris[i].v[2];
		geo->triangles[i].matId = b.tris[i].mat;
	}
	geo->calculateBoundingSphere();
	geo->buildMeshes();

	Clump *c = Clump::create();
	Frame *f = Frame::create();
	Atomic *a = Atomic::create();
	c->setFrame(f);
	a->setFrame(f);
	a->setGeometry(geo, 0);
	c->addAtomic(a);
	char path[96];
	sprintf(path, "%s.dff", name);
	StreamFile out;
	if(out.open(path, "wb") == nil)
		return false;
	c->streamWrite(&out);
	out.close();
	c->destroy();
	return true;
}

// Top-down height image of all exported triangles (debug check), 1024x1024
// over x -2400..1600, y -2000..2000.
struct TopView
{
	enum { N = 1024 };
	std::vector<float> h;
	TopView() : h(N*N, -1e9f) {}
	void tri(const V3d &a, const V3d &b, const V3d &c){
		float s = N / 4000.0f;
		float ax = (a.x - kXStart)*s, ay = (2000.0f - a.y)*s;
		float bx = (b.x - kXStart)*s, by = (2000.0f - b.y)*s;
		float cx = (c.x - kXStart)*s, cy = (2000.0f - c.y)*s;
		int x0 = (int)fmaxf(0, floorf(fminf(ax, fminf(bx, cx)))), x1 = (int)fminf(N-1, ceilf(fmaxf(ax, fmaxf(bx, cx))));
		int y0 = (int)fmaxf(0, floorf(fminf(ay, fminf(by, cy)))), y1 = (int)fminf(N-1, ceilf(fmaxf(ay, fmaxf(by, cy))));
		float den = (by - cy)*(ax - cx) + (cx - bx)*(ay - cy);
		if(fabsf(den) < 1e-9f){ plot(ax, ay, a.z); return; }
		for(int y = y0; y <= y1; y++)
			for(int x = x0; x <= x1; x++){
				float px = x + 0.5f, py = y + 0.5f;
				float l1 = ((by - cy)*(px - cx) + (cx - bx)*(py - cy)) / den;
				float l2 = ((cy - ay)*(px - cx) + (ax - cx)*(py - cy)) / den;
				float l3 = 1.0f - l1 - l2;
				if(l1 < 0 || l2 < 0 || l3 < 0) continue;
				float z = l1*a.z + l2*b.z + l3*c.z;
				float &cell = h[y*N + x];
				if(z > cell) cell = z;
			}
	}
	void plot(float x, float y, float z){
		int ix = (int)x, iy = (int)y;
		if(ix < 0 || iy < 0 || ix >= N || iy >= N) return;
		float &cell = h[iy*N + ix];
		if(z > cell) cell = z;
	}
	void write(const char *path){
		FILE *f = fopen(path, "wb");
		if(f == nil) return;
		fprintf(f, "P5\n%d %d\n255\n", N, N);
		for(int i = 0; i < N*N; i++){
			float z = h[i];
			int v = z < -1e8f ? 0 : 40 + (int)fminf(215.0f, fmaxf(0.0f, (z + 10.0f) * 2.5f));
			fputc(v, f);
		}
		fclose(f);
	}
};

/* Bounds-only COL1 record for a visual building: the engine needs a
 * collision model per building for its bounds (culling) and turns collision
 * off when it has no primitives; the real collision is the separate VCS
 * collision layer (vcsdump colinst). */
void
writeBoundsCol(FILE *f, const char *name, const Building &b)
{
	V3d mn = b.pos[0], mx = b.pos[0];
	for(const V3d &p : b.pos){
		mn.x = fminf(mn.x, p.x); mn.y = fminf(mn.y, p.y); mn.z = fminf(mn.z, p.z);
		mx.x = fmaxf(mx.x, p.x); mx.y = fmaxf(mx.y, p.y); mx.z = fmaxf(mx.z, p.z);
	}
	V3d c = scale(add(mn, mx), 0.5f);
	float r = 0.0f;
	for(const V3d &p : b.pos)
		r = fmaxf(r, length(sub(p, c)));
	float body[10] = { r, c.x, c.y, c.z, mn.x, mn.y, mn.z, mx.x, mx.y, mx.z };
	uint32 counts[5] = { 0, 0, 0, 0, 0 };	// spheres, lines, boxes, vertices, faces
	char nm[22];
	memset(nm, 0, sizeof(nm));
	strncpy(nm, name, 21);
	uint32 size = 22 + 2 + sizeof(body) + sizeof(counts);
	uint16 id = 0;
	fwrite("COLL", 1, 4, f);
	fwrite(&size, 4, 1, f);
	fwrite(nm, 1, 22, f);
	fwrite(&id, 2, 1, f);
	fwrite(body, 4, 10, f);
	fwrite(counts, 4, 5, f);
}

bool
exportPass(int p)
{
	return p == SECLIST_UNDERWATER || p == SECLIST_ROADS || p == SECLIST_NORMAL ||
	       p == SECLIST_NOZWRITE || p == SECLIST_TRANSPARENT;
}

int
convert(Level &lev, const char *prefix, int firstModelId)
{
	for(int n = 0; n < lev.numSectors; n++)
		loadSector(lev, n);
	loadAreas(lev);

	std::vector<Building> blds(0x8000);
	for(int i = 0; i < 0x8000; i++){ blds[i].id = i; blds[i].sector = -1; blds[i].hasRef = false; blds[i].transparent = false; }
	int badParts = 0;
	for(int n = 0; n < lev.numWorldSectors; n++){
		Sector *s = lev.sectors[n];
		int secx, secy;
		if(s == nil || s->passes[0] == nil || !worldSectorCell(lev, n, secx, secy))
			continue;
		V3d origin = sectorOrigin(secx, secy);
		for(int p = 0; p < SECLIST_END; p++){
			if(!exportPass(p)) continue;
			for(sGeomInstance *inst = s->passes[p]; inst != s->passes[p+1]; inst++){
				Building &b = blds[inst->GetId()];
				bool seen = false;
				for(int r : b.resIds) if(r == inst->resId) seen = true;
				if(seen) continue;
				if(inst->resId >= lev.chunk->numResources) continue;
				if(b.sector < 0) b.sector = n;
				b.resIds.push_back(inst->resId);
				if(p == SECLIST_TRANSPARENT) b.transparent = true;
				if(!addPart(lev, b, inst, origin)) badParts++;
			}
		}
	}

	char path[128];
	sprintf(path, "%s.ide", prefix);
	FILE *ide = fopen(path, "w");
	sprintf(path, "%s.ipl", prefix);
	FILE *ipl = fopen(path, "w");
	if(ide == nil || ipl == nil)
		return fail("can't write ide/ipl for", prefix);
	sprintf(path, "%s_bounds.col", prefix);
	FILE *boundsCol = fopen(path, "wb");
	if(boundsCol == nil)
		return fail("can't write", path);
	fprintf(ide, "# %s: converted VCS world buildings (vcsworld)\nobjs\n", prefix);
	fprintf(ipl, "# %s: converted VCS world buildings (vcsworld)\ninst\n", prefix);

	TopView top;
	std::vector<std::vector<int>> sectorTex(lev.numWorldSectors);
	int written = 0, empty = 0, tooBig = 0, modelId = firstModelId;
	long tris = 0;
	for(auto &b : blds){
		if(b.sector < 0) continue;
		if(b.tris.empty()){ empty++; continue; }
		if(b.pos.size() > 0xFFFF){ tooBig++; continue; }
		char name[32], txd[32];
		sprintf(name, "%s_%04d", prefix, b.id);
		sprintf(txd, "%s_s%03d", prefix, b.sector);
		if(!writeDff(b, prefix, name)) continue;
		writeBoundsCol(boundsCol, name, b);
		written++;
		tris += (long)b.tris.size();
		for(int t : b.texIds){
			auto &v = sectorTex[b.sector];
			bool have = false;
			for(int x : v) if(x == t) have = true;
			if(!have) v.push_back(t);
		}
		// flags: 4 = draw last (alpha)
		fprintf(ide, "%d, %s, %s, 1, 250, %d\n", modelId, name, txd, b.transparent ? 4 : 0);
		Quat q = conj(b.ref.getRotation());
		fprintf(ipl, "%d, %s, 0, %f, %f, %f, 1, 1, 1, %g, %g, %g, %g\n", modelId, name,
			b.ref.pos.x, b.ref.pos.y, b.ref.pos.z, q.x, q.y, q.z, q.w);
		for(auto &t : b.tris){
			V3d w[3];
			for(int k = 0; k < 3; k++){
				V3d m = b.pos[t.v[k]];
				w[k] = add(add(add(scale(b.ref.right, m.x), scale(b.ref.up, m.y)), scale(b.ref.at, m.z)), b.ref.pos);
			}
			top.tri(w[0], w[1], w[2]);
		}
		modelId++;
	}
	fprintf(ide, "end\n");
	fprintf(ipl, "end\n");
	fclose(ide);
	fclose(ipl);
	fclose(boundsCol);

	// One TXD per world sector with the textures of the buildings exported there.
	int txds = 0, texOk = 0, texBad = 0;
	for(int n = 0; n < lev.numWorldSectors; n++){
		if(sectorTex[n].empty()) continue;
		TexDictionary *dict = TexDictionary::create();
		for(int id : sectorTex[n]){
			Resource *r = &lev.chunk->resourceTable[id];
			rw::Raster *ras = r->raw ? convertRasterPS2(&r->raster->ps2) : nil;
			if(ras == nil){ texBad++; continue; }
			Texture *t = Texture::create(ras);
			texName(t->name, prefix, id);
			t->setFilter(Texture::LINEAR);
			dict->add(t);
			texOk++;
		}
		sprintf(path, "%s_s%03d.txd", prefix, n);
		StreamFile out;
		if(out.open(path, "wb")){
			dict->streamWrite(&out);
			out.close();
			txds++;
		}
		dict->destroy();
	}
	sprintf(path, "%s_top.pgm", prefix);
	top.write(path);
	printf("%s: %d buildings written (%ld triangles), %d empty, %d too big, %d parts with bad packets\n",
		prefix, written, tris, empty, tooBig, badParts);
	printf("%s: %d TXDs, %d textures (%d failed), model ids %d..%d\n",
		prefix, txds, texOk, texBad, firstModelId, modelId - 1);
	return 0;
}

}	// namespace

int
main(int argc, char *argv[])
{
	if(argc < 4)
		return fail("usage: vcsworld level.lvl level.img stats", nil);
	if(sizeof(void*) != 4)
		return fail("must be built as a 32-bit program", nil);
	rw::Engine::init();
	gta::attachPlugins();
	rw::Engine::open(nil);
	rw::Engine::start();
	rw::Texture::setCreateDummies(1);

	Level lev;
	if(!loadLevel(lev, argv[1], argv[2]))
		return 1;
	if(strcmp(argv[3], "stats") == 0)
		return stats(lev);
	if(strcmp(argv[3], "convert") == 0){
		if(argc < 6)
			return fail("usage: vcsworld level.lvl level.img convert <prefix> <first model id>", nil);
		rw::version = 0x34003;
		rw::platform = PLATFORM_D3D8;
		return convert(lev, argv[4], atoi(argv[5]));
	}
	return fail("unknown mode:", argv[3]);
}
