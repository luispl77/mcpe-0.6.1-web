#ifndef NET_MINECRAFT_CLIENT_GUI_SCREENS__ReconnectScreen_H__
#define NET_MINECRAFT_CLIENT_GUI_SCREENS__ReconnectScreen_H__

#include "../Screen.h"
#include "../components/Button.h"
#include "../../../network/RakNetInstance.h"
#include <string>

class ReconnectScreen: public Screen
{
	typedef Screen super;
public:
	ReconnectScreen(const PingedCompatibleServer& server,
	                const std::string& serverId,
	                const std::string& reason,
	                bool manualRetry = false);
	virtual ~ReconnectScreen();

	virtual void init();
	virtual void setupPositions();
	virtual void tick();
	virtual void render(int xm, int ym, float a);
	virtual void buttonClicked(Button* button);
	virtual bool handleBackEvent(bool isDown);
	virtual bool isInGameScreen() { return false; }

private:
	enum State {
		STATE_WAIT_DELAY = 0,
		STATE_WAIT_NETWORK = 1,
		STATE_CONNECTING = 2,
		STATE_FAILED = 3
	};

	void startAttempt(int attemptNum, int delayTicks);
	void failAttempt(const std::string& detail);
	void layoutButtons();

	PingedCompatibleServer _server;
	std::string _serverId;
	std::string _reason;
	std::string _failDetail;
	bool _manualRetry;

	State _state;
	int _attempt;
	int _maxAttempts;
	int _stateTicks;
	int _delayTicks;
	int _worldFrames;

	Button* _retryBtn;
	Button* _cancelBtn;
};

#endif /* NET_MINECRAFT_CLIENT_GUI_SCREENS__ReconnectScreen_H__ */
