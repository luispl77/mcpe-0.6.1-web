#include "Animal.h"
#include "../EntityEvent.h"
#include "../EntityTypes.h"
#include "../player/Player.h"
#include "../player/Inventory.h"
#include "../../item/Item.h"
#include "../../item/ItemInstance.h"
#include "../../level/Level.h"
#include "../../level/tile/Tile.h"
#include "../../../nbt/CompoundTag.h"

Animal::Animal( Level* level )
:   super(level),
    inLove(0),
    loveTime(0),
    feedCooldown(0),
    temptRepathTick(0)
{
}

bool Animal::hurt( Entity* source, int dmg )
{
    fleeTime = 3 * SharedConstants::TicksPerSecond;
    attackTargetId = 0;
    setInLove(0);
    loveTime = 0;
    return super::hurt(source, dmg);
}

bool Animal::canSpawn()
{
    int xt = Mth::floor(x);
    int yt = Mth::floor(bb.y0);
    int zt = Mth::floor(z);
    return level->getTile(xt, yt - 1, zt) == ((Tile*)Tile::grass)->id && level->getRawBrightness(xt, yt, zt) > 8 && super::canSpawn();
}

int Animal::getAmbientSoundInterval()
{
    return 12 * SharedConstants::TicksPerSecond;
}

float Animal::getWalkTargetValue( int x, int y, int z )
{
    if (level->getTile(x, y - 1, z) == ((Tile*)Tile::grass)->id) return 10;
    return level->getBrightness(x, y, z) - 0.5f;
}

bool Animal::isFood( const ItemInstance* item ) const
{
    return item != NULL && item->id == Item::wheat->id;
}

bool Animal::isInLove()
{
    if (!level->isClientSide) {
        return inLove > 0;
    } else {
        return entityData.getFlag<SynchedEntityData::TypeChar>(DATA_FLAGS_ID, DATAFLAG_INLOVE);
    }
}

void Animal::setInLove( int ticks )
{
    if (ticks < 0) ticks = 0;
    bool wasInLove = (inLove > 0);
    bool nowInLove = (ticks > 0);
    inLove = ticks;
    if (!wasInLove && nowInLove) {
        entityData.setFlag<SynchedEntityData::TypeChar>(DATA_FLAGS_ID, DATAFLAG_INLOVE);
    } else if (wasInLove && !nowInLove) {
        entityData.clearFlag<SynchedEntityData::TypeChar>(DATA_FLAGS_ID, DATAFLAG_INLOVE);
    }
}

bool Animal::canMate( Animal* other )
{
    if (!other || other == this) return false;
    if (!other->isAlive()) return false;
    if (other->getEntityTypeId() != getEntityTypeId()) return false;
    if (!isInLove() || !other->isInLove()) return false;
    if (isBaby() || other->isBaby()) return false;
    if (getAge() != 0 || other->getAge() != 0) return false;
    return true;
}

bool Animal::canBeFed( const ItemInstance* item )
{
    if (!isFood(item)) return false;
    if (isBaby()) return true;
    return !isInLove() && !isBreedCooldown();
}

void Animal::spawnHeartParticles()
{
    for (int i = 0; i < 7; ++i) {
        float xa = random.nextGaussian() * 0.02f;
        float ya = random.nextGaussian() * 0.02f;
        float za = random.nextGaussian() * 0.02f;
        level->addParticle(
            PARTICLETYPE(heart),
            x + random.nextFloat() * bbWidth * 2.0f - bbWidth,
            y + 0.5f + random.nextFloat() * bbHeight,
            z + random.nextFloat() * bbWidth * 2.0f - bbWidth,
            xa, ya, za
        );
    }
}

void Animal::handleEntityEvent( char id )
{
    if (id == EntityEvent::IN_LOVE_HEARTS) {
        spawnHeartParticles();
    } else {
        super::handleEntityEvent(id);
    }
}

