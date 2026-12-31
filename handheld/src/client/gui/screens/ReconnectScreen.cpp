#include "ReconnectScreen.h"
#include "../Font.h"
#include "../Gui.h"
#include "../../Minecraft.h"
#include "../../renderer/Tesselator.h"
#include "../../renderer/Textures.h"
#include "../../../SharedConstants.h"
#if defined(MC_WASM)
#include "../../../network/WebRakNetInstance.h"
#endif

#include <cstdio>

ReconnectScreen::ReconnectScreen(const PingedCompatibleServer& server,
                                 const std::string& serverId,
                                 const std::string& reason,
                                 bool manualRetry)
:	_server(server),
	_serverId(serverId),
	_reason(reason.empty() ? "Connection lost" : reason),
	_manualRetry(manualRetry),
	_state(STATE_WAIT_DELAY),
	_attempt(1),
	_maxAttempts(3),
	_stateTicks(0),
	_delayTicks(manualRetry ? 2 : 10),
	_worldFrames(0),
	_retryBtn(NULL),
	_cancelBtn(NULL)
{
}

ReconnectScreen::~ReconnectScreen()
{
	delete _retryBtn;
	delete _cancelBtn;
}

void ReconnectScreen::init()
{
	if (minecraft->useTouchscreen()) {
		_retryBtn  = new Touch::TButton(2, "Reconnect");
		_cancelBtn = new Touch::TButton(1, "Cancel");
	} else {
		_retryBtn  = new Button(2, "Reconnect");
		_cancelBtn = new Button(1, "Cancel");
	}

	buttons.push_back(_retryBtn);
	buttons.push_back(_cancelBtn);
	tabButtons.push_back(_retryBtn);
	tabButtons.push_back(_cancelBtn);

	minecraft->setReconnecting(true);
#if defined(MC_WASM)
	mcpeNetReopen();
#endif
	layoutButtons();
}

void ReconnectScreen::layoutButtons()
{
	if (!_retryBtn || !_cancelBtn) return;

	if (_state == STATE_FAILED) {
		_retryBtn->visible = true;
		_retryBtn->active = true;
		_cancelBtn->visible = true;
		_cancelBtn->active = true;
		_cancelBtn->msg = "Main Menu";

		int btnW = 108;
		int gap = 10;
		int startX = (width - (btnW * 2 + gap)) / 2;
		_retryBtn->width = btnW;
		_retryBtn->x = startX;
		_retryBtn->y = height / 2 + 24;

		_cancelBtn->width = btnW;
		_cancelBtn->x = startX + btnW + gap;
		_cancelBtn->y = height / 2 + 24;
	} else {
		_retryBtn->visible = false;
		_retryBtn->active = false;
		_cancelBtn->visible = true;
		_cancelBtn->active = true;
		_cancelBtn->msg = "Cancel";

		_cancelBtn->width = 120;
		_cancelBtn->x = (width - _cancelBtn->width) / 2;
		_cancelBtn->y = height / 2 + 30;
	}
}

void ReconnectScreen::startAttempt(int attemptNum, int delayTicks)
{
	_attempt = attemptNum;
	_state = STATE_WAIT_DELAY;
	_stateTicks = 0;
	_delayTicks = delayTicks;
	_worldFrames = 0;
	minecraft->setReconnecting(true);
#if defined(MC_WASM)
	mcpeNetReopen();
#endif
	layoutButtons();
}

void ReconnectScreen::failAttempt(const std::string& detail)
{
	minecraft->cleanupMultiplayerForReconnect();
	if (_attempt < _maxAttempts) {
		startAttempt(_attempt + 1, 30);
	} else {
		_state = STATE_FAILED;
		_stateTicks = 0;
		_failDetail = detail;
		minecraft->setReconnecting(false);
		layoutButtons();
	}
}

void ReconnectScreen::tick()
{
	if (_state == STATE_FAILED)
		return;

	++_stateTicks;

	if (_state == STATE_WAIT_DELAY) {
		if (_stateTicks >= _delayTicks) {
			_state = STATE_WAIT_NETWORK;
			_stateTicks = 0;
#if defined(MC_WASM)
			mcpeNetReopen();
			if (!_serverId.empty()) mcpeLobbyRefreshNow();
#endif
		}
		return;
	}

	if (_state == STATE_WAIT_NETWORK) {
#if defined(MC_WASM)
		int gen = mcpeNetSessionGen();
		if (gen == 0) {
			if (_stateTicks % 20 == 0) mcpeNetReopen();
			if (_stateTicks >= 120) {
				failAttempt("Network unavailable. Check your connection.");
			}
			return;
		}
		// If the lobby restarted and moved the server's route, pick up the new one.
		if (!_serverId.empty()) {
			unsigned int freshRoute = mcpeLobbyRouteForId(_serverId);
			if (freshRoute != 0 && freshRoute != mcpeRouteOf(_server.address)) {
				_server.address = mcpeAddressFromRoute(freshRoute);
			}
		}
		if (_server.isLocked) {
			int u = mcpeLobbyReunlockState(mcpeRouteOf(_server.address), _serverId);
			if (u == 0) {
				if (_stateTicks >= 120) {
					failAttempt("Could not unlock server.");
				}
				return;
			}
			if (u < 0) {
				_attempt = _maxAttempts;
				failAttempt("Server password required. Rejoin from Play.");
				return;
			}
		}
#endif
		_state = STATE_CONNECTING;
		_stateTicks = 0;
		_worldFrames = 0;
		if (!minecraft->beginReconnectAttempt(_server)) {
			failAttempt("Could not reach server.");
		}
		return;
	}

	if (_state == STATE_CONNECTING) {
		if (minecraft->isLevelGenerated()) {
			return;
		}
		// If ClientSideNetworkHandler fired onDisconnect / onUnableToConnect,
		// Minecraft::tick already cleaned up netCallback while keeping us open.
		if (minecraft->netCallback == NULL) {
			failAttempt("Could not reconnect to server.");
			return;
		}
#if defined(MC_WASM)
		if (mcpeNetSessionGen() == 0) {
			failAttempt("Network dropped while reconnecting.");
			return;
		}
#endif
		int statusId = minecraft->getProgressStatusId();
		if (statusId == 0 && _stateTicks >= 160) {
			failAttempt("Server did not respond.");
		} else if (statusId > 0 && _stateTicks >= 360) {
			failAttempt("Timed out loading world.");
		}
	}
}

