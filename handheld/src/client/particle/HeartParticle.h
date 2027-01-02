#ifndef NET_MINECRAFT_CLIENT_PARTICLE__HeartParticle_H__
#define NET_MINECRAFT_CLIENT_PARTICLE__HeartParticle_H__

//package net.minecraft.client.particle;

#include "Particle.h"

class HeartParticle: public Particle
{
	typedef Particle super;

public:
    float oSize;

    HeartParticle(Level* level, float x, float y, float z, float xa, float ya, float za, float scale = 2.0f)
    :   super(level, x, y, z, 0, 0, 0)
    {
        xd *= 0.01f;
        yd *= 0.01f;
        zd *= 0.01f;
        yd += 0.1f;

        size *= 0.75f;
        size *= scale;
        oSize = size;

        lifetime = 16;
        noPhysics = true;
        tex = 80; // row 5, col 0 in particles.png (red heart)
        rCol = gCol = bCol = 1.0f;
    }

    void render(Tesselator& t, float a, float xa, float ya, float za, float xa2, float za2) {
        float l = ((age + a) / lifetime) * 32.0f;
        if (l < 0.0f) l = 0.0f;
        if (l > 1.0f) l = 1.0f;

        size = oSize * l;
        super::render(t, a, xa, ya, za, xa2, za2);
    }

    void tick() {
        xo = x;
        yo = y;
        zo = z;

        if (age++ >= lifetime) remove();

        move(xd, yd, zd);
        if (y == yo) {
            xd *= 1.1f;
            zd *= 1.1f;
        }
        xd *= 0.86f;
        yd *= 0.86f;
        zd *= 0.86f;

        if (onGround) {
            xd *= 0.7f;
            zd *= 0.7f;
        }
    }
};

#endif /*NET_MINECRAFT_CLIENT_PARTICLE__HeartParticle_H__*/
