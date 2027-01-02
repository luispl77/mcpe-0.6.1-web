#include "ServerPlayer.h"

#include "../network/RakNetInstance.h"
#include "../network/packet/ContainerOpenPacket.h"
#include "../network/packet/ContainerClosePacket.h"
#include "../network/packet/ContainerSetDataPacket.h"
#include "../network/packet/ContainerSetSlotPacket.h"
#include "../network/packet/ContainerSetContentPacket.h"
#include "../network/packet/ChatPacket.h"
#include "../network/packet/EntityEventPacket.h"
#include "../network/packet/SetHealthPacket.h"
#include "../network/packet/TakeItemEntityPacket.h"
#include "../client/Minecraft.h"
#include "../world/level/tile/entity/FurnaceTileEntity.h"
#include "../world/inventory/FurnaceMenu.h"
#include "../world/inventory/FillingContainer.h"
#include "../world/inventory/ContainerMenu.h"
#include "../world/entity/EntityEvent.h"
#include "../network/packet/AnimatePacket.h"
#include "../world/level/tile/entity/ChestTileEntity.h"
#include "../network/packet/HurtArmorPacket.h"
#include "../network/ServerSideNetworkHandler.h"
#include "../world/entity/EntityTypes.h"
#include "../world/entity/projectile/Arrow.h"
#include "../world/level/Level.h"
#include "../world/level/material/Material.h"

ServerPlayer::ServerPlayer( Minecraft* minecraft, Level* level )
:   super(level, minecraft->isCreativeMode()),
	_mc(minecraft),
	_sentHealth(-999),
	_containerCounter(0),
	_containerOpenTick(0)
{
	// Real synced inventory via SendInventoryPacket so pickups honor full slots server-side
	hasFakeInventory = false;
	footSize = 0;
}

ServerPlayer::~ServerPlayer() {
	setContainerMenu(NULL);
}

int ServerPlayer::startSleepInBed(int x, int y, int z) {
	bool wasSleeping = isSleeping();
	int res = super::startSleepInBed(x, y, z);
	if (!wasSleeping && res == BedSleepingResult::OK && _mc && _mc->netCallback && level && !level->isClientSide) {
		int sleeping = 0;
		int total = 0;
		bool inLevel = false;
		for (unsigned int i = 0; i < level->players.size(); ++i) {
			Player* p = level->players[i];
			if (!p || p->removed) continue;
			if (p == this) inLevel = true;
			++total;
			if (p->isSleeping()) ++sleeping;
		}
		if (inLevel) {
			std::string pname = name.empty() ? std::string("Player") : name;
			char buf[128];
			if (total > 1) {
				snprintf(buf, sizeof(buf), "%s is sleeping in a bed (%d/%d)", pname.c_str(), sleeping, total);
			} else {
				snprintf(buf, sizeof(buf), "%s is sleeping in a bed", pname.c_str());
			}
			((ServerSideNetworkHandler*)_mc->netCallback)->displayGameMessage(std::string(buf));
		}
	}
	return res;
}

void ServerPlayer::stopSleepInBed(bool forcefulWakeUp, bool updateLevelList, bool saveRespawnPoint) {
	if(isSleeping()) {
		AnimatePacket packet(AnimatePacket::WAKE_UP, this);
		_mc->raknetInstance->send(owner, packet);
	}
	super::stopSleepInBed(forcefulWakeUp, updateLevelList, saveRespawnPoint);
}


void ServerPlayer::aiStep() {
    updateAttackAnim();
    super::aiStep();
}

void ServerPlayer::tick() {
	super::tick();

	if(!useItem.isNull())
		useItemDuration--;

	//LOGI("Server:tick. Cmenu: %p\n", containerMenu);
	if (containerMenu) {
		bool valid = true;
		if (containerMenu->containerType == ContainerType::CONTAINER) {
			ContainerMenu* cm = (ContainerMenu*)containerMenu;
			ChestTileEntity* ce = (ChestTileEntity*)cm->container;
			if (!ce || !ce->stillValid(this)) valid = false;
		} else if (containerMenu->containerType == ContainerType::FURNACE) {
			FurnaceMenu* fm = (FurnaceMenu*)containerMenu;
			if (!fm->furnace || !fm->furnace->stillValid(this)) valid = false;
		}
		if (!valid) {
			closeContainer();
		} else {
			containerMenu->broadcastChanges();
		}
	}

	if (health != _sentHealth) {
		_sentHealth = health;
		SetHealthPacket packet(health);
		_mc->raknetInstance->send(owner, packet);
	}
}

