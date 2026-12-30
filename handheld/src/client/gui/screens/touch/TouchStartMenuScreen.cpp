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
	bMusic(  10, "Music: On"),
	bDiscord(11, "Discord"),
	bInstall(12, "Install"),
	bDismissInstall(13, "X"),
	bInstallClose(14, "Got it"),
	_savedMusicVol(1.0f),
	_canInstall(false),
	_installDismissed(false),
	_showInstallModal(false),
	_installBarX(0),
	_installBarY(0),
	_installBarW(0),
	_installBarH(24)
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
}

void StartMenuScreen::init()
{
	buttons.push_back(&bHost);
	buttons.push_back(&bJoin);
	buttons.push_back(&bOptions);
	buttons.push_back(&bMusic);
	buttons.push_back(&bDiscord);
	buttons.push_back(&bInstall);
	buttons.push_back(&bDismissInstall);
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
		if (minecraft->platform()->hasAccounts()) {
			std::string acc = minecraft->platform()->accountName();
			if (!acc.empty()) signedInAs = "Signed in as " + acc;
		}
	}
	bJoin.active = bHost.active = bOptions.active = false;
	bMusic.active = true;
	bMusic.msg = (minecraft->options.music > 0.0f) ? "Music: On" : "Music: Off";
	if (minecraft->options.music > 0.05f) _savedMusicVol = minecraft->options.music;
	bDiscord.active = true;
	bDiscord.visible = true;
	_showInstallModal = false;
	_syncInstallUi();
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
    bMusic.width = 66;
    bMusic.height = 22;
    bMusic.x = width - bMusic.width - 6;
    bMusic.y = 6;
    bDiscord.width = 66;
    bDiscord.height = 22;
    bDiscord.x = 6;
    bDiscord.y = 6;
    _syncInstallUi();

	copyrightPosX = width - minecraft->font->width(copyright) - 1;
	versionPosX = (width - minecraft->font->width(version)) / 2;// - minecraft->font->width(version) - 2;
}

void StartMenuScreen::_syncInstallUi() {
#ifdef __EMSCRIPTEN__
	_canInstall = EM_ASM_INT({ return (window.mcpePwa && window.mcpePwa.canShow()) ? 1 : 0; }) != 0;
	_installDismissed = EM_ASM_INT({ return (window.mcpePwa && window.mcpePwa.dismissed()) ? 1 : 0; }) != 0;
#else
	_canInstall = false;
	_installDismissed = true;
#endif
	int availTop = bHost.y + bHost.height + 2;
	int availBot = height - 11;
	int availH = availBot - availTop;
	_installBarH = (availH >= 28) ? 24 : 20;
	_installBarW = width - 16;
	if (_installBarW > 256) _installBarW = 256;
	_installBarX = (width - _installBarW) / 2;
	_installBarY = availTop + (availH - _installBarH) / 2;
	if (_installBarY < availTop) _installBarY = availTop;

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
		bMusic.active = bDiscord.active = false;
		bInstall.visible = bInstall.active = false;
		bDismissInstall.visible = bDismissInstall.active = false;
		return;
	}

	bInstallClose.visible = false;
	bInstallClose.active = false;
	bMusic.active = true;
	bDiscord.active = true;

	if (!_canInstall) {
		bInstall.visible = false;
		bInstall.active = false;
		bDismissInstall.visible = false;
		bDismissInstall.active = false;
	} else if (!_installDismissed) {
		int btnH = _installBarH - 4;
		int btnY = _installBarY + 2;
		bInstall.msg = "Install";
		bInstall.width = 50;
		bInstall.height = btnH;
		bDismissInstall.width = btnH;
		bDismissInstall.height = btnH;
		bDismissInstall.x = _installBarX + _installBarW - btnH - 2;
		bDismissInstall.y = btnY;
		bInstall.x = bDismissInstall.x - bInstall.width - 3;
		bInstall.y = btnY;
		bInstall.visible = true;
		bInstall.active = true;
		bDismissInstall.visible = true;
		bDismissInstall.active = true;
	} else {
		bInstall.msg = "Install App";
		bInstall.width = 86;
		bInstall.height = (_installBarH >= 24) ? 20 : 18;
		bInstall.x = (width - bInstall.width) / 2;
		bInstall.y = _installBarY + (_installBarH - bInstall.height) / 2;
		bInstall.visible = true;
		bInstall.active = true;
		bDismissInstall.visible = false;
		bDismissInstall.active = false;
	}
}

void StartMenuScreen::tick() {
	_updateLicense();
	bMusic.msg = (minecraft->options.music > 0.0f) ? "Music: On" : "Music: Off";
	_syncInstallUi();
}

void StartMenuScreen::buttonClicked(::Button* button) {
	if (_showInstallModal) {
		if (button->id == bInstallClose.id) {
			_showInstallModal = false;
			_syncInstallUi();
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
	if (button->id == bMusic.id)
	{
		if (minecraft->options.music > 0.0f) {
			_savedMusicVol = minecraft->options.music;
			minecraft->options.music = 0.0f;
		} else {
			minecraft->options.music = (_savedMusicVol > 0.05f) ? _savedMusicVol : 1.0f;
		}
		bMusic.msg = (minecraft->options.music > 0.0f) ? "Music: On" : "Music: Off";
		minecraft->options.save();
	}
	if (button->id == bDiscord.id)
	{
#ifdef __EMSCRIPTEN__
		EM_ASM({ if (window.mcpeOpenDiscord) window.mcpeOpenDiscord(); });
#endif
	}
	if (button->id == bInstall.id)
	{
#ifdef __EMSCRIPTEN__
		int prompted = EM_ASM_INT({ return (window.mcpePwa && window.mcpePwa.install()) ? 1 : 0; });
		if (!prompted) {
			_showInstallModal = true;
			_syncInstallUi();
		}
#endif
	}
	if (button->id == bDismissInstall.id)
	{
#ifdef __EMSCRIPTEN__
		EM_ASM({ if (window.mcpePwa) window.mcpePwa.dismiss(); });
#endif
		_installDismissed = true;
		_syncInstallUi();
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
		if (!signedInAs.empty())
			drawString(font, signedInAs, 4, height - 10, 0xffcccccc);
		drawString(font, copyright, copyrightPosX, height - 10, 0xffffff);
		//patch->draw(t, 0, 20);
	}
	if (!_showInstallModal && _canInstall && !_installDismissed) {
		int bx = _installBarX, by = _installBarY, bw = _installBarW, bh = _installBarH;
		fill(bx, by, bx + bw, by + bh, 0xc81a1a1a);
		fill(bx, by, bx + bw, by + 1, 0xff8b8b8b);
		fill(bx, by, bx + 1, by + bh, 0xff8b8b8b);
		fill(bx, by + bh - 1, bx + bw, by + bh, 0xff373737);
		fill(bx + bw - 1, by, bx + bw, by + bh, 0xff373737);
		std::string notice = (bw >= 248) ? "Play fullscreen: Add to Home" : "Add to Home Screen";
		drawString(font, notice, bx + 7, by + (bh - 8) / 2, 0xffffa0);
	}

	Screen::render(xm, ym, a);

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
			_syncInstallUi();
		}
		return true;
	}
	minecraft->quit();
	return true;
}

};
