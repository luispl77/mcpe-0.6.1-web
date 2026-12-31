#ifndef NET_MINECRAFT_CLIENT_GUI_SCREENS__DisconnectionScreen_H__
#define NET_MINECRAFT_CLIENT_GUI_SCREENS__DisconnectionScreen_H__

#include "../Screen.h"
#include "../Font.h"
#include "../components/Button.h"
#include "../../Minecraft.h"
#include <string>

class DisconnectionScreen: public Screen
{
	typedef Screen super;
public:
	DisconnectionScreen(const std::string& msg, bool allowRetry = true)
	:	_msg(msg),
		_allowRetry(allowRetry),
		_retry(NULL),
		_back(NULL)
	{}

	~DisconnectionScreen() {
		delete _retry;
		delete _back;
	}

	void init() {
		bool canRetry = _allowRetry && minecraft->hasLastServer();
		if (canRetry) {
			if (minecraft->useTouchscreen()) {
				_retry = new Touch::TButton(2, "Reconnect");
				_back  = new Touch::TButton(1, "Main Menu");
			} else {
				_retry = new Button(2, "Reconnect");
				_back  = new Button(1, "Main Menu");
			}
			buttons.push_back(_retry);
			buttons.push_back(_back);
			tabButtons.push_back(_retry);
			tabButtons.push_back(_back);

			int btnW = 108;
			int gap = 10;
			int startX = (width - (btnW * 2 + gap)) / 2;
			_retry->width = btnW;
			_retry->x = startX;
			_retry->y = height / 2 + 4;
			_back->width = btnW;
			_back->x = startX + btnW + gap;
			_back->y = height / 2 + 4;
		} else {
			if (minecraft->useTouchscreen())
				_back = new Touch::TButton(1, "Ok");
			else
				_back = new Button(1, "Ok");

			buttons.push_back(_back);
			tabButtons.push_back(_back);

			_back->width = 128;
			_back->x = (width - _back->width) / 2;
			_back->y = height / 2 + 4;
		}
	}

	void render( int xm, int ym, float a ) {
		renderBackground();
		super::render(xm, ym, a);

		int center = (width - minecraft->font->width(_msg)) / 2;
		minecraft->font->drawShadow(_msg, (float)center, (float)(height / 2 - 28), 0xffffffff);
	}

	void buttonClicked(Button* button) {
		if (_retry && button->id == _retry->id) {
			minecraft->openReconnectScreen(_msg, true);
			return;
		}
		if (_back && button->id == _back->id) {
			minecraft->forceLeaveGame();
		}
	}

	bool handleBackEvent(bool isDown) {
		if (!isDown) {
			minecraft->forceLeaveGame();
		}
		return true;
	}

	bool isInGameScreen() { return false; }

private:
	std::string _msg;
	bool _allowRetry;
	Button* _retry;
	Button* _back;
};

#endif /*NET_MINECRAFT_CLIENT_GUI_SCREENS__DisconnectionScreen_H__*/
