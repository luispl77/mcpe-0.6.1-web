#include "SurvivalMode.h"
#include "../Minecraft.h"
#include "../player/LocalPlayer.h"
#ifndef STANDALONE_SERVER
#include "../particle/ParticleEngine.h"
#include "../sound/SoundEngine.h"
#endif
#include "../../world/level/Level.h"
#include "../../world/entity/player/Abilities.h"
#include "../../world/item/ShearsItem.h"
#ifndef STANDALONE_SERVER
#include "../../world/entity/item/ItemEntity.h"
#include "../../world/level/tile/LeafTile.h"
#include "../../world/level/tile/FireTile.h"
#include "../multiplayer/MultiPlayerLevel.h"
#endif

SurvivalMode::SurvivalMode( Minecraft* minecraft )
:	super(minecraft),
	xDestroyBlock(-1),
	yDestroyBlock(-1),
	zDestroyBlock(-1)
{
}

void SurvivalMode::continueDestroyBlock( int x, int y, int z, int face ) {
	if (destroyDelay > 0) {
		destroyDelay--;
		return;
	}

	if (x == xDestroyBlock && y == yDestroyBlock && z == zDestroyBlock) {
		int t = minecraft->level->getTile(x, y, z);
		if (t == 0) return;
		Tile* tile = Tile::tiles[t];

		destroyProgress += tile->getDestroyProgress(minecraft->player);

		if ((++destroyTicks & 3) == 1) {
#ifndef STANDALONE_SERVER
			if (tile != NULL) {
				minecraft->soundEngine->play(tile->soundType->getStepSound(), x + 0.5f, y + 0.5f, z + 0.5f, (tile->soundType->getVolume() + 1) / 8, tile->soundType->getPitch() * 0.5f);
			}
#endif
		}

		if (destroyProgress >= 1) {
			destroyBlock(x, y, z, face);
			destroyProgress = 0;
			oDestroyProgress = 0;
			destroyTicks = 0;
			destroyDelay = 5;
		}
	} else {
		destroyProgress = 0;
		oDestroyProgress = 0;
		destroyTicks = 0;
		xDestroyBlock = x;
		yDestroyBlock = y;
		zDestroyBlock = z;
	}
}

bool SurvivalMode::destroyBlock( int x, int y, int z, int face ) {
	int t = minecraft->level->getTile(x, y, z);
	int data = minecraft->level->getData(x, y, z);
	bool changed = GameMode::destroyBlock(x, y, z, face);
	bool couldDestroy = minecraft->player->canDestroy(Tile::tiles[t]);

	ItemInstance* item = minecraft->player->inventory->getSelected();
	const bool heldShears = (item != NULL && item->id == Item::shears->id);
	if (changed && couldDestroy) {
		ItemInstance instance(t, 1, data);
		Tile::tiles[t]->playerDestroy(minecraft->level, minecraft->player, x, y, z, data);
#ifndef STANDALONE_SERVER
		// Predict deterministic 1-item drops immediately on multiplayer clients so items
		// pop out at t=0ms; ClientSideNetworkHandler seamlessly adopts this entity when
		// the authoritative AddItemEntityPacket arrives.
		if (minecraft->level && minecraft->level->isClientSide && t > 0 && Tile::tiles[t]) {
			Tile* tile = Tile::tiles[t];
			bool skip = (tile == (Tile*)Tile::leaves || tile == Tile::tallgrass || tile == Tile::gravel ||
			             tile == Tile::crops || tile == Tile::melonStem || tile == Tile::web ||
			             tile == Tile::ice || tile == Tile::snow || tile == Tile::topSnow ||
			             tile == Tile::bed || tile == Tile::door_wood || tile == Tile::door_iron ||
			             tile == Tile::glass || tile == Tile::thinGlass || tile == Tile::redStoneOre ||
			             tile == Tile::redStoneOre_lit || tile == Tile::lapisOre || tile == Tile::clay ||
			             tile == Tile::lightGem || tile == Tile::bookshelf || tile == Tile::tnt ||
			             tile == (Tile*)Tile::fire ||
			             tile == Tile::sign || tile == Tile::wallSign || tile == Tile::torch);
			if (!skip) {
				int dropId = (tile == Tile::grass && heldShears) ? Tile::grass->id : tile->getResource(data, &minecraft->level->random);
				int dropCount = tile->getResourceCount(&minecraft->level->random);
				if (dropId > 0 && dropCount == 1) {
					static int nextPredId = -100000;
					if (--nextPredId < -199999) nextPredId = -100000;
					ItemEntity* ghost = new ItemEntity(
					    minecraft->level, x + 0.5f, y + 0.5f, z + 0.5f,
					    ItemInstance(dropId, 1, tile->getPredictedDropAux(data)));
					ghost->xd = 0.0f;
					ghost->yd = 0.2f;
					ghost->zd = 0.0f;
					ghost->setLifeTime(15);
					((MultiPlayerLevel*)minecraft->level)->putEntity(nextPredId, ghost);
				}
			}
		}
#endif
	}
	if (item != NULL) {
		item->mineBlock(t, x, y, z);
		if (item->count == 0) {
			//item->snap(minecraft->player);
			minecraft->player->inventory->clearSlot(minecraft->player->inventory->selected);
		}
	}
	return changed;
}

void SurvivalMode::stopDestroyBlock() {
	destroyProgress = 0;
	destroyDelay = 0;
}

void SurvivalMode::initAbilities( Abilities& abilities ) {
	abilities.flying = false;
	abilities.mayfly = false;
	abilities.instabuild = false;
	abilities.invulnerable = false;
}

void SurvivalMode::startDestroyBlock( int x, int y, int z, int face ) {
	if(minecraft->player->getCarriedItem() != NULL && minecraft->player->getCarriedItem()->id == Item::bow->id)
		return;

	int t = minecraft->level->getTile(x, y, z);
	if (t > 0 && destroyProgress == 0) Tile::tiles[t]->attack(minecraft->level, x, y, z, minecraft->player);
	if (t > 0 && Tile::tiles[t]->getDestroyProgress(minecraft->player) >= 1)
		destroyBlock(x, y, z, face);
}
