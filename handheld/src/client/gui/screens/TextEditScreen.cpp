#include "TextEditScreen.h"
#include "../../../world/level/tile/entity/SignTileEntity.h"
#include "../../../AppPlatform.h"
#include "../../Minecraft.h"
#include "../../renderer/tileentity/TileEntityRenderDispatcher.h"
#include "../../renderer/Tesselator.h"
#include "../../renderer/Textures.h"
#include "../../renderer/GameRenderer.h"
#include "../components/Button.h"
#include "../../../network/Packet.h"
#include "../../../network/RakNetInstance.h"
#include "../Gui.h"
#if defined(__EMSCRIPTEN__)
extern "C" void mcpe_notify_keyboard_sync();
#endif
TextEditScreen::TextEditScreen( SignTileEntity* signEntity )
 : sign(signEntity), isShowingKeyboard(false), frame(0), line(0), btnClose(1, ""), _syncDirty(false), _closed(false) {

}
TextEditScreen::~TextEditScreen() {

}
void TextEditScreen::init() {
	super::init();
	minecraft->platform()->showKeyboard();
	isShowingKeyboard = true;
	ImageDef def;
	def.name = "gui/spritesheet.png";
	def.x = 0;
	def.y = 1;
	def.width = def.height = 18;
	def.setSrc(IntRectangle(60, 0, 18, 18));
	btnClose.setImageDef(def, true);
	btnClose.scaleWhenPressed = false;
	buttons.push_back(&btnClose);
}

void TextEditScreen::setupPositions() {
	const bool touch = (minecraft && minecraft->useTouchscreen());
	btnClose.width = btnClose.height = touch ? 22 : 19;
	btnClose.x = width - btnClose.width - (touch ? 4 : 0);
	btnClose.y = touch ? 4 : 0;
}

void TextEditScreen::getSignLayout(float& outScale, float& outTopY) const {
	const bool compact = (minecraft->height <= 260);
	const float availH = compact
		? ((float)minecraft->height - 10.0f)
		: ((float)minecraft->height * 0.5f);
	float scale = (availH / 32.0f) * 0.92f;
	const float sideMargin = compact ? 104.0f : 64.0f;
	const float maxWScale = ((float)minecraft->width - sideMargin) / 64.0f;
	if (maxWScale > 1.0f && scale > maxWScale) scale = maxWScale;
	if (scale < 1.0f) scale = 1.0f;
	outScale = scale;
	outTopY = compact ? (((float)minecraft->height - 32.0f * scale) * 0.5f) : 5.0f;
	if (outTopY < 2.0f) outTopY = 2.0f;
}

void TextEditScreen::finishEditing() {
	if (_closed) return;
	_closed = true;
	if (sign) {
		sign->setChanged();
		if (minecraft && minecraft->raknetInstance) {
			Packet* signUpdatePacket = sign->getUpdatePacket();
			minecraft->raknetInstance->send(signUpdatePacket);
		}
	}
	if (minecraft && minecraft->platform())
		minecraft->platform()->hideKeyboard();
}

void TextEditScreen::removed() {
	finishEditing();
}

void TextEditScreen::updateEvents() {
	super::updateEvents();
	if (_syncDirty) {
		_syncDirty = false;
#if defined(__EMSCRIPTEN__)
		mcpe_notify_keyboard_sync();
#endif
	}
}

int TextEditScreen::fieldHitAt(int x, int y) {
	if (buttonAt(x, y)) return 2;
	return 1;
}

int TextEditScreen::getMobileInputMaxLength() {
	return SignTileEntity::MAX_LINE_LENGTH;
}

std::string TextEditScreen::getMobileInputText() {
	if (!sign || line < 0 || line >= SignTileEntity::NUM_LINES)
		return std::string();
	return sign->messages[line];
}

void TextEditScreen::setMobileInputText(const std::string& text) {
	if (!sign || line < 0 || line >= SignTileEntity::NUM_LINES)
		return;
	std::string clean;
	for (unsigned int i = 0; i < text.size() && clean.size() < SignTileEntity::MAX_LINE_LENGTH; ++i) {
		const unsigned char c = (unsigned char)text[i];
		if (c >= 32 && c < 127)
			clean += (char)c;
	}
	sign->messages[line] = clean;
}

void TextEditScreen::submitMobileInput() {
	if (!sign) return;
	line = (line + 1) % SignTileEntity::NUM_LINES;
}

void TextEditScreen::mobileBackspaceEmpty() {
	if (!sign) return;
	if (sign->messages[line].empty() && line > 0) {
		line--;
	}
}

bool TextEditScreen::getMobileInputRect(int& x, int& y, int& w, int& h) {
	if (!minecraft) return false;
	float scale = 1.0f, topY = 5.0f;
	getSignLayout(scale, topY);
	const float inv = Gui::InvGuiScale;
	x = (int)((minecraft->width * 0.5f - 32.0f * scale) * inv);
	y = (int)(topY * inv);
	w = (int)((64.0f * scale) * inv);
	h = (int)((32.0f * scale) * inv);
	return true;
}

bool TextEditScreen::handleBackEvent( bool isDown ) {
	finishEditing();
	minecraft->setScreen(NULL);
	return true;
}

