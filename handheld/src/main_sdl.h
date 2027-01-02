#ifndef MAIN_SDL_H__
#define MAIN_SDL_H__

/** SDL2 entry point, shared by desktop macOS and Emscripten.

    Replaces the Win32 HWND + EGL setup in main_win32.h. Neither target has EGL,
    so App.h already turns swapBuffers() into a no-op here (NO_EGL) and we
    present the frame ourselves after each App::update().

    The two targets differ in only two structural ways, both handled below:
      - the browser owns the event loop, so the frame body is a callback driven
        by emscripten_set_main_loop instead of a while() loop here;
      - saves live in IndexedDB rather than on a real filesystem, so they need
        an explicit syncfs in both directions. */

#include <SDL2/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>

#if defined(__EMSCRIPTEN__)
	#include <emscripten.h>
#endif

#include "client/renderer/gles.h"
#include "AppPlatform_sdl.h"
#include "platform/input/Mouse.h"
#include "platform/input/Keyboard.h"
#include "platform/input/Multitouch.h"
// mcpe_field_at() asks the screen that is up whether a tap lands in a field,
// and Minecraft.h only forward-declares Screen.
#include "client/gui/Screen.h"
#include "client/player/input/IInputHolder.h"
#include "network/RakNetInstance.h"
#include "client/renderer/LevelRenderer.h"

static SDL_Window* g_window = 0;
static bool g_running = true;

/** True when the page is being viewed on a touch device, in which case the game
    is built with its original touch UI instead of the keyboard + mouse one.

    Decided by the page rather than here: it has to make the same call to lay
    itself out, and one answer with one override (?touch= in the URL) beats two
    that can disagree. Always false off the web, where there is a real pointer. */
static bool g_touchscreen = false;

/** SDL keysym -> the Windows-virtual-key-ish codes this codebase's Keyboard
    and Options key bindings are written against (see platform/input/Keyboard.h). */
static unsigned char transformKey(SDL_Keycode key)
{
	if (key >= SDLK_a && key <= SDLK_z) return (unsigned char)(key - SDLK_a + 65);
	if (key >= SDLK_0 && key <= SDLK_9) return (unsigned char)(key - SDLK_0 + 48);
	if (key >= SDLK_F1 && key <= SDLK_F12) return (unsigned char)(key - SDLK_F1 + 112);

	switch (key) {
	case SDLK_SPACE:     return 32;
	case SDLK_RETURN:    return 13;
	case SDLK_KP_ENTER:  return 13;
	case SDLK_BACKSPACE: return 8;
	case SDLK_ESCAPE:    return 27;
	case SDLK_TAB:       return 9;
	case SDLK_LSHIFT:    return 10;  // Keyboard::KEY_LSHIFT
	case SDLK_RSHIFT:    return 10;
	case SDLK_LEFT:      return 37;
	case SDLK_UP:        return 38;
	case SDLK_RIGHT:     return 39;
	case SDLK_DOWN:      return 40;
	case SDLK_SLASH:     return 47;
	default:             return 0;
	}
}

static void makeDirs(const std::string& path)
{
	for (size_t i = 1; i < path.size(); ++i) {
		if (path[i] == '/')
			mkdir(path.substr(0, i).c_str(), 0755);
	}
	mkdir(path.c_str(), 0755);
}

/** Everything the frame callback needs. On desktop this could all have stayed
    local to main(); the browser main loop is a callback, so it has to outlive
    the function that sets it up. */
struct SdlAppState
{
	MAIN_CLASS* app;
	AppContext appContext;

	int windowWidth;
	int windowHeight;
	int drawableWidth;
	int drawableHeight;

	// On a Retina display the drawable is larger than the window in points;
	// the game works purely in drawable pixels, so mouse coords get scaled.
	float mouseScaleX;
	float mouseScaleY;
};

static SdlAppState g_state;

#if defined(__EMSCRIPTEN__)
/** Set once IndexedDB has been read into the IDBFS mount. Nothing may touch the
    save directory before this, or the world list reads back empty. */
