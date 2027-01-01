#include "Screen.h"
#include "components/Button.h"
#include "components/TextBox.h"
#include "../Minecraft.h"
#include "../renderer/Tesselator.h"
#include "../sound/SoundEngine.h"
#include "../../platform/input/Keyboard.h"
#include "../../platform/input/Mouse.h"
#include "../renderer/Textures.h"

Screen::Screen()
:   passEvents(false),
	clickedButton(NULL),
	tabButtonIndex(0),
	width(1),
	height(1),
	minecraft(NULL),
	font(NULL)
{
}

void Screen::render( int xm, int ym, float a )
{
	for (unsigned int i = 0; i < buttons.size(); i++) {
		Button* button = buttons[i];
		button->render(minecraft, xm, ym);
	}
	for (unsigned int i = 0; i < textBoxes.size(); i++)
		textBoxes[i]->render(minecraft, xm, ym);
}

bool Screen::textBoxAt( int x, int y )
{
	for (unsigned int i = 0; i < textBoxes.size(); ++i)
		if (textBoxes[i]->isInside(x, y))
			return true;
	return false;
}

bool Screen::buttonAt( int x, int y )
{
	for (unsigned int i = 0; i < buttons.size(); ++i) {
		Button* b = buttons[i];
		if (b && b->visible && b->active &&
		    x >= b->x && y >= b->y && x < b->x + b->width && y < b->y + b->height)
			return true;
	}
	return false;
}

bool Screen::hasFocusedTextBox()
{
	return focusedTextBox() != NULL;
}

int Screen::fieldHitAt( int x, int y )
{
	if (textBoxAt(x, y)) return 1;
	if (hasFocusedTextBox() && buttonAt(x, y)) return 2;
	return 0;
}

bool Screen::focusFieldAt( int x, int y )
{
	for (unsigned int i = 0; i < textBoxes.size(); ++i) {
		if (textBoxes[i]->isInside(x, y)) {
			for (unsigned int j = 0; j < textBoxes.size(); ++j)
				if (j != i) textBoxes[j]->focused = false;
			textBoxes[i]->focused = true;
			return true;
		}
	}
	return false;
}

int Screen::getMobileInputMode()
{
	if (!hasFocusedTextBox()) return 0;
	return isChatScreen() ? 1 : 3;
}

int Screen::getMobileInputMaxLength()
{
	TextBox* tb = focusedTextBox();
	return tb ? (int)tb->maxLength : 0;
}

std::string Screen::getMobileInputText()
{
	TextBox* tb = focusedTextBox();
	return tb ? tb->text : std::string();
}

void Screen::setMobileInputText( const std::string& text )
{
	TextBox* tb = focusedTextBox();
	if (!tb) return;
	std::string clean;
	for (unsigned int i = 0; i < text.size() && clean.size() < tb->maxLength; ++i) {
		const unsigned char c = (unsigned char)text[i];
		if (c >= 32 && c < 127)
			clean += (char)c;
	}
	tb->text = clean;
}

void Screen::submitMobileInput()
{
	keyPressed(Keyboard::KEY_RETURN);
}

void Screen::mobileBackspaceEmpty()
{
}

bool Screen::getMobileInputRect( int& x, int& y, int& w, int& h )
{
	TextBox* tb = focusedTextBox();
	if (!tb) return false;
	x = tb->x;
	y = tb->y;
	w = tb->w;
	h = tb->h;
	return true;
}

TextBox* Screen::focusedTextBox()
{
	for (unsigned int i = 0; i < textBoxes.size(); ++i)
		if (textBoxes[i]->focused)
			return textBoxes[i];
	return NULL;
}

void Screen::init( Minecraft* minecraft, int width, int height )
{
	//particles = /*new*/ GuiParticles(minecraft);
	this->minecraft = minecraft;
	this->font = minecraft->font;
	this->width = width;
	this->height = height;
	init();
	setupPositions();
	updateTabButtonSelection();
}

void Screen::init()
{
}

void Screen::setSize( int width, int height )
{
	this->width = width;
	this->height = height;
	setupPositions();
}

