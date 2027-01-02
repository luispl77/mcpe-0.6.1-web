#include "Gui.h"
#include "Font.h"
#include "ChatMentions.h"
#include "../sound/SoundEngine.h"
#include "screens/IngameBlockSelectionScreen.h"
#include "Screen.h"
#include "../Minecraft.h"
#include "../player/LocalPlayer.h"
#include "../renderer/Tesselator.h"
#include "../renderer/TileRenderer.h"
#include "../renderer/LevelRenderer.h"
#include "../renderer/GameRenderer.h"
#include "../renderer/entity/ItemRenderer.h"
#include "../player/input/IInputHolder.h"
#include "../gamemode/GameMode.h"
#include "../gamemode/CreativeMode.h"
#include "../renderer/Textures.h"
#include "../../AppConstants.h"
#include "../../world/entity/player/Inventory.h"
#include "../../world/level/material/Material.h"
#include "../../world/item/Item.h"
#include "../../world/item/ItemInstance.h"
#include "../../platform/input/Mouse.h"
#include "../../platform/input/Keyboard.h"
#include "../../world/level/Level.h"
#include "../../world/PosTranslator.h"
#include <algorithm>

float Gui::InvGuiScale = 1.0f / 3.0f;
float Gui::GuiScale = 1.0f / Gui::InvGuiScale;
const float Gui::DropTicks = 40.0f;

//#include <android/log.h>

Gui::Gui(Minecraft* minecraft)
:	minecraft(minecraft),
	tickCount(0),
	progress(0),
	overlayMessageTime(0),
	animateOverlayMessageColor(false),
	tbr(1),
	_inventoryNeedsUpdate(true),
	_flashSlotId(-1),
	_flashSlotStartTime(-1),
	_slotFont(NULL),
	_numSlots(4),
	_currentDropTicks(-1),
	_currentDropSlot(-1),
	MAX_MESSAGE_WIDTH(200),
	itemNameOverlayTime(2),
	_chatScroll(0),
	_playerListToggled(false)
{
	glGenBuffers2(1, &_inventoryRc.vboId);
	glGenBuffers2(1, &rcFeedbackInner.vboId);
	glGenBuffers2(1, &rcFeedbackOuter.vboId);
	//Gui::InvGuiScale = 1.0f / (int) (3 * Minecraft::width / 854);
}

Gui::~Gui()
{
	if (_slotFont)
		delete _slotFont;

	glDeleteBuffers(1, &_inventoryRc.vboId);
}

void Gui::render(float a, bool mouseFree, int xMouse, int yMouse) {

	if (!minecraft->level || !minecraft->player)
		return;

	//minecraft->gameRenderer->setupGuiScreen();
	Font* font = minecraft->font;

	const bool isTouchInterface = minecraft->useTouchscreen();
	const int screenWidth = (int)(minecraft->width * InvGuiScale);
	const int screenHeight = (int)(minecraft->height * InvGuiScale);
	blitOffset = -90;
	renderProgressIndicator(isTouchInterface, screenWidth, screenHeight, a);

	glColor4f2(1, 1, 1, 1);

	// H: 4
    // T: 7
    // L: 6
    // F: 3
	int ySlot = screenHeight - 16 - 3;

	if (minecraft->gameMode->canHurtPlayer()) {
		minecraft->textures->loadAndBindTexture("gui/icons.png");
		Tesselator& t = Tesselator::instance;
		t.beginOverride();
		t.colorABGR(0xffffffff);
		renderHearts();
		renderBubbles();
		t.endOverrideAndDraw();
	}

	if(minecraft->player->getSleepTimer() > 0) {
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_ALPHA_TEST);

		renderSleepAnimation(screenWidth, screenHeight);

		glEnable(GL_ALPHA_TEST);
		glEnable(GL_DEPTH_TEST);
	}

	bool isInBed = (minecraft->screen != NULL && minecraft->screen->isInBedScreen());
	if (!isInBed) {
		renderToolBar(a, ySlot, screenWidth);
	}


	//font->drawShadow(APP_NAME, 2, 2, 0xffffffff);
	//font->drawShadow("This is a demo, not the finished product", 2, 10 + 2, 0xffffffff);
	#ifdef APPLE_DEMO_PROMOTION
		font->drawShadow("Demo version", 2, 0 + 2, 0xffffffff);
	#endif /*APPLE_DEMO_PROMOTION*/
	glEnable(GL_BLEND);
	bool isChatting = (minecraft->screen != NULL && minecraft->screen->isChatScreen());
	unsigned int max = isChatting ? 24 : 6;
	renderChatMessages(screenHeight, max, isChatting, font);
	if (!minecraft->options.hideGui) {
		renderPlayerCountAndList(screenWidth, screenHeight, font);
	}
#if !defined(RPI)
	renderOnSelectItemNameText(screenWidth, font, ySlot);
#endif
#if defined(RPI)
	renderDebugInfo();
#endif

//        glPopMatrix2();
//
//        glEnable(GL_ALPHA_TEST);
    glDisable(GL_BLEND);
	glEnable2(GL_ALPHA_TEST);
}

int Gui::getSlotIdAt(int x, int y) {
	int screenWidth = (int)(minecraft->width * InvGuiScale);
	int screenHeight = (int)(minecraft->height * InvGuiScale);
	x = (int)(x * InvGuiScale);
	y = (int)(y * InvGuiScale);

	if (y < (screenHeight - 16 - 3) || y > screenHeight)
		return -1;

	int xBase = 2 + screenWidth / 2 - getNumSlots() * 10;
	int xRel  = (x - xBase);
	if (xRel < 0)
		return -1;

	int slot = xRel / 20;
	return (slot >= 0 && slot < getNumSlots())? slot : -1;
}

