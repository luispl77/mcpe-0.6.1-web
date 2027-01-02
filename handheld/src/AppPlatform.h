#ifndef APPPLATFORM_H__
#define APPPLATFORM_H__

#include <vector>
#include <string>
#include <cstring>
#include "client/renderer/TextureData.h"

typedef std::vector<std::string> StringVector;

/*
typedef struct UserInput
{
    static const int STATUS_INVALID = -1;
    static const int STATUS_NOTINITED = -2;
    static const int STATUS_OK = 1;
    static const int STATUS_CANCEL = 0;

    UserInput(int id)
    :   _id(id),
        status(STATUS_NOTINITED)
    {}
    UserInput(int id, int status)
    :   _id(id),
        status(status)
    {}
    int getId() { return _id; }

    int status;
private:
    int _id;
} UserInput;


class UserInputStatus {
	int _status;
public:
	UserInputStatus(int status)
	:	_status(status)
	{}
	bool isAnswered() { return _status >= 0; }
	bool isOk() { return _status == UserInput::STATUS_OK; }
	bool isCancel() { return _status == UserInput::STATUS_CANCEL; }
};
*/

class BinaryBlob {
public:
	BinaryBlob()
	:	data(NULL),
		size(-1) {}

	BinaryBlob(unsigned char* data, unsigned int size)
	:	data(data),
		size(size) {}

	unsigned char* data;
	int size;
};

class PlatformStringVars {
public:
	static const int DEVICE_BUILD_MODEL = 0;
};

class AppPlatform
{
public:
	AppPlatform() : keyboardVisible(false) {}
    virtual ~AppPlatform() {}

	virtual void saveScreenshot(const std::string& filename, int glWidth, int glHeight) {}
	virtual TextureData loadTexture(const std::string& filename_, bool textureFolder) { return TextureData(); }

    virtual void playSound(const std::string& fn, float volume, float pitch) {}

	virtual void showDialog(int dialogId) {}
    virtual void createUserInput() {}
	
	bool is_big_endian(void)  {
		union {
			unsigned int i;
			char c[4];
		} bint = {0x01020304};
		return bint.c[0] == 1;
	} 

	void createUserInput(int dialogId)
	{
		showDialog(dialogId);
		createUserInput();
	}
	virtual int getUserInputStatus() { return 0; }
	virtual StringVector getUserInput() { return StringVector(); }

	/** Dedicated worlds, on deployments that have somewhere to put one.

	    False everywhere except a web build whose page has been given a manager
	    to talk to, which is what keeps the button off github.io without a
	    second build: the page decides, the same way it decides whether there is
	    a lobby or a relay at all. Asking here rather than testing for a URL
	    keeps the screen free of anything web-shaped.

	    createServer() is fire-and-poll for the same reason the dialogs are: the
	    answer comes back over the network whenever it comes back, and a screen
	    that polls is a screen that never blocks a frame. Status follows the
	    USERINPUT convention -- NOTINITED while it is still going. */
	virtual bool canCreateServers() { return false; }
	virtual void createServer(const std::string& name, const std::string& mode,
	                          const std::string& seed, const std::string& password,
	                          bool allowCreativeHazards = true,
	                          bool allowCreativeNetherReactor = true) {}
	virtual int  createServerStatus() { return 0; }

	/** Managing one that already exists.

	    Keyed by the route the game dials rather than by any id of the manager's,
	    because a route is the only handle the game has ever held. The page knows
	    both and does the translation.

	    canManageServer() is what keeps a Delete button off a world somebody else
	    made: asked before the button is drawn, so a stranger's world has no
	    button rather than one that answers 403 when pressed. */
	virtual bool canManageServer(unsigned int route) { return false; }
	virtual void deleteServer(unsigned int route) {}
	virtual void configureServer(unsigned int route, const std::string& name,
	                             const std::string& password, bool setPassword) {}

	/** Signing in, and only for the server list.

	    Not a login for the game. Single player, joining somebody's world and
	    hosting your own all work signed out and never ask, which is why this
	    sits beside the server calls rather than anywhere near startup: the one
	    thing here worth protecting is a world on somebody else's box that
	    outlives the tab that made it, and that is the only thing it guards.

	    What it buys is ownership that follows a person instead of a browser.
	    Before it, canManageServer() was really "does this localStorage hold a
	    secret" -- so your own worlds were strangers' worlds on your phone, and
	    clearing site data lost them for good.

	    logIn() is fire-and-poll like createServer(), for the same reason: the
	    answer comes back over the network whenever it comes back. */
	virtual bool hasAccounts() { return false; }
	virtual std::string accountName() { return ""; }
	virtual bool accountIsAdmin() { return false; }
	virtual bool accountIsModerator() { return false; }
	virtual void logIn(const std::string& user, const std::string& password, bool createNew) {}
	virtual int  logInStatus() { return 0; }
	/// Why the last attempt failed, in words meant for the player.
	virtual std::string logInError() { return ""; }
	virtual void logOut() {}