void TextEditScreen::mouseClicked(int x, int y, int buttonNum) {
	super::mouseClicked(x, y, buttonNum);
	if (buttonNum != MouseAction::ACTION_LEFT || buttonAt(x, y) || !minecraft)
		return;
	float scale = 1.0f, topY = 5.0f;
	getSignLayout(scale, topY);
	const float px = (float)x * Gui::GuiScale;
	const float py = (float)y * Gui::GuiScale;
	const float signLeft = minecraft->width * 0.5f - 32.0f * scale;
	const float signRight = minecraft->width * 0.5f + 32.0f * scale;
	const float signBottom = topY + 32.0f * scale;
	if (px >= signLeft && px <= signRight && py >= topY && py <= signBottom) {
		int tappedLine = (int)(((py - topY) / (32.0f * scale)) * 4.0f);
		if (tappedLine < 0) tappedLine = 0;
		if (tappedLine > 3) tappedLine = 3;
		if (tappedLine != line) {
			line = tappedLine;
			_syncDirty = true;
		}
	}
}

void TextEditScreen::render( int xm, int ym, float a ) {
	glDisable(GL_DEPTH_TEST);
	glDepthMask(GL_FALSE);
	renderBackground();
	glPushMatrix();
	glDisable(GL_CULL_FACE);
	glLoadIdentity();
	Tesselator& t = Tesselator::instance;

	glMatrixMode(GL_PROJECTION);
	glPushMatrix();
	glLoadIdentity();
	glOrthof(0.0f, (float)minecraft->width, (float)minecraft->height, 0,  -1, 1);
	glMatrixMode(GL_MODELVIEW);
	
	minecraft->textures->loadAndBindTexture("item/sign.png");
    glColor4f2(1, 1, 1, 1);

	static float minUV[] = {0.03126f, 0.06249f};
    static float maxUV[] = {0.39063f, 0.4374f};
	float scale = 1.0f, topY = 5.0f;
	getSignLayout(scale, topY);
	
	glTranslatef(minecraft->width / 2.0f, topY, 0.0f);
	glScalef2(scale,scale,1);
	t.begin(GL_QUADS);
	t.vertexUV(-32, 0, 0.0f,minUV[0],minUV[1]);
	t.vertexUV(32,  0, 0.0f, maxUV[0], minUV[1]);
	t.vertexUV(32, 0 + 32, 0.0f, maxUV[0], maxUV[1]);
	t.vertexUV(-32, 0 + 32, 0.0f, minUV[0], maxUV[1]);
	t.draw();
	
	sign->selectedLine = line;
	float textScale = 8.0f / 11.0f;
	
	glTranslatef(0, 2 ,0);
	glScalef2(textScale, textScale, 1);
	for(int i = 0; i < 4; ++i) {
		std::string msg = sign->messages[i];
		if (i == sign->selectedLine) {
			std::string s = (msg.length() < 14) ? ("> " + msg + " <") : (">" + msg + "<");
			font->draw(s, -(float)font->width(s) / 2.0f, 10.0f * i, 0xFF000000, false);
		} else {
			font->draw(msg, -(float)font->width(msg) / 2.0f, 10.0f * i, 0xFF000000, false);
		}
	}
	sign->selectedLine  = -1;
	
	glPopMatrix();
	glEnable(GL_CULL_FACE);
	glMatrixMode(GL_PROJECTION);
	glPopMatrix();
	glMatrixMode(GL_MODELVIEW);

	super::render(xm, ym, a);
	glDepthMask(GL_TRUE);
	glEnable(GL_DEPTH_TEST);
}

void TextEditScreen::lostFocus() {

}

void TextEditScreen::tick() {
	frame++;
}

void TextEditScreen::keyPressed( int eventKey ) {
	LOGW("Key pressed! [%d]", eventKey);
	if(eventKey == Keyboard::KEY_BACKSPACE) {
		if(sign->messages[line].length() > 0) {
			sign->messages[line].erase(sign->messages[line].size() - 1, 1);
		} else if (line > 0) {
            line--;
            _syncDirty = true;
        }
	} else if(eventKey == Keyboard::KEY_RETURN)  {
		line = (line + 1) % 4;
		_syncDirty = true;
	} else {
		super::keyPressed(eventKey);
	}
}

void TextEditScreen::keyboardNewChar( char inputChar ) {
	if (inputChar == '\b') {
		if (!sign->messages[line].empty()) {
			sign->messages[line].erase(sign->messages[line].length() - 1);
		} else if (line > 0) {
			line--;
			_syncDirty = true;
		}
		return;
	}
	if (inputChar == '\r' || inputChar == '\n') {
		line = (line + 1) % 4;
		_syncDirty = true;
		return;
	}
	const unsigned char c = (unsigned char)inputChar;
	if (c < 32 || c == 127) return;
	std::string fullstring = sign->messages[line] + inputChar;
	if(fullstring.length() <= SignTileEntity::MAX_LINE_LENGTH) {
		sign->messages[line] = fullstring;
	}
}

void TextEditScreen::buttonClicked( Button* button ) {
	if(button == &btnClose)
		handleBackEvent(true);
}
