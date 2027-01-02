#ifndef NET_MINECRAFT_WORLD_ITEM__BucketItem_H__
#define NET_MINECRAFT_WORLD_ITEM__BucketItem_H__

//package net.minecraft.world.item;

#include "Item.h"
#include "ItemInstance.h"
#include "../level/Level.h"
#include "../level/tile/Tile.h"
#include "../level/material/Material.h"
#include "../entity/player/Player.h"
#include "../entity/player/Inventory.h"
#include "../phys/HitResult.h"
#include "../phys/Vec3.h"

class BucketItem: public Item
{
	typedef Item super;
public:
	BucketItem(int id, int content)
	:	super(id),
		content(content)
	{
		if (content == 0) {
			setMaxStackSize(16);
		} else {
			setMaxStackSize(1);
		}
	}

	virtual int getUseDuration(ItemInstance* itemInstance) {
		if (content < 0) return 32; // milk
		return 0;
	}

	virtual UseAnim::UseAnimation getUseAnimation() {
		if (content < 0) return UseAnim::drink;
		return UseAnim::none;
	}

	virtual ItemInstance useTimeDepleted(ItemInstance* itemInstance, Level* level, Player* player) {
		if (content < 0) {
			if (player) {
				player->onFire = 0;
			}
			if (!player || !player->abilities.instabuild) {
				if (itemInstance) {
					*itemInstance = ItemInstance(Item::bucket_empty, 1, 0);
				}
				return ItemInstance(Item::bucket_empty, 1, 0);
			}
		}
		return itemInstance ? *itemInstance : ItemInstance();
	}

	virtual bool useOn(ItemInstance* itemInstance, Player* player, Level* level, int x, int y, int z, int face, float clickX, float clickY, float clickZ) {
		// Empty bucket and milk do not place tiles; let handleBuildAction fall through to use().
		if (content <= 0) return false;
		if (!level || !player || !itemInstance) return false;

		if (player->abilities.instabuild && !level->adventureSettings.allowCreativeHazards) {
			return false;
		}

		int tx = x, ty = y, tz = z;
		int clickedTile = level->getTile(x, y, z);
		if (clickedTile == Tile::topSnow->id) {
			// Replace thin snow layer in-place, matching TileItem::useOn
		} else {
			if (face == 0) ty--;
			else if (face == 1) ty++;
			else if (face == 2) tz--;
			else if (face == 3) tz++;
			else if (face == 4) tx--;
			else if (face == 5) tx++;
		}

		if (tx < 0 || tx >= LEVEL_WIDTH || tz < 0 || tz >= LEVEL_WIDTH || ty < 1 || ty >= LEVEL_HEIGHT - 1) {
			return false;
		}

		if (!canPlaceLiquidAt(level, tx, ty, tz)) {
			return false;
		}

		int existing = level->getTile(tx, ty, tz);
		if (existing > 0 && level->getMaterial(tx, ty, tz) != Material::fire && !level->getMaterial(tx, ty, tz)->isLiquid()) {
			if (!level->isClientSide && Tile::tiles[existing]) {
				Tile::tiles[existing]->spawnResources(level, tx, ty, tz, level->getData(tx, ty, tz));
			}
		}

		level->setTileAndData(tx, ty, tz, content, 0);
		level->playSound(tx + 0.5f, ty + 0.5f, tz + 0.5f, "random.splash", 0.5f, 1.0f);

		if (!player->abilities.instabuild) {
			ItemInstance emptyBucket(Item::bucket_empty, 1, 0);
			ItemInstance* held = player->inventory ? player->inventory->getSelected() : NULL;
			if (held && held->id == this->id) {
				*held = emptyBucket;
			}
			if (itemInstance != held) {
				*itemInstance = emptyBucket;
			}
		}
		return true;
	}

	virtual ItemInstance* use(ItemInstance* itemInstance, Level* level, Player* player) {
		if (!level || !player || !itemInstance) return itemInstance;

		// Milk bucket: start drinking animation
		if (content < 0) {
			player->startUsingItem(*itemInstance, getUseDuration(itemInstance));
			return itemInstance;
		}

		// Filled water/lava bucket uses useOn(); ignore air right-clicks
		if (content > 0) {
			return itemInstance;
		}

		// Empty bucket: raycast including liquid source blocks
		Vec3 from(player->x, player->y, player->z);
		Vec3 dir = player->aimDirection;
		float len = dir.length();
		if (len > 0.001f) {
			dir = dir * (1.0f / len);
		} else {
			dir = player->getViewVector(1.0f);
		}

		float range = player->abilities.instabuild ? 12.0f : 5.0f;
		HitResult hr = level->clip(from, from + dir * range, true);
		if (hr.type != TILE) {
			return itemInstance;
		}

		int x = hr.x, y = hr.y, z = hr.z;
		if (x < 0 || x >= LEVEL_WIDTH || z < 0 || z >= LEVEL_WIDTH || y < 0 || y >= LEVEL_HEIGHT) {
			return itemInstance;
		}

		const Material* m = level->getMaterial(x, y, z);
		int data = level->getData(x, y, z);
		if (data != 0 || (m != Material::water && m != Material::lava)) {
			return itemInstance;
		}

		Item* filledItem = (m == Material::water) ? Item::bucket_water : Item::bucket_lava;
		level->setTile(x, y, z, 0);
		level->playSound(x + 0.5f, y + 0.5f, z + 0.5f, "random.splash", 0.5f, 1.0f);

		if (!player->abilities.instabuild) {
			ItemInstance* held = player->inventory ? player->inventory->getSelected() : NULL;
			if (held && held->id == Item::bucket_empty->id && held->count > 0) {
				if (held->count <= 1) {
					*held = ItemInstance(filledItem, 1, 0);
				} else {
					held->count--;
					ItemInstance filledInst(filledItem, 1, 0);
					if (!player->inventory->add(&filledInst) || filledInst.count > 0) {
						if (!level->isClientSide) {
							player->drop(new ItemInstance(filledInst), false);
						}
					}
				}
			}
			if (itemInstance != held) {
				if (itemInstance->count <= 1) {
					*itemInstance = ItemInstance(filledItem, 1, 0);
				} else {
					itemInstance->count--;
				}
			}
		}
		return itemInstance;
	}

private:
	static bool canPlaceLiquidAt(Level* level, int x, int y, int z) {
		int existing = level->getTile(x, y, z);
		if (existing == 0) return true;
		if (existing == Tile::invisible_bedrock->id || existing == Tile::unbreakable->id) return false;
		if (existing == Tile::ladder->id) return false;
		const Material* m = level->getMaterial(x, y, z);
		if (!m) return true;
		if (m->isLiquid()) return true;
		if (m == Material::fire) return true;
		return !m->isSolid();
	}

	int content;
};

#endif /*NET_MINECRAFT_WORLD_ITEM__BucketItem_H__*/