void ServerPlayer::die(Entity* source) {
	if (containerMenu)
		closeContainer();
	super::die(source);

	if (!_mc || !_mc->netCallback || !level || level->isClientSide)
		return;

	std::string victim = name.empty() ? std::string("Player") : name;
	std::string msg;

	if (source != NULL) {
		if (source->isPlayer()) {
			Player* killer = (Player*)source;
			std::string kname = killer->name.empty() ? std::string("a player") : killer->name;
			msg = victim + " was slain by " + kname;
		} else if (source->getEntityTypeId() == EntityTypes::IdArrow) {
			Arrow* arrow = (Arrow*)source;
			Entity* shooter = arrow->ownerId ? level->getEntity(arrow->ownerId) : NULL;
			if (shooter && shooter->isPlayer()) {
				Player* kp = (Player*)shooter;
				msg = victim + " was shot by " + (kp->name.empty() ? std::string("a player") : kp->name);
			} else if (shooter && shooter->getEntityTypeId() == MobTypes::Skeleton) {
				msg = victim + " was shot by a Skeleton";
			} else {
				msg = victim + " was shot";
			}
		} else if (source->getEntityTypeId() == EntityTypes::IdPrimedTnt) {
			msg = victim + " blew up";
		} else if (source->isMob()) {
			switch (source->getEntityTypeId()) {
			case MobTypes::Zombie:    msg = victim + " was slain by a Zombie"; break;
			case MobTypes::Spider:    msg = victim + " was slain by a Spider"; break;
			case MobTypes::Skeleton:  msg = victim + " was shot by a Skeleton"; break;
			case MobTypes::Creeper:   msg = victim + " was blown up by a Creeper"; break;
			case MobTypes::PigZombie: msg = victim + " was slain by a Zombie Pigman"; break;
			default:                  msg = victim + " was slain"; break;
			}
		} else {
			msg = victim + " died";
		}
	} else {
		if (isInLava() || onFire > 0) {
			msg = victim + " burned to death";
		} else if (isUnderLiquid(Material::water) || airSupply <= 0) {
			msg = victim + " drowned";
		} else if (isInWall()) {
			msg = victim + " suffocated in a wall";
		} else if (fallDistance > 3.0f) {
			msg = victim + " fell from a high place";
		} else if (y < -4.0f) {
			msg = victim + " fell out of the world";
		} else {
			msg = victim + " died";
		}
	}

	((ServerSideNetworkHandler*)_mc->netCallback)->displayGameMessage(msg);
}

void ServerPlayer::take( Entity* e, int orgCount ) {
	TakeItemEntityPacket packet(e->entityId, entityId);
	_mc->raknetInstance->send(packet);

	super::take(e, orgCount);
}

void ServerPlayer::hurtArmor(int dmg) {
    super::hurtArmor(dmg);
    HurtArmorPacket packet(dmg);
    _mc->raknetInstance->send(owner, packet);
}

void ServerPlayer::openContainer( ChestTileEntity* container) {
	if (!container || !container->stillValid(this)) return;
	// Ignore rapid double-click on the same chest (<1.5s), but allow clean reopen if client lost its screen
	if (containerMenu && containerMenu->containerType == ContainerType::CONTAINER
	    && containerMenu->tileEntityDestroyedIsInvalid(container->runningId)) {
		if (tickCount - _containerOpenTick < 30)
			return;
		doCloseContainer();
	}
	// Prevent two-player simultaneous chest access (client-authoritative slot sync dupe)
	if (level) {
		for (unsigned int i = 0; i < level->players.size(); ++i) {
			Player* other = level->players[i];
			if (!other || other == this || other->removed || !other->containerMenu) continue;
			if (other->containerMenu->containerType == ContainerType::CONTAINER
			    && other->containerMenu->tileEntityDestroyedIsInvalid(container->runningId)) {
				displayClientMessage("Chest is already in use");
				return;
			}
		}
	}
	LOGI("Client is opening a container\n");
	nextContainerCounter();
	ContainerOpenPacket packet(_containerCounter, ContainerType::CONTAINER, container->getName(), container->getContainerSize());
	_mc->raknetInstance->send(owner, packet);
	_containerOpenTick = tickCount;
	setContainerMenu(new ContainerMenu(container, container->runningId));
}