static bool g_storageReady = false;

extern "C" EMSCRIPTEN_KEEPALIVE void mcpe_storage_ready()
{
	g_storageReady = true;
}

extern "C" EMSCRIPTEN_KEEPALIVE void mcpe_reload_options()
{
	if (g_state.app) {
		g_state.app->options.initDefaultValues();
		g_state.app->reloadOptions();
		g_state.app->useAmbientOcclusion = g_state.app->options.ambientOcclusion;
		if (g_state.app->levelRenderer)
			g_state.app->levelRenderer->allChanged();
	}
}

/** A character typed into the page's off-screen input.

    Only a touch device ever gets here. A browser on a desktop sends everything
    typed at the canvas as SDL_TEXTINPUT, which is already handled below; a
    phone sends nothing at all, because it raises no keyboard for a canvas. The
    page therefore keeps a real input off screen for the game's own text fields
    to focus, and its keystrokes arrive here.

    Deliberately the same queue as the SDL path rather than a second one into
    the focused field: a field should not have to know which kind of keyboard
    the character came from, and the ordering between a typed letter and a
    backspace has to survive the trip. */
extern "C" EMSCRIPTEN_KEEPALIVE void mcpe_feed_text(int ch)
{
	if (ch == 8 || ch == 13 || (ch >= 32 && ch < 127))
		Keyboard::feedText((char)ch);
}

/** Keys that carry no character -- backspace, enter -- from that same input,
    already translated by the page into the codes Keyboard is written against. */
extern "C" EMSCRIPTEN_KEEPALIVE void mcpe_feed_key(int key, int down)
{
	if (key > 0 && key < 256)
		Keyboard::feed((unsigned char)key, down ? 1 : 0);
}

/** Whether a tap at these CSS pixels would land in a text field on the screen
    that is up, so the page can decide whether to raise the keyboard.

    Asked rather than told because of when it has to be answered. A mobile
    browser raises its keyboard for a focus() made during a user gesture and
    ignores one made outside it; the game does not see a tap until the next
    frame drains the SDL queue, by which time the gesture is long over. So the
    page asks inside its own touch handler, before the game knows anything
    happened, and focuses its off-screen input on the answer. */
extern "C" EMSCRIPTEN_KEEPALIVE int mcpe_field_at(int cssX, int cssY)
{
	if (!g_state.app || !g_state.app->screen)
		return 0;

	int x = (int)(cssX * g_state.mouseScaleX);
	int y = (int)(cssY * g_state.mouseScaleY);
	g_state.app->screen->toGUICoordinate(x, y);
	return g_state.app->screen->fieldHitAt(x, y);
}

extern "C" EMSCRIPTEN_KEEPALIVE int mcpe_focus_field_at(int cssX, int cssY)
{
	if (!g_state.app || !g_state.app->screen)
		return 0;

	int x = (int)(cssX * g_state.mouseScaleX);
	int y = (int)(cssY * g_state.mouseScaleY);
	g_state.app->screen->toGUICoordinate(x, y);
	return g_state.app->screen->focusFieldAt(x, y) ? 1 : 0;
}

extern "C" EMSCRIPTEN_KEEPALIVE int mcpe_top_left_busy()
{
	// Hide the floating #exit circle on every menu screen (StartMenu has Discord
	// at top-left, sub-menus have Back at top-left); keep it only in-game.
	return (g_state.app && g_state.app->screen != NULL) ? 1 : 0;
}

extern "C" EMSCRIPTEN_KEEPALIVE int mcpe_input_mode()
{
	if (!g_state.app || !g_state.app->screen)
		return 0;
	return g_state.app->screen->getMobileInputMode();
}

extern "C" EMSCRIPTEN_KEEPALIVE int mcpe_input_max_len()
{
	if (!g_state.app || !g_state.app->screen)
		return 0;
	return g_state.app->screen->getMobileInputMaxLength();
}

