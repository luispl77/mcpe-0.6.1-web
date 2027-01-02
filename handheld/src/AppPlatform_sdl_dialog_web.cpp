#include "AppPlatform_sdl.h"
#include "client/gui/screens/DialogDefinitions.h"

#include <emscripten.h>
#include <cstdlib>
#include <string>

/** Text entry for the web, as an overlay in the page.

    This was window.prompt, which is synchronous: it blocks the whole JS thread,
    so showDialog() had an answer latched before it returned and this file never
    had to think about time. Convenient, and not worth what it cost. A prompt
    cannot hold two fields, so creating a world was a queue of popups with a
    Cancel on each; it cannot be styled, so it arrived in the middle of the game
    looking like nothing else on the page; and Chrome drops fullscreen for the
    duration of any modal dialog, which on a phone means being thrown out of the
    game to name a world.

    So the answer now comes back whenever the player gets round to it. Nothing on
    the game's side had to change for that, which is worth saying plainly because
    it looks like it should have: the screens already call getUserInputStatus()
    every tick and test it with `status > -1`, and USERINPUT_NOTINITED is -2. Not
    having answered yet was always a state they sat in quite happily -- it simply
    never lasted longer than one frame before. */

/** Opens the overlay. A field whose label is empty is not shown.

    `mask` is a bitmask of the fields that should be typed into blind -- bit 0
    for the first, bit 1 for the second. A bitmask rather than another pair of
    parameters because this signature is already at the edge of what is readable
    for two fields, and nothing here has ever wanted three. */
EM_JS(void, mcpe_dialog_open, (const char* title, const char* okLabel,
                               const char* label0, const char* value0,
                               const char* label1, const char* value1,
                               const char* label2, const char* value2,
                               const char* label3, const char* value3,
                               int mask), {
	if (!window.mcpeDialog) return;
	window.mcpeDialog.open({
		title:   UTF8ToString(title),
		okLabel: UTF8ToString(okLabel),
		fields: [
			{ label: UTF8ToString(label0), value: UTF8ToString(value0), password: (mask & 1) !== 0 },
			{ label: UTF8ToString(label1), value: UTF8ToString(value1), password: (mask & 2) !== 0 },
			{ label: UTF8ToString(label2), value: UTF8ToString(value2), password: (mask & 4) !== 0 },
			{ label: UTF8ToString(label3), value: UTF8ToString(value3), password: (mask & 8) !== 0 }
		].filter(function (f) { return f.label !== ''; })
	});
});

/** USERINPUT_NOTINITED while the overlay is still up, then CANCEL or OK.

    Cancels rather than hangs if the page has no dialog in it: a build whose
    shell.html is out of step should drop the player back on the world list, not
    leave a screen polling something that will never answer. */
EM_JS(int, mcpe_dialog_status, (), {
	return window.mcpeDialog ? window.mcpeDialog.status() : 0;
});

/// Field i of the answer, as a malloc'd UTF-8 string the caller owns.
EM_JS(char*, mcpe_dialog_value, (int index), {
	var text = window.mcpeDialog ? window.mcpeDialog.value(index) : '';
	var len = lengthBytesUTF8(text) + 1;
	var buf = _malloc(len);
	stringToUTF8(text, buf, len);
	return buf;
});

/// Copies a malloc'd string out of JS and frees it, so nothing leaks past here.
static std::string takeString(char* raw)
{
	if (!raw)
		return std::string();

	std::string out = raw;
	free(raw);
	return out;
}

static std::string takeValue(int index)
{
	return takeString(mcpe_dialog_value(index));
}

void AppPlatform_sdl::showDialog(int dialogId)
{
	_userInput.clear();
	_userInputStatus = USERINPUT_NOTINITED;
	_dialogFields = 0;

	switch (dialogId) {
	case DialogDefinitions::DIALOG_CREATE_NEW_WORLD:
		// Name and seed only. The game mode is not asked for here: 0.6.1 has a
		// screen of its own for it, and Touch::SelectWorldScreen hands off to
		// SimpleChooseLevelScreen once this comes back.
		_dialogFields = 2;
		mcpe_dialog_open("Create world", "Create",
		                 "World name", "World",
		                 "Seed (blank for random)", "", "", "", "", "", 0);
		break;

	case DialogDefinitions::DIALOG_RENAME_MP_WORLD:
		_dialogFields = 1;
		mcpe_dialog_open("Rename world", "Rename", "New name", "", "", "", "", "", "", "", 0);
		break;

	case DialogDefinitions::DIALOG_NEW_CHAT_MESSAGE:
		_dialogFields = 1;
		mcpe_dialog_open("Chat", "Send", "Message", "", "", "", "", "", "", "", 0);
		break;

	default:
		// Nothing to collect for informational dialogs.
		_userInputStatus = USERINPUT_CANCEL;
		return;
	}
}

