#include "Level.h"
#include "LightUpdate.h"
#include "chunk/LevelChunk.h"
#include "tile/Tile.h"

//LightUpdate::LightUpdate()
//:
//	layer(&LightLayer::Sky),
//	x0(0),
//	y0(0),
//	z0(0),
//	x1(1),
//	y1(1),
//	z1(1)
//{} // for using std::set

LightUpdate::LightUpdate(const LightUpdate* t)
:
	layer(t->layer),
	x0(t->x0),
	y0(t->y0),
	z0(t->z0),
	x1(t->x1),
	y1(t->y1),
	z1(t->z1)
{

}

LightUpdate::LightUpdate(const LightUpdate& t)
:
	layer(t.layer),
	x0(t.x0),
	y0(t.y0),
	z0(t.z0),
	x1(t.x1),
	y1(t.y1),
	z1(t.z1)
{

}

LightUpdate::LightUpdate(const LightLayer& _layer, int _x0, int _y0, int _z0, int _x1, int _y1, int _z1)
:
    layer(&_layer),
    x0(_x0),
    y0(_y0),
    z0(_z0),
    x1(_x1),
    y1(_y1),
    z1(_z1)
{
}

void LightUpdate::operator=(const LightUpdate* t)
{
	layer = t->layer;
	x0 = t->x0;
	y0 = t->y0;
	z0 = t->z0;
	x1 = t->x1;
	y1 = t->y1;
	z1 = t->z1;
}

