#include "TouchStartMenuScreen.h"
#include "../ProgressScreen.h"
#include "../OptionsScreen.h"
#include "../PauseScreen.h"
#include "../InvalidLicenseScreen.h"
//#include "BuyGameScreen.h"

#include "../../Font.h"
#include "../../components/SmallButton.h"
#include "../../components/ScrolledSelectionList.h"
#include "../../components/GuiElement.h"

#include "../../../Minecraft.h"
#include "../../../renderer/Tesselator.h"
#include "../../../renderer/Textures.h"
#include "../../../renderer/TextureData.h"
#include "../../../../SharedConstants.h"
#include "../../../../AppPlatform.h"
#include "../../../../LicenseCodes.h"
#include "../../../../util/Mth.h"

#include "../DialogDefinitions.h"
#include "../SimpleChooseLevelScreen.h"
#include "../AccountScreen.h"
#include "../CreateServerScreen.h"
#include "../../../sound/SoundEngine.h"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

//
// Buy Button implementation
//
BuyButton::BuyButton(int id)
:	super(id, "")
{
	ImageDef def;
	// Setup the source rectangle
	def.setSrc(IntRectangle(64, 182, 190, 55));
	def.width = 75;//rc.w / 3;
	def.height = 75 * (55.0f / 190.0f);//rc.h / 3;
	def.name = "gui/gui.png";

	setImageDef(def, true);
}

void BuyButton::render(Minecraft* minecraft, int xm, int ym) {
	glColor4f2(1, 1, 1, 1);
	bool hovered = active && (minecraft->useTouchscreen()? (xm >= x && ym >= y && xm < x + width && ym < y + height) : false);
	renderBg(minecraft, xm, ym);
	TextureId texId = (_imageDef.name.length() > 0)? minecraft->textures->loadAndBindTexture(_imageDef.name) : Textures::InvalidId;
	if ( Textures::isTextureIdValid(texId) ) {
		const ImageDef& d = _imageDef;
		Tesselator& t = Tesselator::instance;
		
		t.begin();
			if (!active)				t.color(0xff808080);
			else if (hovered||selected) t.color(0xffcccccc);
			//else						t.color(0xffe0e0e0);
			else t.color(0xffffffff);

			float hx = ((float) d.width) * 0.5f;
			float hy = ((float) d.height) * 0.5f;
			const float cx = ((float)x+d.x) + hx;
			const float cy = ((float)y+d.y) + hy;
			if (hovered) {
				hx *= 0.95f;
				hy *= 0.95f;
			}

			const TextureData* td = minecraft->textures->getTemporaryTextureData(texId);
			const IntRectangle* src = _imageDef.getSrc();
			if (td != NULL && src != NULL) {
				float u0 = (src->x) / (float)td->w;
				float u1 = (src->x+src->w) / (float)td->w;
				float v0 = (src->y) / (float)td->h;
				float v1 = (src->y+src->h) / (float)td->h;
				t.vertexUV(cx-hx, cy-hy, blitOffset, u0, v0);
				t.vertexUV(cx-hx, cy+hy, blitOffset, u0, v1);
				t.vertexUV(cx+hx, cy+hy, blitOffset, u1, v1);
				t.vertexUV(cx+hx, cy-hy, blitOffset, u1, v0);
			}
		t.draw();
	}
}