	/** Offering a password for a locked server, before joining it.

	    Before this, the page noticed the first datagram to a locked route and
	    put a prompt up -- by which time RakNet was already counting down its
	    connection attempt, and it gives up long before anybody finds the
	    password and types it. Asked beforehand, nothing is counting. */
	virtual void unlockServer(unsigned int route, const std::string& password) {}

	/** Whether a password for this server has already been typed once.

	    An empty password to unlockServer() then means "use that one". The game
	    never has the secret itself, which is the right way round -- the page is
	    what stored it -- and it cannot be confused with somebody submitting a
	    blank field, because the screen refuses to send one. */
	virtual bool hasServerPassword(unsigned int route) { return false; }

	virtual void startListingPlayers() {}
	virtual void stopListingPlayers() {}
	virtual std::string playerRecords() { return ""; }
	virtual void moderatePlayer(const std::string& action, const std::string& target) {}
	virtual int moderationStatus() { return 0; }
	virtual std::string moderationMessage() { return ""; }
	virtual void clearModerationStatus() {}
	virtual void friendAction(const std::string& action, const std::string& target) {}
	virtual int friendActionStatus() { return 0; }
	virtual std::string friendActionMessage() { return ""; }
	virtual void clearFriendActionStatus() {}

	virtual void startSocialSummary() {}
	virtual void stopSocialSummary() {}
	virtual int socialOnlineCount() { return 0; }
	virtual int socialTotalAccounts() { return 0; }
	virtual int socialUnreadChatCount() { return 0; }
	virtual int socialUnreadGlobalChatCount() { return 0; }
	virtual int socialPendingFriendCount() { return 0; }
	virtual int socialUnreadDmCount() { return 0; }
	virtual int socialUnreadModChatCount() { return 0; }

	virtual void startLobbyChat() {}
	virtual void stopLobbyChat() {}
	virtual void markLobbyChatSeen() {}
	virtual std::string lobbyChatRecords() { return ""; }
	virtual void sendLobbyChat(const std::string& text) {}
	virtual int lobbyChatSendStatus() { return 0; }
	virtual std::string lobbyChatSendError() { return ""; }
	virtual std::string lobbyChatSendNotice() { return ""; }
	virtual std::string dmThreadRecords() { return ""; }
	virtual void openDm(const std::string& peer) {}
	virtual void closeDm() {}
	virtual std::string activeDmPeer() { return ""; }
	virtual std::string dmMessageRecords() { return ""; }
	virtual void sendDm(const std::string& peer, const std::string& text) {}
	virtual void markModChatSeen() {}
	virtual std::string modChatRecords() { return ""; }
	virtual void sendModChat(const std::string& text) {}

	virtual std::string getDateString(int s) { return ""; }
	//virtual void createUserInputScreen(const char* types) {}

    virtual int checkLicense() { return 0; }
	virtual bool hasBuyButtonWhenInvalidLicense() { return false; }

	virtual void uploadPlatformDependentData(int id, void* data) {}
	virtual BinaryBlob readAssetFile(const std::string& filename) { return BinaryBlob(); }
	virtual void _tick() {}

	virtual int getScreenWidth() { return 854; }
	virtual int getScreenHeight() { return 480; }
    virtual float getPixelsPerMillimeter() { return 10; }

	virtual bool isNetworkEnabled(bool onlyWifiAllowed) { return true; }

	virtual bool isPowerVR() {
		return false;
	}
	virtual int getKeyFromKeyCode(int keyCode, int metaState, int deviceId) {return 0;}
#ifdef __APPLE__
    virtual bool isSuperFast() = 0;
#endif

	virtual void buyGame() {}

	virtual void finish() {}
	
	virtual bool supportsTouchscreen() { return true; }
	
	virtual void vibrate(int milliSeconds) {}

	virtual std::string getPlatformStringVar(int stringId) {
		return "<getPlatformStringVar NotImplemented>";
	}

	// Skins system (#82847)
	virtual std::string selectedSkin() { return "steve"; }
	virtual bool hasCustomSkin() { return false; }
	virtual int skinCatalogVersion() { return 0; }
	virtual std::string skinStatusMessage() { return ""; }
	virtual bool skinStatusOk() { return true; }
	virtual void selectSkin(const std::string& skinId) {}
	virtual void uploadCustomSkin() {}
	virtual std::string resolvePlayerSkin(const std::string& playerName) { return "mob/char.png"; }
	virtual bool copyCustomSkinRgba(const std::string& key, unsigned char* dst8192) { return false; }

	virtual void showKeyboard() {
		keyboardVisible = true;
	}
	virtual void hideKeyboard() {
		keyboardVisible = false;
	}
	virtual bool isKeyboardVisible() {return keyboardVisible;}
protected:
	bool keyboardVisible;
};

#endif /*APPPLATFORM_H__*/