int AppPlatform_sdl::getUserInputStatus()
{
	// With a dialog up, this is where its answer is noticed -- the screens poll
	// here and nothing else runs JS on their behalf. Reporting the status also
	// consumes it, which is what the callers expect: they only reset their own
	// state when this reads back as something other than "not inited".
	if (_dialogFields > 0) {
		const int status = mcpe_dialog_status();
		if (status == USERINPUT_NOTINITED)
			return USERINPUT_NOTINITED;

		if (status == USERINPUT_OK) {
			for (int i = 0; i < _dialogFields; ++i)
				_userInput.push_back(takeValue(i));
		}

		_dialogFields = 0;
		return status;
	}

	const int status = _userInputStatus;
	_userInputStatus = USERINPUT_NOTINITED;
	return status;
}

StringVector AppPlatform_sdl::getUserInput()
{
	return _userInput;
}

/* ---------------------------------------------------------------------------
 * Dedicated worlds
 *
 * The page holds the manager's URL for the same reason it holds LOBBY_URL and
 * RELAY_URL: which service a deployment talks to is a property of where it is
 * deployed, not of the build. github.io leaves it empty, window.mcpeServers is
 * never defined there, and the button this feeds simply is not on the screen --
 * one wasm, two deployments, no compile flag.
 * ------------------------------------------------------------------------- */

EM_JS(int, mcpe_servers_enabled, (), {
	return (window.mcpeServers && window.mcpeServers.enabled()) ? 1 : 0;
});

EM_JS(void, mcpe_servers_create, (const char* name, const char* mode, const char* seed, const char* password, int allowCreativeHazards, int allowCreativeNetherReactor), {
	if (window.mcpeServers)
		window.mcpeServers.create(UTF8ToString(name), UTF8ToString(mode), UTF8ToString(seed), UTF8ToString(password), allowCreativeHazards !== 0, allowCreativeNetherReactor !== 0);
});

/// USERINPUT_NOTINITED while the request is in flight, then OK or CANCEL.
EM_JS(int, mcpe_servers_status, (), {
	return window.mcpeServers ? window.mcpeServers.status() : 0;
});

bool AppPlatform_sdl::canCreateServers()
{
	return mcpe_servers_enabled() != 0;
}

void AppPlatform_sdl::createServer(const std::string& name, const std::string& mode,
                                   const std::string& seed, const std::string& password,
                                   bool allowCreativeHazards,
                                   bool allowCreativeNetherReactor)
{
	mcpe_servers_create(name.c_str(), mode.c_str(), seed.c_str(), password.c_str(),
	                    allowCreativeHazards ? 1 : 0,
	                    allowCreativeNetherReactor ? 1 : 0);
}

int AppPlatform_sdl::createServerStatus()
{
	return mcpe_servers_status();
}

EM_JS(int, mcpe_servers_can_manage, (unsigned int route), {
	return (window.mcpeServers && window.mcpeServers.canManage(route)) ? 1 : 0;
});

EM_JS(void, mcpe_servers_remove, (unsigned int route), {
	if (window.mcpeServers) window.mcpeServers.remove(route);
});

/* setPassword separates "clear it" from "leave it alone", which an empty
 * string cannot: renaming a world must not also demand that somebody retype a
 * password they never wrote down. Null on the page's side is "leave it". */
EM_JS(void, mcpe_servers_configure, (unsigned int route, const char* name,
                                     const char* password, int setPassword), {
	if (window.mcpeServers)
		window.mcpeServers.configure(route, UTF8ToString(name),
		                             setPassword ? UTF8ToString(password) : null);
});

bool AppPlatform_sdl::canManageServer(unsigned int route)
{
	return mcpe_servers_can_manage(route) != 0;
}

void AppPlatform_sdl::deleteServer(unsigned int route)
{
	mcpe_servers_remove(route);
}