namespace Touch {

// 
// Start menu screen implementation
//

// Some kind of default settings, might be overridden in ::init
StartMenuScreen::StartMenuScreen()
:	bHost(    2, "Start Game"),
	bJoin(    3, "Join Game"),
	bOptions( 4, "Options"),
	bBuy(     5),
	bTest(    9, "Create"),
	bInstallClose(14, "Got it"),
	_savedMusicVol(1.0f),
	_canInstall(false),
	_showInstallModal(false),
	_pressedSubtle(0)
{
	ImageDef def;
	bJoin.width = 75;
	def.width = def.height = (float) bJoin.width;

	def.setSrc(IntRectangle(0, 26, (int)def.width, (int)def.width));
	def.name = "gui/touchgui.png";
	IntRectangle& defSrc = *def.getSrc();

	bOptions.setImageDef(def, true);

	defSrc.y += defSrc.h;
	bHost.setImageDef(def, true);

	defSrc.y += defSrc.h;
	bJoin.setImageDef(def, true);
}

StartMenuScreen::~StartMenuScreen()
{
	if (minecraft && minecraft->platform())
		minecraft->platform()->stopSocialSummary();
}

void StartMenuScreen::init()
{
	buttons.push_back(&bHost);
	buttons.push_back(&bJoin);
	buttons.push_back(&bOptions);
	buttons.push_back(&bInstallClose);
    
    //buttons.push_back(&bTest);

	tabButtons.push_back(&bHost);
	tabButtons.push_back(&bJoin);
	tabButtons.push_back(&bOptions);

	#ifdef DEMO_MODE
		buttons.push_back(&bBuy);
		tabButtons.push_back(&bBuy);
	#endif

	copyright = "\xffMojang AB";//. Do not distribute!";

	#ifdef PRE_ANDROID23
		std::string versionString = Common::getGameVersionString("j");
	#else
		std::string versionString = Common::getGameVersionString();
	#endif

	#ifdef DEMO_MODE
        #ifdef __APPLE__
            version = versionString + " (Lite)";
        #else
            version = versionString + " (Demo)";
        #endif
	#else
		version = versionString;
	#endif
    
    #ifdef APPLE_DEMO_PROMOTION
        version = versionString + " (Demo)";
    #endif

	signedInAs.clear();
	if (minecraft->platform()->canCreateServers()) {
		// Left (3-people icon) = Friends, Center (world cube) = Worlds, Right (gear) = Options.
		bJoin.msg = "Friends";
		bHost.msg = "Worlds";
		minecraft->platform()->startSocialSummary();
		if (minecraft->platform()->hasAccounts()) {
			std::string acc = minecraft->platform()->accountName();
			if (!acc.empty()) {
				signedInAs = "Signed in as " + acc;
			}
		}
	}
	bJoin.active = bHost.active = bOptions.active = false;
	if (minecraft->options.music > 0.05f) _savedMusicVol = minecraft->options.music;
	_showInstallModal = false;
	_pressedSubtle = 0;
	_syncModalUi();
}

void StartMenuScreen::setupPositions() {
	int yBase = 2 + height / 3;
	int buttonWidth = bHost.width;
	float spacing = (width - (3.0f * buttonWidth)) / 4;

	//#ifdef ANDROID
	bHost.y =	 yBase;
	bJoin.y =	 yBase;
	bOptions.y = yBase;
	//#endif

	//bTest.x = 0; //width - bTest.w;
	//bTest.y = height - bTest.h;

	// Center buttons
	bJoin.x		= 0*buttonWidth + (int)(1*spacing);
	bHost.x		= 1*buttonWidth + (int)(2*spacing);
	bOptions.x	= 2*buttonWidth + (int)(3*spacing);
	//bBuy.y = bOptions.y - bBuy.h - 6;
	//bBuy.x = bOptions.x + bOptions.w - bBuy.w;

	bBuy.y = height - bBuy.height - 3;
	bBuy.x = (width - bBuy.width) / 2;
    
    bTest.x = 4;
    bTest.y = height - bTest.height - 4;

	copyrightPosX = width - minecraft->font->width(copyright) - 1;
	versionPosX = (width - minecraft->font->width(version)) / 2;// - minecraft->font->width(version) - 2;
	_syncModalUi();
}

void StartMenuScreen::_syncModalUi() {
#ifdef __EMSCRIPTEN__
	_canInstall = EM_ASM_INT({ return (window.mcpePwa && window.mcpePwa.canShow()) ? 1 : 0; }) != 0;
#else
	_canInstall = false;
#endif
	if (_showInstallModal) {
		int dlgH = 98;
		int dlgY = (height - dlgH) / 2;
		bInstallClose.width = 66;
		bInstallClose.height = 22;
		bInstallClose.x = (width - bInstallClose.width) / 2;
		bInstallClose.y = dlgY + dlgH - 28;
		bInstallClose.visible = true;
		bInstallClose.active = true;
		bHost.active = bJoin.active = bOptions.active = false;
	} else {
		bInstallClose.visible = false;
		bInstallClose.active = false;
	}
}

int StartMenuScreen::_hitSubtleControl(int x, int y) const {
	if (_showInstallModal || !minecraft || !minecraft->font) return 0;
	// 1 = top-right speaker (music mute)
	if (x >= width - 26 && x <= width - 2 && y >= 2 && y <= 22) return 1;
	// 2 = top-left subtle Discord link
	int dw = minecraft->font->width("Discord");
	if (x >= 2 && x <= 6 + dw + 6 && y >= 2 && y <= 22) return 2;
	// 3 = bottom-center subtle Add to Home Screen link
	if (_canInstall) {
		int iw = minecraft->font->width("Add to Home Screen");
		int ix = (width - iw) / 2;
		int iy = height - 21;
		if (x >= ix - 6 && x <= ix + iw + 6 && y >= iy - 4 && y <= iy + 11) return 3;
	}
	return 0;
}

void StartMenuScreen::_drawSpeakerIcon(int x, int y, bool on, bool hovered) {
	int sh = 0x90000000;
	int fg = hovered ? 0xffffffff : (on ? 0xffcccccc : 0xff888888);
	// Shadow (+1, +1)
	fill(x + 1, y + 4, x + 4, y + 7, sh);
	fill(x + 4, y + 3, x + 5, y + 8, sh);
	fill(x + 5, y + 2, x + 7, y + 9, sh);
	// Speaker body
	fill(x + 0, y + 3, x + 3, y + 6, fg);
	fill(x + 3, y + 2, x + 4, y + 7, fg);
	fill(x + 4, y + 1, x + 6, y + 8, fg);
	if (on) {
		fill(x + 9, y + 4, x + 10, y + 7, sh);
		fill(x + 11, y + 3, x + 12, y + 8, sh);
		fill(x + 8, y + 3, x + 9, y + 6, fg);
		fill(x + 10, y + 2, x + 11, y + 7, fg);
	} else {
		int xc = hovered ? 0xffff8888 : 0xffcc7777;
		fill(x + 9, y + 4, x + 10, y + 5, sh);
		fill(x + 11, y + 4, x + 12, y + 5, sh);
		fill(x + 10, y + 5, x + 11, y + 6, sh);
		fill(x + 9, y + 6, x + 10, y + 7, sh);
		fill(x + 11, y + 6, x + 12, y + 7, sh);
		fill(x + 8, y + 3, x + 9, y + 4, xc);
		fill(x + 10, y + 3, x + 11, y + 4, xc);
		fill(x + 9, y + 4, x + 10, y + 5, xc);
		fill(x + 8, y + 5, x + 9, y + 6, xc);
		fill(x + 10, y + 5, x + 11, y + 6, xc);
	}
}

void StartMenuScreen::mouseClicked(int x, int y, int buttonNum) {
	if (buttonNum == MouseAction::ACTION_LEFT) {
		if (_showInstallModal) {
			int dlgW = width - 24; if (dlgW > 246) dlgW = 246;
			int dlgH = 98;
			int dlgX = (width - dlgW) / 2;
			int dlgY = (height - dlgH) / 2;
			if (x < dlgX || x > dlgX + dlgW || y < dlgY || y > dlgY + dlgH) {
				_showInstallModal = false;
				_syncModalUi();
				return;
			}
		} else {
			_pressedSubtle = _hitSubtleControl(x, y);
			if (_pressedSubtle != 0) return;
		}
	}
	Screen::mouseClicked(x, y, buttonNum);
}

void StartMenuScreen::mouseReleased(int x, int y, int buttonNum) {
	if (buttonNum == MouseAction::ACTION_LEFT && _pressedSubtle != 0) {
		int hit = _hitSubtleControl(x, y);
		int act = (_pressedSubtle == hit) ? hit : 0;
		_pressedSubtle = 0;
		if (act != 0) {
			minecraft->soundEngine->playUI("random.click", 1, 1);
			if (act == 1) {
				if (minecraft->options.music > 0.0f) {
					_savedMusicVol = minecraft->options.music;
					minecraft->options.music = 0.0f;
				} else {
					minecraft->options.music = (_savedMusicVol > 0.05f) ? _savedMusicVol : 1.0f;
				}
				minecraft->options.save();
			} else if (act == 2) {
#ifdef __EMSCRIPTEN__
				EM_ASM({ if (window.mcpeOpenDiscord) window.mcpeOpenDiscord(); });
#endif
			} else if (act == 3) {
#ifdef __EMSCRIPTEN__
				int prompted = EM_ASM_INT({ return (window.mcpePwa && window.mcpePwa.install()) ? 1 : 0; });
				if (!prompted) {
					_showInstallModal = true;
					_syncModalUi();
				}
#endif
			}
		}
		return;
	}
	Screen::mouseReleased(x, y, buttonNum);
}

void StartMenuScreen::tick() {
	_updateLicense();
	_syncModalUi();
}

void StartMenuScreen::buttonClicked(::Button* button) {
	if (_showInstallModal) {
		if (button->id == bInstallClose.id) {
			_showInstallModal = false;
			_syncModalUi();
		}
		return;
	}

	//if (button->id == bTest.id) {
	//	minecraft->selectLevel("Broken", "Broken", 1317199248);
	//	minecraft->hostMultiplayer();
	//	minecraft->setScreen(new ProgressScreen());
	//}
	if (button->id == bHost.id)
	{
		if (minecraft->platform()->canCreateServers()) {
			minecraft->locateMultiplayer();
			minecraft->screenChooser.setScreen(SCREEN_JOINGAME);
		} else {
		#if defined(DEMO_MODE) || defined(APPLE_DEMO_PROMOTION)
			minecraft->setScreen( new SimpleChooseLevelScreen("_DemoLevel") );
		#else
			minecraft->screenChooser.setScreen(SCREEN_SELECTWORLD);
		#endif
		}
	}
	if (button->id == bJoin.id)
	{
		if (minecraft->platform()->canCreateServers()) {
			minecraft->screenChooser.setScreen(SCREEN_PLAYERS);
		} else {
        #ifdef APPLE_DEMO_PROMOTION
            minecraft->platform()->createUserInput(DialogDefinitions::DIALOG_DEMO_FEATURE_DISABLED);
        #else
            minecraft->locateMultiplayer();
            minecraft->screenChooser.setScreen(SCREEN_JOINGAME);
        #endif
		}
	}
	if (button->id == bOptions.id)
	{
		minecraft->setScreen(new OptionsScreen());
	}
	if (button->id == bBuy.id)
	{
		minecraft->platform()->buyGame();
		//minecraft->setScreen(new BuyGameScreen());
	}
}

bool StartMenuScreen::isInGameScreen() { return false; }

void StartMenuScreen::render( int xm, int ym, float a )
{
	renderBackground();
    
    glEnable2(GL_BLEND);

#if defined(RPI)
	TextureId id = minecraft->textures->loadTexture("gui/pi_title.png");
#else
	TextureId id = minecraft->textures->loadTexture("gui/title.png");
#endif
	const TextureData* data = minecraft->textures->getTemporaryTextureData(id);

	if (data) {
		minecraft->textures->bind(id);

		const float x = (float)width / 2;
		const float y = 4;
		const float wh = 0.5f * Mth::Min((float)width/2.0f, (float)data->w / 2);
		const float scale = 2.0f * wh / (float)data->w;
		const float h = scale * (float)data->h;

		// Render title text
		Tesselator& t = Tesselator::instance;
		glColor4f2(1, 1, 1, 1);
		t.begin();
			t.vertexUV(x-wh, y+h, blitOffset, 0, 1);
			t.vertexUV(x+wh, y+h, blitOffset, 1, 1);
			t.vertexUV(x+wh, y+0, blitOffset, 1, 0);
			t.vertexUV(x-wh, y+0, blitOffset, 0, 0);
		t.draw();

		drawString(font, version, versionPosX, (int)(y+h)+2, /*50,*/ 0xffcccccc);//0x666666);
		if (!signedInAs.empty()) {
			const std::string pfx = "Signed in as ";
			if (signedInAs.size() > pfx.size() && signedInAs.compare(0, pfx.size(), pfx) == 0) {
				std::string acc = signedInAs.substr(pfx.size());
				bool isLuis = (acc == "luis" || acc == "Luis" || acc == "LUIS");
				if (isLuis) {
					drawString(font, pfx, 4, height - 10, 0xffcccccc);
					drawString(font, acc, 4 + font->width(pfx), height - 10, 0xffffe040);
				} else {
					drawString(font, signedInAs, 4, height - 10, 0xffcccccc);
				}
			} else {
				drawString(font, signedInAs, 4, height - 10, 0xffcccccc);
			}
		}
		drawString(font, copyright, copyrightPosX, height - 10, 0xffffff);
		//patch->draw(t, 0, 20);
	}
	int hover = _hitSubtleControl(xm, ym);
	// Subtle top-right pixel speaker icon (Music mute toggle)
	_drawSpeakerIcon(width - 18, 7, minecraft->options.music > 0.0f, hover == 1);
	// Subtle top-left Discord text link
	drawString(font, "Discord", 6, 7, (hover == 2) ? 0xffffffff : 0xffaaaaaa);
	if (hover == 2) {
		fill(6, 16, 6 + font->width("Discord"), 17, 0xffffffff);
	}
	// Subtle bottom-center Add to Home Screen text link (hidden when installed)
	if (_canInstall) {
		const char* lbl = "Add to Home Screen";
		int iw = font->width(lbl);
		int ix = (width - iw) / 2;
		int iy = height - 21;
		drawString(font, lbl, ix, iy, (hover == 3) ? 0xffffa0 : 0xffaaaaaa);
		if (hover == 3) {
			fill(ix, iy + 9, ix + iw, iy + 10, 0xffffa0);
		}
	}

	Screen::render(xm, ym, a);

	if (minecraft->platform()->canCreateServers()) {
		_drawFriendsCue();
	}

	if (_showInstallModal) {
		fill(0, 0, width, height, 0xb8000000);
		int dlgW = width - 24;
		if (dlgW > 246) dlgW = 246;
		int dlgH = 98;
		int dlgX = (width - dlgW) / 2;
		int dlgY = (height - dlgH) / 2;
		fill(dlgX, dlgY, dlgX + dlgW, dlgY + dlgH, 0xf0222222);
		fill(dlgX, dlgY, dlgX + dlgW, dlgY + 2, 0xff9a9a9a);
		fill(dlgX, dlgY, dlgX + 2, dlgY + dlgH, 0xff9a9a9a);
		fill(dlgX, dlgY + dlgH - 2, dlgX + dlgW, dlgY + dlgH, 0xff383838);
		fill(dlgX + dlgW - 2, dlgY, dlgX + dlgW, dlgY + dlgH, 0xff383838);
		drawCenteredString(font, "Add to Home Screen", width / 2, dlgY + 10, 0xffffa0);
#ifdef __EMSCRIPTEN__
		int isIOS = EM_ASM_INT({ return (window.mcpePwa && window.mcpePwa.isIOS()) ? 1 : 0; });
		int isAndroid = EM_ASM_INT({ return (window.mcpePwa && window.mcpePwa.isAndroid()) ? 1 : 0; });
#else
		int isIOS = 0, isAndroid = 0;
#endif
		if (isIOS) {
			drawCenteredString(font, "1. Tap Share at the bottom bar", width / 2, dlgY + 28, 0xffffff);
			drawCenteredString(font, "2. Tap 'Add to Home Screen'", width / 2, dlgY + 41, 0xffffff);
			drawCenteredString(font, "3. Launch MCPE fullscreen!", width / 2, dlgY + 54, 0xffcccccc);
		} else if (isAndroid) {
			drawCenteredString(font, "1. Tap your browser menu (...)", width / 2, dlgY + 28, 0xffffff);
			drawCenteredString(font, "2. Tap 'Install app' or", width / 2, dlgY + 41, 0xffffff);
			drawCenteredString(font, "'Add to Home screen'", width / 2, dlgY + 54, 0xffcccccc);
		} else {
			drawCenteredString(font, "Open your browser menu or", width / 2, dlgY + 28, 0xffffff);
			drawCenteredString(font, "address bar and choose", width / 2, dlgY + 41, 0xffffff);
			drawCenteredString(font, "'Install app' / 'Add to Dock'", width / 2, dlgY + 54, 0xffcccccc);
		}
		bInstallClose.render(minecraft, xm, ym);
	}
    glDisable2(GL_BLEND);
}

void StartMenuScreen::_drawFriendsCue() {
	int online = minecraft->platform()->socialOnlineCount();
	int unread = minecraft->platform()->socialUnreadChatCount();
	int reqs = minecraft->platform()->socialPendingFriendCount();
	int dms = minecraft->platform()->socialUnreadDmCount();

	// 1. Subtle pixel-art speech bubble badge inside the top-right corner of the Friends tile
	int bx = bJoin.x + bJoin.width - 14;
	int by = bJoin.y + 4;
	int sh = 0x90000000;
	int fg = (unread > 0) ? 0xffffd84d : ((online > 0) ? 0xff70ff70 : 0xffd0d0d0);
	int ink = (unread > 0) ? 0xff3a2a00 : 0xff303030;
	// Drop shadow
	fill(bx + 1, by + 1, bx + 11, by + 8, sh);
	fill(bx + 3, by + 8, bx + 6, by + 9, sh);
	// Bubble body + tail
	fill(bx, by, bx + 10, by + 7, fg);
	fill(bx + 2, by + 7, bx + 5, by + 8, fg);
	fill(bx + 2, by + 8, bx + 4, by + 9, fg);
	// Two tiny text-line dots inside the bubble
	fill(bx + 2, by + 2, bx + 8, by + 3, ink);
	fill(bx + 2, by + 4, bx + 6, by + 5, ink);

	// Green live dot at top-left of the Friends tile when players are online
	if (online > 0) {
		int dx = bJoin.x + 5;
		int dy = bJoin.y + 5;
		fill(dx - 1, dy - 1, dx + 5, dy + 5, 0x90000000);
		fill(dx, dy, dx + 4, dy + 4, 0xff55ff55);
		fill(dx + 1, dy + 1, dx + 2, dy + 2, 0xffccffcc);
	}

	// 2. One muted 1-line live caption directly below the Friends tile
	char cap[48];
	unsigned int col = 0xffb0b0b0;
	if (online > 0 && unread > 0) {
		if (unread > 9) snprintf(cap, sizeof(cap), "%d online - 9+ new", online);
		else snprintf(cap, sizeof(cap), "%d online - %d new", online, unread);
		col = 0xffffe080;
	} else if (online > 0) {
		snprintf(cap, sizeof(cap), "%d online - Chat", online);
		col = 0xff98f098;
	} else if (reqs > 0 && dms > 0) {
		snprintf(cap, sizeof(cap), "%d req - %d DM", reqs, dms);
		col = 0xffffe080;
	} else if (reqs > 0) {
		snprintf(cap, sizeof(cap), reqs == 1 ? "1 friend req" : "%d friend reqs", reqs);
		col = 0xffffe080;
	} else if (dms > 0) {
		snprintf(cap, sizeof(cap), dms == 1 ? "1 new DM" : "%d new DMs", dms);
		col = 0xffffe080;
	} else if (unread > 0) {
		if (unread > 9) snprintf(cap, sizeof(cap), "Chat - 9+ new");
		else snprintf(cap, sizeof(cap), "Chat - %d new", unread);
		col = 0xffffe080;
	} else {
		snprintf(cap, sizeof(cap), "Friends & Chat");
		col = 0xffaaaaaa;
	}
	int cx = bJoin.x + bJoin.width / 2;
	int cy = bJoin.y + bJoin.height + 2;
	drawCenteredString(font, cap, cx, cy, col);
}

void StartMenuScreen::_updateLicense()
{
	int id = minecraft->getLicenseId();
	if (LicenseCodes::isReady(id))
	{
		if (LicenseCodes::isOk(id))
			bJoin.active = bHost.active = bOptions.active = true;
		else
		{
			bool hasBuyButton = minecraft->platform()->hasBuyButtonWhenInvalidLicense();
			minecraft->setScreen(new InvalidLicenseScreen(id, hasBuyButton));
		}
	} else {
		bJoin.active = bHost.active = bOptions.active = false;
	}
}

bool StartMenuScreen::handleBackEvent( bool isDown ) {
	if (_showInstallModal) {
		if (!isDown) {
			_showInstallModal = false;
			_syncModalUi();
		}
		return true;
	}
	minecraft->quit();
	return true;
}

};