bool Screen::handleBackEvent( bool isDown )
{
	return false;
}

void Screen::updateEvents()
{
	if (passEvents)
		return;

	while (Mouse::next())
		mouseEvent();

	while (Keyboard::nextTextChar())
		keyboardTextEvent();
	while (Keyboard::next())
		keyboardEvent();
}

void Screen::mouseEvent()
{
	const MouseAction& e = Mouse::getEvent();
	if (e.action == MouseAction::ACTION_WHEEL) {
		int xm = e.x * width / minecraft->width;
		int ym = e.y * height / minecraft->height - 1;
		mouseWheel(xm, ym, e.dy);
		return;
	}
	if (!e.isButton())
		return;

	if (Mouse::getEventButtonState()) {
		int xm = e.x * width / minecraft->width;
		int ym = e.y * height / minecraft->height - 1;
		mouseClicked(xm, ym, Mouse::getEventButton());
	} else {
		int xm = e.x * width / minecraft->width;
		int ym = e.y * height / minecraft->height - 1;
		mouseReleased(xm, ym, Mouse::getEventButton());
	}
}

void Screen::keyboardEvent()
{
	if (Keyboard::getEventKeyState()) {
		//if (Keyboard.getEventKey() == Keyboard.KEY_F11) {
		//    minecraft->toggleFullScreen();
		//    return;
		//}
		keyPressed(Keyboard::getEventKey());
	}
}
void Screen::keyboardTextEvent()
{
	keyboardNewChar(Keyboard::getChar());
}

void Screen::keyboardNewChar( char inputChar )
{
	if (inputChar == '\r' || inputChar == '\n') {
		keyPressed(Keyboard::KEY_RETURN);
		return;
	}
	TextBox* field = focusedTextBox();
	if (field)
		field->charTyped(inputChar);
}
void Screen::renderBackground()
{
	renderBackground(0);
}

void Screen::renderBackground( int vo )
{
	if (minecraft->isLevelGenerated()) {
		fillGradient(0, 0, width, height, 0xc0101010, 0xd0101010);
	} else {
		renderDirtBackground(vo);
	}
}

void Screen::renderDirtBackground( int vo )
{
	//glDisable2(GL_LIGHTING);
	glDisable2(GL_FOG);
	Tesselator& t = Tesselator::instance;
	minecraft->textures->loadAndBindTexture("gui/background.png");
	glColor4f2(1, 1, 1, 1);
	float s = 32;
	float fvo = (float) vo;
	t.begin();
	t.color(0x404040);
	t.vertexUV(0, (float)height, 0, 0, height / s + fvo);
	t.vertexUV((float)width, (float)height, 0, width / s, (float)height / s + fvo);
	t.vertexUV((float)width, 0, 0, (float)width / s, 0 + fvo);
	t.vertexUV(0, 0, 0, 0, 0 + fvo);
	t.draw();
}

bool Screen::isPauseScreen()
{
	return true;
}

bool Screen::isErrorScreen()
{
	return false;
}

bool Screen::isInGameScreen()
{
	return true;
}

bool Screen::closeOnPlayerHurt() {
    return false;
}

void Screen::keyPressed( int eventKey )
{
	/* A focused field eats the key. Escape gives up the field rather than the
	 * screen: a form somebody is halfway through is not a thing to throw away
	 * on the key they press to dismiss a keyboard. */
	TextBox* field = focusedTextBox();
	if (field) {
		if (eventKey == Keyboard::KEY_ESCAPE) {
			field->loseFocus(minecraft);
			return;
		}
		field->keyPressed(eventKey);
		return;
	}

	if (eventKey == Keyboard::KEY_ESCAPE) {
		minecraft->setScreen(NULL);
		//minecraft->grabMouse();
	}
	if (minecraft->useTouchscreen())
		return;

	// "Tabbing" the buttons (walking with keys)
	const int tabButtonCount = tabButtons.size();
	if (!tabButtonCount)
		return;

	Options& o = minecraft->options;
	if (eventKey == o.keyMenuNext.key)
		if (++tabButtonIndex == tabButtonCount) tabButtonIndex = 0;
	if (eventKey == o.keyMenuPrevious.key)
		if (--tabButtonIndex == -1) tabButtonIndex = tabButtonCount-1;
	if (eventKey == o.keyMenuOk.key) {
		Button* button = tabButtons[tabButtonIndex];
		if (button->active) {
			minecraft->soundEngine->playUI("random.click", 1, 1);
			buttonClicked(button);
		}
	}

	updateTabButtonSelection();
}