void AppPlatform_sdl::configureServer(unsigned int route, const std::string& name,
                                      const std::string& password, bool setPassword)
{
	mcpe_servers_configure(route, name.c_str(), password.c_str(), setPassword ? 1 : 0);
}

/* ---------------------------------------------------------------------------
 * Accounts
 *
 * The same service as the server list and the same off switch: no manager
 * means no accounts, which is what keeps github.io's Join card exactly as it
 * was. Nothing else in the game asks any of this -- signing out is a normal
 * way to play, and the only thing a name is needed for is saying which worlds
 * are yours.
 * ------------------------------------------------------------------------- */

EM_JS(int, mcpe_account_enabled, (), {
	return (window.mcpeAccounts && window.mcpeAccounts.enabled()) ? 1 : 0;
});

/// The signed-in name as a malloc'd UTF-8 string, or "" when signed out.
EM_JS(char*, mcpe_account_name, (), {
	var text = window.mcpeAccounts ? (window.mcpeAccounts.name() || '') : '';
	var len = lengthBytesUTF8(text) + 1;
	var buf = _malloc(len);
	stringToUTF8(text, buf, len);
	return buf;
});

EM_JS(void, mcpe_account_login, (const char* user, const char* password, int createNew), {
	if (window.mcpeAccounts)
		window.mcpeAccounts.logIn(UTF8ToString(user), UTF8ToString(password), createNew !== 0);
});

EM_JS(int, mcpe_account_status, (), {
	return window.mcpeAccounts ? window.mcpeAccounts.status() : 0;
});

/// Why the last attempt failed, in the manager's own words where it gave any.
EM_JS(char*, mcpe_account_error, (), {
	var text = window.mcpeAccounts ? (window.mcpeAccounts.error() || '') : '';
	var len = lengthBytesUTF8(text) + 1;
	var buf = _malloc(len);
	stringToUTF8(text, buf, len);
	return buf;
});

EM_JS(void, mcpe_account_logout, (), {
	if (window.mcpeAccounts) window.mcpeAccounts.logOut();
});

EM_JS(void, mcpe_servers_unlock, (unsigned int route, const char* password), {
	if (window.mcpeServers) window.mcpeServers.unlock(route, UTF8ToString(password));
});

bool AppPlatform_sdl::hasAccounts()
{
	return mcpe_account_enabled() != 0;
}

EM_JS(int, mcpe_account_is_admin, (), {
	return (window.mcpeAccounts && window.mcpeAccounts.isAdmin()) ? 1 : 0;
});

EM_JS(int, mcpe_account_is_moderator, (), {
	return (window.mcpeAccounts && window.mcpeAccounts.isModerator()) ? 1 : 0;
});

std::string AppPlatform_sdl::accountName()
{
	return takeString(mcpe_account_name());
}

bool AppPlatform_sdl::accountIsAdmin()
{
	return mcpe_account_is_admin() != 0;
}

bool AppPlatform_sdl::accountIsModerator()
{
	return mcpe_account_is_moderator() != 0;
}

void AppPlatform_sdl::logIn(const std::string& user, const std::string& password, bool createNew)
{
	mcpe_account_login(user.c_str(), password.c_str(), createNew ? 1 : 0);
}

int AppPlatform_sdl::logInStatus()
{
	return mcpe_account_status();
}

std::string AppPlatform_sdl::logInError()
{
	return takeString(mcpe_account_error());
}

void AppPlatform_sdl::logOut()
{
	mcpe_account_logout();
}

EM_JS(int, mcpe_servers_has_password, (unsigned int route), {
	return (window.mcpeServers && window.mcpeServers.hasPassword(route)) ? 1 : 0;
});

void AppPlatform_sdl::unlockServer(unsigned int route, const std::string& password)
{
	mcpe_servers_unlock(route, password.c_str());
}

bool AppPlatform_sdl::hasServerPassword(unsigned int route)
{
	return mcpe_servers_has_password(route) != 0;
}

EM_JS(void, mcpe_players_listen, (int active), {
	if (!window.mcpePlayers) return;
	if (active) window.mcpePlayers.startListing();
	else        window.mcpePlayers.stopListing();
});