bool Gui::isInside(int x, int y) {
	return getSlotIdAt(x, y) != -1;
}

int Gui::getNumSlots() {
	return _numSlots;
}

void Gui::flashSlot(int slotId) {
	_flashSlotId = slotId;
	_flashSlotStartTime = getTimeS();
}

void Gui::getSlotPos(int slot, int& posX, int& posY) {
	int screenWidth = (int)(minecraft->width * InvGuiScale);
	int screenHeight = (int)(minecraft->height * InvGuiScale);
	posX = screenWidth / 2 - getNumSlots() * 10 + slot * 20, 
	posY = screenHeight - 22;
}

RectangleArea Gui::getRectangleArea(int extendSide) {
	const int Spacing = 3;
	const float pCenterX   = 2.0f + (float)(minecraft->width / 2);
	const float pHalfWidth = (1.0f + (getNumSlots() * 10 + Spacing)) * Gui::GuiScale;
	const float pHeight    = (22 + Spacing) * Gui::GuiScale;

	if (extendSide < 0)
		return RectangleArea(0, (float)minecraft->height-pHeight, pCenterX+pHalfWidth+2, (float)minecraft->height);
	if (extendSide > 0)
		return RectangleArea(pCenterX-pHalfWidth, (float)minecraft->height-pHeight, (float)minecraft->width, (float)minecraft->height);
	
	return RectangleArea(pCenterX-pHalfWidth, (float)minecraft->height-pHeight, pCenterX+pHalfWidth+2, (float)minecraft->height);
}

void Gui::handleClick(int button, int x, int y) {
	if (button != MouseAction::ACTION_LEFT)	return;

	if (hitPlayerBadge(x, y)) {
		if (!minecraft->useTouchscreen()) {
			togglePlayerList();
		}
		return;
	}
	if (_playerListToggled) {
		_playerListToggled = false;
	}

	int slot = getSlotIdAt(x, y);
	if (slot != -1)
	{
		if (slot == (getNumSlots()-1))
		{
			minecraft->screenChooser.setScreen(SCREEN_BLOCKSELECTION);
		}
		else
		{
			minecraft->player->inventory->selectSlot(slot);
			itemNameOverlayTime = 0;
		}
	}
}

void Gui::handleKeyPressed(int key)
{
	if (key == 99)
	{
		if (minecraft->player->inventory->selected > 0)
		{
			minecraft->player->inventory->selected--;
		}
	}
	else if (key == 4)
	{
		if (minecraft->player->inventory->selected < (getNumSlots() - 2))
		{
			minecraft->player->inventory->selected++;
		}
	}
	else if (key == 100)
	{
		minecraft->screenChooser.setScreen(SCREEN_BLOCKSELECTION);
	}
}

void Gui::tick() {
	if (overlayMessageTime > 0) overlayMessageTime--;
	tickCount++;
	if(itemNameOverlayTime < 2)
		itemNameOverlayTime += 1.0f / SharedConstants::TicksPerSecond;
	for (unsigned int i = 0; i < guiMessages.size(); i++) {
	    guiMessages.at(i).ticks++;
	}

    if (!minecraft->isCreativeMode() && minecraft->level && minecraft->player && !minecraft->screen)
        tickItemDrop();
}

void Gui::addMessage(const std::string& _string) {
	if (!minecraft->font)
		return;

	static bool s_inWrap = false;
	if (!s_inWrap && minecraft->player && minecraft->soundEngine && !minecraft->player->name.empty()) {
		const std::string& selfName = minecraft->player->name;
		std::string selfPrefix = "<" + selfName + "> ";
		bool fromSelf = (_string.size() >= selfPrefix.size() &&
		                 ChatMentions::equalsIgnoreCase(_string.substr(0, selfPrefix.size()), selfPrefix));
		if (!fromSelf && ChatMentions::containsMentionOf(_string, selfName)) {
			minecraft->soundEngine->playUI("random.pop", 0.75f, 1.25f);
		}
	}

	const int screenW = (int)(minecraft->width * InvGuiScale);
	int maxW = MAX_MESSAGE_WIDTH;
	if (screenW > 40 && maxW > screenW - 18) maxW = screenW - 18;
	if (maxW < 100) maxW = 100;

	std::string rem = ChatMentions::sanitizeForBitmapFont(_string);
	std::vector<std::string> lines;
	bool firstLine = true;
	while (!rem.empty()) {
		std::string prefix = firstLine ? "" : "  ";
		std::string candidate = prefix + rem;
		if (minecraft->font->width(candidate) <= maxW) {
			lines.push_back(candidate);
			break;
		}
		unsigned int fit = 1;
		while (fit < rem.length() && minecraft->font->width(prefix + rem.substr(0, fit + 1)) <= maxW) {
			fit++;
		}
		// Prefer breaking at the last space so words are never split mid-word.
		unsigned int cut = fit;
		std::string::size_type sp = rem.rfind(' ', fit);
		if (sp != std::string::npos && sp > 0) {
			cut = (unsigned int)sp;
		}
		lines.push_back(prefix + rem.substr(0, cut));
		unsigned int nextPos = cut;
		while (nextPos < rem.length() && rem[nextPos] == ' ') nextPos++;
		rem = rem.substr(nextPos);
		firstLine = false;
	}
	if (lines.empty()) lines.push_back("");

	s_inWrap = false;
	for (unsigned int li = 0; li < lines.size(); ++li) {
		GuiMessage message;
		message.message = lines[li];
		message.ticks = 0;
		guiMessages.insert(guiMessages.begin(), message);
		if (_chatScroll > 0) {
			_chatScroll++;
		}
		while (guiMessages.size() > 250) {
			guiMessages.pop_back();
		}
	}
}