extern "C" EMSCRIPTEN_KEEPALIVE const char* mcpe_input_text()
{
	static std::string buf;
	if (!g_state.app || !g_state.app->screen) {
		buf.clear();
		return buf.c_str();
	}
	buf = g_state.app->screen->getMobileInputText();
	return buf.c_str();
}

extern "C" EMSCRIPTEN_KEEPALIVE void mcpe_set_input_text(const char* utf8)
{
	if (!g_state.app || !g_state.app->screen)
		return;
	g_state.app->screen->setMobileInputText(utf8 ? std::string(utf8) : std::string());
}

extern "C" EMSCRIPTEN_KEEPALIVE void mcpe_submit_input()
{
	if (!g_state.app || !g_state.app->screen)
		return;
	g_state.app->screen->submitMobileInput();
}

extern "C" EMSCRIPTEN_KEEPALIVE void mcpe_backspace_empty()
{
	if (!g_state.app || !g_state.app->screen)
		return;
	g_state.app->screen->mobileBackspaceEmpty();
}

extern "C" EMSCRIPTEN_KEEPALIVE const char* mcpe_input_rect()
{
	static char buf[64];
	buf[0] = '\0';
	if (!g_state.app || !g_state.app->screen)
		return buf;
	int gx = 0, gy = 0, gw = 0, gh = 0;
	if (!g_state.app->screen->getMobileInputRect(gx, gy, gw, gh))
		return buf;
	const int sw = g_state.app->screen->width;
	const int sh = g_state.app->screen->height;
	const float sx = (sw > 0) ? ((float)g_state.windowWidth / (float)sw) : 1.0f;
	const float sy = (sh > 0) ? ((float)g_state.windowHeight / (float)sh) : 1.0f;
	snprintf(buf, sizeof(buf), "%d,%d,%d,%d",
	         (int)(gx * sx), (int)(gy * sy), (int)(gw * sx), (int)(gh * sy));
	return buf;
}

extern "C" EMSCRIPTEN_KEEPALIVE int mcpe_chat_icon_at(int cssX, int cssY)
{
	if (!g_state.app || g_state.app->screen || !g_state.app->inputHolder)
		return 0;
	IMoveInput* move = g_state.app->inputHolder->getMoveInput();
	if (!move)
		return 0;
	int x = (int)(cssX * g_state.mouseScaleX);
	int y = (int)(cssY * g_state.mouseScaleY);
	return move->isChatButtonAt(x, y) ? 1 : 0;
}

/** Called from the page when the browser drops pointer lock.

    The browser owns Escape while the pointer is locked -- it uses it to exit
    lock and does not deliver the keypress -- so without this the game would go
    on believing it still had the cursor: the world would keep swallowing clicks
    and mouse movement would still turn the player. Releasing the grab here
    keeps the game's idea of the cursor in step with the browser's, and leaves
    Escape behaving as it does on the desktop, one step at a time. */
extern "C" EMSCRIPTEN_KEEPALIVE void mcpe_pointerlock_lost()
{
	if (g_state.app && g_state.app->mouseGrabbed)
		g_state.app->releaseMouse();
}

/** Runs the networking for one turn without drawing a frame.

    The frame loop is requestAnimationFrame, and a browser all but stops handing
    those to a tab nobody is looking at -- none at all in the background, a
    couple a second for a window behind another. So runFrame() stops, and with
    it the RunUpdateCycleOnce() inside runEvents() that is this build's entire
    update thread. Nothing is then sent, acked or picked up off the relay, and
    both ends drop each other on the RakNet timeout. Switching tabs killed the
    game.

    This is the same first half of Minecraft::update(), and nothing else. The
    page calls it when it notices frames have stopped arriving, so the
    connection keeps breathing, but the world is deliberately left frozen:
    ticking a level at whatever rate a throttled background timer happens to
    fire would be worse than not ticking it -- the simulation is written for a
    steady 20Hz -- and a joined player would rather see the host's world paused
    for a moment than be thrown out of it.

    Safe to call at any point the page can reach: before startApp() there is no
    app, and an unstarted peer returns immediately on its endThreads check. */