EM_JS(char*, mcpe_players_records, (), {
	var text = window.mcpePlayers ? (window.mcpePlayers.records() || '') : '';
	var len = lengthBytesUTF8(text) + 1;
	var buf = _malloc(len);
	stringToUTF8(text, buf, len);
	return buf;
});

void AppPlatform_sdl::startListingPlayers()
{
	mcpe_players_listen(1);
}

void AppPlatform_sdl::stopListingPlayers()
{
	mcpe_players_listen(0);
}

EM_JS(void, mcpe_players_moderate, (const char* action, const char* target), {
	if (window.mcpePlayers) window.mcpePlayers.moderate(UTF8ToString(action), UTF8ToString(target));
});

EM_JS(int, mcpe_players_mod_status, (), {
	return window.mcpePlayers ? (window.mcpePlayers.modStatus() | 0) : 0;
});

EM_JS(char*, mcpe_players_mod_message, (), {
	var text = window.mcpePlayers ? (window.mcpePlayers.modMessage() || '') : '';
	var len = lengthBytesUTF8(text) + 1;
	var buf = _malloc(len);
	stringToUTF8(text, buf, len);
	return buf;
});

EM_JS(void, mcpe_players_clear_mod_status, (), {
	if (window.mcpePlayers) window.mcpePlayers.clearModStatus();
});

std::string AppPlatform_sdl::playerRecords()
{
	return takeString(mcpe_players_records());
}

void AppPlatform_sdl::moderatePlayer(const std::string& action, const std::string& target)
{
	mcpe_players_moderate(action.c_str(), target.c_str());
}

int AppPlatform_sdl::moderationStatus()
{
	return mcpe_players_mod_status();
}

std::string AppPlatform_sdl::moderationMessage()
{
	return takeString(mcpe_players_mod_message());
}

void AppPlatform_sdl::clearModerationStatus()
{
	mcpe_players_clear_mod_status();
}

EM_JS(void, mcpe_social_summary_listen, (int active), {
	if (!window.mcpeSocial) return;
	if (active) window.mcpeSocial.startSummary();
	else        window.mcpeSocial.stopSummary();
});

EM_JS(int, mcpe_social_online_count, (), {
	return window.mcpeSocial ? (window.mcpeSocial.onlineCount() | 0) : 0;
});

EM_JS(int, mcpe_social_total_accounts, (), {
	return window.mcpeSocial ? (window.mcpeSocial.totalAccounts() | 0) : 0;
});

EM_JS(int, mcpe_social_unread_chat, (), {
	return window.mcpeSocial ? (window.mcpeSocial.unreadChatCount() | 0) : 0;
});

EM_JS(void, mcpe_social_chat_listen, (int active), {
	if (!window.mcpeSocial) return;
	if (active) window.mcpeSocial.startChat();
	else        window.mcpeSocial.stopChat();
});

EM_JS(void, mcpe_social_chat_mark_seen, (), {
	if (window.mcpeSocial) window.mcpeSocial.markChatSeen();
});

EM_JS(char*, mcpe_social_chat_records, (), {
	var text = window.mcpeSocial ? (window.mcpeSocial.chatRecords() || "") : "";
	var len = lengthBytesUTF8(text) + 1;
	var buf = _malloc(len);
	stringToUTF8(text, buf, len);
	return buf;
});

EM_JS(void, mcpe_social_chat_send, (const char* text), {
	if (window.mcpeSocial) window.mcpeSocial.sendChat(UTF8ToString(text));
});

EM_JS(int, mcpe_social_chat_send_status, (), {
	return window.mcpeSocial ? (window.mcpeSocial.sendStatus() | 0) : 0;
});

EM_JS(char*, mcpe_social_chat_send_error, (), {
	var text = window.mcpeSocial ? (window.mcpeSocial.sendError() || "") : "";
	var len = lengthBytesUTF8(text) + 1;
	var buf = _malloc(len);
	stringToUTF8(text, buf, len);
	return buf;
});

void AppPlatform_sdl::startSocialSummary() { mcpe_social_summary_listen(1); }
void AppPlatform_sdl::stopSocialSummary()  { mcpe_social_summary_listen(0); }
int AppPlatform_sdl::socialOnlineCount()   { return mcpe_social_online_count(); }
int AppPlatform_sdl::socialTotalAccounts() { return mcpe_social_total_accounts(); }
int AppPlatform_sdl::socialUnreadChatCount() { return mcpe_social_unread_chat(); }