void LightUpdate::update(Level* level)
{
    int xd = (x1 - x0) + 1;
    int yd = (y1 - y0) + 1;
    int zd = (z1 - z0) + 1;
    int size = xd * yd * zd;
    if (size > 16 * 16 * 128) {
        //System.out.println("Light too large, skipping!");
        return;
    }


    int lastxc = 0;
    int lastzc = 0;
    bool hasLast = false;
    bool lastOk = false;
    LevelChunk* lastChunk = NULL;

    const bool isSky = (layer == &LightLayer::Sky);
    const bool isBlock = (layer == &LightLayer::Block);
    const int surrounding = layer->surrounding;

    for (int x = x0; x <= x1; x++)
        for (int z = z0; z <= z1; z++) {
            const int xc = x >> 4;
            const int zc = z >> 4;
            const int lx = x & 15;
            const int lz = z & 15;
            const bool interior = (lx > 0 && lx < 15 && lz > 0 && lz < 15);

            if (!hasLast || xc != lastxc || zc != lastzc) {
                lastxc = xc;
                lastzc = zc;
                hasLast = true;
                if (level->hasChunk(xc, zc)) {
                    lastChunk = level->getChunk(xc, zc);
                    lastOk = (lastChunk != NULL && !lastChunk->isEmpty());
                } else {
                    lastChunk = NULL;
                    lastOk = false;
                }
            }

            bool ok = lastOk;
            if (ok && !interior) {
                int xMin = (x > 0) ? (x - 1) : 0;
                int xMax = (x < LEVEL_WIDTH - 1) ? (x + 1) : (LEVEL_WIDTH - 1);
                int zMin = (z > 0) ? (z - 1) : 0;
                int zMax = (z < LEVEL_DEPTH - 1) ? (z + 1) : (LEVEL_DEPTH - 1);
                ok = level->hasChunksAt(xMin, 0, zMin, xMax, 0, zMax);
            }

            if (ok) {
                if (y0 < 0) y0 = 0;
                if (y1 >= Level::DEPTH) y1 = Level::DEPTH - 1;

                LevelChunk* lc = lastChunk;
                const unsigned char* blocks = lc->getBlockData();
                const int colOff = (lx << 11) | (lz << 7);
                const int colH = lc->heightmap[(lz << 4) | lx] & 0xff;
                DataLayer& lightLayer = isSky ? lc->skyLight : lc->blockLight;

                for (int y = y0; y <= y1; y++) {
                    int old = (isSky || isBlock) ? lightLayer.get(lx, y, lz) : 0;

                    int target = 0;
                    int tile = blocks[colOff | y] & 0xff;
                    int block = Tile::lightBlock[tile];
                    if (block == 0) block = 1;
                    int emit = 0;
                    if (isSky) {
                        if (y >= colH) emit = 15;
                    } else if (isBlock) {
                        emit = Tile::lightEmission[tile];
                    }

                    if (block >= 15 && emit == 0) {
                        target = 0;
                    } else if (interior && (isSky || isBlock)) {
                        int d0 = lightLayer.get(lx - 1, y, lz);
                        int d1 = lightLayer.get(lx + 1, y, lz);
                        int d2 = (y > 0) ? lightLayer.get(lx, y - 1, lz) : surrounding;
                        int d3 = (y + 1 < Level::DEPTH) ? lightLayer.get(lx, y + 1, lz) : surrounding;
                        int d4 = lightLayer.get(lx, y, lz - 1);
                        int d5 = lightLayer.get(lx, y, lz + 1);

                        target = d0;
                        if (d1 > target) target = d1;
                        if (d2 > target) target = d2;
                        if (d3 > target) target = d3;
                        if (d4 > target) target = d4;
                        if (d5 > target) target = d5;
                        target -= block;
                        if (target < 0) target = 0;

                        if (emit > target) target = emit;
                    } else {
                        int d0 = level->getBrightness(*layer, x - 1, y, z);
                        int d1 = level->getBrightness(*layer, x + 1, y, z);
                        int d2 = (y > 0) ? lightLayer.get(lx, y - 1, lz) : surrounding;
                        int d3 = (y + 1 < Level::DEPTH) ? lightLayer.get(lx, y + 1, lz) : surrounding;
                        int d4 = level->getBrightness(*layer, x, y, z - 1);
                        int d5 = level->getBrightness(*layer, x, y, z + 1);

                        target = d0;
                        if (d1 > target) target = d1;
                        if (d2 > target) target = d2;
                        if (d3 > target) target = d3;
                        if (d4 > target) target = d4;
                        if (d5 > target) target = d5;
                        target -= block;
                        if (target < 0) target = 0;

                        if (emit > target) target = emit;
                    }

                    if (old != target) {
                        level->setBrightness(*layer, x, y, z, target);
                        int t = target - 1;
                        if (t < 0) t = 0;
                        if (interior && isSky) {
                            const char* hmap = lc->heightmap;
                            int exp;
                            exp = (y >= (hmap[(lz << 4) | (lx - 1)] & 0xff)) ? 15 : t;
                            if (lightLayer.get(lx - 1, y, lz) != exp) level->updateLight(*layer, x - 1, y, z, x - 1, y, z);
                            if (y > 0) {
                                exp = ((y - 1) >= colH) ? 15 : t;
                                if (lightLayer.get(lx, y - 1, lz) != exp) level->updateLight(*layer, x, y - 1, z, x, y - 1, z);
                            }
                            exp = (y >= (hmap[((lz - 1) << 4) | lx] & 0xff)) ? 15 : t;
                            if (lightLayer.get(lx, y, lz - 1) != exp) level->updateLight(*layer, x, y, z - 1, x, y, z - 1);

                            if (x + 1 >= x1) {
                                exp = (y >= (hmap[(lz << 4) | (lx + 1)] & 0xff)) ? 15 : t;
                                if (lightLayer.get(lx + 1, y, lz) != exp) level->updateLight(*layer, x + 1, y, z, x + 1, y, z);
                            }
                            if (y + 1 >= y1 && y + 1 < Level::DEPTH) {
                                exp = ((y + 1) >= colH) ? 15 : t;
                                if (lightLayer.get(lx, y + 1, lz) != exp) level->updateLight(*layer, x, y + 1, z, x, y + 1, z);
                            }
                            if (z + 1 >= z1) {
                                exp = (y >= (hmap[((lz + 1) << 4) | lx] & 0xff)) ? 15 : t;
                                if (lightLayer.get(lx, y, lz + 1) != exp) level->updateLight(*layer, x, y, z + 1, x, y, z + 1);
                            }
                        } else if (interior && isBlock) {
                            int exp, nt;
                            nt = blocks[((lx - 1) << 11) | (lz << 7) | y] & 0xff;
                            exp = Tile::lightEmission[nt] > t ? Tile::lightEmission[nt] : t;
                            if (lightLayer.get(lx - 1, y, lz) != exp) level->updateLight(*layer, x - 1, y, z, x - 1, y, z);
                            if (y > 0) {
                                nt = blocks[colOff | (y - 1)] & 0xff;
                                exp = Tile::lightEmission[nt] > t ? Tile::lightEmission[nt] : t;
                                if (lightLayer.get(lx, y - 1, lz) != exp) level->updateLight(*layer, x, y - 1, z, x, y - 1, z);
                            }
                            nt = blocks[(lx << 11) | ((lz - 1) << 7) | y] & 0xff;
                            exp = Tile::lightEmission[nt] > t ? Tile::lightEmission[nt] : t;
                            if (lightLayer.get(lx, y, lz - 1) != exp) level->updateLight(*layer, x, y, z - 1, x, y, z - 1);

                            if (x + 1 >= x1) {
                                nt = blocks[((lx + 1) << 11) | (lz << 7) | y] & 0xff;
                                exp = Tile::lightEmission[nt] > t ? Tile::lightEmission[nt] : t;
                                if (lightLayer.get(lx + 1, y, lz) != exp) level->updateLight(*layer, x + 1, y, z, x + 1, y, z);
                            }
                            if (y + 1 >= y1 && y + 1 < Level::DEPTH) {
                                nt = blocks[colOff | (y + 1)] & 0xff;
                                exp = Tile::lightEmission[nt] > t ? Tile::lightEmission[nt] : t;
                                if (lightLayer.get(lx, y + 1, lz) != exp) level->updateLight(*layer, x, y + 1, z, x, y + 1, z);
                            }
                            if (z + 1 >= z1) {
                                nt = blocks[(lx << 11) | ((lz + 1) << 7) | y] & 0xff;
                                exp = Tile::lightEmission[nt] > t ? Tile::lightEmission[nt] : t;
                                if (lightLayer.get(lx, y, lz + 1) != exp) level->updateLight(*layer, x, y, z + 1, x, y, z + 1);
                            }
                        } else {
                            level->updateLightIfOtherThan(*layer, x - 1, y, z, t);
                            level->updateLightIfOtherThan(*layer, x, y - 1, z, t);
                            level->updateLightIfOtherThan(*layer, x, y, z - 1, t);

                            if (x + 1 >= x1) level->updateLightIfOtherThan(*layer, x + 1, y, z, t);
                            if (y + 1 >= y1) level->updateLightIfOtherThan(*layer, x, y + 1, z, t);
                            if (z + 1 >= z1) level->updateLightIfOtherThan(*layer, x, y, z + 1, t);
                        }
                    }
                }
            }
        }
}