extern "C" EMSCRIPTEN_KEEPALIVE void mcpe_pump_net()
{
	if (g_state.app && g_state.app->raknetInstance)
		g_state.app->raknetInstance->runEvents(g_state.app->netCallback);
}

/** Called from the page as the tab is closing, to say so on the wire.

    Nothing else does: the game's own disconnect runs on leaveGame, and a tab
    that is simply closed never reaches it -- main() returned to the browser
    long ago and there are no destructors coming. Without this the only thing
    that ends the connection is the peer timeout, which is deliberately long
    enough to survive a backgrounded tab, so a closed one would leave a player
    standing in everyone else's world for the whole of it. */
extern "C" EMSCRIPTEN_KEEPALIVE void mcpe_net_leave()
{
	if (g_state.app && g_state.app->raknetInstance)
		g_state.app->raknetInstance->disconnect();
}

/** Called from the page whenever the canvas needs to be a different size --
    window resize, or entering and leaving fullscreen.

    SDL_SetWindowSize is what actually resizes the canvas under Emscripten, and
    it does not come back as a window event, so the app is told directly. */
extern "C" EMSCRIPTEN_KEEPALIVE void mcpe_resize(int width, int height)
{
	if (width <= 0 || height <= 0 || !g_window)
		return;

	SDL_SetWindowSize(g_window, width, height);

	g_state.windowWidth = g_state.drawableWidth = width;
	g_state.windowHeight = g_state.drawableHeight = height;
	// The canvas backing store is kept equal to its CSS size, so pointer
	// coordinates need no scaling.
	g_state.mouseScaleX = g_state.mouseScaleY = 1.0f;

	if (g_state.appContext.platform)
		((AppPlatform_sdl*)g_state.appContext.platform)->setScreenSize(width, height);
	if (g_state.app)
		g_state.app->setSize(width, height);
}
#endif

/** Fingers to pointer slots.

    Multitouch is indexed by a small dense pointer id -- Android's, which counts
    up from 0 and is reused as fingers lift. An SDL_FingerID is neither: on the
    web it is the browser's Touch.identifier, an opaque number that Safari in
    particular lets grow without bound. So a finger takes the lowest free slot
    when it lands and gives it back when it lifts. */
static const int MAX_FINGERS = 8;
static SDL_FingerID g_fingerIds[MAX_FINGERS];
static bool g_fingerUsed[MAX_FINGERS];

static int findFingerSlot(SDL_FingerID id)
{
	for (int i = 0; i < MAX_FINGERS; ++i)
		if (g_fingerUsed[i] && g_fingerIds[i] == id)
			return i;
	return -1;
}

static int acquireFingerSlot(SDL_FingerID id)
{
	const int existing = findFingerSlot(id);
	if (existing >= 0)
		return existing;

	for (int i = 0; i < MAX_FINGERS; ++i) {
		if (!g_fingerUsed[i]) {
			g_fingerUsed[i] = true;
			g_fingerIds[i] = id;
			return i;
		}
	}
	// More fingers than slots. Dropping the newest is the least surprising
	// answer: the ones already down are the ones holding a button.
	return -1;
}

static void handleFingerEvent(const SDL_TouchFingerEvent& finger, int type)
{
	// SDL reports finger positions normalised to the window, 0..1.
	const short x = (short)(finger.x * g_state.drawableWidth);
	const short y = (short)(finger.y * g_state.drawableHeight);

	int slot;
	if (type == SDL_FINGERDOWN) slot = acquireFingerSlot(finger.fingerId);
	else                        slot = findFingerSlot(finger.fingerId);
	if (slot < 0)
		return;

	// Both queues, as the Android build does: Multitouch drives the d-pad and
	// the look/dig control, while the menu screens read Mouse.
	switch (type) {
	case SDL_FINGERDOWN:
		Mouse::feed(MouseAction::ACTION_LEFT, MouseAction::DATA_DOWN, x, y);
		Multitouch::feed(MouseAction::ACTION_LEFT, MouseAction::DATA_DOWN, x, y, (char)slot);
		break;

	case SDL_FINGERUP:
		Mouse::feed(MouseAction::ACTION_LEFT, MouseAction::DATA_UP, x, y);
		Multitouch::feed(MouseAction::ACTION_LEFT, MouseAction::DATA_UP, x, y, (char)slot);
		g_fingerUsed[slot] = false;
		break;

	case SDL_FINGERMOTION:
		Mouse::feed(MouseAction::ACTION_MOVE, MouseAction::DATA_UP, x, y);
		Multitouch::feed(MouseAction::ACTION_MOVE, MouseAction::DATA_UP, x, y, (char)slot);
		break;
	}
}