void AppPlatform_sdl::startLobbyChat()     { mcpe_social_chat_listen(1); }
void AppPlatform_sdl::stopLobbyChat()      { mcpe_social_chat_listen(0); }
void AppPlatform_sdl::markLobbyChatSeen()  { mcpe_social_chat_mark_seen(); }
std::string AppPlatform_sdl::lobbyChatRecords() { return takeString(mcpe_social_chat_records()); }
void AppPlatform_sdl::sendLobbyChat(const std::string& text) { mcpe_social_chat_send(text.c_str()); }
int AppPlatform_sdl::lobbyChatSendStatus() { return mcpe_social_chat_send_status(); }
EM_JS(char*, mcpe_social_chat_send_notice, (), {
	var text = window.mcpeSocial ? (window.mcpeSocial.sendNotice() || '') : '';
	var len = lengthBytesUTF8(text) + 1;
	var buf = _malloc(len);
	stringToUTF8(text, buf, len);
	return buf;
});

std::string AppPlatform_sdl::lobbyChatSendError() { return takeString(mcpe_social_chat_send_error()); }
std::string AppPlatform_sdl::lobbyChatSendNotice() { return takeString(mcpe_social_chat_send_notice()); }

EM_JS(void, mcpe_players_friend_action, (const char* action, const char* target), {
	if (window.mcpePlayers) window.mcpePlayers.friendAction(UTF8ToString(action), UTF8ToString(target));
});
EM_JS(int, mcpe_players_friend_status, (), {
	return window.mcpePlayers ? (window.mcpePlayers.friendStatus() | 0) : 0;
});
EM_JS(char*, mcpe_players_friend_message, (), {
	var text = window.mcpePlayers ? (window.mcpePlayers.friendMessage() || '') : '';
	var len = lengthBytesUTF8(text) + 1;
	var buf = _malloc(len);
	stringToUTF8(text, buf, len);
	return buf;
});
EM_JS(void, mcpe_players_clear_friend_status, (), {
	if (window.mcpePlayers) window.mcpePlayers.clearFriendStatus();
});
EM_JS(int, mcpe_social_unread_global_chat, (), {
	return window.mcpeSocial ? (window.mcpeSocial.unreadGlobalChatCount() | 0) : 0;
});
EM_JS(int, mcpe_social_pending_friends, (), {
	return window.mcpeSocial ? (window.mcpeSocial.pendingFriendCount() | 0) : 0;
});
EM_JS(int, mcpe_social_unread_dms, (), {
	return window.mcpeSocial ? (window.mcpeSocial.unreadDmCount() | 0) : 0;
});
EM_JS(char*, mcpe_social_dm_threads, (), {
	var text = window.mcpeSocial ? (window.mcpeSocial.dmThreadRecords() || '') : '';
	var len = lengthBytesUTF8(text) + 1;
	var buf = _malloc(len);
	stringToUTF8(text, buf, len);
	return buf;
});
EM_JS(void, mcpe_social_open_dm, (const char* peer), {
	if (window.mcpeSocial) window.mcpeSocial.openDm(UTF8ToString(peer));
});
EM_JS(void, mcpe_social_close_dm, (), {
	if (window.mcpeSocial) window.mcpeSocial.closeDm();
});
EM_JS(char*, mcpe_social_active_dm_peer, (), {
	var text = window.mcpeSocial ? (window.mcpeSocial.activeDmPeer() || '') : '';
	var len = lengthBytesUTF8(text) + 1;
	var buf = _malloc(len);
	stringToUTF8(text, buf, len);
	return buf;
});
EM_JS(char*, mcpe_social_dm_messages, (), {
	var text = window.mcpeSocial ? (window.mcpeSocial.dmMessageRecords() || '') : '';
	var len = lengthBytesUTF8(text) + 1;
	var buf = _malloc(len);
	stringToUTF8(text, buf, len);
	return buf;
});
EM_JS(void, mcpe_social_send_dm, (const char* peer, const char* text), {
	if (window.mcpeSocial) window.mcpeSocial.sendDm(UTF8ToString(peer), UTF8ToString(text));
});
EM_JS(int, mcpe_social_unread_modchat, (), {
	return window.mcpeSocial ? (window.mcpeSocial.unreadModChatCount() | 0) : 0;
});
EM_JS(void, mcpe_social_mark_modchat_seen, (), {
	if (window.mcpeSocial) window.mcpeSocial.markModChatSeen();
});
EM_JS(char*, mcpe_social_modchat_records, (), {
	var text = window.mcpeSocial ? (window.mcpeSocial.modChatRecords() || '') : '';
	var len = lengthBytesUTF8(text) + 1;
	var buf = _malloc(len);
	stringToUTF8(text, buf, len);
	return buf;
});
EM_JS(void, mcpe_social_send_modchat, (const char* text), {
	if (window.mcpeSocial) window.mcpeSocial.sendModChat(UTF8ToString(text));
});