bool LightUpdate::expandToContain(int _x0, int _y0, int _z0, int _x1, int _y1, int _z1) {
    if (_x0 >= x0 && _y0 >= y0 && _z0 >= z0 && _x1 <= x1 && _y1 <= y1 && _z1 <= z1) return true;

    int r = 1;
    if (_x0 >= x0 - r && _y0 >= y0 - r && _z0 >= z0 - r && _x1 <= x1 + r && _y1 <= y1 + r && _z1 <= z1 + r) {
        int xs = x1 - x0;
        int ys = y1 - y0;
        int zs = z1 - z0;

        if (_x0 > x0) _x0 = x0;
        if (_y0 > y0) _y0 = y0;
        if (_z0 > z0) _z0 = z0;
        if (_x1 < x1) _x1 = x1;
        if (_y1 < y1) _y1 = y1;
        if (_z1 < z1) _z1 = z1;

        int _xs = _x1 - _x0;
        int _ys = _y1 - _y0;
        int _zs = _z1 - _z0;

        int os = xs * ys * zs;
        int ns = _xs * _ys * _zs;
        if (ns - os <= 2) {
            x0 = _x0;
            y0 = _y0;
            z0 = _z0;
            x1 = _x1;
            y1 = _y1;
            z1 = _z1;
            return true;
        }
    }
    return false;
}