void Screen::updateTabButtonSelection()
{
	if (minecraft->useTouchscreen())
		return;

	for (unsigned int i = 0; i < tabButtons.size(); ++i)
		tabButtons[i]->selected = (i == tabButtonIndex);
}

void Screen::mouseClicked( int x, int y, int buttonNum )
{
	/* Blur first and focus second, in two passes rather than one: loseFocus()
	 * asks the platform to put the keyboard away, so doing them in list order
	 * would let a field below the tapped one hide the keyboard that the tap had
	 * just raised. */
	if (buttonNum == MouseAction::ACTION_LEFT && !textBoxes.empty()) {
		TextBox* hit = NULL;
		for (unsigned int i = 0; i < textBoxes.size(); ++i)
			if (textBoxes[i]->isInside(x, y)) hit = textBoxes[i];

		// Ignore stale out-of-bounds clicks when the mobile soft keyboard
		// resized the viewport between pointerdown and SDL_MOUSEBUTTONDOWN.
		if (hit != NULL || (x >= 0 && y >= 0 && x < width && y < height && !buttonAt(x, y))) {
			for (unsigned int i = 0; i < textBoxes.size(); ++i)
				if (textBoxes[i] != hit) textBoxes[i]->loseFocus(minecraft);

			if (hit) hit->setFocus(minecraft);
		}
	}

	if (buttonNum == MouseAction::ACTION_LEFT) {
		for (unsigned int i = 0; i < buttons.size(); ++i) {
			Button* button = buttons[i];
            //LOGI("Hit-testing button: %p\n", button);
			if (button->clicked(minecraft, x, y)) {
                button->setPressed();

                //LOGI("Hit-test successful: %p\n", button);
				clickedButton = button;
/*
#if !defined(ANDROID) && !defined(__APPLE__) //if (!minecraft->isTouchscreen()) {
					minecraft->soundEngine->playUI("random.click", 1, 1);
					buttonClicked(button);
#endif }
*/
			}
		}
	}
}

void Screen::mouseReleased( int x, int y, int buttonNum )
{
	//LOGI("b_id: %d, (%p), text: %s\n", buttonNum, clickedButton, clickedButton?clickedButton->msg.c_str():"<null>");
	if (!clickedButton || buttonNum != MouseAction::ACTION_LEFT) return;

#if 1
//#if defined(ANDROID) || defined(__APPLE__) //if (minecraft->isTouchscreen()) {
		Button* btn = clickedButton;
		clickedButton = NULL;
		for (unsigned int i = 0; i < buttons.size(); ++i) {
			if (btn == buttons[i] && btn->clicked(minecraft, x, y)) {
				btn->released(x, y);
				minecraft->soundEngine->playUI("random.click", 1, 1);
				buttonClicked(btn);
				return;
			}
		}
		btn->released(x, y);
# else //	} else {
		clickedButton->released(x, y);
#endif // }
	clickedButton = NULL;
}

bool Screen::renderGameBehind() {
	return true;
}

bool Screen::hasClippingArea( IntRectangle& out )
{
	return false;
}

void Screen::lostFocus() {
	for(std::vector<TextBox*>::iterator it = textBoxes.begin(); it != textBoxes.end(); ++it) {
		TextBox* tb = *it;
		tb->loseFocus(minecraft);
	}
}

void Screen::toGUICoordinate( int& x, int& y ) {
	x = x * width / minecraft->width;
	y = y * height / minecraft->height - 1;
}
