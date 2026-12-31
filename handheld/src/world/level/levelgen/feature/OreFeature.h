#ifndef NET_MINECRAFT_WORLD_LEVEL_LEVELGEN_FEATURE__OreFeature_H__
#define NET_MINECRAFT_WORLD_LEVEL_LEVELGEN_FEATURE__OreFeature_H__

//package net.minecraft.world.level.levelgen.feature;

#include "Feature.h"
#include "../../Level.h"
#include "../../chunk/LevelChunk.h"
#include "../../tile/Tile.h"
#include "../../material/Material.h"
#include "../../../../util/Mth.h"
#include "../../../../util/Random.h"

class OreFeature: public Feature {
    int tile;
    int count;

public:
	OreFeature(int tile, int count) {
        this->tile = tile;
        this->count = count;
    }

    bool place(Level* level, Random* random, int x, int y, int z) {

        float dir = random->nextFloat() * Mth::PI;

        float x0 = x + 8 + Mth::sin(dir) * count / 8;
        float x1 = x + 8 - Mth::sin(dir) * count / 8;
        float z0 = z + 8 + Mth::cos(dir) * count / 8;
        float z1 = z + 8 - Mth::cos(dir) * count / 8;

        float y0 = (float)(y + random->nextInt(3) + 2);
        float y1 = (float)(y + random->nextInt(3) + 2);


        for (int D = 0; D <= count; D++) {
			float d = (float) D;
            float xx = x0 + (x1 - x0) * d / count;
            float yy = y0 + (y1 - y0) * d / count;
            float zz = z0 + (z1 - z0) * d / count;

            float ss = random->nextFloat() * count / 16;
            float sSin = (Mth::sin(d * Mth::PI / count) + 1) * ss + 1;
            float r = sSin;
            float hr = sSin;
            float halfR = r * 0.5f;
            float halfHR = hr * 0.5f;
            float invHalfR = 1.0f / halfR;
            float invHalfHR = 1.0f / halfHR;

            int xt0 = (int) (xx - halfR);
            int yt0 = (int) (yy - halfHR);
            int zt0 = (int) (zz - halfR);

            int xt1 = (int) (xx + halfR);
            int yt1 = (int) (yy + halfHR);
            int zt1 = (int) (zz + halfR);

            if (yt0 < 0) yt0 = 0;
            if (yt1 >= Level::DEPTH) yt1 = Level::DEPTH - 1;
            if (yt0 > yt1) continue;

            const unsigned char rockId = (unsigned char)Tile::rock->id;
            int cachedCx = -999999, cachedCz = -999999;
            LevelChunk* cachedChunk = NULL;

            for (int x2 = xt0; x2 <= xt1; x2++) {
                float xd = ((x2 + 0.5f) - xx) * invHalfR;
                float xd2 = xd * xd;
                if (xd2 < 1.0f) {
                    const int cx = x2 >> 4;
                    const int lx = x2 & 15;
                    for (int z2 = zt0; z2 <= zt1; z2++) {
                        float zd = ((z2 + 0.5f) - zz) * invHalfR;
                        float xz2 = xd2 + zd * zd;
                        if (xz2 < 1.0f) {
                            const int cz = z2 >> 4;
                            if (cx != cachedCx || cz != cachedCz) {
                                cachedCx = cx;
                                cachedCz = cz;
                                cachedChunk = level->getChunk(cx, cz);
                            }
                            if (!cachedChunk || cachedChunk->isEmpty()) continue;
                            const int lz = z2 & 15;
                            const unsigned char* blocks = cachedChunk->getBlockData();
                            const int colOff = (lx << 11) | (lz << 7);
                            for (int y2 = yt0; y2 <= yt1; y2++) {
                                float yd = ((y2 + 0.5f) - yy) * invHalfHR;
                                if (xz2 + yd * yd < 1.0f) {
                                    if (blocks[colOff | y2] == rockId) {
                                        cachedChunk->setTile(lx, y2, lz, tile);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }


        return true;
    }
};

#endif /*NET_MINECRAFT_WORLD_LEVEL_LEVELGEN_FEATURE__OreFeature_H__*/
