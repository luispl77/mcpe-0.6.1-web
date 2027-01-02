#include "InBedScreen.h"
#include "ChatScreen.h"
#include "ScreenChooser.h"
#include "../Gui.h"
#include "../components/Button.h"
#include "../../Minecraft.h"
#include "../../player/LocalPlayer.h"
#include "../../../platform/input/Keyboard.h"
#include "../../../platform/input/Mouse.h"
#include "../../../platform/time.h"

static const int WAIT_TICKS = 30;

InBedScreen::InBedScreen()
	: bWakeUp(0),
	  bChat(0)
{
}

InBedScreen::~InBedScreen() {
	delete bWakeUp;
	delete bChat;
}

void InBedScreen::init() {
	if (minecraft->useTouchscreen()) {
		bWakeUp = new Touch::TButton(1, "Leave Bed");
		bChat = new Touch::TButton(2, "Chat");
	} else {
		bWakeUp = new Button(1, "Leave Bed");
		bChat = new Button(2, "Chat");
	}
	buttons.push_back(bChat);
	buttons.push_back(bWakeUp);

	tabButtons.push_back(bChat);
	tabButtons.push_back(bWakeUp);
}

void InBedScreen::setupPositions() {
	const bool touch = minecraft && minecraft->useTouchscreen();
	const int btnH = touch ? 28 : 24;
	const int gap = 8;
	int totalW = width - 24;
	if (totalW > 220) totalW = 220;
	int chatW = (totalW - gap) * 38 / 100;
	if (chatW < 56) chatW = 56;
	int wakeW = totalW - gap - chatW;
	if (wakeW < 80) wakeW = 80;
	int startX = (width - (chatW + gap + wakeW)) / 2;
	int y = height - btnH - (touch ? 10 : 12);

	bChat->width = chatW;
	bChat->height = btnH;
	bChat->x = startX;
	bChat->y = y;

	bWakeUp->width = wakeW;
	bWakeUp->height = btnH;
	bWakeUp->x = startX + chatW + gap;
	bWakeUp->y = y;
}

void InBedScreen::render( int xm, int ym, float a ) {
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	Screen::render(xm, ym, a);
	glDisable(GL_BLEND);
}

void InBedScreen::buttonClicked( Button* button ) {
	if (button == bWakeUp) {
		minecraft->player->stopSleepInBed(true, true, true);
		minecraft->setScreen(NULL);
	} else if (button == bChat) {
		minecraft->setScreen(new ChatScreen());
	}
}

void InBedScreen::keyPressed( int eventKey ) {
	if (eventKey == Keyboard::KEY_T || eventKey == Keyboard::KEY_RETURN) {
		minecraft->setScreen(new ChatScreen());
		return;
	}
	if (eventKey == 47) {
		minecraft->setScreen(new ChatScreen("/"));
		return;
	}
	if (eventKey == Keyboard::KEY_ESCAPE) {
		minecraft->player->stopSleepInBed(true, true, true);
		minecraft->setScreen(NULL);
		return;
	}
	Screen::keyPressed(eventKey);
}

bool InBedScreen::handleBackEvent( bool isDown ) {
	if (!isDown && minecraft && minecraft->player) {
		minecraft->player->stopSleepInBed(true, true, true);
		minecraft->setScreen(NULL);
	}
	return true;
}

void InBedScreen::mouseClicked( int x, int y, int buttonNum ) {
	if (buttonNum == MouseAction::ACTION_LEFT && minecraft &&
	    minecraft->gui.hitPlayerBadge((int)(x * Gui::GuiScale), (int)(y * Gui::GuiScale))) {
		minecraft->gui.togglePlayerList();
		return;
	}
	Screen::mouseClicked(x, y, buttonNum);
}

int InBedScreen::fieldHitAt( int x, int y ) {
	if (bChat && bChat->visible && bChat->active &&
	    x >= bChat->x && y >= bChat->y &&
	    x < bChat->x + bChat->width && y < bChat->y + bChat->height) {
		return 1;
	}
	return Screen::fieldHitAt(x, y);
}

bool InBedScreen::focusFieldAt( int x, int y ) {
	if (bChat && bChat->visible && bChat->active &&
	    x >= bChat->x && y >= bChat->y &&
	    x < bChat->x + bChat->width && y < bChat->y + bChat->height) {
		return true;
	}
	return Screen::focusFieldAt(x, y);
}
