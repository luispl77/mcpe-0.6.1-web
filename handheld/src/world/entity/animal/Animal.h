#ifndef NET_MINECRAFT_WORLD_ENTITY_ANIMAL__Animal_H__
#define NET_MINECRAFT_WORLD_ENTITY_ANIMAL__Animal_H__

//package net.minecraft.world.entity.animal;

#include "../AgableMob.h"
#include "../Creature.h"

class Level;
class Entity;
class Player;
class ItemInstance;
class CompoundTag;

class Animal:   public AgableMob,
                public Creature
{
	typedef AgableMob super;

public:
    Animal(Level* level);

	//@Override
	bool hurt(Entity* source, int dmg);

    bool canSpawn();

    int getAmbientSoundInterval();

	int getCreatureBaseType() const;

	bool removeWhenFarAway();

	void aiStep();
	bool interact(Player* player);
	void handleEntityEvent(char id);

	void addAdditonalSaveData(CompoundTag* tag);
	void readAdditionalSaveData(CompoundTag* tag);

	virtual bool isFood(const ItemInstance* item) const;
	bool isInLove();
	void setInLove(int ticks);
	bool canMate(Animal* other);
	bool canBeFed(const ItemInstance* item);
	void spawnHeartParticles();

protected:
	float getWalkTargetValue(int x, int y, int z);
	Entity* findAttackTarget();
	void updateAi();
	virtual Animal* getBreedOffspring(Animal* target);

	Animal* findMateTarget();
	Player* findFoodPlayerTarget();
	Animal* findParentTarget();
	void breedWith(Animal* mate);

private:
	int inLove;
	int loveTime;
	int feedCooldown;
	int temptRepathTick;
};

#endif /*NET_MINECRAFT_WORLD_ENTITY_ANIMAL__Animal_H__*/