void AppPlatform_sdl::friendAction(const std::string& action, const std::string& target) { mcpe_players_friend_action(action.c_str(), target.c_str()); }
int AppPlatform_sdl::friendActionStatus() { return mcpe_players_friend_status(); }
std::string AppPlatform_sdl::friendActionMessage() { return takeString(mcpe_players_friend_message()); }
void AppPlatform_sdl::clearFriendActionStatus() { mcpe_players_clear_friend_status(); }

int AppPlatform_sdl::socialUnreadGlobalChatCount() { return mcpe_social_unread_global_chat(); }
int AppPlatform_sdl::socialPendingFriendCount()    { return mcpe_social_pending_friends(); }
int AppPlatform_sdl::socialUnreadDmCount()         { return mcpe_social_unread_dms(); }
int AppPlatform_sdl::socialUnreadModChatCount()    { return mcpe_social_unread_modchat(); }

std::string AppPlatform_sdl::dmThreadRecords() { return takeString(mcpe_social_dm_threads()); }
void AppPlatform_sdl::openDm(const std::string& peer) { mcpe_social_open_dm(peer.c_str()); }
void AppPlatform_sdl::closeDm() { mcpe_social_close_dm(); }
std::string AppPlatform_sdl::activeDmPeer() { return takeString(mcpe_social_active_dm_peer()); }
std::string AppPlatform_sdl::dmMessageRecords() { return takeString(mcpe_social_dm_messages()); }
void AppPlatform_sdl::sendDm(const std::string& peer, const std::string& text) { mcpe_social_send_dm(peer.c_str(), text.c_str()); }
void AppPlatform_sdl::markModChatSeen() { mcpe_social_mark_modchat_seen(); }
std::string AppPlatform_sdl::modChatRecords() { return takeString(mcpe_social_modchat_records()); }
void AppPlatform_sdl::sendModChat(const std::string& text) { mcpe_social_send_modchat(text.c_str()); }

/* ---------------------------------------------------------------------------
 * The soft keyboard
 *
 * A field the game draws itself takes its characters from SDL_TEXTINPUT, which
 * a desktop browser delivers the moment the canvas has focus -- so on a desktop
 * there is nothing to do here at all.
 *
 * A phone delivers nothing, and not because of anything SDL does: a touch
 * device raises its keyboard for a focused form control and for nothing else,
 * and a <canvas> is not one. So the page keeps an input off screen, this is
 * what focuses it, and what gets typed comes back through mcpe_feed_text into
 * the same queue SDL_TEXTINPUT feeds. The screens cannot tell the difference,
 * which is the point.
 * ------------------------------------------------------------------------- */

EM_JS(void, mcpe_keyboard_show, (), {
	if (window.mcpeKeyboard) window.mcpeKeyboard.show(true);
});

EM_JS(void, mcpe_keyboard_hide, (), {
	if (window.mcpeKeyboard) window.mcpeKeyboard.hide();
});

EM_JS(void, mcpe_keyboard_sync_js, (), {
	if (window.mcpeKeyboard && window.mcpeKeyboard.sync) window.mcpeKeyboard.sync();
});

EM_JS(void, mcpe_screen_changed_js, (), {
	if (window.mcpeUpdateExitBtn) window.mcpeUpdateExitBtn();
});

extern "C" void mcpe_notify_keyboard_sync()
{
	mcpe_keyboard_sync_js();
}

extern "C" void mcpe_notify_screen_changed()
{
	mcpe_screen_changed_js();
}

void AppPlatform_sdl::showKeyboard()
{
	mcpe_keyboard_show();
	AppPlatform::showKeyboard();
}