void ServerPlayer::openFurnace( FurnaceTileEntity* furnace ) {
	if (!furnace || !furnace->stillValid(this)) return;
	if (containerMenu && containerMenu->containerType == ContainerType::FURNACE
	    && containerMenu->tileEntityDestroyedIsInvalid(furnace->runningId)) {
		if (tickCount - _containerOpenTick < 30)
			return;
		doCloseContainer();
	}
	if (level) {
		for (unsigned int i = 0; i < level->players.size(); ++i) {
			Player* other = level->players[i];
			if (!other || other == this || other->removed || !other->containerMenu) continue;
			if (other->containerMenu->containerType == ContainerType::FURNACE
			    && other->containerMenu->tileEntityDestroyedIsInvalid(furnace->runningId)) {
				displayClientMessage("Furnace is already in use");
				return;
			}
		}
	}
	LOGI("Client is opening a furnace\n");
	nextContainerCounter();
	ContainerOpenPacket packet(_containerCounter, ContainerType::FURNACE, furnace->getName(), furnace->getContainerSize());
	_mc->raknetInstance->send(owner, packet);
	_containerOpenTick = tickCount;
	setContainerMenu(new FurnaceMenu(furnace));
}

void ServerPlayer::closeContainer() {
	if (!containerMenu) return;
	LOGI("Client is closing a container\n");
	ContainerClosePacket packet(containerMenu->containerId);
	_mc->raknetInstance->send(owner, packet);
	doCloseContainer();
}

void ServerPlayer::doCloseContainer() {
	if (!containerMenu) {
		LOGE("Container is missing @ doCloseContainer!\n");
		return;
	}
	LOGI("Client closed container\n");
	setContainerMenu(NULL);
}

bool ServerPlayer::hasResource( int id ) {
	return true;
}

//
// IContainerListener
//
void ServerPlayer::setContainerData( BaseContainerMenu* menu, int id, int value ) {
	ContainerSetDataPacket p(menu->containerId, id, value);
	_mc->raknetInstance->send(owner, p);
	//LOGI("Setting container data for id %d: %d\n", id, value);
}

void ServerPlayer::slotChanged( BaseContainerMenu* menu, int slot, const ItemInstance& item, bool isResultSlot ) {
	if (isResultSlot) return;
	ContainerSetSlotPacket p(menu->containerId, slot, item);
	_mc->raknetInstance->send(owner, p);
	//LOGI("Slot %d changed\n", slot);
}

void ServerPlayer::refreshContainer( BaseContainerMenu* menu, const std::vector<ItemInstance>& items ) {
	ContainerSetContentPacket p(menu->containerId, menu->getItems());
	_mc->raknetInstance->send(owner, p);
	//LOGI("Refreshing container with %d items\n", items.size());
}

void ServerPlayer::nextContainerCounter() {
	if (++_containerCounter >= 100)
		_containerCounter = 1;
}

void ServerPlayer::setContainerMenu( BaseContainerMenu* menu ) {
	if (containerMenu == menu)
		return;

	if (containerMenu)
		delete containerMenu;

	containerMenu = menu;
	if (containerMenu) {
		containerMenu->containerId = _containerCounter;
		containerMenu->setListener(this);
	}
}

void ServerPlayer::completeUsingItem() {
	EntityEventPacket p(entityId, EntityEvent::USE_ITEM_COMPLETE);
	_mc->raknetInstance->send(owner, p);
	super::completeUsingItem();
}

void ServerPlayer::displayClientMessage( const std::string& messageId ) {
	ChatPacket package(messageId);
	_mc->raknetInstance->send(owner, package);
}