#if defined(__EMSCRIPTEN__)
static int g_screenshotCountdown = 0;
extern "C" void mcpe_request_screenshot()
{
	g_screenshotCountdown = 2;
}
#endif

static void handleEvent(const SDL_Event& event)
{
	switch (event.type) {
	case SDL_QUIT:
		g_running = false;
		break;

	case SDL_WINDOWEVENT:
		if (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
			g_state.windowWidth = event.window.data1;
			g_state.windowHeight = event.window.data2;
			SDL_GL_GetDrawableSize(g_window, &g_state.drawableWidth, &g_state.drawableHeight);
			g_state.mouseScaleX = (float)g_state.drawableWidth / (float)g_state.windowWidth;
			g_state.mouseScaleY = (float)g_state.drawableHeight / (float)g_state.windowHeight;
			((AppPlatform_sdl*)g_state.appContext.platform)->setScreenSize(g_state.drawableWidth, g_state.drawableHeight);
			g_state.app->setSize(g_state.drawableWidth, g_state.drawableHeight);
		}
		break;

	case SDL_KEYDOWN: {
#if defined(__EMSCRIPTEN__)
		if (event.key.keysym.sym == SDLK_F2 && !event.key.repeat) {
			mcpe_request_screenshot();
			break;
		}
#endif
		const unsigned char k = transformKey(event.key.keysym.sym);
		if (k) Keyboard::feed(k, 1);
		break;
	}
	case SDL_KEYUP: {
		const unsigned char k = transformKey(event.key.keysym.sym);
		if (k) Keyboard::feed(k, 0);
		break;
	}
	case SDL_TEXTINPUT: {
		for (const char* c = event.text.text; *c; ++c) {
			if ((unsigned char)*c >= 32)
				Keyboard::feedText(*c);
		}
		break;
	}

	case SDL_FINGERDOWN:
	case SDL_FINGERUP:
	case SDL_FINGERMOTION:
		handleFingerEvent(event.tfinger, event.type);
		break;

	case SDL_MOUSEBUTTONDOWN:
	case SDL_MOUSEBUTTONUP: {
		// SDL also reports every touch as a mouse click. handleFingerEvent has
		// already fed that finger, and letting the copy through would feed the
		// GUI two clicks for one tap -- enough to walk a menu selection past
		// where the player put it.
		if (event.button.which == SDL_TOUCH_MOUSEID)
			break;

		const char down = (event.type == SDL_MOUSEBUTTONDOWN) ? 1 : 0;
		char button = 0;
		if (event.button.button == SDL_BUTTON_LEFT)  button = MouseAction::ACTION_LEFT;
		else if (event.button.button == SDL_BUTTON_RIGHT) button = MouseAction::ACTION_RIGHT;
		if (button) {
			const short x = (short)(event.button.x * g_state.mouseScaleX);
			const short y = (short)(event.button.y * g_state.mouseScaleY);
			Mouse::feed(button, down, x, y);
			Multitouch::feed(button, down, x, y, 0);
		}
		break;
	}

	case SDL_MOUSEMOTION: {
		if (event.motion.which == SDL_TOUCH_MOUSEID)
			break;

		const short x = (short)(event.motion.x * g_state.mouseScaleX);
		const short y = (short)(event.motion.y * g_state.mouseScaleY);
		Multitouch::feed(0, 0, x, y, 0);
		Mouse::feed(MouseAction::ACTION_MOVE, 0, x, y,
					(short)event.motion.xrel, (short)event.motion.yrel);
		break;
	}

	case SDL_MOUSEWHEEL: {
		int mx = 0, my = 0;
		SDL_GetMouseState(&mx, &my);
		Mouse::feed(MouseAction::ACTION_WHEEL, 0,
					(short)(mx * g_state.mouseScaleX), (short)(my * g_state.mouseScaleY),
					0, (short)event.wheel.y);
		break;
	}

	default:
		break;
	}
}