void ReconnectScreen::render(int xm, int ym, float a)
{
	if (_state == STATE_CONNECTING && minecraft->isLevelGenerated() && ++_worldFrames > 4) {
		Minecraft* mc = minecraft;
		mc->setReconnecting(false);
		mc->gui.addMessage("Reconnected to server");
		mc->setScreen(NULL);
		return;
	}

	Tesselator& t = Tesselator::instance;
	renderBackground();

	minecraft->textures->loadAndBindTexture("gui/background.png");
	const float s = 32;
	t.begin();
	t.color(0x404040);
	t.vertexUV(0, (float)height, 0, 0, height / s);
	t.vertexUV((float)width, (float)height, 0, width / s, height / s);
	t.vertexUV((float)width, 0, 0, width / s, 0);
	t.vertexUV(0, 0, 0, 0, 0);
	t.draw();

	super::render(xm, ym, a);

	std::string serverLabel = _server.name.C_String();
	if (serverLabel.empty()) serverLabel = "server";

	glEnable2(GL_BLEND);
	if (_state == STATE_FAILED) {
		std::string title = "Disconnected from server";
		std::string sub = _failDetail.empty()
			? ("Could not reconnect to " + serverLabel + ".")
			: _failDetail;
		int titleX = (width - minecraft->font->width(title)) / 2;
		int subX   = (width - minecraft->font->width(sub)) / 2;
		minecraft->font->drawShadow(title, (float)titleX, (float)(height / 2 - 28), 0xffffffff);
		minecraft->font->drawShadow(sub,   (float)subX,   (float)(height / 2 - 8),  0xffcccccc);
		glDisable2(GL_BLEND);
		return;
	}
	glDisable2(GL_BLEND);

	int progress = (_state == STATE_CONNECTING) ? minecraft->progressStagePercentage : -1;
	bool loadingChunks = (_state == STATE_CONNECTING && (minecraft->getProgressStatusId() > 0 || _worldFrames > 0));

	if (loadingChunks && progress >= 0) {
		int w = 100;
		int h = 2;
		int x = width / 2 - w / 2;
		int y = height / 2 + 12;

		glDisable2(GL_TEXTURE_2D);
		t.begin();
		t.color(0x808080);
		t.vertex((float)x, (float)y, 0);
		t.vertex((float)x, (float)(y + h), 0);
		t.vertex((float)(x + w), (float)(y + h), 0);
		t.vertex((float)(x + w), (float)y, 0);

		t.color(0x80ff80);
		t.vertex((float)x, (float)y, 0);
		t.vertex((float)x, (float)(y + h), 0);
		t.vertex((float)(x + progress), (float)(y + h), 0);
		t.vertex((float)(x + progress), (float)y, 0);
		t.draw();
		glEnable2(GL_TEXTURE_2D);
	}

	std::string title = _manualRetry ? "Reconnecting..." : _reason;
	std::string status;
	if (loadingChunks) {
		status = _worldFrames ? "Preparing" : minecraft->getProgressMessage();
	} else {
		char buf[128];
		if (_state == STATE_WAIT_NETWORK
#if defined(MC_WASM)
		    && mcpeNetSessionGen() == 0
#endif
		) {
			std::snprintf(buf, sizeof(buf), "Waiting for network (%d/%d)", _attempt, _maxAttempts);
		} else {
			std::snprintf(buf, sizeof(buf), "Reconnecting to %s (%d/%d)", serverLabel.c_str(), _attempt, _maxAttempts);
		}
		status = buf;
	}

	int titleX = (width - minecraft->font->width(title)) / 2;
	int statusW = minecraft->font->width(status);
	int statusX = (width - statusW) / 2;
	int statusY = height / 2 - 6;

	glEnable2(GL_BLEND);
	minecraft->font->drawShadow(title,  (float)titleX,  (float)(height / 2 - 26), 0xffffffff);
	minecraft->font->drawShadow(status, (float)statusX, (float)statusY,           0xffdddddd);

	if (!loadingChunks) {
		static const char* spinner[] = {"-", "\\", "|", "/"};
		int idx = ((int)(5.5f * getTimeS()) % 4);
		drawCenteredString(minecraft->font, spinner[idx], statusX + statusW + 8, statusY, 0xffffffff);
	}
	glDisable2(GL_BLEND);
}

void ReconnectScreen::buttonClicked(Button* button)
{
	if (_retryBtn && button->id == _retryBtn->id) {
		_manualRetry = true;
		startAttempt(1, 2);
		return;
	}
	if (_cancelBtn && button->id == _cancelBtn->id) {
		minecraft->forceLeaveGame();
	}
}

bool ReconnectScreen::handleBackEvent(bool isDown)
{
	if (!isDown) {
		minecraft->forceLeaveGame();
	}
	return true;
}