void Gui::addHistoryMessage(const std::string& _string) {
	if (!minecraft->font || _string.empty())
		return;
	const int screenW = (int)(minecraft->width * InvGuiScale);
	int maxW = MAX_MESSAGE_WIDTH;
	if (screenW > 40 && maxW > screenW - 18) maxW = screenW - 18;
	if (maxW < 100) maxW = 100;

	std::string rem = ChatMentions::sanitizeForBitmapFont(_string);
	bool firstLine = true;
	while (!rem.empty()) {
		std::string prefix = firstLine ? "" : "  ";
		std::string candidate = prefix + rem;
		if (minecraft->font->width(candidate) <= maxW) {
			GuiMessage message;
			message.message = candidate;
			message.ticks = 20 * 10 + 1;
			guiMessages.insert(guiMessages.begin(), message);
			while (guiMessages.size() > 250) guiMessages.pop_back();
			break;
		}
		unsigned int fit = 1;
		while (fit < rem.length() && minecraft->font->width(prefix + rem.substr(0, fit + 1)) <= maxW) {
			fit++;
		}
		unsigned int cut = fit;
		std::string::size_type sp = rem.rfind(' ', fit);
		if (sp != std::string::npos && sp > 0) cut = (unsigned int)sp;
		GuiMessage message;
		message.message = prefix + rem.substr(0, cut);
		message.ticks = 20 * 10 + 1;
		guiMessages.insert(guiMessages.begin(), message);
		while (guiMessages.size() > 250) guiMessages.pop_back();
		unsigned int nextPos = cut;
		while (nextPos < rem.length() && rem[nextPos] == ' ') nextPos++;
		rem = rem.substr(nextPos);
		firstLine = false;
	}
}

void Gui::clearMessages() {
	guiMessages.clear();
	_chatScroll = 0;
	_playerListToggled = false;
}

void Gui::scrollChat(int delta) {
	_chatScroll += delta;
	if (_chatScroll < 0) _chatScroll = 0;
	int maxOff = (int)guiMessages.size() - 1;
	if (maxOff < 0) maxOff = 0;
	if (_chatScroll > maxOff) _chatScroll = maxOff;
}

void Gui::resetChatScroll() {
	_chatScroll = 0;
}

bool Gui::isPlayerListVisible() const {
	if (!minecraft || !minecraft->level) return false;
	if (_playerListToggled) return true;
	if (!minecraft->screen && Keyboard::isKeyDown(9)) return true;
	return false;
}

void Gui::togglePlayerList() {
	_playerListToggled = !_playerListToggled;
}

void Gui::closePlayerList() {
	_playerListToggled = false;
}

void Gui::getPlayerBadgeRect(int& x0, int& y0, int& x1, int& y1) const {
	if (!minecraft || !minecraft->font) {
		x0 = y0 = x1 = y1 = 0;
		return;
	}
	const int screenWidth = (int)(minecraft->width * InvGuiScale);
	int count = 1;
	if (minecraft->level && !minecraft->level->players.empty())
		count = (int)minecraft->level->players.size();
	char buf[32];
	if (minecraft->useTouchscreen())
		snprintf(buf, sizeof(buf), "%d", count);
	else
		snprintf(buf, sizeof(buf), "%d online", count);
	int tw = minecraft->font->width(buf);
	int w = tw + 13; // 4px pad + 3px dot + 3px gap + text + 3px pad
	int h = 12;
	if (minecraft->useTouchscreen()) {
		// Top-center: clear of hearts/armor (top-left) and Chat/Pause buttons (top-right).
		x0 = (screenWidth - w) / 2;
		y0 = 3;
	} else {
		// Top-right corner: completely open sky on desktop.
		x0 = screenWidth - w - 4;
		y0 = 4;
	}
	x1 = x0 + w;
	y1 = y0 + h;
}

bool Gui::hitPlayerBadge(int screenPxX, int screenPxY) const {
	if (!minecraft || !minecraft->level || minecraft->options.hideGui)
		return false;
	int gx = (int)(screenPxX * InvGuiScale);
	int gy = (int)(screenPxY * InvGuiScale);
	int x0, y0, x1, y1;
	getPlayerBadgeRect(x0, y0, x1, y1);
	// Generous 3px tap padding around the compact badge
	return gx >= (x0 - 3) && gx <= (x1 + 3) && gy >= (y0 - 3) && gy <= (y1 + 3);
}