static void runFrame()
{
	SDL_Event event;
	while (SDL_PollEvent(&event))
		handleEvent(event);

	g_state.app->update();
	SDL_GL_SwapWindow(g_window);
#if defined(__EMSCRIPTEN__)
	if (g_screenshotCountdown > 0) {
		--g_screenshotCountdown;
		if (g_screenshotCountdown == 0) {
			glFinish();
			EM_ASM({
				if (window.mcpeCaptureScreenshot) window.mcpeCaptureScreenshot();
			});
		}
	}
#endif

#if defined(__EMSCRIPTEN__)
	// beforeunload is best-effort at the best of times and is skipped outright
	// when a mobile browser discards a backgrounded tab, so don't rely on it as
	// the only flush. IDBFS diffs by mtime, so a periodic sync of an unchanged
	// tree is cheap. ~30s at 60fps.
	static int framesSinceSync = 0;
	if (++framesSinceSync >= 1800) {
		framesSinceSync = 0;
		EM_ASM(if (window.mcpeLocalWorlds !== false) FS.syncfs(false, function () {}););
	}
#endif
}

/** Constructs the game once the storage it will read from is actually there. */
static void startApp(const std::string& dataDir, const std::string& storagePath)
{
	printf("Assets:  %s\nSaves:   %s\n", dataDir.c_str(), storagePath.c_str());

	g_state.appContext.doRender = true;
	g_state.appContext.platform = new AppPlatform_sdl(dataDir, g_state.drawableWidth, g_state.drawableHeight, g_touchscreen);

	g_state.app = new MAIN_CLASS();
	g_state.app->externalStoragePath = storagePath;
	g_state.app->externalCacheStoragePath = storagePath;

	// NinecraftApp::init() hides App::init(AppContext&), so go through the base.
	((App*)g_state.app)->init(g_state.appContext);
	g_state.app->setSize(g_state.drawableWidth, g_state.drawableHeight);

	SDL_StartTextInput();
}

#if defined(__EMSCRIPTEN__)
/** Runs instead of runFrame() until IndexedDB has finished loading, then swaps
    itself out. Spinning a frame callback is the only way to wait here: syncfs
    is asynchronous and the browser will not let us block for it. */
static void bootFrame()
{
	if (!g_storageReady)
		return;

	startApp(MC_DATA_DIR, "/saves");

	emscripten_cancel_main_loop();
	emscripten_set_main_loop(runFrame, 0, 0);
}
#endif

int main(int argc, char** argv)
{
	// LOGI/LOGW/LOGE are all printf here, and stdout is block-buffered when
	// redirected to a file, which hides everything up to a crash.
	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);

#if defined(__EMSCRIPTEN__)
	// The page has already worked this out for its own layout; see shell.html.
	g_touchscreen = EM_ASM_INT({ return window.mcpeTouch ? 1 : 0; }) != 0;
	printf("Touchscreen: %d\n", g_touchscreen ? 1 : 0);
#endif

	if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) < 0) {
		printf("Couldn't initialize SDL: %s\n", SDL_GetError());
		return -1;
	}

	// No core-profile request: on macOS that yields the legacy 2.1 compatibility
	// context, which is what this fixed-function renderer needs. Under Emscripten
	// the context is WebGL either way and LEGACY_GL_EMULATION does the emulating.
	SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
	SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

	g_state.windowWidth = 854;
	g_state.windowHeight = 480;

	// ALLOW_HIGHDPI is deliberately absent on the web. With it, SDL sizes the
	// canvas backing store at window size x devicePixelRatio while the page
	// asks for -- and the game is told about -- the CSS size, so on a phone at
	// dpr 2.6 the game drew an 863x360 frame into a 2265x945 buffer and filled
	// a corner of the screen. A desktop browser at dpr 1 never showed it. The
	// page's own comment on fitCanvas has the reasoning for staying at CSS
	// pixels; this is the flag that has to agree with it.
	Uint32 windowFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE;
