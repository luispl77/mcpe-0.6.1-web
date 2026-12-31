#include "ChatScreen.h"
#include "../Gui.h"
#include "../Font.h"
#include "../../Minecraft.h"
#include "../../player/LocalPlayer.h"
#include "../../User.h"
#include "../../../AppPlatform.h"
#include "../../../platform/time.h"
#include "../../../platform/input/Keyboard.h"
#include "../../../platform/input/Mouse.h"
#include "../../../network/RakNetInstance.h"
#include "../../../network/packet/MessagePacket.h"

static const int ID_CHAT_SEND  = 1;
static const int ID_CHAT_CLOSE = 2;

ChatScreen::ChatScreen()
:	tInput(10, ""),
	bSend(ID_CHAT_SEND, "Send"),
	bClose(ID_CHAT_CLOSE, "X"),
	_openedAt(0.0)
{
	tInput.placeholder = "Type a message...";
	tInput.maxLength = 100;
}

ChatScreen::~ChatScreen()
{
}

void ChatScreen::init()
{
	_openedAt = getTimeS();
	buttons.push_back(&bSend);
	buttons.push_back(&bClose);
	textBoxes.push_back(&tInput);
	tInput.setFocus(minecraft);
}

void ChatScreen::removed()
{
	tInput.loseFocus(minecraft);
}

void ChatScreen::setupPositions()
{
	const bool touch = minecraft && minecraft->useTouchscreen();
	const int barH = touch ? 22 : 18;
	const int y = height - barH - 4;
	const int closeW = touch ? 22 : 18;
	const int sendW = touch ? 46 : 40;
	const int gap = 3;

	bClose.width = closeW;
	bClose.height = barH;
	bClose.x = width - 4 - closeW;
	bClose.y = y;

	bSend.width = sendW;
	bSend.height = barH;
	bSend.x = bClose.x - gap - sendW;
	bSend.y = y;

	tInput.x = 4;
	tInput.y = y;
	tInput.w = bSend.x - gap - 4;
	if (tInput.w < 60) tInput.w = 60;
	tInput.h = barH;
}

void ChatScreen::closeChat()
{
	tInput.loseFocus(minecraft);
	minecraft->setScreen(NULL);
}

void ChatScreen::submitMessage()
{
	std::string msg = tInput.text;
	while (!msg.empty() && msg[0] == ' ') msg.erase(0, 1);
	while (!msg.empty() && msg[msg.size() - 1] == ' ') msg.erase(msg.size() - 1, 1);

	if (!msg.empty()) {
		std::string sender = (minecraft->player && !minecraft->player->name.empty())
			? minecraft->player->name
			: (minecraft->user ? minecraft->user->name : std::string("Steve"));

		if (minecraft->raknetInstance && !minecraft->raknetInstance->isServer()) {
			MessagePacket packet(msg.c_str());
			minecraft->raknetInstance->send(packet);
		} else {
			std::string formatted = "<" + sender + "> " + msg;
			minecraft->gui.addMessage(formatted);
			if (minecraft->raknetInstance && minecraft->raknetInstance->isServer()) {
				MessagePacket packet(formatted.c_str());
				minecraft->raknetInstance->send(packet);
			}
		}
	}
	closeChat();
}

void ChatScreen::buttonClicked(Button* button)
{
	if (button->id == ID_CHAT_SEND) {
		submitMessage();
	} else if (button->id == ID_CHAT_CLOSE) {
		closeChat();
	}
}

void ChatScreen::mouseClicked(int x, int y, int buttonNum)
{
	const int stripH = (minecraft && minecraft->useTouchscreen()) ? 30 : 26;
	if (buttonNum == MouseAction::ACTION_LEFT && y < height - stripH) {
		closeChat();
		return;
	}
	Screen::mouseClicked(x, y, buttonNum);
}

void ChatScreen::keyPressed(int eventKey)
{
	if (eventKey == Keyboard::KEY_RETURN) {
		submitMessage();
		return;
	}
	if (eventKey == Keyboard::KEY_ESCAPE) {
		closeChat();
		return;
	}
	Screen::keyPressed(eventKey);
}

void ChatScreen::keyboardNewChar(char inputChar)
{
	// Opening chat with 'T' delivers SDL_TEXTINPUT('t') right after SDL_KEYDOWN.
	if (!(minecraft && minecraft->useTouchscreen()) && getTimeS() - _openedAt < 0.08) return;
	Screen::keyboardNewChar(inputChar);
}

bool ChatScreen::handleBackEvent(bool isDown)
{
	if (!isDown) closeChat();
	return true;
}

void ChatScreen::render(int xm, int ym, float a)
{
	// Subtle dark strip behind the input bar so the live world stays visible above.
	const int stripH = (minecraft && minecraft->useTouchscreen()) ? 30 : 26;
	fill(0, height - stripH, width, height, 0x90000000);
	Screen::render(xm, ym, a);
}