bool Animal::interact( Player* player )
{
    if (!player || !player->inventory) {
        return super::interact(player);
    }
    ItemInstance* item = player->inventory->getSelected();
    if (item && isFood(item)) {
        if (!isBaby() && !isInLove() && !isBreedCooldown()) {
            if (feedCooldown > 0) return true;
            feedCooldown = 10;
            if (!player->abilities.instabuild) {
                item->count--;
                if (item->count <= 0) {
                    player->inventory->clearSlot(player->inventory->selected);
                }
            }
            if (!level->isClientSide) {
                setInLove(600);
                loveTime = 0;
                attackTargetId = 0;
                level->broadcastEntityEvent(this, EntityEvent::IN_LOVE_HEARTS);
#ifndef STANDALONE_SERVER
                spawnHeartParticles();
#endif
            }
            return true;
        } else if (isBaby()) {
            if (feedCooldown > 0) return true;
            feedCooldown = 10;
            if (!player->abilities.instabuild) {
                item->count--;
                if (item->count <= 0) {
                    player->inventory->clearSlot(player->inventory->selected);
                }
            }
            if (!level->isClientSide) {
                int remaining = -getAge();
                int boost = remaining / 10;
                if (boost < SharedConstants::TicksPerSecond * 60) {
                    boost = SharedConstants::TicksPerSecond * 60;
                }
                int nextAge = getAge() + boost;
                if (nextAge > 0) nextAge = 0;
                setAge(nextAge);
                level->broadcastEntityEvent(this, EntityEvent::IN_LOVE_HEARTS);
#ifndef STANDALONE_SERVER
                spawnHeartParticles();
#endif
            }
            return true;
        }
    }
    return super::interact(player);
}

void Animal::aiStep()
{
    super::aiStep();

    if (feedCooldown > 0) {
        --feedCooldown;
    }

    if (!level->isClientSide) {
        if (getAge() != 0 && inLove > 0) {
            setInLove(0);
            loveTime = 0;
        }
        if (inLove > 0) {
            int nextLove = inLove - 1;
            setInLove(nextLove);
            if (nextLove == 0) {
                loveTime = 0;
            } else if ((nextLove % 30) == 0) {
                level->broadcastEntityEvent(this, EntityEvent::IN_LOVE_HEARTS);
#ifndef STANDALONE_SERVER
                spawnHeartParticles();
#endif
            }
        }
    }
}

Animal* Animal::findMateTarget()
{
    if (inLove <= 0 || getAge() != 0) return NULL;
    float r = 8.0f;
    EntityList others;
    level->getEntitiesOfType(getEntityTypeId(), bb.grow(r, r, r), others);
    Animal* closest = NULL;
    float bestDist = 1e9f;
    for (unsigned int i = 0; i < others.size(); ++i) {
        Animal* p = (Animal*)others[i];
        if (canMate(p)) {
            float d = distanceToSqr(p);
            if (d < bestDist) {
                bestDist = d;
                closest = p;
            }
        }
    }
    return closest;
}

Player* Animal::findFoodPlayerTarget()
{
    float maxR = 10.0f;
    float bestDistSq = maxR * maxR;
    Player* closest = NULL;
    for (unsigned int i = 0; i < level->players.size(); ++i) {
        Player* p = level->players[i];
        if (!p || !p->isAlive() || !p->inventory) continue;
        if (!isFood(p->inventory->getSelected())) continue;
        float dSq = distanceToSqr(p);
        if (dSq < bestDistSq) {
            bestDistSq = dSq;
            closest = p;
        }
    }
    return closest;
}

Animal* Animal::findParentTarget()
{
    if (!isBaby()) return NULL;
    float r = 8.0f;
    EntityList others;
    level->getEntitiesOfType(getEntityTypeId(), bb.grow(r, 4.0f, r), others);
    Animal* closest = NULL;
    float bestDistSq = 9.0f * 9.0f;
    for (unsigned int i = 0; i < others.size(); ++i) {
        Animal* p = (Animal*)others[i];
        if (!p || p == this || !p->isAlive() || p->isBaby()) continue;
        float dSq = distanceToSqr(p);
        if (dSq >= 3.0f * 3.0f && dSq < bestDistSq) {
            bestDistSq = dSq;
            closest = p;
        }
    }
    return closest;
}

Entity* Animal::findAttackTarget()
{
    if (fleeTime > 0) return NULL;

    // Priority 1: seek a mate while in love
    if (inLove > 0 && getAge() == 0) {
        Animal* mate = findMateTarget();
        if (mate) return mate;
    }

    // Priority 2: lure toward nearest player holding this animal's food
    Player* foodPlayer = findFoodPlayerTarget();
    if (foodPlayer) return foodPlayer;

    // Priority 3: babies follow nearby adult of the same species
    if (isBaby()) {
        Animal* parent = findParentTarget();
        if (parent) return parent;
    }

    return NULL;
}