#if !defined(__EMSCRIPTEN__)
	windowFlags |= SDL_WINDOW_ALLOW_HIGHDPI;
#endif

	g_window = SDL_CreateWindow(
		"Minecraft Pocket Edition v0.6.1 alpha",
		SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
		g_state.windowWidth, g_state.windowHeight,
		windowFlags);

	if (!g_window) {
		printf("Couldn't create window: %s\n", SDL_GetError());
		SDL_Quit();
		return -2;
	}

	SDL_GLContext glContext = SDL_GL_CreateContext(g_window);
	if (!glContext) {
		printf("Couldn't create GL context: %s\n", SDL_GetError());
		SDL_DestroyWindow(g_window);
		SDL_Quit();
		return -3;
	}
	SDL_GL_MakeCurrent(g_window, glContext);
	SDL_GL_SetSwapInterval(1);

	printf("GL_VERSION:  %s\n", (const char*)glGetString(GL_VERSION));
	printf("GL_RENDERER: %s\n", (const char*)glGetString(GL_RENDERER));

	glInit();

	g_state.drawableWidth = g_state.windowWidth;
	g_state.drawableHeight = g_state.windowHeight;
	SDL_GL_GetDrawableSize(g_window, &g_state.drawableWidth, &g_state.drawableHeight);
	g_state.mouseScaleX = (float)g_state.drawableWidth / (float)g_state.windowWidth;
	g_state.mouseScaleY = (float)g_state.drawableHeight / (float)g_state.windowHeight;

	const std::string dataDir = MC_DATA_DIR;

#if defined(__EMSCRIPTEN__)
	// Assets are baked into the preload package at MC_DATA_DIR (MEMFS). Saves
	// have to outlive the tab, so they get their own IDBFS mount -- but an IDBFS
	// mount starts empty and is only filled by syncfs(true), which is async.
	// So: mount, start the load, and let bootFrame() hold off app startup until
	// mcpe_storage_ready() fires.
	mkdir("/saves", 0755);
	EM_ASM(
		if (window.mcpeLocalWorlds === false) {
			// Server-only deployment: all worlds live on dedicated servers.
			// /saves stays ephemeral in-memory cache only (no permanent IndexedDB).
			_mcpe_storage_ready();
		} else {
			FS.mount(IDBFS, {}, '/saves');
			FS.syncfs(true, function (err) {
				if (err) console.error('mcpe: could not load saves from IndexedDB:', err);
				_mcpe_storage_ready();
			});

			window.addEventListener('beforeunload', function () {
				FS.syncfs(false, function () {});
			});
			document.addEventListener('visibilitychange', function () {
				if (document.visibilityState === 'hidden')
					FS.syncfs(false, function () {});
			});
		}
	);

	// 0 fps means "drive from requestAnimationFrame", which matches the display.
	// The trailing 0 means don't simulate an infinite loop: main() returns and
	// the runtime is kept alive by the callback.
	emscripten_set_main_loop(bootFrame, 0, 0);
	return 0;
#else
	std::string storagePath = getenv("HOME") ? getenv("HOME") : ".";
	storagePath += "/Library/Application Support/mcpe-0.6.1";
	makeDirs(storagePath);

	startApp(dataDir, storagePath);

	while (g_running && !g_state.app->wantToQuit())
		runFrame();

	delete g_state.app;
	g_state.appContext.platform->finish();
	delete g_state.appContext.platform;

	SDL_GL_DeleteContext(glContext);
	SDL_DestroyWindow(g_window);
	SDL_Quit();

	return 0;
#endif
}

#endif /*MAIN_SDL_H__*/
