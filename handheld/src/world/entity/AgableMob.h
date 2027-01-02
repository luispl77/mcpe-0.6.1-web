#ifndef NET_MINECRAFT_WORLD_ENTITY__AgableMob_H__
#define NET_MINECRAFT_WORLD_ENTITY__AgableMob_H__

#include "PathfinderMob.h"

//package net.minecraft.world.entity;

class AgableMob: public PathfinderMob
{
    typedef PathfinderMob super;
public:
    AgableMob(Level* level);

    int getAge();
    void setAge(int age);
    bool isBaby();
    bool isBreedCooldown();

    void addAdditonalSaveData(CompoundTag* tag);
    void readAdditionalSaveData(CompoundTag* tag);

    void aiStep();
protected:
	static const int DATA_FLAGS_ID = 14;
	// Flags values are bit shifted
	static const int DATAFLAG_ISBABY = 0;
	static const int DATAFLAG_INLOVE = 1;
	static const int DATAFLAG_BREED_COOLDOWN = 2;
private:
    int age;
};

#endif /*NET_MINECRAFT_WORLD_ENTITY__AgableMob_H__*/
