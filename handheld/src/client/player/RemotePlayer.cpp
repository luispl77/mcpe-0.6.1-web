#include "RemotePlayer.h"
#include "../../world/entity/player/Inventory.h"
#include "../../world/entity/SharedFlags.h"
#include "../../world/level/Level.h"

RemotePlayer::RemotePlayer(Level* level, bool isCreative)
:	Player(level, isCreative),
	hasStartedUsingItem(false)
{
	hasFakeInventory = true;
}

void RemotePlayer::tick() {
	super::tick();

	bool flagUsing = getSharedFlag(SharedFlagsInformation::FLAG_USINGITEM);
	if (flagUsing) {
		ItemInstance* instance = getCarriedItem();
		if (!instance) instance = inventory->getItem(Inventory::MAX_SELECTION_SIZE);
		if (!hasStartedUsingItem || (instance && instance->id != useItem.id)) {
			if (instance && instance->id > 0) {
				Item* item = Item::items[instance->id];
				if (item && item->getUseDuration(instance) > 0) {
					hasStartedUsingItem = true;
					startUsingItem(*instance, item->getUseDuration(instance));
				}
			}
		}
		if (hasStartedUsingItem && !useItem.isNull()) {
			if (useItemDuration <= 25 && useItemDuration % 4 == 0) {
				spawnEatParticles(&useItem, 5);
			}
			if (useItemDuration > 1) {
				useItemDuration--;
			}
		}
	} else if (hasStartedUsingItem) {
		if (!useItem.isNull() && useItemDuration <= 6) {
			spawnEatParticles(&useItem, 8);
			if (useItem.getUseAnimation() == UseAnim::eat && level) {
				level->playSound(this, "random.burp", 0.5f, level->random.nextFloat() * 0.1f + 0.9f);
			}
		}
		stopUsingItem();
		hasStartedUsingItem = false;
	}
}

void RemotePlayer::aiStep() {
	updateAttackAnim();
	super::aiStep();
}