void AppPlatform_sdl::hideKeyboard()
{
	mcpe_keyboard_hide();
	AppPlatform::hideKeyboard();
}

/* -------------------------------------------------------------------------
 * Skins system (#82847) — bridge to window.mcpeSkins in shell.html
 * ------------------------------------------------------------------------- */

EM_JS(char*, mcpe_skin_selected_js, (), {
	var s = (window.mcpeSkins && window.mcpeSkins.selected) ? window.mcpeSkins.selected() : 'steve';
	var len = lengthBytesUTF8(s) + 1;
	var ptr = _malloc(len);
	stringToUTF8(s, ptr, len);
	return ptr;
});

EM_JS(int, mcpe_skin_has_custom_js, (), {
	return (window.mcpeSkins && window.mcpeSkins.hasCustom && window.mcpeSkins.hasCustom()) ? 1 : 0;
});

EM_JS(int, mcpe_skin_version_js, (), {
	return (window.mcpeSkins && window.mcpeSkins.version) ? (window.mcpeSkins.version() | 0) : 0;
});

EM_JS(char*, mcpe_skin_status_msg_js, (), {
	var s = (window.mcpeSkins && window.mcpeSkins.statusMsg) ? window.mcpeSkins.statusMsg() : '';
	var len = lengthBytesUTF8(s) + 1;
	var ptr = _malloc(len);
	stringToUTF8(s, ptr, len);
	return ptr;
});

EM_JS(int, mcpe_skin_status_ok_js, (), {
	return (window.mcpeSkins && window.mcpeSkins.statusOk && window.mcpeSkins.statusOk()) ? 1 : 0;
});

EM_JS(void, mcpe_skin_select_js, (const char* idPtr), {
	if (window.mcpeSkins && window.mcpeSkins.select)
		window.mcpeSkins.select(UTF8ToString(idPtr));
});

EM_JS(void, mcpe_skin_upload_js, (), {
	if (window.mcpeSkins && window.mcpeSkins.upload)
		window.mcpeSkins.upload();
});

EM_JS(char*, mcpe_skin_resolve_js, (const char* namePtr), {
	var s = (window.mcpeSkins && window.mcpeSkins.resolveForPlayer)
		? window.mcpeSkins.resolveForPlayer(UTF8ToString(namePtr))
		: 'mob/char.png';
	var len = lengthBytesUTF8(s) + 1;
	var ptr = _malloc(len);
	stringToUTF8(s, ptr, len);
	return ptr;
});

EM_JS(int, mcpe_skin_copy_rgba_js, (const char* keyPtr, unsigned char* dstPtr), {
	if (!window.mcpeSkins || !window.mcpeSkins.getCustomRgba) return 0;
	var arr = window.mcpeSkins.getCustomRgba(UTF8ToString(keyPtr));
	if (!arr || arr.length !== 8192) return 0;
	HEAPU8.set(arr, dstPtr);
	return 1;
});

static std::string takeMallocStringSkin(char* p)
{
	if (!p) return "";
	std::string out(p);
	free(p);
	return out;
}

std::string AppPlatform_sdl::selectedSkin()
{
	return takeMallocStringSkin(mcpe_skin_selected_js());
}

bool AppPlatform_sdl::hasCustomSkin()
{
	return mcpe_skin_has_custom_js() != 0;
}

int AppPlatform_sdl::skinCatalogVersion()
{
	return mcpe_skin_version_js();
}

std::string AppPlatform_sdl::skinStatusMessage()
{
	return takeMallocStringSkin(mcpe_skin_status_msg_js());
}

bool AppPlatform_sdl::skinStatusOk()
{
	return mcpe_skin_status_ok_js() != 0;
}

void AppPlatform_sdl::selectSkin(const std::string& skinId)
{
	mcpe_skin_select_js(skinId.c_str());
}

void AppPlatform_sdl::uploadCustomSkin()
{
	mcpe_skin_upload_js();
}

std::string AppPlatform_sdl::resolvePlayerSkin(const std::string& playerName)
{
	return takeMallocStringSkin(mcpe_skin_resolve_js(playerName.c_str()));
}

bool AppPlatform_sdl::copyCustomSkinRgba(const std::string& key, unsigned char* dst8192)
{
	if (!dst8192) return false;
	return mcpe_skin_copy_rgba_js(key.c_str(), dst8192) != 0;
}