void Animal::breedWith( Animal* mate )
{
    if (!mate || level->isClientSide) return;
    Animal* baby = getBreedOffspring(mate);
    if (!baby) return;

    setAge(6000);
    mate->setAge(6000);
    setInLove(0);
    mate->setInLove(0);
    loveTime = 0;
    mate->loveTime = 0;
    attackTargetId = 0;
    mate->attackTargetId = 0;
    clearPath();
    mate->clearPath();

    baby->setAge(-24000);
    float bx = (x + mate->x) * 0.5f;
    float by = (y > mate->y) ? y : mate->y;
    float bz = (z + mate->z) * 0.5f;
    baby->moveTo(bx, by, bz, yRot, 0.0f);
    level->addEntity(baby);
    level->broadcastEntityEvent(baby, EntityEvent::IN_LOVE_HEARTS);
#ifndef STANDALONE_SERVER
    baby->spawnHeartParticles();
#endif
}

void Animal::updateAi()
{
    if (attackTargetId != 0) {
        Entity* target = level->getEntity(attackTargetId);
        bool keep = false;
        if (target && target->isAlive() && fleeTime <= 0) {
            float d = target->distanceTo(this);
            if (target->isPlayer()) {
                Player* p = (Player*)target;
                if (d <= 10.5f && p->inventory && isFood(p->inventory->getSelected())) {
                    if (inLove > 0 && findMateTarget() != NULL) {
                        keep = false;
                    } else {
                        keep = true;
                        if (d >= 2.2f && ++temptRepathTick >= 10) {
                            temptRepathTick = 0;
                            clearPath();
                        }
                    }
                }
            } else if (target->getCreatureBaseType() == MobTypes::BaseCreature) {
                Animal* other = (Animal*)target;
                if (inLove > 0) {
                    keep = canMate(other) && d <= 16.0f;
                    if (keep && d >= 1.8f && ++temptRepathTick >= 10) {
                        temptRepathTick = 0;
                        clearPath();
                    }
                } else if (isBaby()) {
                    if (!other->isBaby() && other->getEntityTypeId() == getEntityTypeId()
                        && d > 2.5f && d <= 10.0f && findFoodPlayerTarget() == NULL) {
                        keep = true;
                    }
                }
            }
        }
        if (!keep) {
            attackTargetId = 0;
            loveTime = 0;
            temptRepathTick = 0;
            clearPath();
        }
    }

    super::updateAi();

    if (attackTargetId != 0 && fleeTime <= 0) {
        Entity* target = level->getEntity(attackTargetId);
        if (target && target->isAlive()) {
            float d = target->distanceTo(this);
            if (target->isPlayer()) {
                noActionTime = 0;
                if (d < 2.2f) {
                    clearPath();
                    xxa = 0;
                    yya = 0;
                    yRotA = 0;
                    jumping = false;
                }
                lookAt(target, 30, 30);
            } else if (inLove > 0 && target->getCreatureBaseType() == MobTypes::BaseCreature) {
                Animal* mate = (Animal*)target;
                if (canMate(mate)) {
                    noActionTime = 0;
                    lookAt(mate, 30, 30);
                    if (d < 1.8f) {
                        clearPath();
                        xxa = 0;
                        yya = 0;
                        yRotA = 0;
                        jumping = false;
                    }
                    if (d < 2.8f) {
                        ++loveTime;
                        if (loveTime >= 20) {
                            breedWith(mate);
                        }
                    } else if (d > 3.5f) {
                        loveTime = 0;
                    }
                }
            }
        }
    }
}

Animal* Animal::getBreedOffspring( Animal* target )
{
    return NULL;
}

void Animal::addAdditonalSaveData( CompoundTag* tag )
{
    super::addAdditonalSaveData(tag);
    tag->putInt("InLove", inLove);
}

void Animal::readAdditionalSaveData( CompoundTag* tag )
{
    super::readAdditionalSaveData(tag);
    setInLove(tag->getInt("InLove"));
}

bool Animal::removeWhenFarAway()
{
    return false;
}

int Animal::getCreatureBaseType() const
{
    return MobTypes::BaseCreature;
}