void Gui::renderPlayerCountAndList(const int screenWidth, const int screenHeight, Font* font) {
	if (!minecraft || !minecraft->level || !font)
		return;
	// Don't draw over full-screen menus (only HUD + ChatScreen + InBedScreen)
	if (minecraft->screen && !minecraft->screen->isChatScreen() && !minecraft->screen->isInBedScreen())
		return;

	std::vector<std::string> names;
	for (unsigned int i = 0; i < minecraft->level->players.size(); ++i) {
		Player* p = minecraft->level->players[i];
		if (!p || p->removed) continue;
		std::string n = p->name.empty() ? std::string("Player") : p->name;
		bool dup = false;
		for (unsigned int j = 0; j < names.size(); ++j) {
			if (names[j] == n) { dup = true; break; }
		}
		if (!dup) names.push_back(n);
	}
	if (names.empty() && minecraft->player) {
		names.push_back(minecraft->player->name.empty() ? std::string("Player") : minecraft->player->name);
	}
	std::sort(names.begin(), names.end());
	// Put Owner (luis) right at the top of the player list
	for (unsigned int i = 0; i < names.size(); ++i) {
		if (ChatMentions::isOwnerName(names[i]) && i > 0) {
			std::string ownerName = names[i];
			names.erase(names.begin() + i);
			names.insert(names.begin(), ownerName);
			break;
		}
	}

	int count = (int)names.size();
	int x0, y0, x1, y1;
	getPlayerBadgeRect(x0, y0, x1, y1);

	bool listOpen = isPlayerListVisible();
	// Subtle, borderless translucent HUD strip so it blends cleanly with the world
	if (listOpen) {
		fill(x0, y0, x1, y1, 0x68101410);
	} else {
		fill(x0, y0, x1, y1, 0x34000000);
	}
	// Tiny muted emerald dot
	fill(x0 + 4, y0 + 5, x0 + 6, y0 + 7, count > 1 ? 0xd866dd66 : 0xb088cc88);

	char cbuf[32];
	if (minecraft->useTouchscreen())
		snprintf(cbuf, sizeof(cbuf), "%d", count);
	else
		snprintf(cbuf, sizeof(cbuf), "%d online", count);
	font->drawShadow(cbuf, (float)(x0 + 9), (float)(y0 + 2), listOpen ? 0xfff0f0f0 : 0xd0e2e2e2);

	if (!listOpen)
		return;

	std::string selfName = (minecraft->player && !minecraft->player->name.empty())
		? minecraft->player->name : std::string();

	char hdr[48];
	snprintf(hdr, sizeof(hdr), count == 1 ? "1 Player Online" : "%d Players Online", count);
	int cols = (count > 8) ? 2 : 1;
	int rows = (count + cols - 1) / cols;
	int maxNameW = font->width(hdr);
	for (unsigned int i = 0; i < names.size(); ++i) {
		int nw = font->width(names[i]) + 10;
		if (nw > maxNameW) maxNameW = nw;
	}
	int colW = (cols == 2) ? Mth::Max(72, Mth::Min(110, maxNameW + 8)) : Mth::Max(96, Mth::Min(160, maxNameW + 14));
	int panelW = cols * colW + 12;
	if (panelW > screenWidth - 16) panelW = screenWidth - 16;
	int rowH = 11;
	int maxVisibleRows = Mth::Max(3, (screenHeight - 48) / rowH);
	int shownRows = Mth::Min(rows, maxVisibleRows);
	int panelH = 16 + shownRows * rowH + 4;
	int px0 = (screenWidth - panelW) / 2;
	int py0 = 19;

	fill(px0 - 1, py0 - 1, px0 + panelW + 1, py0 + panelH + 1, 0x38ffffff);
	fill(px0, py0, px0 + panelW, py0 + panelH, 0xa8101010);
	fill(px0 + 4, py0 + 13, px0 + panelW - 4, py0 + 14, 0x2cffffff);
	font->drawShadow(hdr, (float)(px0 + (panelW - font->width(hdr)) / 2), (float)(py0 + 3), 0xffe8d288);

	for (int idx = 0; idx < count; ++idx) {
		int col = idx / shownRows;
		int row = idx % shownRows;
		if (col >= cols) break;
		int rx = px0 + 6 + col * colW;
		int ry = py0 + 17 + row * rowH;
		bool isOwner = ChatMentions::isOwnerName(names[idx]);
		bool isSelf = (!selfName.empty() && names[idx] == selfName);
		int dotCol = isOwner ? 0xffe8cc44 : (isSelf ? 0xff80ff80 : 0xff66cc66);
		int nameCol = isOwner ? 0xffffe040 : (isSelf ? 0xffb8f4b8 : 0xffe8e8e8);
		fill(rx, ry + 3, rx + 2, ry + 5, dotCol);
		font->drawShadow(names[idx], (float)(rx + 5), (float)ry, nameCol);
	}
}

void Gui::setNowPlaying(const std::string& string) {
	overlayMessageString = "Now playing: " + string;
	overlayMessageTime = 20 * 3;
	animateOverlayMessageColor = true;
}

void Gui::displayClientMessage(const std::string& messageId) {
	//Language language = Language.getInstance();
	//std::string languageString = language.getElement(messageId);
	addMessage(messageId);
}

void Gui::renderVignette(float br, int w, int h) {
	br = 1 - br;
	if (br < 0) br = 0;
	if (br > 1) br = 1;
	tbr += (br - tbr) * 0.01f;

	glDisable(GL_DEPTH_TEST);
	glDepthMask(false);
	glBlendFunc2(GL_ZERO, GL_ONE_MINUS_SRC_COLOR);
	glColor4f2(tbr, tbr, tbr, 1);
	minecraft->textures->loadAndBindTexture("misc/vignette.png");

	Tesselator& t = Tesselator::instance;
	t.begin();
	t.vertexUV(0, (float)h, -90, 0, 1);
	t.vertexUV((float)w, (float)h, -90, 1, 1);
	t.vertexUV((float)w, 0, -90, 1, 0);
	t.vertexUV(0, 0, -90, 0, 0);
	t.draw();
	glDepthMask(true);
	glEnable(GL_DEPTH_TEST);
	glColor4f2(1, 1, 1, 1);
	glBlendFunc2(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

void Gui::renderSlot(int slot, int x, int y, float a) {
	ItemInstance* item = minecraft->player->inventory->getItem(slot);
	if (!item) {
		//LOGW("Warning: item @ Gui::renderSlot is NULL\n");
		return;
	}

	const bool fancy = true;
	ItemRenderer::renderGuiItem(minecraft->font, minecraft->textures, item, (float)x, (float)y, fancy);
}

void Gui::renderSlotText( const ItemInstance* item, float x, float y, bool hasFinite, bool shadow )
{
	//if (!item || item->getItem()->getMaxStackSize() <= 1) {
	if (item->count <= 1) {
		return;
	}

	int c = item->count;

	char buffer[4] = {0,0,0,0};
	if (hasFinite)
		itemCountItoa(buffer, c);
	else
		buffer[0] = (char)157;

	//LOGI("slot: %d - %s\n", slot, buffer);
	if (shadow)
		minecraft->font->drawShadow(buffer, x, y, item->count>0?0xffcccccc:0x60cccccc);
	else
		minecraft->font->draw(buffer, x, y, item->count>0?0xffcccccc:0x60cccccc);
}

void Gui::inventoryUpdated() {
	_inventoryNeedsUpdate = true;
}

void Gui::onGraphicsReset() {
    inventoryUpdated();
}

void Gui::texturesLoaded( Textures* textures ) {
	//_slotFont = new Font(&minecraft->options, "gui/gui_blocks.png", textures, 0, 504, 10, 1, '0');
}

void Gui::onConfigChanged( const Config& c ) {
	Tesselator& t = Tesselator::instance;
	t.begin();

	//
	// Create outer feedback circle
	//
#ifdef ANDROID
	const float mm = 12;
#else
	const float mm = 12;
#endif
	const float maxRadius = minecraft->pixelCalcUi.millimetersToPixels(mm);
	const float radius = Mth::Min(80.0f/2, maxRadius);
	//LOGI("radius, maxradius: %f, %f\n", radius, maxRadius);
	const float radiusInner = radius * 0.95f;

	const int steps = 24;
	const float fstep = Mth::TWO_PI / steps;
	for (int i = 0; i < steps; ++i) {
		float a = i * fstep;;
		float b = a + fstep;

		float aCos = Mth::cos(a);
		float bCos = Mth::cos(b);
		float aSin = Mth::sin(a);
		float bSin = Mth::sin(b);
		float x00 = radius * aCos;
		float x01 = radiusInner * aCos;
		float x10 = radius * bCos;
		float x11 = radiusInner * bCos;
		float y00 = radius * aSin;
		float y01 = radiusInner * aSin;
		float y10 = radius * bSin;
		float y11 = radiusInner * bSin;

		t.vertexUV(x01, y01, 0, 0, 1);
		t.vertexUV(x11, y11, 0, 1, 1);
		t.vertexUV(x10, y10, 0, 1, 0);
		t.vertexUV(x00, y00, 0, 0, 0);
	}
	rcFeedbackOuter = t.end(true, rcFeedbackOuter.vboId);

	//
	// Create the inner feedback ring
	//
	t.begin(GL_TRIANGLE_FAN);
	t.vertex(0, 0, 0);
	for (int i = 0; i < steps + 1; ++i) {
		float a = -i * fstep;
		float xx = radiusInner * Mth::cos(a);
		float yy = radiusInner * Mth::sin(a);
		t.vertex(xx, yy, 0);
		//LOGI("x,y: %f, %f\n", xx, yy);
	}
	rcFeedbackInner = t.end(true, rcFeedbackInner.vboId);

	if (c.minecraft->useTouchscreen()) {
		// I'll bump this up to 6.
		int num = 6; // without "..." dots
		if (c.width > 480) {
			while (num < Inventory::MAX_SELECTION_SIZE - 1) {
				int x0, x1, y;
				getSlotPos(0, x0, y);
				getSlotPos(num, x1, y);
				int width = x1 - x0;
				float leftoverPixels = c.width - c.guiScale*width;
				if (c.pixelCalc.pixelsToMillimeters(leftoverPixels) < 80)
					break;
				num++;
			}
		}
		_numSlots = num;
#if defined(__APPLE__)
		_numSlots = Mth::Min(7, _numSlots);
#endif
	} else {
		_numSlots = Inventory::MAX_SELECTION_SIZE; // Xperia Play
	}
	MAX_MESSAGE_WIDTH = Mth::Max(120, c.guiWidth - 18);
}

float Gui::floorAlignToScreenPixel(float v) {
	return (int)(v * Gui::GuiScale) * Gui::InvGuiScale;
}

int Gui::itemCountItoa( char* buffer, int count )
{
	if (count < 0)
		return 0;

	if (count < 10) { // 1 digit
		buffer[0] = '0' + count;
		buffer[1] = 0;
		return 1;
	} else if (count < 100) { // 2 digits
		int digit = count/10;
		buffer[0] = '0' + digit;
		buffer[1] = '0' + count - digit*10;
		buffer[2] = 0;
	} else { // 3 digits -> "99+"
		buffer[0] = buffer[1] = '9';
		buffer[2] = '+';
		buffer[3] = 0;
		return 3;
	}
	return 2;
}

void Gui::tickItemDrop()
{
	if (!minecraft->level || !minecraft->player || !minecraft->player->inventory || minecraft->screen || minecraft->mouseGrabbed) {
		_currentDropSlot = -1;
		_currentDropTicks = -1;
		return;
	}
	// Handle item drop
	static bool isCurrentlyActive = false;
	isCurrentlyActive = false;
	if (Mouse::isButtonDown(MouseAction::ACTION_LEFT)) {
		int slot = getSlotIdAt(Mouse::getX(), Mouse::getY());
		if (slot >= 0 && slot < getNumSlots()-1) {
			if (slot != _currentDropSlot) {
				_currentDropTicks = 0;
				_currentDropSlot = slot;
			}
			isCurrentlyActive = true;
			if ((_currentDropTicks += 1.0f) >= DropTicks) {
				minecraft->player->inventory->dropSlot(slot, false);
				minecraft->level->playSound(minecraft->player, "random.pop", 0.3f, 1);
				isCurrentlyActive = false;
			}
		}
	}
	if (!isCurrentlyActive) {
		_currentDropSlot = -1;
		_currentDropTicks = -1;
	}
}

void Gui::postError( int errCode )
{
	static std::set<int> posted;
	if (posted.find(errCode) != posted.end())
		return;

	posted.insert(errCode);

	std::stringstream s;
	s << "Something went wrong! (errcode " << errCode << ")\n";
	addMessage(s.str());
}

void Gui::setScissorRect( const IntRectangle& bbox )
{
	GLuint x = (GLuint)(GuiScale * bbox.x);
	GLuint y = minecraft->height - (GLuint)(GuiScale * (bbox.y + bbox.h));
	GLuint w = (GLuint)(GuiScale * bbox.w);
	GLuint h = (GLuint)(GuiScale * bbox.h);
	glScissor(x, y, w, h);
}

float Gui::cubeSmoothStep(float percentage, float min, float max) {
	//percentage = percentage * percentage;
	//return (min * percentage) + (max * (1 - percentage));
	return (percentage) * (percentage) * (3 - 2 * (percentage));
}

void Gui::renderProgressIndicator( const bool isTouchInterface, const int screenWidth, const int screenHeight, float a ) {
	ItemInstance* currentItem = minecraft->player->inventory->getSelected();
	bool bowEquipped = currentItem != NULL ? currentItem->getItem() == Item::bow : false;
	bool itemInUse = currentItem != NULL ? currentItem->getItem() == minecraft->player->getUseItem()->getItem() : false;
	if (!isTouchInterface || minecraft->options.isJoyTouchArea || (bowEquipped && itemInUse)) {
		minecraft->textures->loadAndBindTexture("gui/icons.png");
		glEnable(GL_BLEND);
		glBlendFunc2(GL_ONE_MINUS_DST_COLOR, GL_ONE_MINUS_SRC_COLOR);
		blit(screenWidth/2 - 8, screenHeight/2 - 8, 0, 0, 16, 16);
		glBlendFunc2(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		glDisable(GL_BLEND);
	} else if(!bowEquipped) {
		const float tprogress = minecraft->gameMode->destroyProgress;
		const float alpha = Mth::clamp(minecraft->inputHolder->alpha, 0.0f, 1.0f);
		//LOGI("alpha: %f\n", alpha);

		if (tprogress <= 0 && minecraft->inputHolder->alpha >= 0) {
			glDisable2(GL_TEXTURE_2D);
			glEnable2(GL_BLEND);
			glBlendFunc2(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			if (minecraft->hitResult.isHit())
				glColor4f2(1, 1, 1, 0.8f * alpha);
			else
				glColor4f2(1, 1, 1, Mth::Min(0.4f, alpha*0.4f));

			//LOGI("alpha2: %f\n", alpha);
			const float x = InvGuiScale * minecraft->inputHolder->mousex;
			const float y = InvGuiScale * minecraft->inputHolder->mousey;
			glTranslatef2(x, y, 0);
			drawArrayVT(rcFeedbackOuter.vboId, rcFeedbackOuter.vertexCount, 24);
			glTranslatef2(-x, -y, 0);

			glEnable2(GL_TEXTURE_2D);
			glDisable(GL_BLEND);
		} else if (tprogress > 0) {
			const float oProgress = minecraft->gameMode->oDestroyProgress;
			const float progress = 0.5f * (oProgress + (tprogress - oProgress) * a);

			//static Stopwatch w;
			//w.start();

			glDisable2(GL_TEXTURE_2D);
			glColor4f2(1, 1, 1, 0.8f * alpha);
			glEnable(GL_BLEND);
			glBlendFunc2(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

			const float x = InvGuiScale * minecraft->inputHolder->mousex;
			const float y = InvGuiScale * minecraft->inputHolder->mousey;
			glPushMatrix2();
			glTranslatef2(x, y, 0);
			drawArrayVT(rcFeedbackOuter.vboId, rcFeedbackOuter.vertexCount, 24);
			glScalef2(0.5f + progress, 0.5f + progress, 1);
			//glDisable2(GL_CULL_FACE);
			glColor4f2(1, 1, 1, 1);
			glBlendFunc2(GL_ONE_MINUS_DST_COLOR, GL_ONE_MINUS_SRC_COLOR);
			drawArrayVT(rcFeedbackInner.vboId, rcFeedbackInner.vertexCount, 24, GL_TRIANGLE_FAN);
			glPopMatrix2();

			glDisable(GL_BLEND);
			glEnable2(GL_TEXTURE_2D);

			//w.stop();
			//w.printEvery(100, "feedback-r ");
		}
	}
}

void Gui::renderHearts() {
	bool blink = (minecraft->player->invulnerableTime / 3) % 2 == 1;
	if (minecraft->player->invulnerableTime < 10) blink = false;
	int h = minecraft->player->health;
	int oh = minecraft->player->lastHealth;
	random.setSeed(tickCount * 312871);

	int xx = 2;//screenWidth / 2 - getNumSlots() * 10;

	int armor = minecraft->player->getArmorValue();
	for (int i = 0; i < Player::MAX_HEALTH / 2; i++) {
		int yo = 2;
		int ip2 = i + i + 1;

		if (armor > 0) {
		    int xo = xx + 80 + i * 8 + 4;
		    if (ip2 < armor) blit(xo, yo, 16 + 2 * 9, 9 * 1, 9, 9);
		    else if (ip2 == armor) blit(xo, yo, 16 + 4 * 9, 9 * 1, 9, 9);
		    else if (ip2 > armor) blit(xo, yo, 16 + 0 * 9, 9 * 1, 9, 9);
		}

		int bg = 0;
		if (blink) bg = 1;
		int xo = xx + i * 8;
		if (h <= 4) {
			yo = yo + random.nextInt(2) - 1;
		}
		blit(xo, yo, 16 + bg * 9, 9 * 0, 9, 9);
		if (blink) {
			if (ip2 < oh) blit(xo, yo, 16 + 6 * 9, 9 * 0, 9, 9);
			else if (ip2 == oh) blit(xo, yo, 16 + 7 * 9, 9 * 0, 9, 9);
		}
		if (ip2 < h) blit(xo, yo, 16 + 4 * 9, 9 * 0, 9, 9);
		else if (ip2 == h) blit(xo, yo, 16 + 5 * 9, 9 * 0, 9, 9);
	}
}

void Gui::renderBubbles() {
	if (minecraft->player->isUnderLiquid(Material::water)) {
		int yo = 12;
		int count = (int) std::ceil((minecraft->player->airSupply - 2) * 10.0f / Player::TOTAL_AIR_SUPPLY);
		int extra = (int) std::ceil((minecraft->player->airSupply) * 10.0f / Player::TOTAL_AIR_SUPPLY) - count;
		for (int i = 0; i < count + extra; i++) {
			int xo =  i * 8 + 2;
			if (i < count) blit(xo, yo, 16, 9 * 2, 9, 9);
			else blit(xo, yo, 16 + 9, 9 * 2, 9, 9);
		}
	}
}

static OffsetPosTranslator posTranslator;
void Gui::onLevelGenerated() {
	if (Level* level = minecraft->level) {
		Pos p = level->getSharedSpawnPos();
		posTranslator = OffsetPosTranslator((float)-p.x, (float)-p.y, (float)-p.z);
	}
}

void Gui::renderDebugInfo() {
	static char buf[256];
	float xx = minecraft->player->x;
	float yy = minecraft->player->y - minecraft->player->heightOffset;
	float zz = minecraft->player->z;
	posTranslator.to(xx, yy, zz);
	sprintf(buf, "pos: %3.1f, %3.1f, %3.1f\n", xx, yy, zz);
	Tesselator& t = Tesselator::instance;
	t.beginOverride();
	t.scale2d(InvGuiScale, InvGuiScale);
	minecraft->font->draw(buf, 2, 2, 0xffffff);
	t.resetScale();
	t.endOverrideAndDraw();
}

void Gui::renderSleepAnimation( const int screenWidth, const int screenHeight ) {
	int timer = minecraft->player->getSleepTimer();
	float amount = (float) timer / (float) Player::SLEEP_DURATION;
	if (amount > 1) {
		// waking up
		amount = 1.0f - ((float) (timer - Player::SLEEP_DURATION) / (float) Player::WAKE_UP_DURATION);
	}

	int color = (int) (220.0f * amount) << 24 | (0x101020);
	fill(0, 0, screenWidth, screenHeight, color);
}

void Gui::renderOnSelectItemNameText( const int screenWidth, Font* font, int ySlot ) {
	if(itemNameOverlayTime < 1.0f) {
		ItemInstance* item = minecraft->player->inventory->getSelected();
		if(item != NULL) {
			float x = float(screenWidth / 2 - font->width(item->getName()) / 2);
			float y = float(ySlot - 22);
			int alpha = 255;
			if(itemNameOverlayTime > 0.75) {
				float time = 0.25f - (itemNameOverlayTime - 0.75f);
				float percentage = cubeSmoothStep(time *  4, 0.0f, 1.0f);
				alpha = int(percentage * 255);
			}
			if(alpha != 0)
				font->drawShadow(item->getName(), x, y, 0x00ffffff + (alpha << 24));
		}
	}
}

void Gui::renderChatMessages( const int screenHeight, unsigned int max, bool isChatting, Font* font ) {
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	const int screenWidth = (int)(minecraft->width * InvGuiScale);
	int boxW = MAX_MESSAGE_WIDTH;
	if (boxW > screenWidth - 12) boxW = screenWidth - 12;
	std::string selfName = (minecraft->player && !minecraft->player->name.empty())
		? minecraft->player->name : std::string();

	if (!isChatting) {
		bool isInBed = (minecraft->screen != NULL && minecraft->screen->isInBedScreen());
		int baseY = isInBed ? (screenHeight - 54) : (screenHeight - 44);
		for (unsigned int i = 0; i < guiMessages.size() && i < max; i++) {
			if (guiMessages.at(i).ticks < 20 * 10) {
				float t = guiMessages.at(i).ticks / (20 * 10.0f);
				t = 1 - t;
				t = t * 10;
				if (t < 0) t = 0;
				if (t > 1) t = 1;
				t = t * t;
				int alpha = (int) (255 * t);
				if (alpha > 0) {
					const float x = 4;
					const float y = (float)(baseY - i * 9);
					if (y < 16) break;
					std::string msg = guiMessages.at(i).message;
					bool pingMe = ChatMentions::containsMentionOf(msg, selfName);
					int bg = pingMe ? (((alpha / 2) << 24) | 0x3b2b00) : ((alpha / 2) << 24);
					this->fill(x - 2, y - 1, x + boxW, y + 8, bg);
					glEnable(GL_BLEND);
					ChatMentions::drawChatLine(font, msg, (int)x, (int)y, selfName, alpha, true);
				}
			}
		}
		return;
	}

	// Scrollable chat history panel when ChatScreen is open
	const int stripH = minecraft->useTouchscreen() ? 32 : 28;
	const int baseY = screenHeight - stripH - 22; // room above input bar & mention chips
	const int topLimit = 18;
	int visibleLines = (baseY - topLimit) / 9 + 1;
	if (visibleLines < 3) visibleLines = 3;
	if (visibleLines > 28) visibleLines = 28;

	int total = (int)guiMessages.size();
	int maxScroll = total - visibleLines;
	if (maxScroll < 0) maxScroll = 0;
	if (_chatScroll > maxScroll) _chatScroll = maxScroll;
	if (_chatScroll < 0) _chatScroll = 0;

	int linesToDraw = Mth::Min(visibleLines, total - _chatScroll);
	if (linesToDraw <= 0)
		return;

	const float x = 4;
	int topY = baseY - (linesToDraw - 1) * 9 - 2;
	int botY = baseY + 9;
	this->fill(x - 2, (float)topY, x + boxW + 6, (float)botY, 0x90000000);

	for (int row = 0; row < linesToDraw; ++row) {
		int idx = _chatScroll + row;
		const float y = (float)(baseY - row * 9);
		std::string msg = guiMessages.at(idx).message;
		bool pingMe = ChatMentions::containsMentionOf(msg, selfName);
		if (pingMe) {
			this->fill(x - 1, y - 1, x + boxW, y + 8, 0x803b2b00);
		}
		glEnable(GL_BLEND);
		ChatMentions::drawChatLine(font, msg, (int)x, (int)y, selfName, 255, true);
	}

	// Slim scrollbar when history exceeds visible lines
	if (total > visibleLines) {
		int trackX = (int)x + boxW + 2;
		int trackTop = topY + 2;
		int trackH = (botY - topY) - 4;
		if (trackH > 8) {
			this->fill((float)trackX, (float)trackTop, (float)(trackX + 2), (float)(trackTop + trackH), 0x40ffffff);
			int thumbH = Mth::Max(8, (trackH * visibleLines) / total);
			float ratio = (maxScroll > 0) ? (1.0f - (float)_chatScroll / (float)maxScroll) : 1.0f;
			int thumbY = trackTop + (int)((trackH - thumbH) * ratio);
			this->fill((float)trackX, (float)thumbY, (float)(trackX + 2), (float)(thumbY + thumbH), 0xd8ffffff);
		}
	}
}

void Gui::renderToolBar( float a, int ySlot, const int screenWidth ) {
	glColor4f2(1, 1, 1, .5);
	minecraft->textures->loadAndBindTexture("gui/gui.png");

	Inventory* inventory = minecraft->player->inventory;

	int xBase, yBase;
	getSlotPos(0, xBase, yBase);
	const float baseItemX = (float)xBase + 3;
	const int slotsWidth = 20 * getNumSlots();
	// Left + right side of the selection bar
	blit(xBase, yBase, 0, 0, slotsWidth, 22);
	blit(xBase + slotsWidth, yBase, 180, 0, 2, 22);

	if (_currentDropSlot >= 0 && inventory->getItem(_currentDropSlot)) {
		int x = xBase + 3 +  _currentDropSlot * 20;
		int color = 0x8000ff00;
		int yy = (int)(17.0f * (_currentDropTicks + a) / DropTicks);

		if (_currentDropTicks >= 3) {
			glColor4f2(0, 1, 0, 0.5f);
		}
		fill(x, ySlot+16-yy, x+16, ySlot+16, color);
	}
	blit(xBase-1 + 20*inventory->selected, yBase - 1, 0, 22, 24, 22);
	glColor4f2(1, 1, 1, 1);

	// Flash a slot background
	if (_flashSlotId >= 0) {
		const float since = getTimeS() - _flashSlotStartTime;
		if (since > 0.2f) _flashSlotId = -1;
		else {
			int x = screenWidth / 2 - getNumSlots() * 10 + _flashSlotId * 20 + 2;
			int color = 0xffffff + (((int)(/*0x80 * since +*/ 0x51 - 0x50 * Mth::cos(10 * 6.28f * since))) << 24);
			//LOGI("Color: %.8x\n", color);
			fill(x, ySlot, x+16, ySlot+16, color);
		}
	}
	glColor4f2(1, 1, 1, 1);

	//static Stopwatch w;
	//w.start();

	Tesselator& t = Tesselator::instance;
	t.beginOverride();

	float x = baseItemX;
	for (int i = 0; i < getNumSlots()-1; i++) {
		renderSlot(i, (int)x, ySlot, a);
		x += 20;
	}
	_inventoryNeedsUpdate = false;
	//_inventoryRc = t.end(_inventoryRc.vboId);

	//drawArrayVTC(_inventoryRc.vboId, _inventoryRc.vertexCount);

	//renderSlotWatch.stop();
	//renderSlotWatch.printEvery(100, "Render slots:");

	//int x = screenWidth / 2 + getNumSlots() * 10 + (getNumSlots()-1) * 20 + 2;
	blit(screenWidth / 2 + 10 * getNumSlots() - 20 + 4, ySlot + 6, 242, 252, 14, 4, 14, 4);

	minecraft->textures->loadAndBindTexture("gui/gui_blocks.png");
	t.endOverrideAndDraw();

	// Render damaged items (@todo: investigate if it's faster by drawing in same batch)
	glDisable2(GL_DEPTH_TEST);
	glDisable2(GL_TEXTURE_2D);
	t.beginOverride();
	x = baseItemX;
	for (int i = 0; i < getNumSlots()-1; i++) {
		ItemRenderer::renderGuiItemDecorations(minecraft->player->inventory->getItem(i), x, (float)ySlot);
		x += 20;
	}
	t.endOverrideAndDraw();
	glEnable(GL_DEPTH_TEST);
	glEnable(GL_TEXTURE_2D);

	//w.stop();
	//w.printEvery(100, "gui-slots");

	// Draw count
	//Tesselator& t = Tesselator::instance;
	glPushMatrix2();
	glScalef2(InvGuiScale + InvGuiScale, InvGuiScale + InvGuiScale, 1);
	const float k = 0.5f * GuiScale;

	t.beginOverride();
	if (minecraft->gameMode->isSurvivalType()) {
		x = baseItemX;
		for (int i = 0; i < getNumSlots()-1; i++) {
			ItemInstance* item = minecraft->player->inventory->getItem(i);
			if (item && item->count >= 0)
				renderSlotText(item, k*x, k*ySlot + 1, true, true);
			x += 20;
		}
	}
	minecraft->textures->loadAndBindTexture("font/default8.png");
	t.endOverrideAndDraw();

	glPopMatrix2();
}
