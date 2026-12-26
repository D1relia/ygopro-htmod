#include "config.h"
#include "game.h"
#include "client_card.h"
#include "CGUITTFont.h"
#include "file_system.h"
#include "image_manager.h"
#include "data_manager.h"
#include "deck_manager.h"
#include "sound_manager.h"
#include "materials.h"
#include "duelclient.h"
#include "netserver.h"
#include "single_mode.h"
#include "../ocgcore/ocgapi.h"
#include <sstream>
#include <regex>
#include <algorithm>
#include <thread>
#include <chrono>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#include <timeapi.h>
#else
#include <spawn.h>
#ifdef __APPLE__
#include <crt_externs.h>
#define GetEnviron() (*_NSGetEnviron())
#else
extern char **environ;
#define GetEnviron() environ
#endif
#endif
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif

#if defined(__SSE2__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2) || \
	defined(__x86_64__) || defined(_M_X64) || defined(__x86_64) || defined(_M_AMD64)
	#include <immintrin.h>
	#define CPU_PAUSE() _mm_pause()
#elif defined(_M_ARM) || defined(_M_ARM64) || defined(__arm__) || defined(__aarch64__)
    #if defined(_MSC_VER)
        #include <intrin.h>
        #define CPU_PAUSE() __yield()
    #else
        #define CPU_PAUSE() __asm__ __volatile__("yield" ::: "memory")
    #endif
#else
	#define CPU_PAUSE() ((void)0)
#endif

namespace ygo {

Game* mainGame;

static irr::gui::CGUITTFont* CreateResolvedTTFont(irr::gui::IGUIEnvironment* env, const char* path, irr::u32 size) {
	std::string resolved = FileSystem::ResolveAssetPath(path);
	return irr::gui::CGUITTFont::createTTFont(env, resolved.c_str(), size);
}

void DuelInfo::Clear() {
	isStarted = false;
	isInDuel = false;
	isFinished = false;
	isReplay = false;
	isReplaySkiping = false;
	isFirst = false;
	isTag = false;
	isSingleMode = false;
	is_shuffling = false;
	tag_player[0] = false;
	tag_player[1] = false;
	isReplaySwapped = false;
	lp[0] = 0;
	lp[1] = 0;
	start_lp = 0;
	duel_rule = 0;
	turn = 0;
	curMsg = 0;
	hostname[0] = 0;
	clientname[0] = 0;
	hostname_tag[0] = 0;
	clientname_tag[0] = 0;
	strLP[0][0] = 0;
	strLP[1][0] = 0;
	player_type = 0;
	time_player = 0;
	time_limit = 0;
	time_left[0] = 0;
	time_left[1] = 0;

	str_time_left[0][0] = 0;
	str_time_left[1][0] = 0;
	time_color[0] = 0;
	time_color[1] = 0;
	str_card_count[0][0] = 0;
	str_card_count[1][0] = 0;
	str_total_attack[0][0] = 0;
	str_total_attack[1][0] = 0;
	card_count_color[0] = 0;
	card_count_color[1] = 0;
	total_attack_color[0] = 0;
	total_attack_color[1] = 0;
	announce_cache.clear();
}

bool Game::Initialize() {
#ifdef _WIN32
	{
		HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
		if(hUser32) {
			typedef BOOL(WINAPI* SetDpiCtxFn)(HANDLE);
			auto setDpiCtx = reinterpret_cast<SetDpiCtxFn>(GetProcAddress(hUser32, "SetProcessDpiAwarenessContext"));
			if(!setDpiCtx || !setDpiCtx(reinterpret_cast<HANDLE>(-4))) {
				SetProcessDPIAware();
			}
		}
	}
#endif
	initUtils();
	LoadConfig();
	irr::SIrrlichtCreationParameters params{};
	params.LoggingLevel = ELL_NONE;
	params.AntiAlias = gameConf.antialias;
#ifdef _WIN32
	if(gameConf.use_d3d)
		params.DriverType = irr::video::EDT_DIRECT3D9;
	else
		params.DriverType = irr::video::EDT_OPENGL;
#else
	params.DriverType = irr::video::EDT_OPENGL;
#endif
	params.WindowSize = irr::core::dimension2d<irr::u32>(gameConf.window_width, gameConf.window_height);
	device = irr::createDeviceEx(params);
#ifdef __APPLE__
	if(!custom_workdir.empty())
		FileSystem::SetCurrentDir(custom_workdir.c_str());
	else
		FixMacOSBundleWorkingDirectory();
#endif
	if(!device) {
		ErrorLog("Failed to create Irrlicht Engine device!");
		return false;
	}
	// Apply skin
	if(gameConf.modern_ui) {
		auto* modernSkin = new irr::gui::CModernLightSkin(device, device->getGUIEnvironment()->getSkin());
		device->getGUIEnvironment()->setSkin(modernSkin);
		modernSkin->drop();
	} else if(gameConf.skin_index) {
		wchar_t skin_dir[16];
		myswprintf(skin_dir, L"skin");
		skinSystem = new CGUISkinSystem(skin_dir, device);
		core::array<core::stringw> skins = skinSystem->listSkins();
		size_t count = skins.size();
		if(count > 0) {
			int index = -1;
			if(gameConf.skin_index < 0) {
				std::random_device rd;
				index = rd() % count;
			}
			else if((size_t)gameConf.skin_index <= skins.size())
				index = skins.size() - gameConf.skin_index; // reverse index
			if(index >= 0)
				skinSystem->applySkin(skins[index].c_str());
		}
	}
#ifndef _DEBUG
	//device->getLogger()->setLogLevel(irr::ELOG_LEVEL::ELL_ERROR);
#endif
	deckManager.LoadLFList();
	if(gameConf.default_lflist >= (int)deckManager._lfList.size() || gameConf.default_lflist < 0)
		gameConf.default_lflist = 0;
	driver = device->getVideoDriver();
	driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, false);
	driver->setTextureCreationFlag(irr::video::ETCF_OPTIMIZED_FOR_QUALITY, true);
	imageManager.SetDevice(device);
	if(!imageManager.Initial()) {
		ErrorLog("Failed to load textures!");
		return false;
	}
	dataManager.IrrFileSystem = device->getFileSystem();
	if(dataManager.LoadDB(GetLocaleDir("cards.cdb"))) {} else
	if(!dataManager.LoadDB("cards.cdb")) {
		std::string errmsg = "Failed to load card database (cards.cdb)! ";
		errmsg.append(dataManager.errmsg);
		ErrorLog(errmsg.c_str());
		return false;
	}
	if(dataManager.LoadStrings(GetLocaleDir("strings.conf"))) {} else
	if(!dataManager.LoadStrings("strings.conf")) {
		ErrorLog("Failed to load strings!");
		return false;
	}
	if(dataManager.LoadServerList(GetLocaleDir("servers.conf"))) {} else
	dataManager.LoadServerList("servers.conf");
	dataManager.LoadDB("specials/special.cdb");
	env = device->getGUIEnvironment();
	numFont = CreateResolvedTTFont(env, gameConf.numfont, 16);
	if(!numFont) {
		const char* numFontPaths[] = {
			"./fonts/numFont.ttf",
			"./fonts/numFont.ttc",
			"./fonts/numFont.otf",
			"C:/Windows/Fonts/arialbd.ttf",
			"/usr/share/fonts/truetype/DroidSansFallbackFull.ttf",
			"/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",
			"/usr/share/fonts/google-noto-cjk/NotoSansCJK-Bold.ttc",
			"/usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc",
			"/System/Library/Fonts/SFNSTextCondensed-Bold.otf",
			"/System/Library/Fonts/SFNS.ttf",
		};
		for(auto path : numFontPaths) {
			BufferIO::CopyString(path, gameConf.numfont);
			numFont = CreateResolvedTTFont(env, gameConf.numfont, 16);
			if(numFont)
				break;
		}
	}
	textFont = nullptr;
	regularFontPath[0] = 0;
	mediumFontPath[0] = 0;
	if(gameConf.modern_ui) {
		textFont = CreateResolvedTTFont(env, "./fonts/MiSans-Medium.ttf", gameConf.textfontsize);
		if(textFont) {
			BufferIO::CopyString("./fonts/MiSans-Medium.ttf", mediumFontPath);
			BufferIO::CopyString("./fonts/MiSans-Medium.ttf", gameConf.textfont);
			BufferIO::CopyString("./fonts/MiSans-Medium.ttf", gameConf.numfont);
			if(numFont)
				numFont->drop();
			numFont = CreateResolvedTTFont(env, gameConf.numfont, 16);
		}
	}
	if(!textFont)
		textFont = CreateResolvedTTFont(env, gameConf.textfont, gameConf.textfontsize);
	if(!textFont) {
		const char* textFontPaths[] = {
			"./fonts/textFont.ttf",
			"./fonts/textFont.ttc",
			"./fonts/textFont.otf",
			"C:/Windows/Fonts/msyh.ttc",
			"C:/Windows/Fonts/msyh.ttf",
			"C:/Windows/Fonts/simsun.ttc",
			"C:/Windows/Fonts/YuGothM.ttc",
			"C:/Windows/Fonts/meiryo.ttc",
			"C:/Windows/Fonts/msgothic.ttc",
			"/usr/share/fonts/truetype/DroidSansFallbackFull.ttf",
			"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
			"/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
			"/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
			"/System/Library/Fonts/PingFang.ttc",
			"/System/Library/Fonts/STHeiti Medium.ttc",
		};
		for(auto path : textFontPaths) {
			BufferIO::CopyString(path, gameConf.textfont);
			textFont = CreateResolvedTTFont(env, gameConf.textfont, gameConf.textfontsize);
			if(textFont)
				break;
		}
	}
	if(!numFont || !textFont) {
		wchar_t fpath[1024]{};
		FileSystem::TraversalDir(L"./fonts", [&fpath](const wchar_t* name, bool isdir) {
			if(!isdir && (IsExtension(name, L".ttf") || IsExtension(name, L".ttc") || IsExtension(name, L".otf"))) {
				myswprintf(fpath, L"./fonts/%ls", name);
			}
		});
		if(fpath[0] == 0) {
			ErrorLog("No fonts found! Please place appropriate font file in the fonts directory, or edit system.conf manually.");
			return false;
		}
		if(!numFont) {
			BufferIO::EncodeUTF8(fpath, gameConf.numfont);
			numFont = CreateResolvedTTFont(env, gameConf.numfont, 16);
		}
		if(!textFont) {
			BufferIO::EncodeUTF8(fpath, gameConf.textfont);
			textFont = CreateResolvedTTFont(env, gameConf.textfont, gameConf.textfontsize);
		}
	}
	if(!numFont || !textFont) {
		ErrorLog("Failed to load font(s)!");
		return false;
	}
	if(mediumFontPath[0] == 0)
		BufferIO::CopyString(gameConf.textfont, mediumFontPath);
	adFont = CreateResolvedTTFont(env, gameConf.numfont, 12);
	lpcFont = CreateResolvedTTFont(env, gameConf.numfont, gameConf.modern_ui ? 26 : 48);
	float initScale = gameConf.window_height / 640.0f;
	irr::u32 initTitleSize = std::max<irr::u32>(12, static_cast<irr::u32>(gameConf.textfontsize * initScale * 0.92f + 0.5f));
	irr::u32 initGuiSize = std::max<irr::u32>(12, static_cast<irr::u32>(gameConf.textfontsize * initScale * 0.82f + 0.5f));
	if(gameConf.modern_ui) {
		guiFont = CreateResolvedTTFont(env, "./fonts/MiSans-Regular.ttf", initGuiSize);
		if(guiFont)
			BufferIO::CopyString("./fonts/MiSans-Regular.ttf", regularFontPath);
	}
	if(!guiFont) {
		BufferIO::CopyString(mediumFontPath, regularFontPath);
		guiFont = CreateResolvedTTFont(env, regularFontPath, initGuiSize);
	}
	titleFont = CreateResolvedTTFont(env, mediumFontPath, initTitleSize);
	smgr = device->getSceneManager();
	device->setWindowCaption(L"YGOPro-HTmod");
	device->setResizable(false);
#ifdef _WIN32
	irr::video::SExposedVideoData exposedData = driver->getExposedVideoData();
	if(gameConf.use_d3d)
		hWnd = reinterpret_cast<HWND>(exposedData.D3D9.HWnd);
	else
		hWnd = reinterpret_cast<HWND>(exposedData.OpenGLWin32.HWnd);
	{
		int scrW = GetSystemMetrics(SM_CXSCREEN);
		int scrH = GetSystemMetrics(SM_CYSCREEN);
		if(gameConf.window_width >= scrW && gameConf.window_height >= scrH) {
			// HTmod: 高度 +1 像素落在屏幕底边外，绕过 OpenGL 隐式独占全屏，防止重启后吞掉鼠标指针
			SetWindowLongPtr(hWnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
			SetWindowPos(hWnd, HWND_TOP, 0, 0, scrW, scrH + 1, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
			driver->OnResize(irr::core::dimension2d<irr::u32>(scrW, scrH + 1));
			if(device->getCursorControl())
				device->getCursorControl()->setVisible(true);
		} else {
			RECT rc = { 0, 0, gameConf.window_width, gameConf.window_height };
			DWORD style = static_cast<DWORD>(GetWindowLongPtr(hWnd, GWL_STYLE));
			DWORD exStyle = static_cast<DWORD>(GetWindowLongPtr(hWnd, GWL_EXSTYLE));
			AdjustWindowRectEx(&rc, style, FALSE, exStyle);
			int winW = rc.right - rc.left;
			int winH = rc.bottom - rc.top;
			int posX = (scrW - winW) / 2;
			int posY = (scrH - winH) / 2;
			if(posX < 0) posX = 0;
			if(posY < 0) posY = 0;
			SetWindowPos(hWnd, nullptr, posX, posY, winW, winH, SWP_NOZORDER | SWP_FRAMECHANGED);
			RECT clientRc{};
			if(GetClientRect(hWnd, &clientRc) && clientRc.right > 0 && clientRc.bottom > 0) {
				const irr::u32 clientW = static_cast<irr::u32>(clientRc.right);
				const irr::u32 clientH = static_cast<irr::u32>(clientRc.bottom);
				const auto screenSize = driver->getScreenSize();
				if(clientW != screenSize.Width || clientH != screenSize.Height)
					driver->OnResize(irr::core::dimension2d<irr::u32>(clientW, clientH));
			}
		}
	}
#endif
	SetWindowsIcon();
	//main menu
	wchar_t strbuf[256];
	myswprintf(strbuf, L"YGOPro-HTmod %X.0%X.%X", (PRO_VERSION & 0xf000U) >> 12, (PRO_VERSION & 0x0ff0U) >> 4, PRO_VERSION & 0x000fU);
	wMainMenu = env->addWindow(irr::core::rect<irr::s32>(370, 200, 650, 415), false, strbuf);
	wMainMenu->getCloseButton()->setVisible(false);
	btnLanMode = env->addButton(irr::core::rect<irr::s32>(10, 30, 270, 60), wMainMenu, BUTTON_LAN_MODE, dataManager.GetSysString(1200));
	btnSingleMode = env->addButton(irr::core::rect<irr::s32>(10, 65, 270, 95), wMainMenu, BUTTON_SINGLE_MODE, dataManager.GetSysString(1201));
	btnReplayMode = env->addButton(irr::core::rect<irr::s32>(10, 100, 270, 130), wMainMenu, BUTTON_REPLAY_MODE, dataManager.GetSysString(1202));
//	btnTestMode = env->addButton(irr::core::rect<irr::s32>(10, 135, 270, 165), wMainMenu, BUTTON_TEST_MODE, dataManager.GetSysString(1203));
	btnDeckEdit = env->addButton(irr::core::rect<irr::s32>(10, 135, 270, 165), wMainMenu, BUTTON_DECK_EDIT, dataManager.GetSysString(1204));
	btnModeExit = env->addButton(irr::core::rect<irr::s32>(10, 170, 270, 200), wMainMenu, BUTTON_MODE_EXIT, dataManager.GetSysString(1210));
	//lan mode
	wLanWindow = env->addWindow(irr::core::rect<irr::s32>(220, 100, 800, 520), false, dataManager.GetSysString(1200));
	wLanWindow->getCloseButton()->setVisible(false);
	wLanWindow->setVisible(false);
	env->addStaticText(dataManager.GetSysString(1220), irr::core::rect<irr::s32>(10, 30, 220, 50), false, false, wLanWindow);
	ebNickName = env->addEditBox(gameConf.nickname, irr::core::rect<irr::s32>(110, 25, 450, 50), true, wLanWindow);
	ebNickName->setTextAlignment(irr::gui::EGUIA_UPPERLEFT, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebNickName);
	lstHostList = env->addListBox(irr::core::rect<irr::s32>(10, 60, 570, 320), wLanWindow, LISTBOX_LAN_HOST, true);
	lstHostList->setItemHeight(18);
	btnLanRefresh = env->addButton(irr::core::rect<irr::s32>(150, 325, 250, 350), wLanWindow, BUTTON_LAN_REFRESH, dataManager.GetSysString(1217));
	btnServerList = env->addButton(irr::core::rect<irr::s32>(280, 325, 380, 350), wLanWindow, BUTTON_SERVER_LIST, L"常用服务器");
	env->addStaticText(dataManager.GetSysString(1221), irr::core::rect<irr::s32>(10, 360, 220, 380), false, false, wLanWindow);
	ebJoinHost = env->addEditBox(gameConf.lasthost, irr::core::rect<irr::s32>(110, 355, 420, 380), true, wLanWindow);
	ebJoinHost->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebJoinHost);
	env->addStaticText(dataManager.GetSysString(1222), irr::core::rect<irr::s32>(10, 390, 220, 410), false, false, wLanWindow);
	ebJoinPass = env->addEditBox(gameConf.roompass, irr::core::rect<irr::s32>(110, 385, 420, 410), true, wLanWindow);
	ebJoinPass->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebJoinPass);
	btnJoinHost = env->addButton(irr::core::rect<irr::s32>(460, 355, 570, 380), wLanWindow, BUTTON_JOIN_HOST, dataManager.GetSysString(1223));
	btnJoinCancel = env->addButton(irr::core::rect<irr::s32>(460, 385, 570, 410), wLanWindow, BUTTON_JOIN_CANCEL, dataManager.GetSysString(1212));
	btnCreateHost = env->addButton(irr::core::rect<irr::s32>(460, 25, 570, 50), wLanWindow, BUTTON_CREATE_HOST, dataManager.GetSysString(1224));
	//create host
	wCreateHost = env->addWindow(irr::core::rect<irr::s32>(320, 100, 700, 520), false, dataManager.GetSysString(1224));
	wCreateHost->getCloseButton()->setVisible(false);
	wCreateHost->setVisible(false);
	env->addStaticText(dataManager.GetSysString(1226), irr::core::rect<irr::s32>(20, 30, 220, 50), false, false, wCreateHost);
	cbHostLFlist = env->addComboBox(irr::core::rect<irr::s32>(140, 25, 300, 50), wCreateHost);
	env->addStaticText(dataManager.GetSysString(1225), irr::core::rect<irr::s32>(20, 60, 220, 80), false, false, wCreateHost);
	cbRule = env->addComboBox(irr::core::rect<irr::s32>(140, 55, 300, 80), wCreateHost);
	cbRule->setMaxSelectionRows(10);
	cbRule->addItem(dataManager.GetSysString(1481));
	cbRule->addItem(dataManager.GetSysString(1482));
	cbRule->addItem(dataManager.GetSysString(1483));
	cbRule->addItem(dataManager.GetSysString(1484));
	cbRule->addItem(dataManager.GetSysString(1485));
	cbRule->addItem(dataManager.GetSysString(1486));
	switch(gameConf.defaultOT) {
	case 1:
		cbRule->setSelected(0);
		break;
	case 2:
		cbRule->setSelected(1);
		break;
	case 4:
		cbRule->setSelected(3);
		break;
	case 8:
		cbRule->setSelected(2);
		break;
	default:
		cbRule->setSelected(5);
		break;
	}	
	env->addStaticText(dataManager.GetSysString(1227), irr::core::rect<irr::s32>(20, 90, 220, 110), false, false, wCreateHost);
	cbMatchMode = env->addComboBox(irr::core::rect<irr::s32>(140, 85, 300, 110), wCreateHost);
	cbMatchMode->addItem(dataManager.GetSysString(1244));
	cbMatchMode->addItem(dataManager.GetSysString(1245));
	cbMatchMode->addItem(dataManager.GetSysString(1246));
	env->addStaticText(dataManager.GetSysString(1237), irr::core::rect<irr::s32>(20, 120, 320, 140), false, false, wCreateHost);
	myswprintf(strbuf, L"%d", 180);
	ebTimeLimit = env->addEditBox(strbuf, irr::core::rect<irr::s32>(140, 115, 220, 140), true, wCreateHost);
	ebTimeLimit->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebTimeLimit);
	env->addStaticText(dataManager.GetSysString(1228), irr::core::rect<irr::s32>(20, 150, 320, 170), false, false, wCreateHost);
	env->addStaticText(dataManager.GetSysString(1236), irr::core::rect<irr::s32>(20, 180, 220, 200), false, false, wCreateHost);
	cbDuelRule = env->addComboBox(irr::core::rect<irr::s32>(140, 175, 300, 200), wCreateHost);
	cbDuelRule->addItem(dataManager.GetSysString(1260));
	cbDuelRule->addItem(dataManager.GetSysString(1261));
	cbDuelRule->addItem(dataManager.GetSysString(1262));
	cbDuelRule->addItem(dataManager.GetSysString(1263));
	cbDuelRule->addItem(dataManager.GetSysString(1264));
	cbDuelRule->setSelected(gameConf.default_rule - 1);
	chkNoCheckDeck = env->addCheckBox(false, irr::core::rect<irr::s32>(20, 210, 170, 230), wCreateHost, -1, dataManager.GetSysString(1229));
	chkNoShuffleDeck = env->addCheckBox(false, irr::core::rect<irr::s32>(180, 210, 360, 230), wCreateHost, -1, dataManager.GetSysString(1230));
	env->addStaticText(dataManager.GetSysString(1231), irr::core::rect<irr::s32>(20, 240, 320, 260), false, false, wCreateHost);
	myswprintf(strbuf, L"%d", 8000);
	ebStartLP = env->addEditBox(strbuf, irr::core::rect<irr::s32>(140, 235, 220, 260), true, wCreateHost);
	ebStartLP->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebStartLP);
	env->addStaticText(dataManager.GetSysString(1232), irr::core::rect<irr::s32>(20, 270, 320, 290), false, false, wCreateHost);
	myswprintf(strbuf, L"%d", 5);
	ebStartHand = env->addEditBox(strbuf, irr::core::rect<irr::s32>(140, 265, 220, 290), true, wCreateHost);
	ebStartHand->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebStartHand);
	env->addStaticText(dataManager.GetSysString(1233), irr::core::rect<irr::s32>(20, 300, 320, 320), false, false, wCreateHost);
	myswprintf(strbuf, L"%d", 1);
	ebDrawCount = env->addEditBox(strbuf, irr::core::rect<irr::s32>(140, 295, 220, 320), true, wCreateHost);
	ebDrawCount->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebDrawCount);
	env->addStaticText(dataManager.GetSysString(1234), irr::core::rect<irr::s32>(10, 360, 220, 380), false, false, wCreateHost);
	ebServerName = env->addEditBox(gameConf.gamename, irr::core::rect<irr::s32>(110, 355, 250, 380), true, wCreateHost);
	ebServerName->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebServerName);
	env->addStaticText(dataManager.GetSysString(1235), irr::core::rect<irr::s32>(10, 390, 220, 410), false, false, wCreateHost);
	ebServerPass = env->addEditBox(L"", irr::core::rect<irr::s32>(110, 385, 250, 410), true, wCreateHost);
	ebServerPass->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebServerPass);
	btnHostConfirm = env->addButton(irr::core::rect<irr::s32>(260, 355, 370, 380), wCreateHost, BUTTON_HOST_CONFIRM, dataManager.GetSysString(1211));
	btnHostCancel = env->addButton(irr::core::rect<irr::s32>(260, 385, 370, 410), wCreateHost, BUTTON_HOST_CANCEL, dataManager.GetSysString(1212));
	//host(single)
	wHostPrepare = env->addWindow(irr::core::rect<irr::s32>(270, 120, 750, 440), false, dataManager.GetSysString(1250));
	wHostPrepare->getCloseButton()->setVisible(false);
	wHostPrepare->setVisible(false);
	btnHostPrepDuelist = env->addButton(irr::core::rect<irr::s32>(10, 30, 110, 55), wHostPrepare, BUTTON_HP_DUELIST, dataManager.GetSysString(1251));
	for(int i = 0; i < 2; ++i) {
		stHostPrepDuelist[i] = env->addStaticText(L"", irr::core::rect<irr::s32>(40, 65 + i * 25, 240, 85 + i * 25), true, false, wHostPrepare);
		btnHostPrepKick[i] = env->addButton(irr::core::rect<irr::s32>(10, 65 + i * 25, 30, 85 + i * 25), wHostPrepare, BUTTON_HP_KICK, L"X");
		chkHostPrepReady[i] = env->addCheckBox(false, irr::core::rect<irr::s32>(250, 65 + i * 25, 270, 85 + i * 25), wHostPrepare, CHECKBOX_HP_READY, L"");
		chkHostPrepReady[i]->setEnabled(false);
	}
	for(int i = 2; i < 4; ++i) {
		stHostPrepDuelist[i] = env->addStaticText(L"", irr::core::rect<irr::s32>(40, 75 + i * 25, 240, 95 + i * 25), true, false, wHostPrepare);
		btnHostPrepKick[i] = env->addButton(irr::core::rect<irr::s32>(10, 75 + i * 25, 30, 95 + i * 25), wHostPrepare, BUTTON_HP_KICK, L"X");
		chkHostPrepReady[i] = env->addCheckBox(false, irr::core::rect<irr::s32>(250, 75 + i * 25, 270, 95 + i * 25), wHostPrepare, CHECKBOX_HP_READY, L"");
		chkHostPrepReady[i]->setEnabled(false);
	}
	btnHostPrepOB = env->addButton(irr::core::rect<irr::s32>(10, 180, 110, 205), wHostPrepare, BUTTON_HP_OBSERVER, dataManager.GetSysString(1252));
	myswprintf(strbuf, L"%ls%d", dataManager.GetSysString(1253), 0);
	stHostPrepOB = env->addStaticText(strbuf, irr::core::rect<irr::s32>(10, 285, 270, 305), false, false, wHostPrepare);
	stHostPrepRule = env->addStaticText(L"", irr::core::rect<irr::s32>(280, 30, 460, 230), false, true, wHostPrepare);
	env->addStaticText(dataManager.GetSysString(1254), irr::core::rect<irr::s32>(10, 210, 110, 230), false, false, wHostPrepare);
	cbCategorySelect = env->addComboBox(irr::core::rect<irr::s32>(10, 230, 138, 255), wHostPrepare, COMBOBOX_HP_CATEGORY);
	cbCategorySelect->setMaxSelectionRows(10);
	cbDeckSelect = env->addComboBox(irr::core::rect<irr::s32>(142, 230, 340, 255), wHostPrepare);
	cbDeckSelect->setMaxSelectionRows(10);
	btnHostPrepReady = env->addButton(irr::core::rect<irr::s32>(170, 180, 270, 205), wHostPrepare, BUTTON_HP_READY, dataManager.GetSysString(1218));
	btnHostPrepNotReady = env->addButton(irr::core::rect<irr::s32>(170, 180, 270, 205), wHostPrepare, BUTTON_HP_NOTREADY, dataManager.GetSysString(1219));
	btnHostPrepNotReady->setVisible(false);
	btnHostPrepStart = env->addButton(irr::core::rect<irr::s32>(230, 280, 340, 305), wHostPrepare, BUTTON_HP_START, dataManager.GetSysString(1215));
	btnHostPrepCancel = env->addButton(irr::core::rect<irr::s32>(350, 280, 460, 305), wHostPrepare, BUTTON_HP_CANCEL, dataManager.GetSysString(1210));
	//server list
	wServerList = env->addWindow(irr::core::rect<irr::s32>(25, 80, 325, 400), false, L"服务器列表");
	wServerList->getCloseButton()->setVisible(false);
	wServerList->setVisible(false);
	wServerList->setDraggable(true);
	lstServerList = env->addListBox(irr::core::rect<irr::s32>(10, 28, 290, 270), wServerList, LISTBOX_SERVER_LIST, true);
	lstServerList->setItemHeight(18);
	RefreshServerList();
	btnServerReturn = env->addButton(irr::core::rect<irr::s32>(100, 280, 200, 310), wServerList, BUTTON_SERVER_RETURN, dataManager.GetSysString(1210));
	//img
	wCardImg = env->addStaticText(L"", irr::core::rect<irr::s32>(1, 1, 1 + CARD_IMG_WIDTH + 20, 1 + CARD_IMG_HEIGHT + 18), true, false, 0, -1, true);
	if(!gameConf.modern_ui)
		wCardImg->setBackgroundColor(0xc0c0c0c0);
	wCardImg->setVisible(false);
	imgCard = env->addImage(irr::core::rect<irr::s32>(10, 9, 10 + CARD_IMG_WIDTH, 9 + CARD_IMG_HEIGHT), wCardImg);
	showingcode = 0;
	imgCard->setScaleImage(true);
	imgCard->setUseAlphaChannel(true);
	//phase
	wPhase = env->addStaticText(L"", irr::core::rect<irr::s32>(493, 287, 829, 311));
	wPhase->setVisible(false);
	btnPhaseStatus = env->addButton(irr::core::rect<irr::s32>(0, 0, 54, 24), wPhase, BUTTON_PHASE, L"");
	btnPhaseStatus->setIsPushButton(true);
	btnPhaseStatus->setPressed(true);
	btnPhaseStatus->setVisible(false);
	btnBP = env->addButton(irr::core::rect<irr::s32>(140, 0, 194, 24), wPhase, BUTTON_BP, L"\xff22\xff30");
	btnBP->setVisible(false);
	btnM2 = env->addButton(irr::core::rect<irr::s32>(140, 0, 194, 24), wPhase, BUTTON_M2, L"\xff2d\xff12");
	btnM2->setVisible(false);
	btnEP = env->addButton(irr::core::rect<irr::s32>(280, 0, 334, 24), wPhase, BUTTON_EP, L"\xff25\xff30");
	btnEP->setVisible(false);
	//tab
	wInfos = env->addTabControl(irr::core::rect<irr::s32>(1, 275, 301, 639), 0, true);
	wInfos->setTabExtraWidth(16);
	wInfos->setVisible(false);
	//info
	irr::gui::IGUITab* tabInfo = wInfos->addTab(dataManager.GetSysString(1270));
	stName = env->addStaticText(L"", irr::core::rect<irr::s32>(10, 10, 287, 32), true, false, tabInfo, -1, false);
	stName->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	stInfo = env->addStaticText(L"", irr::core::rect<irr::s32>(15, 37, 296, 60), false, true, tabInfo, -1, false);
	stInfo->setOverrideColor(irr::video::SColor(255, 0, 0, 255));
	stDataInfo = env->addStaticText(L"", irr::core::rect<irr::s32>(15, 60, 296, 83), false, true, tabInfo, -1, false);
	stDataInfo->setOverrideColor(irr::video::SColor(255, 0, 0, 255));
	stSetName = env->addStaticText(L"", irr::core::rect<irr::s32>(15, 83, 296, 106), false, true, tabInfo, -1, false);
	stSetName->setOverrideColor(irr::video::SColor(255, 0, 0, 255));
	stText = env->addStaticText(L"", irr::core::rect<irr::s32>(15, 106, 287, 324), false, true, tabInfo, -1, false);
	scrCardText = env->addScrollBar(false, irr::core::rect<irr::s32>(267, 106, 287, 324), tabInfo, SCROLL_CARDTEXT);
	scrCardText->setLargeStep(1);
	scrCardText->setSmallStep(1);
	scrCardText->setVisible(false);
	btnSetcodeDrawer = env->addButton(irr::core::rect<irr::s32>(240, 83, 296, 106), tabInfo, BUTTON_SETCODE_DRAWER, L"系列");
	btnSetcodeDrawer->setVisible(false);
	wDuelCardInfo = env->addStaticText(L"", irr::core::rect<irr::s32>(0, 0, 100, 100), false, false, 0, -1, false);
	wDuelCardInfo->setVisible(false);
	if(auto* root = wDuelCardInfo->getParent())
		root->sendToBack(wDuelCardInfo);
	//log
	irr::gui::IGUITab* tabLog = wInfos->addTab(dataManager.GetSysString(1271));
	lstLog = env->addListBox(irr::core::rect<irr::s32>(10, 10, 290, 290), tabLog, LISTBOX_LOG, false);
	lstLog->setItemHeight(18);
	btnClearLog = env->addButton(irr::core::rect<irr::s32>(160, 300, 260, 325), tabLog, BUTTON_CLEAR_LOG, dataManager.GetSysString(1272));
	//helper
	irr::gui::IGUITab* _tabHelper = wInfos->addTab(dataManager.GetSysString(1298));
	_tabHelper->setRelativePosition(irr::core::recti(16, 49, 299, 362));
	tabHelper = env->addWindow(irr::core::recti(0, 0, 250, 300), false, L"", _tabHelper);
	tabHelper->setDrawTitlebar(false);
	tabHelper->getCloseButton()->setVisible(false);
	tabHelper->setDrawBackground(false);
	tabHelper->setDraggable(false);
	scrTabHelper = env->addScrollBar(false, irr::core::rect<irr::s32>(252, 0, 272, 300), _tabHelper, SCROLL_TAB_HELPER);
	scrTabHelper->setLargeStep(1);
	scrTabHelper->setSmallStep(1);
	scrTabHelper->setVisible(false);
	int posX = 0;
	int posY = 0;
	int chkBoxLabelWidth = 520;
	chkMAutoPos = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, -1, dataManager.GetSysString(1274));
	chkMAutoPos->setChecked(gameConf.chkMAutoPos != 0);
	posY += 30;
	chkSTAutoPos = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, -1, dataManager.GetSysString(1278));
	chkSTAutoPos->setChecked(gameConf.chkSTAutoPos != 0);
	posY += 30;
	chkRandomPos = env->addCheckBox(false, irr::core::rect<irr::s32>(posX + 20, posY, posX + 20 + chkBoxLabelWidth, posY + 25), tabHelper, -1, dataManager.GetSysString(1275));
	chkRandomPos->setChecked(gameConf.chkRandomPos != 0);
	posY += 30;
	chkAutoChain = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, -1, dataManager.GetSysString(1276));
	chkAutoChain->setChecked(gameConf.chkAutoChain != 0);
	posY += 30;
	chkWaitChain = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, -1, dataManager.GetSysString(1277));
	chkWaitChain->setChecked(gameConf.chkWaitChain != 0);
	posY += 30;
	chkDefaultShowChain = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, -1, dataManager.GetSysString(1354));
	chkDefaultShowChain->setChecked(gameConf.chkDefaultShowChain != 0);
	posY += 30;
	chkQuickAnimation = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, CHECKBOX_QUICK_ANIMATION, dataManager.GetSysString(1299));
	chkQuickAnimation->setChecked(gameConf.quick_animation != 0);
	posY += 30;
	chkDrawSingleChain = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, CHECKBOX_DRAW_SINGLE_CHAIN, dataManager.GetSysString(1287));
	chkDrawSingleChain->setChecked(gameConf.draw_single_chain != 0);
	posY += 30;
	chkAskMSet = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, CHECKBOX_ASK_MSET, L"盖放怪兽时再次确认");
	chkAskMSet->setChecked(gameConf.ask_mset != 0);
	posY += 30;
	chkAutoSaveReplay = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, -1, dataManager.GetSysString(1366));
	chkAutoSaveReplay->setChecked(gameConf.auto_save_replay != 0);
	elmTabHelperLast = chkAutoSaveReplay;
	//system
	irr::gui::IGUITab* _tabSystem = wInfos->addTab(dataManager.GetSysString(1273));
	_tabSystem->setRelativePosition(irr::core::recti(16, 49, 299, 362));
	tabSystem = env->addWindow(irr::core::recti(0, 0, 250, 300), false, L"", _tabSystem);
	tabSystem->setDrawTitlebar(false);
	tabSystem->getCloseButton()->setVisible(false);
	tabSystem->setDrawBackground(false);
	tabSystem->setDraggable(false);
	scrTabSystem = env->addScrollBar(false, irr::core::rect<irr::s32>(252, 0, 272, 300), _tabSystem, SCROLL_TAB_SYSTEM);
	scrTabSystem->setLargeStep(1);
	scrTabSystem->setSmallStep(1);
	scrTabSystem->setVisible(false);
	posY = 0;
	chkIgnore1 = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_DISABLE_CHAT, dataManager.GetSysString(1290));
	chkIgnore1->setChecked(gameConf.chkIgnore1 != 0);
	posY += 30;
	chkIgnore2 = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, -1, dataManager.GetSysString(1291));
	chkIgnore2->setChecked(gameConf.chkIgnore2 != 0);
	posY += 30;
	chkHidePlayerName = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_HIDE_PLAYER_NAME, dataManager.GetSysString(1289));
	chkHidePlayerName->setChecked(gameConf.hide_player_name != 0);
	posY += 30;
	chkIgnoreDeckChanges = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, -1, dataManager.GetSysString(1357));
	chkIgnoreDeckChanges->setChecked(gameConf.chkIgnoreDeckChanges != 0);
	posY += 30;
	chkAutoSearch = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_AUTO_SEARCH, dataManager.GetSysString(1358));
	chkAutoSearch->setChecked(gameConf.auto_search_limit >= 0);
	posY += 30;
	chkMultiKeywords = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_MULTI_KEYWORDS, dataManager.GetSysString(1378));
	chkMultiKeywords->setChecked(gameConf.search_multiple_keywords > 0);
	posY += 30;
	chkRegex = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_REGEX, L"使用正则表达式搜索卡片");
	chkRegex->setChecked(gameConf.search_regex > 0);
	posY += 30;
	chkPreferExpansionScript = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_PREFER_EXPANSION, dataManager.GetSysString(1379));
	chkPreferExpansionScript->setChecked(gameConf.prefer_expansion_script != 0);
	posY += 30;
	chkSwapYesNoButton = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_SWAP_YES_NO_BUTTON, dataManager.GetSysString(1388));
	chkSwapYesNoButton->setChecked(gameConf.swap_yes_no_button);
	posY += 30;
	chkResizeSelectWindow = env->addCheckBox(gameConf.resize_select_window, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_RESIZE_SELECT_WINDOW, dataManager.GetSysString(1387));
	posY += 30;
	chkConfirmCardSelect = env->addCheckBox(gameConf.confirm_card_select, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_CONFIRM_CARD_SELECT, L"弹窗选卡二次确认");
	btnWinResizeS = env->addButton(irr::core::rect<irr::s32>(0, 0, 1, 1), tabSystem, BUTTON_WINDOW_RESIZE_S, dataManager.GetSysString(1283));
	btnWinResizeM = env->addButton(irr::core::rect<irr::s32>(0, 0, 1, 1), tabSystem, BUTTON_WINDOW_RESIZE_M, dataManager.GetSysString(1284));
	btnWinResizeL = env->addButton(irr::core::rect<irr::s32>(0, 0, 1, 1), tabSystem, BUTTON_WINDOW_RESIZE_L, dataManager.GetSysString(1285));
	btnWinResizeXL = env->addButton(irr::core::rect<irr::s32>(0, 0, 1, 1), tabSystem, BUTTON_WINDOW_RESIZE_XL, dataManager.GetSysString(1286));
	btnWinResizeS->setVisible(false);
	btnWinResizeM->setVisible(false);
	btnWinResizeL->setVisible(false);
	btnWinResizeXL->setVisible(false);
	posY += 30;
	chkResizePopupMenu = env->addCheckBox(gameConf.resize_popup_menu > 0, irr::core::rect<irr::s32>(posX, posY, posX + 110, posY + 25), tabSystem, CHECKBOX_RESIZE_POPUP_MENU, dataManager.GetSysString(1386));
	scrResizePopupMenu = env->addScrollBar(true, irr::core::rect<irr::s32>(posX + 115, posY + 4, posX + 250, posY + 21), tabSystem, SCROLL_RESIZE_POPUP_MENU);
	scrResizePopupMenu->setMax(5);
	scrResizePopupMenu->setMin(1);
	scrResizePopupMenu->setPos(gameConf.resize_popup_menu > 0 ? gameConf.resize_popup_menu : 3);
	scrResizePopupMenu->setLargeStep(1);
	scrResizePopupMenu->setSmallStep(1);
	posY += 30;
	chkLFlist = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + 110, posY + 25), tabSystem, CHECKBOX_LFLIST, dataManager.GetSysString(1288));
	chkLFlist->setChecked(gameConf.use_lflist);
	cbLFlist = env->addComboBox(irr::core::rect<irr::s32>(posX + 115, posY, posX + 250, posY + 25), tabSystem, COMBOBOX_LFLIST);
	cbLFlist->setMaxSelectionRows(6);
	RefreshLFList();
	posY += 30;
	chkEnableSound = env->addCheckBox(gameConf.enable_sound, irr::core::rect<irr::s32>(posX, posY, posX + 120, posY + 25), tabSystem, CHECKBOX_ENABLE_SOUND, dataManager.GetSysString(1279));
	chkEnableSound->setChecked(gameConf.enable_sound);
	scrSoundVolume = env->addScrollBar(true, irr::core::rect<irr::s32>(posX + 115, posY + 4, posX + 250, posY + 21), tabSystem, SCROLL_VOLUME);
	scrSoundVolume->setMax(100);
	scrSoundVolume->setMin(0);
	scrSoundVolume->setPos(gameConf.sound_volume);
	scrSoundVolume->setLargeStep(1);
	scrSoundVolume->setSmallStep(1);
	posY += 30;
	chkEnableMusic = env->addCheckBox(gameConf.enable_music, irr::core::rect<irr::s32>(posX, posY, posX + 120, posY + 25), tabSystem, CHECKBOX_ENABLE_MUSIC, dataManager.GetSysString(1280));
	chkEnableMusic->setChecked(gameConf.enable_music);
	scrMusicVolume = env->addScrollBar(true, irr::core::rect<irr::s32>(posX + 115, posY + 4, posX + 250, posY + 21), tabSystem, SCROLL_VOLUME);
	scrMusicVolume->setMax(100);
	scrMusicVolume->setMin(0);
	scrMusicVolume->setPos(gameConf.music_volume);
	scrMusicVolume->setLargeStep(1);
	scrMusicVolume->setSmallStep(1);
	posY += 30;
	chkMusicMode = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, -1, dataManager.GetSysString(1281));
	chkMusicMode->setChecked(gameConf.music_mode != 0);
	posY += 30;
	chkEnablePScale = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, -1, L"显示灵摆刻度");
	chkEnablePScale->setChecked(gameConf.chkEnablePScale != 0);
	posY += 30;
	env->addStaticText(L"场地不透明度", irr::core::rect<irr::s32>(posX + 23, posY + 3, posX + 148, posY + 28), false, false, tabSystem);
	scrFieldAlpha = env->addScrollBar(true, irr::core::rect<irr::s32>(posX + 150, posY + 4, posX + 250, posY + 21), tabSystem, SCROLL_FIELD_ALPHA);
	scrFieldAlpha->setMax(100);
	scrFieldAlpha->setMin(0);
	scrFieldAlpha->setPos(gameConf.field_spell_alpha);
	scrFieldAlpha->setLargeStep(5);
	scrFieldAlpha->setSmallStep(1);
	posY += 30;
	env->addStaticText(L"语言", irr::core::rect<irr::s32>(posX + 23, posY + 3, posX + 160, posY + 28), false, false, tabSystem);
	cbLocale = env->addComboBox(irr::core::rect<irr::s32>(posX + 150, posY + 4, posX + 250, posY + 21), tabSystem, COMBOBOX_LOCALE);
	RefreshLocales();
	posY += 30;
	env->addStaticText(L"皮肤", irr::core::rect<irr::s32>(posX + 23, posY + 3, posX + 160, posY + 28), false, false, tabSystem);
	cbSkin = env->addComboBox(irr::core::rect<irr::s32>(posX + 150, posY + 4, posX + 250, posY + 21), tabSystem, COMBOBOX_SKIN);
	cbSkin->setMaxSelectionRows(8);
	RefreshSkins();
	posY += 30;
	env->addStaticText(L"分辨率", irr::core::rect<irr::s32>(posX + 23, posY + 3, posX + 160, posY + 28), false, false, tabSystem);
	cbResolution = env->addComboBox(irr::core::rect<irr::s32>(posX + 150, posY + 4, posX + 250, posY + 21), tabSystem, COMBOBOX_RESOLUTION);
	cbResolution->addItem(L"1280x720", 720);
	cbResolution->addItem(L"1600x900", 900);
	cbResolution->addItem(L"1920x1080", 1080);
	cbResolution->addItem(L"2560x1440", 1440);
	cbResolution->setMaxSelectionRows(4);
	{
		int resIdx = 0;
		if(gameConf.resolution_preset == 900) resIdx = 1;
		else if(gameConf.resolution_preset == 1080) resIdx = 2;
		else if(gameConf.resolution_preset == 1440) resIdx = 3;
		cbResolution->setSelected(resIdx);
	}
	posY += 30;
	env->addStaticText(L"抗锯齿(需重启)", irr::core::rect<irr::s32>(posX + 23, posY + 3, posX + 148, posY + 28), false, false, tabSystem);
	cbAntialias = env->addComboBox(irr::core::rect<irr::s32>(posX + 150, posY + 4, posX + 250, posY + 21), tabSystem, COMBOBOX_ANTIALIAS);
	cbAntialias->addItem(L"关闭", 0);
	cbAntialias->addItem(L"2x", 2);
	cbAntialias->addItem(L"4x(推荐)", 4);
	cbAntialias->addItem(L"8x", 8);
	cbAntialias->setMaxSelectionRows(4);
	{
		int aaIdx = 2;
		if(gameConf.antialias == 0) aaIdx = 0;
		else if(gameConf.antialias <= 2) aaIdx = 1;
		else if(gameConf.antialias <= 4) aaIdx = 2;
		else aaIdx = 3;
		cbAntialias->setSelected(aaIdx);
	}
	elmTabSystemLast = cbAntialias;
	//
	wHand = env->addWindow(irr::core::rect<irr::s32>(500, 450, 825, 605), false, L"");
	wHand->getCloseButton()->setVisible(false);
	wHand->setDraggable(false);
	wHand->setDrawTitlebar(false);
	wHand->setVisible(false);
	for(int i = 0; i < 3; ++i) {
		btnHand[i] = env->addButton(irr::core::rect<irr::s32>(10 + 105 * i, 10, 105 + 105 * i, 144), wHand, BUTTON_HAND1 + i, L"");
		btnHand[i]->setImage(imageManager.tHand[i]);
		btnHand[i]->setScaleImage(true);
		btnHand[i]->setUseAlphaChannel(true);
	}
	LayoutHandSelectWindow();
	//
	if(gameConf.modern_ui) {
		wFTSelect = env->addWindow(irr::core::rect<irr::s32>(529, 254, 797, 346), false, L"请选择先攻或后攻");
		wFTSelect->getCloseButton()->setVisible(false);
		wFTSelect->setVisible(false);
		btnFirst = env->addButton(irr::core::rect<irr::s32>(14, 38, 128, 76), wFTSelect, BUTTON_FIRST, dataManager.GetSysString(100));
		btnSecond = env->addButton(irr::core::rect<irr::s32>(140, 38, 254, 76), wFTSelect, BUTTON_SECOND, dataManager.GetSysString(101));
		//message
		wMessage = env->addWindow(irr::core::rect<irr::s32>(495, 217, 831, 343), false, dataManager.GetSysString(1216));
		wMessage->getCloseButton()->setVisible(false);
		wMessage->setVisible(false);
		stMessage = env->addStaticText(L"", irr::core::rect<irr::s32>(16, 34, 320, 86), false, true, wMessage, -1, false);
		stMessage->setTextAlignment(irr::gui::EGUIA_UPPERLEFT, irr::gui::EGUIA_CENTER);
		btnMsgOK = env->addButton(irr::core::rect<irr::s32>(122, 92, 214, 116), wMessage, BUTTON_MSG_OK, dataManager.GetSysString(1211));
		//auto fade message
		wACMessage = env->addWindow(irr::core::rect<irr::s32>(503, 246, 823, 290), false, L"");
		wACMessage->getCloseButton()->setVisible(false);
		wACMessage->setVisible(false);
		wACMessage->setDrawBackground(false);
		stACMessage = env->addStaticText(L"", irr::core::rect<irr::s32>(0, 0, 320, 44), true, true, wACMessage, -1, false);
		stACMessage->enableOverrideColor(true);
		stACMessage->setOverrideColor(irr::video::SColor(255, 241, 245, 249));
		stACMessage->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
		//yes/no
		wQuery = env->addWindow(irr::core::rect<irr::s32>(495, 214, 831, 346), false, dataManager.GetSysString(560));
		wQuery->getCloseButton()->setVisible(false);
		wQuery->setVisible(false);
		stQMessage = env->addStaticText(L"", irr::core::rect<irr::s32>(16, 34, 320, 92), false, true, wQuery, -1, false);
		stQMessage->setTextAlignment(irr::gui::EGUIA_UPPERLEFT, irr::gui::EGUIA_CENTER);
		btnYes = env->addButton(irr::core::rect<irr::s32>(74, 98, 158, 122), wQuery, BUTTON_YES, dataManager.GetSysString(1213));
		btnNo = env->addButton(irr::core::rect<irr::s32>(178, 98, 262, 122), wQuery, BUTTON_NO, dataManager.GetSysString(1214));
		//surrender yes/no
		wSurrender = env->addWindow(irr::core::rect<irr::s32>(495, 217, 831, 343), false, dataManager.GetSysString(560));
		wSurrender->getCloseButton()->setVisible(false);
		wSurrender->setVisible(false);
		stSurrenderMessage = env->addStaticText(dataManager.GetSysString(1359), irr::core::rect<irr::s32>(16, 34, 320, 86), false, true, wSurrender, -1, false);
		stSurrenderMessage->setTextAlignment(irr::gui::EGUIA_UPPERLEFT, irr::gui::EGUIA_CENTER);
		btnSurrenderYes = env->addButton(irr::core::rect<irr::s32>(74, 92, 158, 116), wSurrender, BUTTON_SURRENDER_YES, dataManager.GetSysString(1213));
		btnSurrenderNo = env->addButton(irr::core::rect<irr::s32>(178, 92, 262, 116), wSurrender, BUTTON_SURRENDER_NO, dataManager.GetSysString(1214));
		//options
		wOptions = env->addWindow(irr::core::rect<irr::s32>(488, 210, 838, 350), false, L"");
		wOptions->getCloseButton()->setVisible(false);
		wOptions->setVisible(false);
		stOptions = env->addStaticText(L"", irr::core::rect<irr::s32>(16, 36, 334, 98), false, true, wOptions, -1, false);
		stOptions->setTextAlignment(irr::gui::EGUIA_UPPERLEFT, irr::gui::EGUIA_CENTER);
		btnOptionOK = env->addButton(irr::core::rect<irr::s32>(129, 104, 221, 128), wOptions, BUTTON_OPTION_OK, dataManager.GetSysString(1211));
		btnOptionp = env->addButton(irr::core::rect<irr::s32>(16, 104, 66, 128), wOptions, BUTTON_OPTION_PREV, L"<<<");
		btnOptionn = env->addButton(irr::core::rect<irr::s32>(284, 104, 334, 128), wOptions, BUTTON_OPTION_NEXT, L">>>");
		for(int i = 0; i < 5; ++i) {
			btnOption[i] = env->addButton(irr::core::rect<irr::s32>(12, 36 + 36 * i, 338, 66 + 36 * i), wOptions, BUTTON_OPTION_0 + i, L"");
		}
		scrOption = env->addScrollBar(false, irr::core::rect<irr::s32>(344, 36, 358, 210), wOptions, SCROLL_OPTION_SELECT);
	} else {
		wFTSelect = env->addWindow(irr::core::rect<irr::s32>(550, 240, 780, 340), false, L"");
		wFTSelect->getCloseButton()->setVisible(false);
		wFTSelect->setVisible(false);
		btnFirst = env->addButton(irr::core::rect<irr::s32>(10, 30, 220, 55), wFTSelect, BUTTON_FIRST, dataManager.GetSysString(100));
		btnSecond = env->addButton(irr::core::rect<irr::s32>(10, 60, 220, 85), wFTSelect, BUTTON_SECOND, dataManager.GetSysString(101));
		//message (310)
		wMessage = env->addWindow(irr::core::rect<irr::s32>(490, 200, 840, 340), false, dataManager.GetSysString(1216));
		wMessage->getCloseButton()->setVisible(false);
		wMessage->setVisible(false);
		stMessage =  env->addStaticText(L"", irr::core::rect<irr::s32>(20, 20, 350, 100), false, true, wMessage, -1, false);
		stMessage->setTextAlignment(irr::gui::EGUIA_UPPERLEFT, irr::gui::EGUIA_CENTER);
		btnMsgOK = env->addButton(irr::core::rect<irr::s32>(130, 105, 220, 130), wMessage, BUTTON_MSG_OK, dataManager.GetSysString(1211));
		//auto fade message (310)
		wACMessage = env->addWindow(irr::core::rect<irr::s32>(490, 240, 840, 300), false, L"");
		wACMessage->getCloseButton()->setVisible(false);
		wACMessage->setVisible(false);
		wACMessage->setDrawBackground(false);
		stACMessage = env->addStaticText(L"", irr::core::rect<irr::s32>(0, 0, 350, 60), true, true, wACMessage, -1, true);
		stACMessage->setBackgroundColor(0xc0c0c0ff);
		stACMessage->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
		//yes/no (310)
		wQuery = env->addWindow(irr::core::rect<irr::s32>(490, 200, 840, 340), false, dataManager.GetSysString(560));
		wQuery->getCloseButton()->setVisible(false);
		wQuery->setVisible(false);
		stQMessage =  env->addStaticText(L"", irr::core::rect<irr::s32>(20, 20, 350, 100), false, true, wQuery, -1, false);
		stQMessage->setTextAlignment(irr::gui::EGUIA_UPPERLEFT, irr::gui::EGUIA_CENTER);
		btnYes = env->addButton(irr::core::rect<irr::s32>(100, 105, 150, 130), wQuery, BUTTON_YES, dataManager.GetSysString(1213));
		btnNo = env->addButton(irr::core::rect<irr::s32>(200, 105, 250, 130), wQuery, BUTTON_NO, dataManager.GetSysString(1214));
		//surrender yes/no (310)
		wSurrender = env->addWindow(irr::core::rect<irr::s32>(490, 200, 840, 340), false, dataManager.GetSysString(560));
		wSurrender->getCloseButton()->setVisible(false);
		wSurrender->setVisible(false);
		stSurrenderMessage = env->addStaticText(dataManager.GetSysString(1359), irr::core::rect<irr::s32>(20, 20, 350, 100), false, true, wSurrender, -1, false);
		stSurrenderMessage->setTextAlignment(irr::gui::EGUIA_UPPERLEFT, irr::gui::EGUIA_CENTER);
		btnSurrenderYes = env->addButton(irr::core::rect<irr::s32>(100, 105, 150, 130), wSurrender, BUTTON_SURRENDER_YES, dataManager.GetSysString(1213));
		btnSurrenderNo = env->addButton(irr::core::rect<irr::s32>(200, 105, 250, 130), wSurrender, BUTTON_SURRENDER_NO, dataManager.GetSysString(1214));
		//options (310)
		wOptions = env->addWindow(irr::core::rect<irr::s32>(490, 200, 840, 340), false, L"");
		wOptions->getCloseButton()->setVisible(false);
		wOptions->setVisible(false);
		stOptions = env->addStaticText(L"", irr::core::rect<irr::s32>(20, 20, 350, 100), false, true, wOptions, -1, false);
		stOptions->setTextAlignment(irr::gui::EGUIA_UPPERLEFT, irr::gui::EGUIA_CENTER);
		btnOptionOK = env->addButton(irr::core::rect<irr::s32>(130, 105, 220, 130), wOptions, BUTTON_OPTION_OK, dataManager.GetSysString(1211));
		btnOptionp = env->addButton(irr::core::rect<irr::s32>(20, 105, 60, 130), wOptions, BUTTON_OPTION_PREV, L"<<<");
		btnOptionn = env->addButton(irr::core::rect<irr::s32>(290, 105, 330, 130), wOptions, BUTTON_OPTION_NEXT, L">>>");
		for(int i = 0; i < 5; ++i) {
			btnOption[i] = env->addButton(irr::core::rect<irr::s32>(10, 30 + 40 * i, 340, 60 + 40 * i), wOptions, BUTTON_OPTION_0 + i, L"");
		}
		scrOption = env->addScrollBar(false, irr::core::rect<irr::s32>(350, 30, 365, 220), wOptions, SCROLL_OPTION_SELECT);
	}
	scrOption->setLargeStep(1);
	scrOption->setSmallStep(1);
	scrOption->setMin(0);
	//pos select
	wPosSelect = env->addWindow(irr::core::rect<irr::s32>(425, 210, 900, 399), false, dataManager.GetSysString(561));
	wPosSelect->getCloseButton()->setVisible(false);
	wPosSelect->setVisible(false);
	btnPSAU = env->addButton(irr::core::rect<irr::s32>(27, 35, 164, 172), wPosSelect, BUTTON_POS_AU);
	btnPSAU->setUseAlphaChannel(true);
	btnPSAD = env->addButton(irr::core::rect<irr::s32>(27, 35, 164, 172), wPosSelect, BUTTON_POS_AD);
	btnPSAD->setUseAlphaChannel(true);
	btnFacedownImgInfo[btnPSAD] = {0, false};
	btnPSAD->setVisible(false); // PSAD = PoSition Attack face-Down, is not allowed in the rules, so the width of wPosSelect only support 3 buttons
	btnPSDU = env->addButton(irr::core::rect<irr::s32>(169, 35, 306, 172), wPosSelect, BUTTON_POS_DU);
	btnPSDU->setUseAlphaChannel(true);
	btnPSDD = env->addButton(irr::core::rect<irr::s32>(311, 35, 448, 172), wPosSelect, BUTTON_POS_DD);
	btnPSDD->setUseAlphaChannel(true);
	btnFacedownImgInfo[btnPSDD] = {0, true};
	//card select
	wCardSelect = env->addWindow(irr::core::rect<irr::s32>(320, 100, 1000, 400), false, L"");
	wCardSelect->getCloseButton()->setVisible(false);
	wCardSelect->setVisible(false);
	for(int i = 0; i < 5; ++i) {
		stCardPos[i] = env->addStaticText(L"", irr::core::rect<irr::s32>(30 + 125 * i, 30, 150 + 125 * i, 50), true, false, wCardSelect, -1, true);
		stCardPos[i]->setBackgroundColor(CARD_LIST_DEFAULT_BACKGROUND_COLOR);
		stCardPos[i]->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
		btnCardSelect[i] = env->addButton(irr::core::rect<irr::s32>(30 + 125 * i, 55, 150 + 125 * i, 225), wCardSelect, BUTTON_CARD_0 + i);
		btnCardSelect[i]->setUseAlphaChannel(true);
	}
	scrCardList = env->addScrollBar(true, irr::core::rect<irr::s32>(30, 235, 650, 255), wCardSelect, SCROLL_CARD_SELECT);
	btnSelectOK = env->addButton(irr::core::rect<irr::s32>(300, 265, 380, 290), wCardSelect, BUTTON_CARD_SEL_OK, dataManager.GetSysString(1211));
	//card display
	wCardDisplay = env->addWindow(irr::core::rect<irr::s32>(320, 100, 1000, 400), false, L"");
	wCardDisplay->getCloseButton()->setVisible(false);
	wCardDisplay->setVisible(false);
	for(int i = 0; i < 5; ++i) {
		stDisplayPos[i] = env->addStaticText(L"", irr::core::rect<irr::s32>(30 + 125 * i, 30, 150 + 125 * i, 50), true, false, wCardDisplay, -1, true);
		stDisplayPos[i]->setBackgroundColor(CARD_LIST_DEFAULT_BACKGROUND_COLOR);
		stDisplayPos[i]->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
		btnCardDisplay[i] = env->addButton(irr::core::rect<irr::s32>(30 + 125 * i, 55, 150 + 125 * i, 225), wCardDisplay, BUTTON_DISPLAY_0 + i);
		btnCardDisplay[i]->setUseAlphaChannel(true);
	}
	scrDisplayList = env->addScrollBar(true, irr::core::rect<irr::s32>(30, 235, 650, 255), wCardDisplay, SCROLL_CARD_DISPLAY);
	btnDisplayOK = env->addButton(irr::core::rect<irr::s32>(300, 265, 380, 290), wCardDisplay, BUTTON_CARD_DISP_OK, dataManager.GetSysString(1211));
	//announce number
	if(gameConf.modern_ui) {
		wANNumber = env->addWindow(irr::core::rect<irr::s32>(547, 185, 779, 401), false, L"");
		wANNumber->getCloseButton()->setVisible(false);
		wANNumber->setVisible(false);
		cbANNumber = env->addComboBox(irr::core::rect<irr::s32>(20, 38, 212, 62), wANNumber, -1);
		cbANNumber->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
		for(int i = 0; i < 12; ++i) {
			myswprintf(strbuf, L"%d", i + 1);
			btnANNumber[i] = env->addButton(irr::core::rect<irr::s32>(16 + 51 * (i % 4), 38 + 44 * (i / 4), 60 + 51 * (i % 4), 74 + 44 * (i / 4)), wANNumber, BUTTON_ANNUMBER_1 + i, strbuf);
			btnANNumber[i]->setIsPushButton(true);
		}
		btnANNumberOK = env->addButton(irr::core::rect<irr::s32>(16, 174, 216, 202), wANNumber, BUTTON_ANNUMBER_OK, dataManager.GetSysString(1211));
		//announce card
		wANCard = env->addWindow(irr::core::rect<irr::s32>(506, 125, 820, 435), false, L"");
		wANCard->getCloseButton()->setVisible(false);
		wANCard->setVisible(false);
		ebANCard = env->addEditBox(L"", irr::core::rect<irr::s32>(14, 38, 300, 62), true, wANCard, EDITBOX_ANCARD);
		ebANCard->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
		editbox_list.push_back(ebANCard);
		lstANCard = env->addListBox(irr::core::rect<irr::s32>(14, 68, 300, 266), wANCard, LISTBOX_ANCARD, true);
		btnANCardOK = env->addButton(irr::core::rect<irr::s32>(109, 274, 205, 300), wANCard, BUTTON_ANCARD_OK, dataManager.GetSysString(1211));
		//announce attribute
		wANAttribute = env->addWindow(irr::core::rect<irr::s32>(491, 200, 835, 306), false, dataManager.GetSysString(562));
		wANAttribute->getCloseButton()->setVisible(false);
		wANAttribute->setVisible(false);
		for (int i = 0; i < ATTRIBUTES_COUNT; ++i)
			chkAttribute[i] = env->addCheckBox(false, irr::core::rect<irr::s32>(14 + (i % 4) * 80, 38 + (i / 4) * 28, 90 + (i % 4) * 80, 62 + (i / 4) * 28),
				wANAttribute, CHECK_ATTRIBUTE, dataManager.GetSysString(DataManager::STRING_ID_ATTRIBUTE + i));
		//announce race
		const irr::s32 raceH = 38 + ((RACES_COUNT + 3) / 4) * 24 + 12;
		wANRace = env->addWindow(irr::core::rect<irr::s32>(473, 195, 853, 195 + raceH), false, dataManager.GetSysString(563));
		wANRace->getCloseButton()->setVisible(false);
		wANRace->setVisible(false);
		for (int i = 0; i < RACES_COUNT; ++i)
			chkRace[i] = env->addCheckBox(false, irr::core::rect<irr::s32>(14 + (i % 4) * 88, 38 + (i / 4) * 24, 100 + (i % 4) * 88, 60 + (i / 4) * 24),
				wANRace, CHECK_RACE, dataManager.GetSysString(DataManager::STRING_ID_RACE + i));
	} else {
		wANNumber = env->addWindow(irr::core::rect<irr::s32>(550, 180, 780, 430), false, L"");
		wANNumber->getCloseButton()->setVisible(false);
		wANNumber->setVisible(false);
		cbANNumber =  env->addComboBox(irr::core::rect<irr::s32>(40, 30, 190, 50), wANNumber, -1);
		cbANNumber->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
		for(int i = 0; i < 12; ++i) {
			myswprintf(strbuf, L"%d", i + 1);
			btnANNumber[i] = env->addButton(irr::core::rect<irr::s32>(20 + 50 * (i % 4), 40 + 50 * (i / 4), 60 + 50 * (i % 4), 80 + 50 * (i / 4)), wANNumber, BUTTON_ANNUMBER_1 + i, strbuf);
			btnANNumber[i]->setIsPushButton(true);
		}
		btnANNumberOK = env->addButton(irr::core::rect<irr::s32>(80, 60, 150, 85), wANNumber, BUTTON_ANNUMBER_OK, dataManager.GetSysString(1211));
		//announce card
		wANCard = env->addWindow(irr::core::rect<irr::s32>(510, 120, 820, 420), false, L"");
		wANCard->getCloseButton()->setVisible(false);
		wANCard->setVisible(false);
		ebANCard = env->addEditBox(L"", irr::core::rect<irr::s32>(20, 25, 290, 45), true, wANCard, EDITBOX_ANCARD);
		ebANCard->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
		editbox_list.push_back(ebANCard);
		lstANCard = env->addListBox(irr::core::rect<irr::s32>(20, 50, 290, 265), wANCard, LISTBOX_ANCARD, true);
		btnANCardOK = env->addButton(irr::core::rect<irr::s32>(110, 270, 200, 295), wANCard, BUTTON_ANCARD_OK, dataManager.GetSysString(1211));
		//announce attribute
		wANAttribute = env->addWindow(irr::core::rect<irr::s32>(500, 200, 830, 285), false, dataManager.GetSysString(562));
		wANAttribute->getCloseButton()->setVisible(false);
		wANAttribute->setVisible(false);
		for (int i = 0; i < ATTRIBUTES_COUNT; ++i)
			chkAttribute[i] = env->addCheckBox(false, irr::core::rect<irr::s32>(10 + (i % 4) * 80, 25 + (i / 4) * 25, 90 + (i % 4) * 80, 50 + (i / 4) * 25),
				wANAttribute, CHECK_ATTRIBUTE, dataManager.GetSysString(DataManager::STRING_ID_ATTRIBUTE + i));
		//announce race
		wANRace = env->addWindow(irr::core::rect<irr::s32>(480, 200, 850, 410), false, dataManager.GetSysString(563));
		wANRace->getCloseButton()->setVisible(false);
		wANRace->setVisible(false);
		for (int i = 0; i < RACES_COUNT; ++i)
			chkRace[i] = env->addCheckBox(false, irr::core::rect<irr::s32>(10 + (i % 4) * 90, 25 + (i / 4) * 25, 100 + (i % 4) * 90, 50 + (i / 4) * 25),
				wANRace, CHECK_RACE, dataManager.GetSysString(DataManager::STRING_ID_RACE + i));
	}
	//selection hint
	stHintMsg = env->addStaticText(L"", irr::core::rect<irr::s32>(500, 60, 820, 90), true, false, 0, -1, false);
	if(gameConf.modern_ui) {
		stHintMsg->setDrawBorder(false);
		stHintMsg->setDrawBackground(false);
		stHintMsg->setRelativePosition(irr::core::recti(-200, -200, -199, -199));
	} else {
		stHintMsg->setBackgroundColor(0xc0ffffff);
	}
	stHintMsg->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	stHintMsg->setVisible(false);
	//cmd menu
	wCmdMenu = env->addWindow(irr::core::rect<irr::s32>(10, 10, 110, 179), false, L"");
	wCmdMenu->setDrawTitlebar(false);
	wCmdMenu->setVisible(false);
	wCmdMenu->getCloseButton()->setVisible(false);
	btnActivate = env->addButton(irr::core::rect<irr::s32>(1, 1, 99, 21), wCmdMenu, BUTTON_CMD_ACTIVATE, dataManager.GetSysString(1150));
	btnSummon = env->addButton(irr::core::rect<irr::s32>(1, 22, 99, 42), wCmdMenu, BUTTON_CMD_SUMMON, dataManager.GetSysString(1151));
	btnSPSummon = env->addButton(irr::core::rect<irr::s32>(1, 43, 99, 63), wCmdMenu, BUTTON_CMD_SPSUMMON, dataManager.GetSysString(1152));
	btnMSet = env->addButton(irr::core::rect<irr::s32>(1, 64, 99, 84), wCmdMenu, BUTTON_CMD_MSET, dataManager.GetSysString(1153));
	btnSSet = env->addButton(irr::core::rect<irr::s32>(1, 85, 99, 105), wCmdMenu, BUTTON_CMD_SSET, dataManager.GetSysString(1153));
	btnRepos = env->addButton(irr::core::rect<irr::s32>(1, 106, 99, 126), wCmdMenu, BUTTON_CMD_REPOS, dataManager.GetSysString(1154));
	btnAttack = env->addButton(irr::core::rect<irr::s32>(1, 127, 99, 147), wCmdMenu, BUTTON_CMD_ATTACK, dataManager.GetSysString(1157));
	btnShowList = env->addButton(irr::core::rect<irr::s32>(1, 148, 99, 168), wCmdMenu, BUTTON_CMD_SHOWLIST, dataManager.GetSysString(1158));
	btnOperation = env->addButton(irr::core::rect<irr::s32>(1, 169, 99, 189), wCmdMenu, BUTTON_CMD_ACTIVATE, dataManager.GetSysString(1161));
	btnReset = env->addButton(irr::core::rect<irr::s32>(1, 190, 99, 210), wCmdMenu, BUTTON_CMD_RESET, dataManager.GetSysString(1162));
	//deck edit
	wDeckEdit = env->addStaticText(L"", irr::core::rect<irr::s32>(309, 5, 605, 130), true, false, 0, -1, true);
	wDeckEdit->setVisible(false);
	btnManageDeck = env->addButton(irr::core::rect<irr::s32>(225, 5, 290, 30), wDeckEdit, BUTTON_MANAGE_DECK, dataManager.GetSysString(1328));
	//deck manage
	wDeckManage = env->addWindow(irr::core::rect<irr::s32>(310, 135, 800, 515), false, dataManager.GetSysString(1460), 0, WINDOW_DECK_MANAGE);
	wDeckManage->setVisible(false);
	lstCategories = env->addListBox(irr::core::rect<irr::s32>(10, 30, 140, 370), wDeckManage, LISTBOX_CATEGORIES, true);
	lstDecks = env->addListBox(irr::core::rect<irr::s32>(150, 30, 340, 370), wDeckManage, LISTBOX_DECKS, true);
	posY = 30;
	btnNewCategory = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_NEW_CATEGORY, dataManager.GetSysString(1461));
	posY += 35;
	btnRenameCategory = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_RENAME_CATEGORY, dataManager.GetSysString(1462));
	posY += 35;
	btnDeleteCategory = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_DELETE_CATEGORY, dataManager.GetSysString(1463));
	posY += 35;
	btnNewDeck = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_NEW_DECK, dataManager.GetSysString(1464));
	posY += 35;
	btnRenameDeck = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_RENAME_DECK, dataManager.GetSysString(1465));
	posY += 35;
	btnDMDeleteDeck = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_DELETE_DECK_DM, dataManager.GetSysString(1466));
	posY += 35;
	btnMoveDeck = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_MOVE_DECK, dataManager.GetSysString(1467));
	posY += 35;
	btnCopyDeck = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_COPY_DECK, dataManager.GetSysString(1468));
	posY += 35;
	btnImportDeckCode = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_IMPORT_DECK_CODE, dataManager.GetSysString(1478));
	posY += 35;
	btnExportDeckCode = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_EXPORT_DECK_CODE, dataManager.GetSysString(1479));
	//deck manage query
	wDMQuery = env->addWindow(irr::core::rect<irr::s32>(400, 200, 710, 320), false, dataManager.GetSysString(1460));
	wDMQuery->getCloseButton()->setVisible(false);
	wDMQuery->setVisible(false);
	stDMMessage = env->addStaticText(L"", irr::core::rect<irr::s32>(20, 25, 290, 45), false, false, wDMQuery);
	stDMMessage2 = env->addStaticText(L"", irr::core::rect<irr::s32>(20, 50, 290, 70), false, false, wDMQuery, -1, true);
	stDMMessage2->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	ebDMName = env->addEditBox(L"", irr::core::rect<irr::s32>(20, 50, 290, 70), true, wDMQuery, -1);
	ebDMName->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebDMName);
	cbDMCategory = env->addComboBox(irr::core::rect<irr::s32>(20, 50, 290, 70), wDMQuery, -1);
	stDMMessage2->setVisible(false);
	ebDMName->setVisible(false);
	cbDMCategory->setVisible(false);
	cbDMCategory->setMaxSelectionRows(10);
	btnDMOK = env->addButton(irr::core::rect<irr::s32>(70, 80, 140, 105), wDMQuery, BUTTON_DM_OK, dataManager.GetSysString(1211));
	btnDMCancel = env->addButton(irr::core::rect<irr::s32>(170, 80, 240, 105), wDMQuery, BUTTON_DM_CANCEL, dataManager.GetSysString(1212));
	scrPackCards = env->addScrollBar(false, irr::core::recti(775, 161, 795, 629), 0, SCROLL_FILTER);
	scrPackCards->setLargeStep(1);
	scrPackCards->setSmallStep(1);
	scrPackCards->setVisible(false);

	stDBCategory = env->addStaticText(dataManager.GetSysString(1300), irr::core::rect<irr::s32>(10, 9, 100, 29), false, false, wDeckEdit);
	cbDBCategory = env->addComboBox(irr::core::rect<irr::s32>(80, 5, 220, 30), wDeckEdit, COMBOBOX_DBCATEGORY);
	cbDBCategory->setMaxSelectionRows(15);
	stDeck = env->addStaticText(dataManager.GetSysString(1301), irr::core::rect<irr::s32>(10, 39, 100, 59), false, false, wDeckEdit);
	cbDBDecks = env->addComboBox(irr::core::rect<irr::s32>(80, 35, 220, 60), wDeckEdit, COMBOBOX_DBDECKS);
	cbDBDecks->setMaxSelectionRows(15);
	btnSaveDeck = env->addButton(irr::core::rect<irr::s32>(225, 35, 290, 60), wDeckEdit, BUTTON_SAVE_DECK, dataManager.GetSysString(1302));
	ebDeckname = env->addEditBox(L"", irr::core::rect<irr::s32>(80, 65, 220, 90), true, wDeckEdit, -1);
	ebDeckname->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebDeckname);
	btnSaveDeckAs = env->addButton(irr::core::rect<irr::s32>(225, 65, 290, 90), wDeckEdit, BUTTON_SAVE_DECK_AS, dataManager.GetSysString(1303));
	btnDeleteDeck = env->addButton(irr::core::rect<irr::s32>(225, 95, 290, 120), wDeckEdit, BUTTON_DELETE_DECK, dataManager.GetSysString(1308));
	btnShuffleDeck = env->addButton(irr::core::rect<irr::s32>(5, 99, 55, 120), wDeckEdit, BUTTON_SHUFFLE_DECK, dataManager.GetSysString(1307));
	btnSortDeck = env->addButton(irr::core::rect<irr::s32>(60, 99, 110, 120), wDeckEdit, BUTTON_SORT_DECK, dataManager.GetSysString(1305));
	btnClearDeck = env->addButton(irr::core::rect<irr::s32>(115, 99, 165, 120), wDeckEdit, BUTTON_CLEAR_DECK, dataManager.GetSysString(1304));
	btnSideOK = env->addButton(irr::core::rect<irr::s32>(400, 40, 710, 80), 0, BUTTON_SIDE_OK, dataManager.GetSysString(1334));
	btnSideOK->setVisible(false);
	btnSideShuffle = env->addButton(irr::core::rect<irr::s32>(310, 100, 370, 130), 0, BUTTON_SHUFFLE_DECK, dataManager.GetSysString(1307));
	btnSideShuffle->setVisible(false);
	btnSideSort = env->addButton(irr::core::rect<irr::s32>(375, 100, 435, 130), 0, BUTTON_SORT_DECK, dataManager.GetSysString(1305));
	btnSideSort->setVisible(false);
	btnSideReload = env->addButton(irr::core::rect<irr::s32>(440, 100, 500, 130), 0, BUTTON_SIDE_RELOAD, dataManager.GetSysString(1309));
	btnSideReload->setVisible(false);
	btnDeckCode = env->addButton(irr::core::rect<irr::s32>(5, 65, 75, 90), wDeckEdit, BUTTON_DECK_CODE, L"卡组代码");
	//
	scrFilter = env->addScrollBar(false, irr::core::recti(999, 161, 1019, 629), 0, SCROLL_FILTER);
	scrFilter->setLargeStep(10);
	scrFilter->setSmallStep(1);
	scrFilter->setVisible(false);
	//deck code
	wDeckCode = env->addWindow(irr::core::rect<irr::s32>(510, 200, 820, 320), false, dataManager.GetSysString(1394));
	wDeckCode->getCloseButton()->setVisible(false);
	wDeckCode->setVisible(false);
	env->addStaticText(dataManager.GetSysString(1395), irr::core::rect<irr::s32>(20, 25, 290, 45), false, false, wDeckCode);
	ebDeckCode =  env->addEditBox(L"", irr::core::rect<irr::s32>(20, 50, 290, 70), true, wDeckCode, -1);
	ebDeckCode->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	btnDeckCodeYes = env->addButton(irr::core::rect<irr::s32>(70, 80, 140, 105), wDeckCode, BUTTON_DECK_CODE_SAVE, dataManager.GetSysString(1341));
	btnDeckCodeNo = env->addButton(irr::core::rect<irr::s32>(170, 80, 240, 105), wDeckCode, BUTTON_DECK_CODE_CANCEL, dataManager.GetSysString(1212));
	//sort type
	wSort = env->addStaticText(L"", irr::core::rect<irr::s32>(930, 132, 1020, 156), true, false, 0, -1, true);
	cbSortType = env->addComboBox(irr::core::rect<irr::s32>(10, 2, 85, 22), wSort, COMBOBOX_SORTTYPE);
	cbSortType->setMaxSelectionRows(10);
	for(int i = 1370; i <= 1373; i++)
		cbSortType->addItem(dataManager.GetSysString(i));
	wSort->setVisible(false);
	//filters
	wFilter = env->addStaticText(L"", irr::core::rect<irr::s32>(610, 5, 1020, 130), true, false, 0, -1, true);
	wFilter->setVisible(false);
	stCategory = env->addStaticText(dataManager.GetSysString(1311), irr::core::rect<irr::s32>(10, 2 + 25 / 6, 70, 22 + 25 / 6), false, false, wFilter);
	cbCardType = env->addComboBox(irr::core::rect<irr::s32>(60, 25 / 6, 120, 20 + 25 / 6), wFilter, COMBOBOX_MAINTYPE);
	cbCardType->addItem(dataManager.GetSysString(1310));
	cbCardType->addItem(dataManager.GetSysString(1312));
	cbCardType->addItem(dataManager.GetSysString(1313));
	cbCardType->addItem(dataManager.GetSysString(1314));
	cbCardType2 = env->addComboBox(irr::core::rect<irr::s32>(125, 25 / 6, 195, 20 + 25 / 6), wFilter, COMBOBOX_SECONDTYPE);
	cbCardType2->setMaxSelectionRows(10);
	cbCardType2->addItem(dataManager.GetSysString(1310), 0);
	stLimit = env->addStaticText(dataManager.GetSysString(1315), irr::core::rect<irr::s32>(205, 2 + 25 / 6, 280, 22 + 25 / 6), false, false, wFilter);
	cbLimit = env->addComboBox(irr::core::rect<irr::s32>(260, 25 / 6, 390, 20 + 25 / 6), wFilter, COMBOBOX_LIMIT);
	cbLimit->setMaxSelectionRows(10);
	cbLimit->addItem(dataManager.GetSysString(1310));
	cbLimit->addItem(dataManager.GetSysString(1316));
	cbLimit->addItem(dataManager.GetSysString(1317));
	cbLimit->addItem(dataManager.GetSysString(1318));
	cbLimit->addItem(dataManager.GetSysString(1481));
	cbLimit->addItem(dataManager.GetSysString(1482));
	cbLimit->addItem(dataManager.GetSysString(1483));
	cbLimit->addItem(dataManager.GetSysString(1484));
	cbLimit->addItem(dataManager.GetSysString(1487));
	cbLimit->addItem(dataManager.GetSysString(1488));
	cbLimit->addItem(dataManager.GetSysString(1485));
	stAttribute = env->addStaticText(dataManager.GetSysString(1319), irr::core::rect<irr::s32>(10, 22 + 50 / 6, 70, 42 + 50 / 6), false, false, wFilter);
	cbAttribute = env->addComboBox(irr::core::rect<irr::s32>(60, 20 + 50 / 6, 195, 40 + 50 / 6), wFilter, COMBOBOX_ATTRIBUTE);
	cbAttribute->setMaxSelectionRows(10);
	cbAttribute->addItem(dataManager.GetSysString(1310), 0);
	for (int i = 0; i < ATTRIBUTES_COUNT; ++i)
		cbAttribute->addItem(dataManager.GetSysString(DataManager::STRING_ID_ATTRIBUTE + i), 0x1U << i);
	stRace = env->addStaticText(dataManager.GetSysString(1321), irr::core::rect<irr::s32>(10, 42 + 75 / 6, 70, 62 + 75 / 6), false, false, wFilter);
	cbRace = env->addComboBox(irr::core::rect<irr::s32>(60, 40 + 75 / 6, 195, 60 + 75 / 6), wFilter, COMBOBOX_RACE);
	cbRace->setMaxSelectionRows(10);
	cbRace->addItem(dataManager.GetSysString(1310), 0);
	for (int i = 0; i < RACES_COUNT; ++i)
		cbRace->addItem(dataManager.GetSysString(DataManager::STRING_ID_RACE + i), 0x1U << i);
	stAttack = env->addStaticText(dataManager.GetSysString(1322), irr::core::rect<irr::s32>(205, 22 + 50 / 6, 280, 42 + 50 / 6), false, false, wFilter);
	ebAttack = env->addEditBox(L"", irr::core::rect<irr::s32>(260, 20 + 50 / 6, 340, 40 + 50 / 6), true, wFilter, EDITBOX_INPUTS);
	ebAttack->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebAttack);
	stDefense = env->addStaticText(dataManager.GetSysString(1323), irr::core::rect<irr::s32>(205, 42 + 75 / 6, 280, 62 + 75 / 6), false, false, wFilter);
	ebDefense = env->addEditBox(L"", irr::core::rect<irr::s32>(260, 40 + 75 / 6, 340, 60 + 75 / 6), true, wFilter, EDITBOX_INPUTS);
	ebDefense->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebDefense);
	stStar = env->addStaticText(dataManager.GetSysString(1324), irr::core::rect<irr::s32>(10, 62 + 100 / 6, 70, 82 + 100 / 6), false, false, wFilter);
	ebStar = env->addEditBox(L"", irr::core::rect<irr::s32>(60, 60 + 100 / 6, 95, 80 + 100 / 6), true, wFilter, EDITBOX_INPUTS);
	ebStar->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebStar);
	stScale = env->addStaticText(dataManager.GetSysString(1336), irr::core::rect<irr::s32>(105, 62 + 100 / 6, 165, 82 + 100 / 6), false, false, wFilter);
	ebScale = env->addEditBox(L"", irr::core::rect<irr::s32>(155, 60 + 100 / 6, 195, 80 + 100 / 6), true, wFilter, EDITBOX_INPUTS);
	ebScale->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebScale);
	stSearch = env->addStaticText(dataManager.GetSysString(1325), irr::core::rect<irr::s32>(205, 62 + 100 / 6, 280, 82 + 100 / 6), false, false, wFilter);
	ebCardName = env->addEditBox(L"", irr::core::rect<irr::s32>(260, 60 + 100 / 6, 390, 80 + 100 / 6), true, wFilter, EDITBOX_KEYWORD);
	ebCardName->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebCardName);
	btnEffectFilter = env->addButton(irr::core::rect<irr::s32>(345, 20 + 50 / 6, 390, 60 + 75 / 6), wFilter, BUTTON_EFFECT_FILTER, dataManager.GetSysString(1326));
	btnStartFilter = env->addButton(irr::core::rect<irr::s32>(205, 80 + 125 / 6, 390, 100 + 125 / 6), wFilter, BUTTON_START_FILTER, dataManager.GetSysString(1327));
	if(gameConf.separate_clear_button) {
		btnStartFilter->setRelativePosition(irr::core::rect<irr::s32>(260, 80 + 125 / 6, 390, 100 + 125 / 6));
		btnClearFilter = env->addButton(irr::core::rect<irr::s32>(205, 80 + 125 / 6, 255, 100 + 125 / 6), wFilter, BUTTON_CLEAR_FILTER, dataManager.GetSysString(1304));
	}
	wCategories = env->addWindow(irr::core::rect<irr::s32>(600, 55, 1000, 300), false, L"");
	wCategories->getCloseButton()->setVisible(false);
	wCategories->setDrawTitlebar(false);
	wCategories->setDraggable(false);
	wCategories->setVisible(false);
	btnCategoryOK = env->addButton(irr::core::rect<irr::s32>(150, 210, 250, 235), wCategories, BUTTON_CATEGORY_OK, dataManager.GetSysString(1211));
	int catewidth = 0;
	for(int i = 0; i < 32; ++i) {
		irr::core::dimension2d<unsigned int> dtxt = guiFont->getDimension(dataManager.GetSysString(1100 + i));
		if((int)dtxt.Width + 40 > catewidth)
			catewidth = dtxt.Width + 40;
	}
	for(int i = 0; i < 32; ++i)
		chkCategory[i] = env->addCheckBox(false, irr::core::recti(10 + (i % 4) * catewidth, 5 + (i / 4) * 25, 10 + (i % 4 + 1) * catewidth, 5 + (i / 4 + 1) * 25), wCategories, -1, dataManager.GetSysString(1100 + i));
	int wcatewidth = catewidth * 4 + 16;
	wCategories->setRelativePosition(irr::core::rect<irr::s32>(1000 - wcatewidth, 55, 1000, 300));
	btnCategoryOK->setRelativePosition(irr::core::recti(wcatewidth / 2 - 50, 210, wcatewidth / 2 + 50, 235));
	btnMarksFilter = env->addButton(irr::core::rect<irr::s32>(60, 80 + 125 / 6, 195, 100 + 125 / 6), wFilter, BUTTON_MARKS_FILTER, dataManager.GetSysString(1374));
	wLinkMarks = env->addWindow(irr::core::rect<irr::s32>(700, 30, 820, 150), false, L"");
	wLinkMarks->getCloseButton()->setVisible(false);
	wLinkMarks->setDrawTitlebar(false);
	wLinkMarks->setDraggable(false);
	wLinkMarks->setVisible(false);
	btnMarksOK = env->addButton(irr::core::recti(45, 45, 75, 75), wLinkMarks, BUTTON_MARKERS_OK, dataManager.GetSysString(1211));
	btnMark[0] = env->addButton(irr::core::recti(10, 10, 40, 40), wLinkMarks, -1, L"\u2196");
	btnMark[1] = env->addButton(irr::core::recti(45, 10, 75, 40), wLinkMarks, -1, L"\u2191");
	btnMark[2] = env->addButton(irr::core::recti(80, 10, 110, 40), wLinkMarks, -1, L"\u2197");
	btnMark[3] = env->addButton(irr::core::recti(10, 45, 40, 75), wLinkMarks, -1, L"\u2190");
	btnMark[4] = env->addButton(irr::core::recti(80, 45, 110, 75), wLinkMarks, -1, L"\u2192");
	btnMark[5] = env->addButton(irr::core::recti(10, 80, 40, 110), wLinkMarks, -1, L"\u2199");
	btnMark[6] = env->addButton(irr::core::recti(45, 80, 75, 110), wLinkMarks, -1, L"\u2193");
	btnMark[7] = env->addButton(irr::core::recti(80, 80, 110, 110), wLinkMarks, -1, L"\u2198");
	for(int i=0;i<8;i++)
		btnMark[i]->setIsPushButton(true);
	//replay window
	wReplay = env->addWindow(irr::core::rect<irr::s32>(220, 100, 800, 520), false, dataManager.GetSysString(1202));
	wReplay->getCloseButton()->setVisible(false);
	wReplay->setVisible(false);
	lstReplayList = env->addListBox(irr::core::rect<irr::s32>(10, 30, 350, 400), wReplay, LISTBOX_REPLAY_LIST, true);
	lstReplayList->setItemHeight(18);
	btnLoadReplay = env->addButton(irr::core::rect<irr::s32>(470, 355, 570, 380), wReplay, BUTTON_LOAD_REPLAY, dataManager.GetSysString(1348));
	btnDeleteReplay = env->addButton(irr::core::rect<irr::s32>(360, 355, 460, 380), wReplay, BUTTON_DELETE_REPLAY, dataManager.GetSysString(1361));
	btnRenameReplay = env->addButton(irr::core::rect<irr::s32>(360, 385, 460, 410), wReplay, BUTTON_RENAME_REPLAY, dataManager.GetSysString(1362));
	btnReplayCancel = env->addButton(irr::core::rect<irr::s32>(470, 385, 570, 410), wReplay, BUTTON_CANCEL_REPLAY, dataManager.GetSysString(1347));
	btnExportDeck = env->addButton(irr::core::rect<irr::s32>(470, 325, 570, 350), wReplay, BUTTON_EXPORT_DECK, dataManager.GetSysString(1369));
	env->addStaticText(dataManager.GetSysString(1349), irr::core::rect<irr::s32>(360, 30, 570, 50), false, true, wReplay);
	stReplayInfo = env->addStaticText(L"", irr::core::rect<irr::s32>(360, 60, 570, 320), false, true, wReplay);
	env->addStaticText(dataManager.GetSysString(1353), irr::core::rect<irr::s32>(360, 275, 570, 295), false, true, wReplay);
	ebRepStartTurn = env->addEditBox(L"", irr::core::rect<irr::s32>(360, 300, 460, 320), true, wReplay, -1);
	ebRepStartTurn->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebRepStartTurn);
	//single play window
	wSinglePlay = env->addWindow(irr::core::rect<irr::s32>(220, 100, 800, 520), false, dataManager.GetSysString(1201));
	wSinglePlay->getCloseButton()->setVisible(false);
	wSinglePlay->setVisible(false);
	irr::gui::IGUITabControl* wSingle = env->addTabControl(irr::core::rect<irr::s32>(0, 20, 579, 419), wSinglePlay, true);
	if(gameConf.enable_bot_mode) {
		irr::gui::IGUITab* tabBot = wSingle->addTab(dataManager.GetSysString(1380));
		lstBotList = env->addListBox(irr::core::rect<irr::s32>(10, 10, 350, 350), tabBot, LISTBOX_BOT_LIST, true);
		lstBotList->setItemHeight(18);
		btnStartBot = env->addButton(irr::core::rect<irr::s32>(459, 301, 569, 326), tabBot, BUTTON_BOT_START, dataManager.GetSysString(1211));
		btnBotCancel = env->addButton(irr::core::rect<irr::s32>(459, 331, 569, 356), tabBot, BUTTON_CANCEL_SINGLEPLAY, dataManager.GetSysString(1210));
		env->addStaticText(dataManager.GetSysString(1382), irr::core::rect<irr::s32>(360, 10, 550, 30), false, true, tabBot);
		stBotInfo = env->addStaticText(L"", irr::core::rect<irr::s32>(360, 40, 560, 160), false, true, tabBot);
		cbBotDeckCategory = env->addComboBox(irr::core::rect<irr::s32>(360, 95, 560, 120), tabBot, COMBOBOX_BOT_DECKCATEGORY);
		cbBotDeckCategory->setMaxSelectionRows(6);
		cbBotDeckCategory->setVisible(false);
		cbBotDeck = env->addComboBox(irr::core::rect<irr::s32>(360, 130, 560, 155), tabBot);
		cbBotDeck->setMaxSelectionRows(6);
		cbBotDeck->setVisible(false);
		cbBotRule = env->addComboBox(irr::core::rect<irr::s32>(360, 165, 560, 190), tabBot, COMBOBOX_BOT_RULE);
		cbBotRule->addItem(dataManager.GetSysString(1262));
		cbBotRule->addItem(dataManager.GetSysString(1263));
		cbBotRule->addItem(dataManager.GetSysString(1264));
		cbBotRule->setSelected(gameConf.default_rule - 3);
		chkBotHand = env->addCheckBox(false, irr::core::rect<irr::s32>(360, 200, 560, 220), tabBot, -1, dataManager.GetSysString(1384));
		chkBotNoCheckDeck = env->addCheckBox(false, irr::core::rect<irr::s32>(360, 230, 560, 250), tabBot, -1, dataManager.GetSysString(1229));
		chkBotNoShuffleDeck = env->addCheckBox(false, irr::core::rect<irr::s32>(360, 260, 560, 280), tabBot, -1, dataManager.GetSysString(1230));
	} else { // avoid null pointer
		btnStartBot = env->addButton(irr::core::rect<irr::s32>(0, 0, 0, 0), wSinglePlay);
		btnBotCancel = env->addButton(irr::core::rect<irr::s32>(0, 0, 0, 0), wSinglePlay);
		btnStartBot->setVisible(false);
		btnBotCancel->setVisible(false);
	}
	irr::gui::IGUITab* tabSingle = wSingle->addTab(dataManager.GetSysString(1381));
	lstSinglePlayList = env->addListBox(irr::core::rect<irr::s32>(10, 10, 350, 350), tabSingle, LISTBOX_SINGLEPLAY_LIST, true);
	lstSinglePlayList->setItemHeight(18);
	btnLoadSinglePlay = env->addButton(irr::core::rect<irr::s32>(459, 301, 569, 326), tabSingle, BUTTON_LOAD_SINGLEPLAY, dataManager.GetSysString(1211));
	btnSinglePlayCancel = env->addButton(irr::core::rect<irr::s32>(459, 331, 569, 356), tabSingle, BUTTON_CANCEL_SINGLEPLAY, dataManager.GetSysString(1210));
	env->addStaticText(dataManager.GetSysString(1352), irr::core::rect<irr::s32>(360, 10, 550, 30), false, true, tabSingle);
	stSinglePlayInfo = env->addStaticText(L"", irr::core::rect<irr::s32>(360, 40, 560, 160), false, true, tabSingle);
	chkSinglePlayReturnDeckTop = env->addCheckBox(false, irr::core::rect<irr::s32>(360, 260, 560, 280), tabSingle, -1, dataManager.GetSysString(1238));
	//replay save
	wReplaySave = env->addWindow(irr::core::rect<irr::s32>(510, 200, 820, 320), false, dataManager.GetSysString(1340));
	wReplaySave->getCloseButton()->setVisible(false);
	wReplaySave->setVisible(false);
	env->addStaticText(dataManager.GetSysString(1342), irr::core::rect<irr::s32>(20, 25, 290, 45), false, false, wReplaySave);
	ebRSName =  env->addEditBox(L"", irr::core::rect<irr::s32>(20, 50, 290, 70), true, wReplaySave, -1);
	ebRSName->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	editbox_list.push_back(ebRSName);
	btnRSYes = env->addButton(irr::core::rect<irr::s32>(70, 80, 140, 105), wReplaySave, BUTTON_REPLAY_SAVE, dataManager.GetSysString(1341));
	btnRSNo = env->addButton(irr::core::rect<irr::s32>(170, 80, 240, 105), wReplaySave, BUTTON_REPLAY_CANCEL, dataManager.GetSysString(1212));
	//replay control
	wReplayControl = env->addStaticText(L"", irr::core::rect<irr::s32>(205, 143, 295, 273), true, false, 0, -1, true);
	wReplayControl->setVisible(false);
	btnReplayStart = env->addButton(irr::core::rect<irr::s32>(5, 5, 85, 25), wReplayControl, BUTTON_REPLAY_START, dataManager.GetSysString(1343));
	btnReplayPause = env->addButton(irr::core::rect<irr::s32>(5, 5, 85, 25), wReplayControl, BUTTON_REPLAY_PAUSE, dataManager.GetSysString(1344));
	btnReplaySwap = env->addButton(irr::core::rect<irr::s32>(5, 30, 85, 50), wReplayControl, BUTTON_REPLAY_SWAP, dataManager.GetSysString(1346));
	btnReplayStep = env->addButton(irr::core::rect<irr::s32>(5, 55, 85, 75), wReplayControl, BUTTON_REPLAY_STEP, dataManager.GetSysString(1345));
	btnReplayUndo = env->addButton(irr::core::rect<irr::s32>(5, 80, 85, 100), wReplayControl, BUTTON_REPLAY_UNDO, dataManager.GetSysString(1360));
	btnReplayExit = env->addButton(irr::core::rect<irr::s32>(5, 105, 85, 125), wReplayControl, BUTTON_REPLAY_EXIT, dataManager.GetSysString(1347));
	//chat
	wChat = env->addWindow(irr::core::rect<irr::s32>(307, 615, GAME_WINDOW_WIDTH, GAME_WINDOW_HEIGHT), false, L"");
	wChat->getCloseButton()->setVisible(false);
	wChat->setDraggable(false);
	wChat->setDrawTitlebar(false);
	wChat->setVisible(false);
	ebChatInput = env->addEditBox(L"", irr::core::rect<irr::s32>(3, 2, 711, 22), true, wChat, EDITBOX_CHAT);
	editbox_list.push_back(ebChatInput);
	//swap
	btnSpectatorSwap = env->addButton(irr::core::rect<irr::s32>(205, 100, 295, 135), 0, BUTTON_REPLAY_SWAP, dataManager.GetSysString(1346));
	btnSpectatorSwap->setVisible(false);
	//chain buttons
	btnChainIgnore = env->addButton(irr::core::rect<irr::s32>(205, 100, 295, 135), 0, BUTTON_CHAIN_IGNORE, L"忽略");
	btnChainAlways = env->addButton(irr::core::rect<irr::s32>(205, 140, 295, 175), 0, BUTTON_CHAIN_ALWAYS, L"全时点");
	btnChainWhenAvail = env->addButton(irr::core::rect<irr::s32>(205, 180, 295, 215), 0, BUTTON_CHAIN_WHENAVAIL, L"可用");
	btnChainIgnore->setIsPushButton(true);
	btnChainAlways->setIsPushButton(true);
	btnChainWhenAvail->setIsPushButton(true);
	btnChainIgnore->setVisible(false);
	btnChainAlways->setVisible(false);
	btnChainWhenAvail->setVisible(false);
	//shuffle
	btnShuffle = env->addButton(irr::core::rect<irr::s32>(205, 230, 295, 265), 0, BUTTON_CMD_SHUFFLE, dataManager.GetSysString(1297));
	btnShuffle->setVisible(false);
	//cancel or finish
	btnCancelOrFinish = env->addButton(irr::core::rect<irr::s32>(205, 230, 295, 265), 0, BUTTON_CANCEL_OR_FINISH, dataManager.GetSysString(1295));
	btnCancelOrFinish->setVisible(false);
	//big picture
	wBigCard = env->addWindow(irr::core::rect<irr::s32>(0, 0, 0, 0), false, L"");
	wBigCard->getCloseButton()->setVisible(false);
	wBigCard->setDrawTitlebar(false);
	wBigCard->setDrawBackground(false);
	wBigCard->setVisible(false);
	imgBigCard = env->addImage(irr::core::rect<irr::s32>(0, 0, 0, 0), wBigCard);
	imgBigCard->setScaleImage(false);
	imgBigCard->setUseAlphaChannel(true);
	btnBigCardOriginalSize = env->addButton(irr::core::rect<irr::s32>(205, 100, 295, 135), 0, BUTTON_BIG_CARD_ORIG_SIZE, dataManager.GetSysString(1443));
	btnBigCardZoomIn = env->addButton(irr::core::rect<irr::s32>(205, 140, 295, 175), 0, BUTTON_BIG_CARD_ZOOM_IN, dataManager.GetSysString(1441));
	btnBigCardZoomOut = env->addButton(irr::core::rect<irr::s32>(205, 180, 295, 215), 0, BUTTON_BIG_CARD_ZOOM_OUT, dataManager.GetSysString(1442));
	btnBigCardClose = env->addButton(irr::core::rect<irr::s32>(205, 230, 295, 265), 0, BUTTON_BIG_CARD_CLOSE, dataManager.GetSysString(1440));
	btnBigCardOriginalSize->setVisible(false);
	btnBigCardZoomIn->setVisible(false);
	btnBigCardZoomOut->setVisible(false);
	btnBigCardClose->setVisible(false);
	//leave/surrender/exit
	btnLeaveGame = env->addButton(irr::core::rect<irr::s32>(205, 5, 295, 80), 0, BUTTON_LEAVE_GAME, L"");
	btnLeaveGame->setVisible(false);
	//tip
	stTip = env->addStaticText(L"", irr::core::rect<irr::s32>(0, 0, 150, 150), false, true, 0, -1, true);
	if(gameConf.modern_ui) {
		stTip->setOverrideColor(0xfff8fafc);
	} else {
		stTip->setBackgroundColor(0xc0ffffff);
	}
	stTip->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	stTip->setVisible(false);
	//tip for cards in select / display list
	stCardListTip = env->addStaticText(L"", irr::core::rect<irr::s32>(0, 0, 150, 150), false, true, wCardSelect, TEXT_CARD_LIST_TIP, true);
	if(gameConf.modern_ui) {
		stCardListTip->setOverrideColor(0xfff8fafc);
	} else {
		stCardListTip->setBackgroundColor(0xc0ffffff);
	}
	stCardListTip->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	stCardListTip->setVisible(false);
	device->setEventReceiver(&menuHandler);
	if(!soundManager.Init()) {
		chkEnableSound->setChecked(false);
		chkEnableSound->setEnabled(false);
		chkEnableSound->setVisible(false);
		chkEnableMusic->setChecked(false);
		chkEnableMusic->setEnabled(false);
		chkEnableMusic->setVisible(false);
		scrSoundVolume->setVisible(false);
		scrMusicVolume->setVisible(false);
		chkMusicMode->setEnabled(false);
		chkMusicMode->setVisible(false);
	}
	SwapYesNoButtons(gameConf.swap_yes_no_button);
	env->getSkin()->setFont(guiFont, irr::gui::EGDF_DEFAULT);
	env->getSkin()->setFont(guiFont, irr::gui::EGDF_BUTTON);
	env->getSkin()->setFont(titleFont ? titleFont : guiFont, irr::gui::EGDF_WINDOW);
	env->setFocus(wMainMenu);
	if(!gameConf.modern_ui) {
		for (int i = 0; i < irr::gui::EGDC_COUNT; ++i) {
			auto col = env->getSkin()->getColor((irr::gui::EGUI_DEFAULT_COLOR)i);
			col.setAlpha(224);
			env->getSkin()->setColor((irr::gui::EGUI_DEFAULT_COLOR)i, col);
		}
	}
	for (auto ptr : editbox_list)
		ptr->setMax(LEN_CHAT_MSG - 1);
	window_size = driver->getScreenSize();
	xScale = window_size.Width / static_cast<float>(GAME_WINDOW_WIDTH);
	yScale = window_size.Height / static_cast<float>(GAME_WINDOW_HEIGHT);
	gMutex.lock();
	OnResize();
	gMutex.unlock();
	return true;
}
void Game::MainLoop() {
	wchar_t cap[256];
	camera = smgr->addCameraSceneNode(0);
	irr::core::matrix4 mProjection;
	BuildProjectionMatrix(mProjection, gameConf.proj_left, gameConf.proj_right, gameConf.proj_bottom, gameConf.proj_top, 1.0f, 100.0f);
	camera->setProjectionMatrix(mProjection);

	mProjection.buildCameraLookAtMatrixLH(
		irr::core::vector3df(gameConf.cam_x, gameConf.cam_y, gameConf.cam_z),
		irr::core::vector3df(gameConf.cam_look_x, gameConf.cam_look_y, gameConf.cam_look_z),
		irr::core::vector3df(0, 0, 1));
	camera->setViewMatrixAffector(mProjection);
	smgr->setAmbientLight(irr::video::SColorf(1.0f, 1.0f, 1.0f));
	float atkframe = 0.1f;
	int fps = 0;
	auto lastFpsTime = std::chrono::steady_clock::now();
#ifdef _WIN32
	HANDLE hWaitTimer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE);
	bool useHighResTimer = (hWaitTimer != NULL);
	if(!useHighResTimer)
		timeBeginPeriod(1);
#endif
	auto lastFrameTime = std::chrono::steady_clock::now();
	constexpr auto targetFrameDuration = std::chrono::microseconds(16667);
	while(device->run()) {
		auto size = driver->getScreenSize();
		if(window_size != size) {
			window_size = size;
			xScale = window_size.Width / static_cast<float>(GAME_WINDOW_WIDTH);
			yScale = window_size.Height / static_cast<float>(GAME_WINDOW_HEIGHT);
			gMutex.lock();
			OnResize();
			gMutex.unlock();
		}
		linePattern = (linePattern + 1) % 30;
		stippleMask = (stippleMask << 1) | (stippleMask >> 15);
		atkframe += 0.1f;
		if(atkframe > 6.2832f)
			atkframe -= 6.2832f;
		atkdy = (float)sin(atkframe);
		driver->beginScene(true, true, irr::video::SColor(0, 0, 0, 0));
		gMutex.lock();
		if(!dInfo.isStarted && (cam_shake_dirty || atk_beam_active || atk_motion_active || atk_impact_frame > 0)) {
			ResetAttackEffects();
			UpdateCameraShake();
		}
		if(dInfo.isStarted) {
			UpdateCameraShake();
			UpdateAttackMotion();
			if(dInfo.isFinished && showcardcode == 1)
				soundManager.PlayBGM(BGM_WIN);
			else if(dInfo.isFinished && (showcardcode == 2 || showcardcode == 3))
				soundManager.PlayBGM(BGM_LOSE);
			else if(dInfo.lp[0] > 0 && dInfo.lp[0] <= dInfo.lp[1] / 2)
				soundManager.PlayBGM(BGM_DISADVANTAGE);
			else if(dInfo.lp[0] > 0 && dInfo.lp[0] >= dInfo.lp[1] * 2)
				soundManager.PlayBGM(BGM_ADVANTAGE);
			else
				soundManager.PlayBGM(BGM_DUEL);
			DrawBackImage(imageManager.tBackGround);
			DrawBackGround();
			DrawCards();
			if(gameConf.modern_ui) {
				DrawModernAttackReadyMarkers();
				DrawAttackEffects();
			}
			DrawMisc();
			smgr->drawAll();
			driver->setMaterial(irr::video::IdentityMaterial);
			driver->clearZBuffer();
		} else if(is_building) {
			soundManager.PlayBGM(BGM_DECK);
			DrawBackImage(imageManager.tBackGround_deck);
			DrawDeckBd();
		} else {
			soundManager.PlayBGM(BGM_MENU);
			DrawBackImage(imageManager.tBackGround_menu);
		}
		DrawGUI();
		DrawSpec();
		gMutex.unlock();
		if(signalFrame > 0) {
			signalFrame--;
			if(!signalFrame)
				frameSignal.Set();
		}
		if(waitFrame >= 0) {
			waitFrame++;
			if(waitFrame % 90 == 0) {
				stHintMsg->setText(dataManager.GetSysString(1390));
			} else if(waitFrame % 90 == 30) {
				stHintMsg->setText(dataManager.GetSysString(1391));
			} else if(waitFrame % 90 == 60) {
				stHintMsg->setText(dataManager.GetSysString(1392));
			}
		}
		driver->endScene();
		if(closeSignal.TryWait())
			CloseDuelWindow();
		fps++;
		auto targetTime = lastFrameTime + targetFrameDuration;
		auto now = std::chrono::steady_clock::now();
		if(now < targetTime) {
#ifdef _WIN32
			if(useHighResTimer)
			{
				auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(targetTime - now);
				if(remaining.count() > 1500) {
					LARGE_INTEGER dueTime;
					dueTime.QuadPart = -(LONGLONG)(remaining.count() - 1000) * 10;
					if(SetWaitableTimer(hWaitTimer, &dueTime, 0, NULL, NULL, FALSE))
						WaitForSingleObject(hWaitTimer, INFINITE);
				}
			}
			else
#endif
			{
				auto sleepTime = targetTime - now - std::chrono::milliseconds(2);
				if(sleepTime > std::chrono::milliseconds(0)) {
					std::this_thread::sleep_for(sleepTime);
				}
			}
			// Spin-wait for sub-millisecond precision.
			// If the window is inactive, sleep 1ms per iteration to avoid wasting CPU.
			while(std::chrono::steady_clock::now() < targetTime) {
				if(device->isWindowActive())
					CPU_PAUSE();
				else
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
		}
		lastFrameTime = targetTime;
		now = std::chrono::steady_clock::now();
		if(now - targetTime > targetFrameDuration)
			lastFrameTime = now;
		if(now - lastFpsTime >= std::chrono::milliseconds(1000)) {
			myswprintf(cap, L"YGOPro-HTmod FPS: %d", fps);
			device->setWindowCaption(cap);
			fps = 0;
			lastFpsTime += std::chrono::milliseconds(1000);
			if(now - lastFpsTime > std::chrono::milliseconds(1000))
				lastFpsTime = now;
			if(dInfo.time_player == 0 || dInfo.time_player == 1)
				if(dInfo.time_left[dInfo.time_player]) {
					dInfo.time_left[dInfo.time_player]--;
					RefreshTimeDisplay();
				}
		}
		if (DuelClient::try_needed) {
			DuelClient::try_needed = false;
			DuelClient::StartClient(DuelClient::temp_ip, DuelClient::temp_port, false);
		}
	}
#ifdef _WIN32
	if(useHighResTimer)
		CloseHandle(hWaitTimer);
	else
		timeEndPeriod(1);
#endif
	DuelClient::StopClient(CLIENT_CLOSE_REASON_EXIT);
	if(dInfo.isSingleMode)
		SingleMode::StopPlay(true);
	std::this_thread::sleep_for(std::chrono::milliseconds(practice_mode ? 80 : 500));
	SaveConfig();
	device->drop();
}
void Game::RefreshTimeDisplay() {
	for(int i = 0; i < 2; ++i) {
		if(dInfo.time_left[i] && dInfo.time_limit) {
			if(dInfo.time_left[i] >= dInfo.time_limit / 2)
				dInfo.time_color[i] = 0xffffffff;
			else if(dInfo.time_left[i] >= dInfo.time_limit / 3)
				dInfo.time_color[i] = 0xffffff00;
			else if(dInfo.time_left[i] >= dInfo.time_limit / 6)
				dInfo.time_color[i] = 0xffff7f00;
			else
				dInfo.time_color[i] = 0xffff0000;
		} else
			dInfo.time_color[i] = 0xffffffff;
	}
	myswprintf(dInfo.str_time_left[0], L"%d", dInfo.time_left[0]);
	myswprintf(dInfo.str_time_left[1], L"%d", dInfo.time_left[1]);
}
void Game::BuildProjectionMatrix(irr::core::matrix4& mProjection, irr::f32 left, irr::f32 right, irr::f32 bottom, irr::f32 top, irr::f32 znear, irr::f32 zfar) {
	for(int i = 0; i < 16; ++i)
		mProjection[i] = 0;
	mProjection[0] = 2.0f * znear / (right - left);
	mProjection[5] = 2.0f * znear / (top - bottom);
	mProjection[8] = (left + right) / (left - right);
	mProjection[9] = (top + bottom) / (bottom - top);
	mProjection[10] = zfar / (zfar - znear);
	mProjection[11] = 1.0f;
	mProjection[14] = znear * zfar / (znear - zfar);
}
void Game::FixFontGlitch() {
	if(textFont)
		textFont->setTransparency(true);
	if(guiFont)
		guiFont->setTransparency(true);
	if(titleFont)
		titleFont->setTransparency(true);
	if(zoneMiniFont)
		zoneMiniFont->setTransparency(true);
}
// Wrapper for source files which don't include CGUITTFont.
irr::core::dimension2d<irr::u32> Game::GetGUIFontDimension(const wchar_t* text) const {
	return guiFont->getDimension(text);
}
void Game::InitStaticText(irr::gui::IGUIStaticText* pControl, irr::u32 cWidth, irr::u32 cHeight, irr::gui::CGUITTFont* font, const wchar_t* text) {
	std::wstring format_text;
	format_text = SetStaticText(pControl, cWidth, font, text);
	if(font->getDimension(format_text.c_str()).Height <= cHeight) {
		scrCardText->setVisible(false);
		if(env->hasFocus(scrCardText))
			env->removeFocus(scrCardText);
		return;
	}
	irr::u32 fontheight = font->getDimension(L"A").Height + font->getKerningHeight();
	irr::u32 step = (font->getDimension(format_text.c_str()).Height - cHeight) / fontheight + 1;
	scrCardText->setVisible(true);
	scrCardText->setMin(0);
	scrCardText->setMax(step);
	scrCardText->setPos(0);
}
std::wstring Game::SetStaticText(irr::gui::IGUIStaticText* pControl, irr::u32 cWidth, irr::gui::CGUITTFont* font, const wchar_t* text, irr::u32 pos) {
	if(pControl && pControl != stText && pControl != stTip && pControl != stCardListTip) {
		irr::s32 ctrlW = pControl->getRelativePosition().getWidth();
		if(ctrlW > 40 && static_cast<irr::u32>(ctrlW - 16) > cWidth)
			cWidth = static_cast<irr::u32>(ctrlW - 16);
	}
	irr::u32 _width = 0, _height = 0;
	wchar_t prev = 0;
	std::wstring result;
	result.reserve(4096);
	const bool track_card_text = pControl && pControl == stText;
	std::vector<size_t> card_text_index;
	if(track_card_text)
		card_text_index.reserve(4096);
	const size_t no_source_index = static_cast<size_t>(-1);
	auto push_result = [&](wchar_t c, size_t source_index) {
		result.push_back(c);
		if(track_card_text)
			card_text_index.push_back(source_index);
	};
	auto clear_result = [&]() {
		result.clear();
		if(track_card_text)
			card_text_index.clear();
	};
	const size_t text_len = std::wcslen(text);

	for(size_t i = 0; i < text_len ; ++i) {
		wchar_t c = text[i];
		irr::u32 w = font->getCharDimension(c).Width + font->getKerningWidth(c, prev);
		prev = c;
		if (c == L'\r') {
			continue;
		}
		if (c == L'\n') {
			push_result(L'\n', i);
			_width = 0;
			_height++;
			prev = 0;
			if (_height == pos)
				clear_result();
			continue;
		}
		if (_width > 0 && _width + w > cWidth) {
			push_result(L'\n', no_source_index);
			_width = 0;
			_height++;
			prev = 0;
			if (_height == pos)
				clear_result();
		}
		_width += w;
		push_result(c, i);
	}
	if(track_card_text) {
		formatted_card_text = result;
		formatted_card_text_index = std::move(card_text_index);
	}
	if (pControl) {
		pControl->setText(result.c_str());
		if(pControl == stQMessage || pControl == stMessage || pControl == stACMessage || pControl == stSurrenderMessage)
			popup_raw_text[pControl] = { text ? std::wstring(text) : std::wstring(), result };
	}
	return result;
}

static bool MatchAt(const std::wstring& text, size_t offset, const std::wstring& needle) {
	if(needle.empty() || offset + needle.size() > text.size())
		return false;
	return text.compare(offset, needle.size(), needle) == 0;
}

static void TrimLineEnd(std::wstring& text) {
	while(!text.empty() && (text.back() == L'\r' || text.back() == L'\n'))
		text.pop_back();
}

void Game::RefreshCardTextSearchLinks() {
	card_text_search_links.clear();
	if(!showingtext)
		return;
	std::wstring open_quote = dataManager.GetSysString(8);
	std::wstring close_quote = dataManager.GetSysString(9);
	TrimLineEnd(open_quote);
	TrimLineEnd(close_quote);
	if(open_quote.empty() || open_quote == dataManager.unknown_string)
		open_quote = L"\u300c";
	if(close_quote.empty() || close_quote == dataManager.unknown_string)
		close_quote = L"\u300d";
	std::wstring text = showingtext;
	std::vector<size_t> quote_stack;
	const bool same_quote = open_quote == close_quote;
	bool invalid_quote = false;
	for(size_t i = 0; i < text.size();) {
		if(MatchAt(text, i, open_quote)) {
			if(same_quote && !quote_stack.empty()) {
				size_t start = quote_stack.back();
				quote_stack.pop_back();
				size_t content_start = start + open_quote.size();
				if(i > content_start) {
					CardTextSearchLink link;
					link.start = content_start;
					link.end = i;
					link.text = text.substr(content_start, i - content_start);
					card_text_search_links.push_back(std::move(link));
				}
			} else {
				quote_stack.push_back(i);
			}
			i += open_quote.size();
			continue;
		}
		if(!same_quote && MatchAt(text, i, close_quote)) {
			if(quote_stack.empty()) {
				invalid_quote = true;
				break;
			}
			size_t start = quote_stack.back();
			quote_stack.pop_back();
			size_t content_start = start + open_quote.size();
			if(i > content_start) {
				CardTextSearchLink link;
				link.start = content_start;
				link.end = i;
				link.text = text.substr(content_start, i - content_start);
				card_text_search_links.push_back(std::move(link));
			}
			i += close_quote.size();
			continue;
		}
		++i;
	}
	if(invalid_quote || !quote_stack.empty())
		card_text_search_links.clear();
}

bool Game::ShouldShowCardTextSearchLinks() const {
	if(!stText)
		return false;
	if(wBigCard && wBigCard->isVisible())
		return false;
	if(is_building && !is_siding) {
		return wInfos && wInfos->isVisible() && wInfos->getActiveTab() == 0
			&& !wQuery->isVisible() && !wCategories->isVisible() && !wLinkMarks->isVisible()
			&& !wDeckManage->isVisible() && !wDMQuery->isVisible() && !wDeckCode->isVisible();
	}
	if(dInfo.isStarted && !is_building) {
		if(duel_cardinfo_docked)
			return wDuelCardInfo && wDuelCardInfo->isVisible() && stText->isVisible();
		return wInfos && wInfos->isVisible() && wInfos->getActiveTab() == 0;
	}
	return false;
}

void Game::CollectCardTextSearchSegments(std::vector<CardTextSearchSegment>& segments) const {
	segments.clear();
	if(!ShouldShowCardTextSearchLinks() || card_text_search_links.empty() || formatted_card_text.empty()
			|| formatted_card_text.size() != formatted_card_text_index.size())
		return;
	irr::core::recti text_rect = stText->getAbsolutePosition();
	const irr::s32 line_height = guiFont->getDimension(L"A").Height;
	const size_t no_source_index = static_cast<size_t>(-1);
	for(size_t link_index = 0; link_index < card_text_search_links.size(); ++link_index) {
		const auto& link = card_text_search_links[link_index];
		irr::s32 x = text_rect.UpperLeftCorner.X;
		irr::s32 y = text_rect.UpperLeftCorner.Y;
		irr::s32 run_start = 0;
		irr::s32 run_end = 0;
		bool in_run = false;
		std::wstring run_text;
		wchar_t prev = 0;
		auto flush_run = [&]() {
			if(!in_run || run_text.empty())
				return;
			CardTextSearchSegment segment;
			segment.rect = irr::core::recti(run_start, y, run_end, y + line_height);
			segment.link_index = link_index;
			segment.text = run_text;
			segments.push_back(std::move(segment));
			in_run = false;
			run_text.clear();
		};
		for(size_t i = 0; i < formatted_card_text.size(); ++i) {
			wchar_t c = formatted_card_text[i];
			if(c == L'\n') {
				flush_run();
				x = text_rect.UpperLeftCorner.X;
				y += line_height;
				prev = 0;
				continue;
			}
			irr::s32 char_start = x + guiFont->getKerningWidth(c, prev);
			irr::s32 char_end = char_start + guiFont->getCharDimension(c).Width;
			x = char_end;
			size_t source_index = formatted_card_text_index[i];
			bool in_link = source_index != no_source_index && source_index >= link.start && source_index < link.end;
			if(in_link) {
				if(!in_run) {
					in_run = true;
					run_start = char_start;
					run_text.clear();
				}
				run_end = char_end;
				run_text.push_back(c);
			} else {
				flush_run();
			}
			prev = c;
		}
		flush_run();
	}
}

bool Game::GetCardTextSearchTextAt(const irr::core::vector2di& point, std::wstring& text) const {
	std::vector<CardTextSearchSegment> segments;
	CollectCardTextSearchSegments(segments);
	size_t best_link = static_cast<size_t>(-1);
	size_t best_length = static_cast<size_t>(-1);
	for(const auto& segment : segments) {
		if(!segment.rect.isPointInside(point))
			continue;
		const auto& link = card_text_search_links[segment.link_index];
		size_t length = link.end - link.start;
		if(length < best_length) {
			best_length = length;
			best_link = segment.link_index;
		}
	}
	if(best_link == static_cast<size_t>(-1))
		return false;
	text = card_text_search_links[best_link].text;
	return true;
}
static bool IsCaseInsensitiveEqual(const char* a, const char* b) {
	const size_t len = std::strlen(b);
	return std::strlen(a) == len && mystrncasecmp(a, b, len) == 0;
}
static bool IsTextOverlayDBName(const char* name) {
	return IsCaseInsensitiveEqual(name, "sc_official.cdb") || IsCaseInsensitiveEqual(name, "zzz_sc_official.cdb");
}
void Game::LoadExpansions(const char* expansions_path, std::vector<std::string>* deferred_text_dbs, std::vector<std::string>* deferred_strings) {
	bool lflist_changed = false;
	bool server_list_changed = false;
	std::vector<std::string> local_deferred_text_dbs;
	std::vector<std::string> local_deferred_strings;
	auto& text_dbs_out = deferred_text_dbs ? *deferred_text_dbs : local_deferred_text_dbs;
	auto& strings_out = deferred_strings ? *deferred_strings : local_deferred_strings;

	auto processArchive = [&](irr::io::IFileArchive* archiveObj) {
		auto archive = archiveObj->getFileList();
		auto packStart = deckBuilder.expansionPacks.size();
		for(irr::u32 j = 0; j < archive->getFileCount(); ++j) {
			const char* name = archive->getFullFileName(j).c_str();
			auto createReader = [&]() {
				return archiveObj->createAndOpenFile(name);
			};
			if (IsExtension(name, ".cdb")) {
				auto reader = createReader();
				if (reader == nullptr) {
					mysnprintf(dataManager.errmsg, "File does not exist or failed to unzip: %s", name);
				}
				if (reader == nullptr || !dataManager.LoadDB(reader)) {
					std::string errmsg = "Warning: Failed to load DB file in expansion archive (";
					errmsg.append(archiveObj->getArchiveName().c_str());
					errmsg.append(" : ");
					errmsg.append(name);
					errmsg.append(")! ");
					errmsg.append(dataManager.errmsg);
					ErrorLog(errmsg.c_str());
				}
				continue;
			}
			if (IsExtension(name, ".conf")) {
				auto reader = createReader();
				if(reader == nullptr)
					continue;
				if(!std::strcmp(name, "lflist.conf")) {
					deckManager.LoadLFListSingle(reader, true);
					lflist_changed = true;
				} else if(!std::strcmp(name, "servers.conf")) {
					dataManager.LoadServerList(reader);
					server_list_changed = true;
				} else {
					dataManager.LoadStrings(reader);
				}
				continue;
			}
			if (!std::strcmp(name, "corres_srv.ini")) {
				auto reader = createReader();
				if(reader) {
					dataManager.LoadCorresSrvIni(reader);
					server_list_changed = true;
				}
			}
			if (!mystrncasecmp(name, "pack/", 5) && IsExtension(name, ".ydk")) {
				wchar_t fname[1024];
				int len = BufferIO::DecodeUTF8(name, fname);
				// TODO: zip file may contain non-UTF8 file name. DecodeUTF8 can't parse it and returns 0.
				if (!len) {
					std::string errmsg = "Warning: Failed to decode deck file name in expansion archive (";
					errmsg.append(archiveObj->getArchiveName().c_str());
					errmsg.append(" : ");
					errmsg.append(name);
					errmsg.append(")! Please make sure the file name is UTF-8 encoded in the archive.");
					ErrorLog(errmsg.c_str());
					continue;
				}
				deckBuilder.expansionPacks.push_back(fname);
				continue;
			}
		}
		std::sort(deckBuilder.expansionPacks.begin() + packStart, deckBuilder.expansionPacks.end());
	};

	auto mountAndProcess = [&](const char* fpath) {
		irr::u32 countBefore = dataManager.IrrFileSystem->getFileArchiveCount();
		dataManager.IrrFileSystem->addFileArchive(fpath, false, false, irr::io::EFAT_ZIP);
		for(irr::u32 i = countBefore; i < dataManager.IrrFileSystem->getFileArchiveCount(); ++i)
			processArchive(dataManager.IrrFileSystem->getFileArchive(i));
	};

	if (IsExtension(expansions_path, ".zip") || IsExtension(expansions_path, ".ypk")) {
		mountAndProcess(expansions_path);
	} else {
		FileSystem::TraversalDir(expansions_path, [&](const char* name, bool isdir) {
			if (isdir)
				return;
			char fpath[1024];
			mysnprintf(fpath, "%s/%s", expansions_path, name);
			if (IsExtension(name, ".cdb")) {
				if (IsTextOverlayDBName(name)) {
					text_dbs_out.emplace_back(fpath);
					return;
				}
				if (!dataManager.LoadDB(fpath)) {
					std::string errmsg = "Warning: Failed to load DB file on disk (";
					errmsg.append(fpath);
					errmsg.append(")! ");
					errmsg.append(dataManager.errmsg);
					mainGame->ErrorLog(errmsg.c_str());
				}
				return;
			}
			if (IsExtension(name, ".conf")) {
				if(!std::strcmp(name, "lflist.conf")) {
					deckManager.LoadLFListSingle(fpath, true);
					lflist_changed = true;
				} else if(!std::strcmp(name, "servers.conf")) {
					dataManager.LoadServerList(fpath);
					server_list_changed = true;
				} else if(IsCaseInsensitiveEqual(name, "strings.conf")) {
					strings_out.emplace_back(fpath);
				} else {
					dataManager.LoadStrings(fpath);
				}
				return;
			}
			if (!std::strcmp(name, "corres_srv.ini")) {
				dataManager.LoadCorresSrvIni(fpath);
				server_list_changed = true;
				return;
			}
			if (IsExtension(name, ".zip") || IsExtension(name, ".ypk")) {
				mountAndProcess(fpath);
				return;
			}
		});
	}

	if (!deferred_strings) {
		for (const auto& fpath : local_deferred_strings) {
			dataManager.LoadStrings(fpath.c_str());
		}
	}
	if (!deferred_text_dbs) {
		for (const auto& fpath : local_deferred_text_dbs) {
			if (!dataManager.LoadTextOverlayDB(fpath.c_str())) {
				std::string errmsg = "Warning: Failed to load text overlay DB file on disk (";
				errmsg.append(fpath);
				errmsg.append(")! ");
				errmsg.append(dataManager.errmsg);
				mainGame->ErrorLog(errmsg.c_str());
			}
		}
	}

	if(lflist_changed)
		RefreshLFList();
	if(server_list_changed)
		RefreshServerList();
}
void Game::LoadExpansionsAll() {
	auto list = GetExpansionsListU();
	std::vector<std::string> deferred_text_dbs;
	std::vector<std::string> deferred_strings;
	for (const auto& exp : list) {
		LoadExpansions(exp.c_str(), &deferred_text_dbs, &deferred_strings);
	}
	for (const auto& fpath : deferred_strings) {
		dataManager.LoadStrings(fpath.c_str());
	}
	for (const auto& fpath : deferred_text_dbs) {
		if (!dataManager.LoadTextOverlayDB(fpath.c_str())) {
			std::string errmsg = "Warning: Failed to load text overlay DB file on disk (";
			errmsg.append(fpath);
			errmsg.append(")! ");
			errmsg.append(dataManager.errmsg);
			mainGame->ErrorLog(errmsg.c_str());
		}
	}
}
std::vector<std::wstring> Game::GetExpansionsList(const wchar_t* suffix) {
	if(!suffix)
		return expansions_list;
	std::vector<std::wstring> list;
	wchar_t buf[1024];
	for(const auto& exp : expansions_list) {
		myswprintf(buf, L"%ls%ls", exp.c_str(), suffix);
		list.push_back(buf);
	}
	return list;
}
std::vector<std::string> Game::GetExpansionsListU(const char* suffix) {
	auto list = GetExpansionsList(nullptr);
	std::vector<std::string> expansions_list_u;
	char exp_u[1024];
	char exp_u2[1024];
	for (const auto& exp : list) {
		BufferIO::EncodeUTF8(exp.c_str(), exp_u);
		if(!suffix)
			expansions_list_u.push_back(exp_u);
		else {
			std::snprintf(exp_u2, sizeof exp_u2, "%s%s", exp_u, suffix);
			expansions_list_u.push_back(exp_u2);
		}
	}
	return expansions_list_u;
}
void Game::RefreshCategoryDeck(irr::gui::IGUIComboBox* cbCategory, irr::gui::IGUIComboBox* cbDeck, bool selectlastused) {
	cbCategory->clear();
	cbCategory->addItem(dataManager.GetSysString(1450));
	cbCategory->addItem(dataManager.GetSysString(1451));
	cbCategory->addItem(dataManager.GetSysString(1452));
	cbCategory->addItem(dataManager.GetSysString(1453));
	FileSystem::TraversalDir(FileSystem::UserDataPathW(L"deck").c_str(), [cbCategory](const wchar_t* name, bool isdir) {
		if(isdir) {
			cbCategory->addItem(name);
		}
	});
	cbCategory->setSelected(2);
	if(selectlastused) {
		for(size_t i = 0; i < cbCategory->getItemCount(); ++i) {
			if(!std::wcscmp(cbCategory->getItem(i), gameConf.lastcategory)) {
				cbCategory->setSelected(i);
				break;
			}
		}
	}
	RefreshDeck(cbCategory, cbDeck);
	if(selectlastused) {
		for(size_t i = 0; i < cbDeck->getItemCount(); ++i) {
			if(!std::wcscmp(cbDeck->getItem(i), gameConf.lastdeck)) {
				cbDeck->setSelected(i);
				break;
			}
		}
	}
}
void Game::RefreshDeck(irr::gui::IGUIComboBox* cbCategory, irr::gui::IGUIComboBox* cbDeck) {
	if(cbCategory != cbDBCategory && cbCategory->getSelected() == 0) {
		// can't use pack list in duel
		cbDeck->clear();
		return;
	}
	wchar_t catepath[1024];
	DeckManager::GetCategoryPath(catepath, cbCategory->getSelected(), cbCategory->getText(), 1024);
	cbDeck->clear();
	RefreshDeck(catepath, [cbDeck](const wchar_t* item) { cbDeck->addItem(item); });
}
void Game::RefreshDeck(const wchar_t* deckpath, const std::function<void(const wchar_t*)>& additem) {
	bool isPack = !mywcsncasecmp(deckpath, L"pack", 5); // match 4 chars + 1 null terminator
	if(isPack) {
		for(auto& pack : deckBuilder.expansionPacks) {
			// add pack/xxx.ydk
			additem(pack.substr(5, pack.size() - 9).c_str());
		}
	}
	std::vector<std::wstring> localPacks;
	FileSystem::TraversalDir(deckpath, [additem, isPack, &localPacks](const wchar_t* name, bool isdir) {
		if (!isdir && IsExtension(name, L".ydk")) {
			wchar_t deckname[256]{};
			BufferIO::CopyWideString(name, deckname, std::wcslen(name) - 4);
			if(isPack)
				localPacks.emplace_back(deckname);
			else
				additem(deckname);
		}
	});
	std::sort(localPacks.rbegin(), localPacks.rend());
	for(const auto& pack : localPacks)
		additem(pack.c_str());
}
void Game::RefreshReplay() {
	lstReplayList->clear();
	FileSystem::TraversalDir(FileSystem::UserDataPathW(L"replay").c_str(), [this](const wchar_t* name, bool isdir) {
		if (!isdir && IsExtension(name, L".yrp")) {
			lstReplayList->addItem(name);
		} else if (isdir && std::wcscmp(name, L".") != 0 && std::wcscmp(name, L"..") != 0) {
			std::wstring subdir = FileSystem::UserDataPathW((std::wstring(L"replay/") + name).c_str());
			std::wstring prefix = std::wstring(name) + L"/";
			FileSystem::TraversalDir(subdir.c_str(), [this, &prefix](const wchar_t* sub_name, bool sub_isdir) {
				if (!sub_isdir && IsExtension(sub_name, L".yrp"))
					lstReplayList->addItem((prefix + sub_name).c_str());
			});
		}
	});
}
void Game::RefreshSingleplay() {
	lstSinglePlayList->clear();
	stSinglePlayInfo->setText(L"");
	FileSystem::TraversalDir(L"./single", [this](const wchar_t* name, bool isdir) {
		if(!isdir && IsExtension(name, L".lua"))
			lstSinglePlayList->addItem(name);
	});
}
void Game::RefreshLocales() {
	cbLocale->clear();
	cbLocale->addItem(L"default");
	FileSystem::TraversalDir(L"./locales", [this](const wchar_t* name, bool isdir) {
		if(isdir && wcscmp(name, L".") && wcscmp(name, L".."))
			cbLocale->addItem(name);
	});
	for(size_t i = 0; i < cbLocale->getItemCount(); ++i) {
		if(!wcscmp(cbLocale->getItem(i), gameConf.locale)) {
			cbLocale->setSelected(i);
			break;
		}
	}
}
void Game::RefreshSkins() {
	cbSkin->clear();
	cbSkin->addItem(dataManager.GetSysString(1310));
	cbSkin->addItem(dataManager.GetSysString(1491));

	CGUISkinSystem skinList(L"skin", device);
	auto skins = skinList.listSkins();
	for(size_t i = 0; i < skins.size(); ++i)
		cbSkin->addItem(skins[i].c_str());

	if(gameConf.skin_index < 0) {
		cbSkin->setSelected(1);
	} else if(gameConf.skin_index == 0) {
		cbSkin->setSelected(0);
	} else if(static_cast<size_t>(gameConf.skin_index) <= skins.size()) {
		cbSkin->setSelected(skins.size() - gameConf.skin_index + 2);
	} else {
		cbSkin->setSelected(0);
	}
}
void Game::RefreshLFList() {
	cbLFlist->clear();
	for(unsigned int i = 0; i < deckManager._lfList.size(); ++i)
		cbLFlist->addItem(deckManager._lfList[i].listName.c_str());
	cbLFlist->setEnabled(gameConf.use_lflist);
	const int selected = gameConf.use_lflist ? gameConf.default_lflist : cbLFlist->getItemCount() - 1;
	cbLFlist->setSelected(selected);
	cbHostLFlist->clear();
	for(unsigned int i = 0; i < deckManager._lfList.size(); ++i)
		cbHostLFlist->addItem(deckManager._lfList[i].listName.c_str(), deckManager._lfList[i].hash);
	cbHostLFlist->setSelected(selected);
	if(is_building)
		deckBuilder.filterList = &deckManager._lfList[selected];
}
void Game::RefreshBot() {
	if(!gameConf.enable_bot_mode)
		return;
	botInfo.clear();
	FILE* fp = myfopen(GetLocaleDir("bot.conf"), "r");
	if(!fp)
		fp = myfopen("bot.conf", "r");
	char linebuf[256]{};
	char strbuf[256]{};
	if(fp) {
		while(std::fgets(linebuf, 256, fp)) {
			if(linebuf[0] == '#')
				continue;
			if(linebuf[0] == '!') {
				BotInfo newinfo;
				if (std::sscanf(linebuf, "!%240[^\n]", strbuf) != 1)
					continue;
				BufferIO::DecodeUTF8(strbuf, newinfo.name);
				if (!std::fgets(linebuf, 256, fp))
					break;
				if (std::sscanf(linebuf, "%240[^\n]", strbuf) != 1)
					continue;
#ifndef _WIN32
				bool skipRandom = !!strstr(strbuf, "Random=");
#endif
				BufferIO::DecodeUTF8(strbuf, newinfo.command);
				if (!std::fgets(linebuf, 256, fp))
					break;
				if (std::sscanf(linebuf, "%240[^\n]", strbuf) != 1)
					continue;
				BufferIO::DecodeUTF8(strbuf, newinfo.desc);
				if (!std::fgets(linebuf, 256, fp))
					break;
#ifndef _WIN32
				if(skipRandom) {
					continue;
				}
#endif
				newinfo.support_master_rule_3 = !!std::strstr(linebuf, "SUPPORT_MASTER_RULE_3");
				newinfo.support_new_master_rule = !!std::strstr(linebuf, "SUPPORT_NEW_MASTER_RULE");
				newinfo.support_master_rule_2020 = !!std::strstr(linebuf, "SUPPORT_MASTER_RULE_2020");
				newinfo.select_deckfile = !!std::strstr(linebuf, "SELECT_DECKFILE");
				int rule = cbBotRule->getSelected() + 3;
				if((rule == 3 && newinfo.support_master_rule_3)
					|| (rule == 4 && newinfo.support_new_master_rule)
					|| (rule == 5 && newinfo.support_master_rule_2020))
					botInfo.push_back(newinfo);
				continue;
			}
		}
		std::fclose(fp);
	}
	lstBotList->clear();
	stBotInfo->setText(L"");
	cbBotDeckCategory->setVisible(false);
	cbBotDeck->setVisible(false);
	for(unsigned int i = 0; i < botInfo.size(); ++i) {
		lstBotList->addItem(botInfo[i].name);
	}
	if(botInfo.size() == 0) {
		SetStaticText(stBotInfo, 200, guiFont, dataManager.GetSysString(1385));
	}
	else {
		RefreshCategoryDeck(cbBotDeckCategory, cbBotDeck);
	}
}
void Game::RefreshServerList() {
	lstServerList->clear();
	for (const auto& pair : dataManager._serverStrings) {
		const wchar_t* key = pair.first.c_str();
		lstServerList->addItem(key);
	}
}
bool Game::LoadConfigFromFile(const char* file) {
	FILE* fp = myfopen(file, "r");
	if(!fp){
		return false;
	}
	char linebuf[CONFIG_LINE_SIZE]{};
	char strbuf[64]{};
	char valbuf[960]{};
	while(std::fgets(linebuf, sizeof linebuf, fp)) {
		if (std::sscanf(linebuf, "%63s = %959s", strbuf, valbuf) != 2)
			continue;
		if(!std::strcmp(strbuf, "antialias")) {
			gameConf.antialias = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "htmod_aa_init")) {
			gameConf.htmod_aa_init = std::strtol(valbuf, nullptr, 10) > 0;
		} else if(!std::strcmp(strbuf, "use_d3d")) {
			gameConf.use_d3d = std::strtol(valbuf, nullptr, 10) > 0;
#ifdef _OPENMP
		} else if (!std::strcmp(strbuf, "use_image_scale_multi_thread")) {
			gameConf.use_image_scale_multi_thread = std::strtol(valbuf, nullptr, 10) > 0;
#endif
		} else if (!std::strcmp(strbuf, "use_image_load_background_thread")) {
			gameConf.use_image_load_background_thread = std::strtol(valbuf, nullptr, 10) > 0;
		} else if(!std::strcmp(strbuf, "pro_version")) {
			PRO_VERSION = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "freever")) {
			gameConf.freever = std::strtol(valbuf, nullptr, 10) > 0;
		} else if(!std::strcmp(strbuf, "errorlog")) {
			gameConf.enable_log = std::strtol(valbuf, nullptr, 10) & 0xff;
		} else if(!std::strcmp(strbuf, "serverport")) {
			gameConf.serverport = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "lasthost")) {
			BufferIO::DecodeUTF8(valbuf, gameConf.lasthost);
		} else if(!std::strcmp(strbuf, "lastport")) {
			// for migration
			auto old_lastport = std::strtol(valbuf, nullptr, 10);
			wchar_t old_host[100];
			memcpy(old_host, gameConf.lasthost, sizeof(wchar_t) * 100);
			myswprintf(gameConf.lasthost, L"%ls:%d", old_host, old_lastport);
		} else if(!std::strcmp(strbuf, "automonsterpos")) {
			gameConf.chkMAutoPos = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "autospellpos")) {
			gameConf.chkSTAutoPos = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "randompos")) {
			gameConf.chkRandomPos = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "autochain")) {
			gameConf.chkAutoChain = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "waitchain")) {
			gameConf.chkWaitChain = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "showchain")) {
			gameConf.chkDefaultShowChain = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "mute_opponent")) {
			gameConf.chkIgnore1 = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "mute_spectators")) {
			gameConf.chkIgnore2 = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "use_lflist")) {
			gameConf.use_lflist = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "default_lflist")) {
			gameConf.default_lflist = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "default_rule")) {
			gameConf.default_rule = std::strtol(valbuf, nullptr, 10);
			if(gameConf.default_rule <= 0)
				gameConf.default_rule = YGOPRO_DEFAULT_DUEL_RULE;
		} else if(!std::strcmp(strbuf, "hide_setname")) {
			gameConf.hide_setname = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "hide_hint_button")) {
			gameConf.hide_hint_button = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "control_mode")) {
			gameConf.control_mode = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "draw_field_spell")) {
			gameConf.draw_field_spell = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "field_spell_alpha")) {
			gameConf.field_spell_alpha = std::max(0, std::min(100, static_cast<int>(std::strtol(valbuf, nullptr, 10))));
		} else if(!std::strcmp(strbuf, "separate_clear_button")) {
			gameConf.separate_clear_button = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "auto_search_limit")) {
			gameConf.auto_search_limit = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "search_multiple_keywords")) {
			gameConf.search_multiple_keywords = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "search_regex")) {
			gameConf.search_regex = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "ignore_deck_changes")) {
			gameConf.chkIgnoreDeckChanges = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "default_ot")) {
			gameConf.defaultOT = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "enable_bot_mode")) {
			gameConf.enable_bot_mode = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "bot_room_public")) {
			gameConf.bot_room_public = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "quick_animation")) {
			gameConf.quick_animation = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "auto_save_replay")) {
			gameConf.auto_save_replay = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "draw_single_chain")) {
			gameConf.draw_single_chain = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "solid_selection_line")) {
			gameConf.solid_selection_line = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "hide_player_name")) {
			gameConf.hide_player_name = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "prefer_expansion_script")) {
			gameConf.prefer_expansion_script = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "ask_mset")) {
			gameConf.ask_mset = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "swap_yes_no_button")) {
			gameConf.swap_yes_no_button = std::strtol(valbuf, nullptr, 10) > 0;
		} else if(!std::strcmp(strbuf, "window_maximized")) {
			gameConf.window_maximized = std::strtol(valbuf, nullptr, 10) > 0;
		} else if(!std::strcmp(strbuf, "window_width")) {
			gameConf.window_width = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "window_height")) {
			gameConf.window_height = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "resize_select_window")) {
			gameConf.resize_select_window = std::strtol(valbuf, nullptr, 10) > 0;
		} else if(!std::strcmp(strbuf, "confirm_card_select")) {
			gameConf.confirm_card_select = std::strtol(valbuf, nullptr, 10) > 0;
		} else if(!std::strcmp(strbuf, "resize_popup_menu")) {
			int val = std::strtol(valbuf, nullptr, 10);
			gameConf.resize_popup_menu = myclamp(val, 0, 5);
#ifdef YGOPRO_USE_AUDIO
		} else if(!std::strcmp(strbuf, "enable_sound")) {
			gameConf.enable_sound = std::strtol(valbuf, nullptr, 10) > 0;
		} else if(!std::strcmp(strbuf, "sound_volume")) {
			int vol = std::strtol(valbuf, nullptr, 10);
			gameConf.sound_volume = myclamp(vol, 0, 100);
		} else if(!std::strcmp(strbuf, "enable_music")) {
			gameConf.enable_music = std::strtol(valbuf, nullptr, 10) > 0;
		} else if(!std::strcmp(strbuf, "music_volume")) {
			int vol = std::strtol(valbuf, nullptr, 10);
			gameConf.music_volume = myclamp(vol, 0, 100);
		} else if(!std::strcmp(strbuf, "music_mode")) {
			gameConf.music_mode = std::strtol(valbuf, nullptr, 10);
#endif
		} else if(!std::strcmp(strbuf, "enable_pendulum_scale")) {
			gameConf.chkEnablePScale = strtol(valbuf, nullptr, 10);
		} else if (!std::strcmp(strbuf, "skin_index")) {
			gameConf.skin_index = atoi(valbuf);
		} else if (!std::strcmp(strbuf, "resolution_preset")) {
			gameConf.resolution_preset = std::strtol(valbuf, nullptr, 10);
		} else if (!std::strcmp(strbuf, "modern_ui")) {
			gameConf.modern_ui = std::strtol(valbuf, nullptr, 10) > 0;
		} else if (!std::strcmp(strbuf, "cam_x")) {
			gameConf.cam_x = std::strtof(valbuf, nullptr);
		} else if (!std::strcmp(strbuf, "cam_y")) {
			gameConf.cam_y = std::strtof(valbuf, nullptr);
		} else if (!std::strcmp(strbuf, "cam_z")) {
			gameConf.cam_z = std::strtof(valbuf, nullptr);
		} else if (!std::strcmp(strbuf, "cam_look_x")) {
			gameConf.cam_look_x = std::strtof(valbuf, nullptr);
		} else if (!std::strcmp(strbuf, "cam_look_y")) {
			gameConf.cam_look_y = std::strtof(valbuf, nullptr);
		} else if (!std::strcmp(strbuf, "cam_look_z")) {
			gameConf.cam_look_z = std::strtof(valbuf, nullptr);
		} else if (!std::strcmp(strbuf, "proj_left")) {
			gameConf.proj_left = std::strtof(valbuf, nullptr);
		} else if (!std::strcmp(strbuf, "proj_right")) {
			gameConf.proj_right = std::strtof(valbuf, nullptr);
		} else if (!std::strcmp(strbuf, "proj_bottom")) {
			gameConf.proj_bottom = std::strtof(valbuf, nullptr);
		} else if (!std::strcmp(strbuf, "proj_top")) {
			gameConf.proj_top = std::strtof(valbuf, nullptr);
		} else {
			// options allowing multiple words
			if (std::sscanf(linebuf, "%63s = %959[^\n]", strbuf, valbuf) != 2)
				continue;
			if (!std::strcmp(strbuf, "textfont")) {
				char* last_space = std::strrchr(valbuf, ' ');
				if (last_space == nullptr)
					continue;
				int fontsize = std::strtol(last_space + 1, nullptr, 10);
				if (fontsize > 0)
					gameConf.textfontsize = fontsize;
				*last_space = 0;
				BufferIO::CopyString(valbuf, gameConf.textfont);
			} else if (!std::strcmp(strbuf, "numfont")) {
				BufferIO::CopyString(valbuf, gameConf.numfont);
			} else if (!std::strcmp(strbuf, "nickname")) {
				BufferIO::DecodeUTF8(valbuf, gameConf.nickname);
			} else if (!std::strcmp(strbuf, "gamename")) {
				BufferIO::DecodeUTF8(valbuf, gameConf.gamename);
			} else if (!std::strcmp(strbuf, "roompass")) {
				BufferIO::DecodeUTF8(valbuf, gameConf.roompass);
			} else if (!std::strcmp(strbuf, "lastcategory")) {
				BufferIO::DecodeUTF8(valbuf, gameConf.lastcategory);
			} else if (!std::strcmp(strbuf, "lastdeck")) {
				BufferIO::DecodeUTF8(valbuf, gameConf.lastdeck);
			} else if (!std::strcmp(strbuf, "locale")) {
				BufferIO::DecodeUTF8(valbuf, gameConf.locale);
			} else if(!std::strcmp(strbuf, "bot_deck_path")) {
				BufferIO::DecodeUTF8(valbuf, gameConf.bot_deck_path);
			}
		}
	}
	return true;
}
void Game::LoadConfig() {
	if(!LoadConfigFromFile(FileSystem::UserDataPath("system.conf").c_str()) && !custom_userdata_dir.empty()) {
		LoadConfigFromFile("system.conf"); // fallback default config from workdir
	}
#ifdef YGOPRO_COMPAT_MYCARD
	if(!gameConf.locale || wcslen(gameConf.locale) <= 0)
#else // YGOPRO_COMPAT_MYCARD
	if(!LoadConfigFromFile(FileSystem::UserDataPath("system_user.conf").c_str()))
#endif
	{
		unsigned int lcid = 0;
#ifdef _WIN32
		lcid = ((unsigned int)GetSystemDefaultLangID()) & 0xff;
		switch(lcid) {
			case 0x04: {
				myswprintf(mainGame->gameConf.locale, L"%ls", L"zh-CN");
				break;
			}
			case 0x09: {
				myswprintf(mainGame->gameConf.locale, L"%ls", L"en-US");
				break;
			}
			case 0x0a: {
				myswprintf(mainGame->gameConf.locale, L"%ls", L"es-ES");
				break;
			}
			case 0x11: {
				myswprintf(mainGame->gameConf.locale, L"%ls", L"ja-JP");
				break;
			}
			case 0x12: {
				myswprintf(mainGame->gameConf.locale, L"%ls", L"ko-KR");
				break;
			}
			case 0x16: {
				myswprintf(mainGame->gameConf.locale, L"%ls", L"pt-BR");
				break;
			}
		}
#else
		/* temp broken
		char* locale_str = getenv("LANG");
		if(locale_str) {
			if(strstr(locale_str, "zh"))
				lcid = 0x04;
			else
			if(strstr(locale_str, "en"))
				lcid = 0x09;
			else
			if(strstr(locale_str, "es"))
				lcid = 0x0a;
			else
			if(strstr(locale_str, "ja"))
				lcid = 0x11;
			else
			if(strstr(locale_str, "ko"))
				lcid = 0x12;
			else
			if(strstr(locale_str, "pt"))
				lcid = 0x16;
		}
		*/
#endif
	}
	LoadConfigFromFile(FileSystem::UserDataPath("load-once.conf").c_str());
	if(!gameConf.htmod_aa_init) {
		if(gameConf.antialias < 4)
			gameConf.antialias = 4;
		gameConf.htmod_aa_init = true;
	}
	if(gameConf.resolution_preset == 0) {
#ifdef _WIN32
		int scrH = GetSystemMetrics(SM_CYSCREEN);
		if(scrH >= 1440)
			gameConf.resolution_preset = 1080;
		else if(scrH >= 1080)
			gameConf.resolution_preset = 900;
		else
			gameConf.resolution_preset = 720;
#else
		gameConf.resolution_preset = 720;
#endif
	}
	switch(gameConf.resolution_preset) {
		case 720:
			gameConf.window_width = 1280;
			gameConf.window_height = 720;
			break;
		case 900:
			gameConf.window_width = 1600;
			gameConf.window_height = 900;
			break;
		case 1080:
			gameConf.window_width = 1920;
			gameConf.window_height = 1080;
			break;
		case 1440:
			gameConf.window_width = 2560;
			gameConf.window_height = 1440;
			break;
		default:
			gameConf.resolution_preset = 720;
			gameConf.window_width = 1280;
			gameConf.window_height = 720;
			break;
	}
	gameConf.window_maximized = false;
}
void Game::SaveConfig() {
	FileSystem::RemoveFile(FileSystem::UserDataPath("load-once.conf").c_str());
	if(!custom_userdata_dir.empty())
		FileSystem::MakeDirRecursive(custom_userdata_dir.c_str());
#ifdef YGOPRO_COMPAT_MYCARD
	FILE* fp = myfopen(FileSystem::UserDataPath("system.conf").c_str(), "w");
#else
	FILE* fp = myfopen(FileSystem::UserDataPath("system_user.conf").c_str(), "w");
#endif //YGOPRO_COMPAT_MYCARD
	if(!fp)
		return;
	std::fprintf(fp, "#config file\n#nickname & gamename should be less than 20 characters\n");
	char linebuf[CONFIG_LINE_SIZE];
	std::fprintf(fp, "use_d3d = %d\n", gameConf.use_d3d ? 1 : 0);
#ifdef _OPENMP
	std::fprintf(fp, "use_image_scale_multi_thread = %d\n", gameConf.use_image_scale_multi_thread ? 1 : 0);
#endif
	std::fprintf(fp, "use_image_load_background_thread = %d\n", gameConf.use_image_load_background_thread ? 1 : 0);
	std::fprintf(fp, "pro_version = %d\n", PRO_VERSION);
	std::fprintf(fp, "freever = %d\n", gameConf.freever ? 1 : 0);
	std::fprintf(fp, "antialias = %d\n", gameConf.antialias);
	std::fprintf(fp, "htmod_aa_init = %d\n", gameConf.htmod_aa_init ? 1 : 0);
	std::fprintf(fp, "errorlog = %u\n", gameConf.enable_log);
	BufferIO::CopyWideString(ebNickName->getText(), gameConf.nickname);
	BufferIO::EncodeUTF8(gameConf.nickname, linebuf);
	std::fprintf(fp, "nickname = %s\n", linebuf);
	BufferIO::EncodeUTF8(gameConf.gamename, linebuf);
	std::fprintf(fp, "gamename = %s\n", linebuf);
	BufferIO::EncodeUTF8(gameConf.lastcategory, linebuf);
	std::fprintf(fp, "lastcategory = %s\n", linebuf);
	BufferIO::EncodeUTF8(gameConf.lastdeck, linebuf);
	std::fprintf(fp, "lastdeck = %s\n", linebuf);
	std::fprintf(fp, "textfont = %s %d\n", gameConf.textfont, gameConf.textfontsize);
	std::fprintf(fp, "numfont = %s\n", gameConf.numfont);
	std::fprintf(fp, "serverport = %d\n", gameConf.serverport);
	BufferIO::EncodeUTF8(gameConf.lasthost, linebuf);
	std::fprintf(fp, "lasthost = %s\n", linebuf);
	BufferIO::EncodeUTF8(gameConf.roompass, linebuf);
	std::fprintf(fp, "roompass = %s\n", linebuf);
	//settings
	std::fprintf(fp, "automonsterpos = %d\n", (chkMAutoPos->isChecked() ? 1 : 0));
	std::fprintf(fp, "autospellpos = %d\n", (chkSTAutoPos->isChecked() ? 1 : 0));
	std::fprintf(fp, "randompos = %d\n", (chkRandomPos->isChecked() ? 1 : 0));
	std::fprintf(fp, "autochain = %d\n", (chkAutoChain->isChecked() ? 1 : 0));
	std::fprintf(fp, "waitchain = %d\n", (chkWaitChain->isChecked() ? 1 : 0));
	std::fprintf(fp, "showchain = %d\n", (chkDefaultShowChain->isChecked() ? 1 : 0));
	std::fprintf(fp, "mute_opponent = %d\n", (chkIgnore1->isChecked() ? 1 : 0));
	std::fprintf(fp, "mute_spectators = %d\n", (chkIgnore2->isChecked() ? 1 : 0));
	std::fprintf(fp, "use_lflist = %d\n", gameConf.use_lflist);
	std::fprintf(fp, "default_lflist = %d\n", gameConf.default_lflist);
	std::fprintf(fp, "default_rule = %d\n", gameConf.default_rule == YGOPRO_DEFAULT_DUEL_RULE ? 0 : gameConf.default_rule);
	std::fprintf(fp, "hide_setname = %d\n", gameConf.hide_setname);
	std::fprintf(fp, "hide_hint_button = %d\n", gameConf.hide_hint_button);
	std::fprintf(fp, "#control_mode = 0: Key A/S/D/R Chain Buttons. control_mode = 1: MouseLeft/MouseRight/NULL/F9 Without Chain Buttons\n");
	std::fprintf(fp, "control_mode = %d\n", gameConf.control_mode);
	std::fprintf(fp, "draw_field_spell = %d\n", gameConf.draw_field_spell);
	std::fprintf(fp, "field_spell_alpha = %d\n", gameConf.field_spell_alpha);
	std::fprintf(fp, "separate_clear_button = %d\n", gameConf.separate_clear_button);
	std::fprintf(fp, "#auto_search_limit >= 0: Start search automatically when the user enters N chars\n");
	std::fprintf(fp, "auto_search_limit = %d\n", gameConf.auto_search_limit);
	std::fprintf(fp, "#search_multiple_keywords = 0: Disable. 1: Search mutiple keywords with separator \" \". 2: with separator \"+\"\n");
	std::fprintf(fp, "search_multiple_keywords = %d\n", gameConf.search_multiple_keywords);
	std::fprintf(fp, "search_regex = %d\n", gameConf.search_regex);
	std::fprintf(fp, "ignore_deck_changes = %d\n", (chkIgnoreDeckChanges->isChecked() ? 1 : 0));
	std::fprintf(fp, "default_ot = %d\n", gameConf.defaultOT);
	std::fprintf(fp, "enable_bot_mode = %d\n", gameConf.enable_bot_mode);
	BufferIO::EncodeUTF8(gameConf.bot_deck_path, linebuf);
	std::fprintf(fp, "bot_deck_path = %s\n", linebuf);
	std::fprintf(fp, "bot_room_public = %d\n", gameConf.bot_room_public);
	std::fprintf(fp, "quick_animation = %d\n", gameConf.quick_animation);
	std::fprintf(fp, "auto_save_replay = %d\n", (chkAutoSaveReplay->isChecked() ? 1 : 0));
	std::fprintf(fp, "draw_single_chain = %d\n", gameConf.draw_single_chain);
	std::fprintf(fp, "solid_selection_line = %d\n", gameConf.solid_selection_line);
	std::fprintf(fp, "hide_player_name = %d\n", gameConf.hide_player_name);
	std::fprintf(fp, "prefer_expansion_script = %d\n", gameConf.prefer_expansion_script);
	std::fprintf(fp, "ask_mset = %d\n", gameConf.ask_mset);
	std::fprintf(fp, "swap_yes_no_button = %d\n", (chkSwapYesNoButton->isChecked() ? 1 : 0));
	std::fprintf(fp, "window_maximized = %d\n", (gameConf.window_maximized ? 1 : 0));
	std::fprintf(fp, "window_width = %d\n", gameConf.window_width);
	std::fprintf(fp, "window_height = %d\n", gameConf.window_height);
	std::fprintf(fp, "resize_select_window = %d\n", (chkResizeSelectWindow->isChecked() ? 1 : 0));
	std::fprintf(fp, "confirm_card_select = %d\n", (chkConfirmCardSelect->isChecked() ? 1 : 0));
	std::fprintf(fp, "resize_popup_menu = %d\n", gameConf.resize_popup_menu);
#ifdef YGOPRO_USE_AUDIO
	std::fprintf(fp, "enable_sound = %d\n", (chkEnableSound->isChecked() ? 1 : 0));
	std::fprintf(fp, "enable_music = %d\n", (chkEnableMusic->isChecked() ? 1 : 0));
	std::fprintf(fp, "#Volume of sound and music, between 0 and 100\n");
	std::fprintf(fp, "sound_volume = %d\n", gameConf.sound_volume);
	std::fprintf(fp, "music_volume = %d\n", gameConf.music_volume);
	std::fprintf(fp, "music_mode = %d\n", (chkMusicMode->isChecked() ? 1 : 0));
#endif
	std::fprintf(fp, "enable_pendulum_scale = %d\n", ((mainGame->chkEnablePScale->isChecked()) ? 1 : 0));
	std::fprintf(fp, "skin_index = %d\n", gameConf.skin_index);
	std::fprintf(fp, "resolution_preset = %d\n", gameConf.resolution_preset);
	std::fprintf(fp, "modern_ui = %d\n", gameConf.modern_ui ? 1 : 0);
	std::fprintf(fp, "cam_x = %.3f\n", gameConf.cam_x);
	std::fprintf(fp, "cam_y = %.3f\n", gameConf.cam_y);
	std::fprintf(fp, "cam_z = %.3f\n", gameConf.cam_z);
	std::fprintf(fp, "cam_look_x = %.3f\n", gameConf.cam_look_x);
	std::fprintf(fp, "cam_look_y = %.3f\n", gameConf.cam_look_y);
	std::fprintf(fp, "cam_look_z = %.3f\n", gameConf.cam_look_z);
	std::fprintf(fp, "proj_left = %.3f\n", gameConf.proj_left);
	std::fprintf(fp, "proj_right = %.3f\n", gameConf.proj_right);
	std::fprintf(fp, "proj_bottom = %.3f\n", gameConf.proj_bottom);
	std::fprintf(fp, "proj_top = %.3f\n", gameConf.proj_top);
	BufferIO::EncodeUTF8(gameConf.locale, linebuf);
	std::fprintf(fp, "locale = %s\n", linebuf);
	std::fclose(fp);
}
void Game::ShowCardInfo(int code, bool resize, bool force) {
	if(cardinfo_locked && !resize && !force)
		return;
	if(showingcode == code && !resize)
		return;
	wchar_t formatBuffer[256];
	auto& _datas = dataManager.GetDataTable();
	auto cit = _datas.find(code);
	bool is_valid = (cit != _datas.end());
	imgCard->setImage(imageManager.GetTexture(code, true));
	const uint32_t display_code = is_valid ? cit->second.get_original_code() : static_cast<uint32_t>(code);
	const wchar_t* card_name = dataManager.GetName(display_code);
	std::wstring nameText = card_name ? card_name : L"";
	myswprintf(formatBuffer, L"%ls[%08u]", nameText.c_str(), display_code);
	if(gameConf.modern_ui) {
		stName->setOverrideColor(0xfff8fafc);     // 卡名：纯净柔白
		stInfo->setOverrideColor(0xff7dd3fc);     // 种类/种族/属性：柔和冰蓝
		stDataInfo->setOverrideColor(0xfff5d08a); // 星级/攻守：暖琥珀金
		stSetName->setOverrideColor(0xff67c3b8);  // 系列名：柔和青碧
		stText->setOverrideColor(0xffe2e8f0);     // 效果正文：护眼冷白
	}
	float uiScale = std::min(xScale, yScale);
	float sx = std::max(1u, window_size.Width) / 2560.0f;
	float sy = std::max(1u, window_size.Height) / 1440.0f;
	bool docked = duel_cardinfo_docked && wDuelCardInfo;
	auto* nameFont = titleFont ? titleFont : guiFont;
	irr::s32 nameFontH = static_cast<irr::s32>(nameFont->getDimension(L"A").Height);
	irr::s32 fontH = static_cast<irr::s32>(guiFont->getDimension(L"A").Height);
	irr::s32 lineH = docked ? std::max<irr::s32>(18, fontH) : std::max<irr::s32>(23, fontH + 6);
	irr::s32 infoW = docked ? wDuelCardInfo->getRelativePosition().getWidth() : wInfos->getRelativePosition().getWidth();
	irr::s32 padX = docked ? std::max<irr::s32>(8, static_cast<irr::s32>(14 * sx + 0.5f))
		: std::max<irr::s32>(10, stName->getRelativePosition().UpperLeftCorner.X);
	irr::s32 padTop = docked ? std::max<irr::s32>(5, static_cast<irr::s32>(9 * sy + 0.5f))
		: stName->getRelativePosition().UpperLeftCorner.Y;
	if(docked) {
		irr::s32 nameH = std::max<irr::s32>(22, nameFontH + 8);
		stName->setRelativePosition(irr::core::rect<irr::s32>(padX, padTop, infoW - padX, padTop + nameH));
	}
	{
		const auto& nameRc = stName->getRelativePosition();
		irr::s32 curNameH = nameRc.getHeight();
		irr::s32 barW = std::max<irr::s32>(3, curNameH / 8);
		irr::s32 safePadX = std::max<irr::s32>(4, barW) + barW + std::max<irr::s32>(6, curNameH / 5);
		irr::s32 maxNameW = std::max<irr::s32>(16, nameRc.getWidth() - safePadX * 2);
		std::wstring displayName = nameText;
		if(nameFont && !displayName.empty() && static_cast<irr::s32>(nameFont->getDimension(displayName.c_str()).Width) > maxNameW) {
			const wchar_t* ellipsis = L"\u2026";
			std::wstring trimmed = displayName;
			bool fitted = false;
			while(!trimmed.empty()) {
				trimmed.pop_back();
				if(!trimmed.empty() && trimmed.back() >= 0xD800 && trimmed.back() <= 0xDBFF)
					trimmed.pop_back();
				std::wstring candidate = trimmed;
				while(!candidate.empty() && candidate.back() == L' ')
					candidate.pop_back();
				candidate += ellipsis;
				if(static_cast<irr::s32>(nameFont->getDimension(candidate.c_str()).Width) <= maxNameW) {
					displayName = std::move(candidate);
					fitted = true;
					break;
				}
			}
			if(!fitted)
				displayName = ellipsis;
		}
		stName->setText(displayName.c_str());
		stName->setToolTipText(formatBuffer);
	}
	irr::s32 rightX = infoW - padX;
	irr::s32 infoTop = stName->getRelativePosition().LowerRightCorner.Y
		+ std::max<irr::s32>(docked ? 5 : 8, static_cast<irr::s32>((docked ? 5 : 8) * uiScale + 0.5f));
	irr::s32 sepGap = std::max<irr::s32>(docked ? 4 : 10, static_cast<irr::s32>((docked ? 4 : 7) * uiScale + 0.5f));
	irr::s32 sbW = std::max<irr::s32>(18, env->getSkin()->getSize(irr::gui::EGDS_SCROLLBAR_SIZE));
	irr::s32 textRight = std::max<irr::s32>(padX + 1, rightX - sbW - 4);
	irr::s32 textBot = docked
		? (wDuelCardInfo->getRelativePosition().getHeight() - padTop)
		: (wInfos->getRelativePosition().getHeight() - wInfos->getTabHeight() - padX - 4);
	if(!docked && textBot < infoTop + lineH * 3)
		textBot = static_cast<irr::s32>(324 * yScale);
	else if(docked && textBot < infoTop + lineH)
		textBot = infoTop + lineH;
	int offset = 0;
	if (is_valid && !gameConf.hide_setname) {
		auto& cd = cit->second;
		auto target = cit;
		if (cd.rule_code && _datas.count(cd.rule_code)) {
			target = _datas.find(cd.rule_code);
		}
		if (target->second.setcode[0]) {
			offset = lineH;
			const auto& setname = dataManager.FormatSetName(target->second.setcode);
			myswprintf(formatBuffer, L"%ls%ls", dataManager.GetSysString(1329), setname.c_str());
			stSetName->setText(formatBuffer);
		}
		else
			stSetName->setText(L"");
	}
	else {
		stSetName->setText(L"");
	}
	irr::s32 pinH = std::max<irr::s32>(16, std::min<irr::s32>(lineH - 2, fontH + 2));
	irr::s32 pinW = pinH + 4;
	irr::s32 pinGap = 6;
	if(is_valid && cit->second.type & TYPE_MONSTER) {
		auto& cd = cit->second;
		const auto& type = dataManager.FormatType(cd.type);
		const auto& race = dataManager.FormatRace(cd.race);
		const auto& attribute = dataManager.FormatAttribute(cd.attribute);
		myswprintf(formatBuffer, L"[%ls] %ls/%ls", type.c_str(), race.c_str(), attribute.c_str());
		stInfo->setText(formatBuffer);
		int offset_info = 0;
		irr::core::dimension2d<unsigned int> dtxt = guiFont->getDimension(formatBuffer);
		if(dtxt.Width > (unsigned int)(rightX - padX))
			offset_info = lineH;
		const wchar_t* form = L"\u2605";
		wchar_t adBuffer[64]{};
		wchar_t scaleBuffer[16]{};
		if(!(cd.type & TYPE_LINK)) {
			if(cd.type & TYPE_XYZ)
				form = L"\u2606";
			if(cd.attack < 0 && cd.defense < 0)
				myswprintf(adBuffer, L"?/?");
			else if(cd.attack < 0)
				myswprintf(adBuffer, L"?/%d", cd.defense);
			else if(cd.defense < 0)
				myswprintf(adBuffer, L"%d/?", cd.attack);
			else
				myswprintf(adBuffer, L"%d/%d", cd.attack, cd.defense);
		} else {
			form = L"LINK-";
			const auto& link_marker = dataManager.FormatLinkMarker(cd.link_marker);
			if(cd.attack < 0)
				myswprintf(adBuffer, L"?/-   %ls", link_marker.c_str());
			else
				myswprintf(adBuffer, L"%d/-   %ls", cd.attack, link_marker.c_str());
		}
		if(cd.type & TYPE_PENDULUM) {
			myswprintf(scaleBuffer, L"   %d/%d", cd.lscale, cd.rscale);
		}
		myswprintf(formatBuffer, L"[%ls%d] %ls%ls", form, cd.level, adBuffer, scaleBuffer);
		stDataInfo->setText(formatBuffer);
		int offset_arrows = offset_info;
		dtxt = guiFont->getDimension(formatBuffer);
		irr::s32 dataMaxW = std::max<irr::s32>(24, rightX - padX - pinW - pinGap);
		if(dtxt.Width > (unsigned int)dataMaxW)
			offset_arrows += lineH;
		irr::s32 y1 = infoTop + lineH + offset_info;
		irr::s32 y2 = infoTop + lineH * 2 + offset_arrows;
		irr::s32 textTop = y2 + offset + sepGap;
		stInfo->setRelativePosition(irr::core::rect<irr::s32>(padX, infoTop, rightX, y1));
		stDataInfo->setRelativePosition(irr::core::rect<irr::s32>(padX, y1, rightX - pinW - pinGap, y2));
		irr::s32 pinRowTop = y2 - lineH;
		irr::s32 pinTop = pinRowTop + std::max<irr::s32>(0, (lineH - pinH) / 2 - 1);
		if(pinTop + pinH > y2 - 2)
			pinTop = std::max<irr::s32>(pinRowTop, y2 - 2 - pinH);
		cardinfo_pin_rel_rect = irr::core::recti(rightX - pinW, pinTop, rightX, pinTop + pinH);
		bool show_drawer_btn = btnSetcodeDrawer && dInfo.isStarted && !is_building && offset > 0;
		irr::s32 drawerBtnW = show_drawer_btn ? std::max<irr::s32>(46, fontH * 2 + 20) : 0;
		stSetName->setRelativePosition(irr::core::rect<irr::s32>(padX, y2, show_drawer_btn ? (rightX - drawerBtnW - 4) : rightX, y2 + offset));
		if(btnSetcodeDrawer) {
			btnSetcodeDrawer->setVisible(show_drawer_btn);
			if(show_drawer_btn)
				btnSetcodeDrawer->setRelativePosition(irr::core::rect<irr::s32>(rightX - drawerBtnW, y2, rightX, y2 + offset));
		}
		stText->setRelativePosition(irr::core::rect<irr::s32>(padX, textTop, textRight, textBot));
		scrCardText->setRelativePosition(irr::core::rect<irr::s32>(rightX - sbW, textTop, rightX, textBot));
	}
	else {
		if (is_valid) {
			const auto& type = dataManager.FormatType(cit->second.type);
			myswprintf(formatBuffer, L"[%ls]", type.c_str());
		}
		else
			myswprintf(formatBuffer, L"[%ls]", dataManager.unknown_string);
		stInfo->setText(formatBuffer);
		stDataInfo->setText(L"");
		irr::s32 y1 = infoTop + lineH;
		irr::s32 textTop = y1 + offset + sepGap;
		stInfo->setRelativePosition(irr::core::rect<irr::s32>(padX, infoTop, std::max<irr::s32>(padX + 24, rightX - pinW - pinGap), y1));
		irr::s32 pinTop = infoTop + std::max<irr::s32>(0, (lineH - pinH) / 2 - 1);
		if(pinTop + pinH > y1 - 2)
			pinTop = std::max<irr::s32>(infoTop, y1 - 2 - pinH);
		cardinfo_pin_rel_rect = irr::core::recti(rightX - pinW, pinTop, rightX, pinTop + pinH);
		bool show_drawer_btn = btnSetcodeDrawer && dInfo.isStarted && !is_building && offset > 0;
		irr::s32 drawerBtnW = show_drawer_btn ? std::max<irr::s32>(46, fontH * 2 + 20) : 0;
		stSetName->setRelativePosition(irr::core::rect<irr::s32>(padX, y1, show_drawer_btn ? (rightX - drawerBtnW - 4) : rightX, y1 + offset));
		if(btnSetcodeDrawer) {
			btnSetcodeDrawer->setVisible(show_drawer_btn);
			if(show_drawer_btn)
				btnSetcodeDrawer->setRelativePosition(irr::core::rect<irr::s32>(rightX - drawerBtnW, y1, rightX, y1 + offset));
		}
		stText->setRelativePosition(irr::core::rect<irr::s32>(padX, textTop, textRight, textBot));
		scrCardText->setRelativePosition(irr::core::rect<irr::s32>(rightX - sbW, textTop, rightX, textBot));
	}
	if(docked && fontH > 0 && stText && scrCardText) {
		auto stRect = stText->getRelativePosition();
		irr::s32 lines = std::max<irr::s32>(1, stRect.getHeight() / fontH);
		irr::s32 finalTextBot = stRect.UpperLeftCorner.Y + lines * fontH;
		stRect.LowerRightCorner.Y = finalTextBot;
		stText->setRelativePosition(stRect);
		auto sbRect = scrCardText->getRelativePosition();
		sbRect.LowerRightCorner.Y = finalTextBot;
		scrCardText->setRelativePosition(sbRect);
	}
	showingcode = code;
	showingtext = dataManager.GetText(code);
	RefreshCardTextSearchLinks();
	const auto& tsize = stText->getRelativePosition();
	InitStaticText(stText, tsize.getWidth(), tsize.getHeight(), guiFont, showingtext);
	if(scrCardText && scrCardText->isVisible()) {
		irr::s32 visLines = std::max<irr::s32>(2, tsize.getHeight() / std::max<irr::s32>(1, fontH));
		scrCardText->setSmallStep(1);
		scrCardText->setLargeStep(std::max<irr::s32>(2, visLines - 1));
	}
}
void Game::ClearCardInfo(int player, bool force) {
	if(cardinfo_locked && !force)
		return;
	if(force) {
		cardinfo_locked = false;
		cardinfo_locked_code = 0;
		cardinfo_pin_hovered = false;
		cardinfo_autolock_win = nullptr;
	}
	imgCard->setImage(imageManager.tCover[player]);
	showingcode = 0;
	stName->setText(L"");
	stName->setToolTipText(nullptr);
	stInfo->setText(L"");
	stDataInfo->setText(L"");
	stSetName->setText(L"");
	stText->setText(L"");
	showingtext = L"";
	formatted_card_text.clear();
	formatted_card_text_index.clear();
	card_text_search_links.clear();
	scrCardText->setVisible(false);
}
void Game::LockCardInfo(int code, irr::gui::IGUIElement* autolockWin) {
	if(code <= 0)
		return;
	cardinfo_locked = true;
	cardinfo_locked_code = code;
	cardinfo_autolock_win = autolockWin;
	ShowCardInfo(code, false, true);
}
void Game::ToggleCardInfoLock(int code) {
	if(code <= 0)
		return;
	if(cardinfo_locked && cardinfo_locked_code == code) {
		UnlockCardInfo(false);
		return;
	}
	LockCardInfo(code);
}
void Game::UnlockCardInfo(bool refreshHovered) {
	if(!cardinfo_locked)
		return;
	cardinfo_locked = false;
	cardinfo_locked_code = 0;
	cardinfo_pin_hovered = false;
	cardinfo_autolock_win = nullptr;
	if(refreshHovered) {
		if(is_building) {
			if(deckBuilder.hovered_code > 0)
				ShowCardInfo(deckBuilder.hovered_code);
		} else if(dInfo.isStarted) {
			if(dField.hovered_card && dField.hovered_card->code)
				ShowCardInfo(dField.hovered_card->code);
		}
	}
}
bool Game::IsCardInfoVisible() const {
	if(!stName || !stText)
		return false;
	if(wBigCard && wBigCard->isVisible())
		return false;
	if(dInfo.isStarted && !is_building) {
		if(duel_cardinfo_docked)
			return wDuelCardInfo && wDuelCardInfo->isVisible();
		return wInfos && wInfos->isVisible() && wInfos->getActiveTab() == 0;
	}
	if(is_building) {
		return wInfos && wInfos->isVisible() && wInfos->getActiveTab() == 0;
	}
	return false;
}
bool Game::ScrollCardInfoText(float wheelDelta) {
	if(wheelDelta == 0.0f || !IsCardInfoVisible() || !stText || !showingtext
		|| !scrCardText || !scrCardText->isVisible() || scrCardText->getMax() <= 0)
		return false;
	irr::s32 curPos = scrCardText->getPos();
	irr::s32 maxPos = scrCardText->getMax();
	irr::s32 delta = (wheelDelta > 0.0f) ? -2 : 2;
	irr::s32 nextPos = std::max<irr::s32>(0, std::min<irr::s32>(maxPos, curPos + delta));
	if(nextPos != curPos) {
		scrCardText->setPos(nextPos);
		const auto& tsize = stText->getRelativePosition();
		SetStaticText(stText, static_cast<irr::u32>(std::max<irr::s32>(1, tsize.getWidth())), guiFont, showingtext, static_cast<irr::u32>(nextPos));
	}
	return true;
}
irr::core::recti Game::GetCardInfoPinRect() const {
	if(!IsCardInfoVisible() || showingcode <= 0 || !stName)
		return irr::core::recti(0, 0, 0, 0);
	if(cardinfo_pin_rel_rect.getWidth() <= 0 || cardinfo_pin_rel_rect.getHeight() <= 0)
		return irr::core::recti(0, 0, 0, 0);
	auto* parent = stName->getParent();
	if(!parent)
		return irr::core::recti(0, 0, 0, 0);
	const irr::core::vector2di origin = parent->getAbsolutePosition().UpperLeftCorner;
	return irr::core::recti(
		origin.X + cardinfo_pin_rel_rect.UpperLeftCorner.X,
		origin.Y + cardinfo_pin_rel_rect.UpperLeftCorner.Y,
		origin.X + cardinfo_pin_rel_rect.LowerRightCorner.X,
		origin.Y + cardinfo_pin_rel_rect.LowerRightCorner.Y);
}
bool Game::HandleCardInfoPinAndKeyEvent(const irr::SEvent& event) {
	if(event.EventType == irr::EET_KEY_INPUT_EVENT && event.KeyInput.Key == irr::KEY_ESCAPE) {
		if(!HasFocus(irr::gui::EGUIET_EDIT_BOX)) {
			if(event.KeyInput.PressedDown) {
				if(cardinfo_locked) {
					UnlockCardInfo(true);
					cardinfo_esc_consumed = true;
					soundManager.PlaySoundEffect(SOUND_BUTTON);
					return true;
				}
			} else if(cardinfo_esc_consumed) {
				cardinfo_esc_consumed = false;
				return true;
			}
		}
		return false;
	}
	if(event.EventType != irr::EET_MOUSE_INPUT_EVENT)
		return false;
	if(!cardinfo_locked || !IsCardInfoVisible() || showingcode <= 0) {
		cardinfo_pin_hovered = false;
		return false;
	}
	const auto ev = event.MouseInput.Event;
	if(ev != irr::EMIE_MOUSE_MOVED
		&& ev != irr::EMIE_LMOUSE_PRESSED_DOWN
		&& ev != irr::EMIE_LMOUSE_LEFT_UP)
		return false;
	irr::core::vector2di mousepos(event.MouseInput.X, event.MouseInput.Y);
	auto hitVisible = [&](irr::gui::IGUIElement* el) {
		return el && el->isVisible() && el->getAbsolutePosition().isPointInside(mousepos);
	};
	bool blocked = hitVisible(dField.panel) || hitVisible(wCardSelect) || hitVisible(wCardDisplay)
		|| hitVisible(wCmdMenu) || hitVisible(wSurrender) || hitVisible(wOptions)
		|| hitVisible(wMessage) || hitVisible(wQuery) || hitVisible(wACMessage)
		|| hitVisible(wCategories) || hitVisible(wLinkMarks) || hitVisible(wDeckManage)
		|| hitVisible(wDMQuery) || hitVisible(wDeckCode);
	const irr::core::recti pinRc = GetCardInfoPinRect();
	const bool inPin = !blocked && pinRc.getWidth() > 0 && pinRc.getHeight() > 0 && pinRc.isPointInside(mousepos);
	if(ev == irr::EMIE_MOUSE_MOVED) {
		cardinfo_pin_hovered = inPin;
		return false;
	}
	if(inPin) {
		if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN) {
			soundManager.PlaySoundEffect(SOUND_BUTTON);
			UnlockCardInfo(true);
		}
		return true;
	}
	return false;
}
void Game::AddLog(const wchar_t* msg, int param) {
	logParam.push_back(param);
	lstLog->addItem(msg);
	if(!env->hasFocus(lstLog)) {
		lstLog->setSelected(-1);
	}
}
void Game::AddChatMsg(const wchar_t* msg, int player, bool play_sound) {
	for(int i = 7; i > 0; --i) {
		chatMsg[i] = chatMsg[i - 1];
		chatTiming[i] = chatTiming[i - 1];
		chatType[i] = chatType[i - 1];
	}
	chatMsg[0].clear();
	chatTiming[0] = 1200;
	chatType[0] = player;
	if(gameConf.hide_player_name && player < 4)
		player = 10;
	if(play_sound)
		soundManager.PlaySoundEffect(SOUND_CHAT);
	switch(player) {
	case 0: //from host
		chatMsg[0].append(dInfo.hostname);
		chatMsg[0].append(L": ");
		break;
	case 1: //from client
		chatMsg[0].append(dInfo.clientname);
		chatMsg[0].append(L": ");
		break;
	case 2: //host tag
		chatMsg[0].append(dInfo.hostname_tag);
		chatMsg[0].append(L": ");
		break;
	case 3: //client tag
		chatMsg[0].append(dInfo.clientname_tag);
		chatMsg[0].append(L": ");
		break;
	case 7: //local name
		chatMsg[0].append(ebNickName->getText());
		chatMsg[0].append(L": ");
		break;
	case 8: //system custom message, no prefix.
		chatMsg[0].append(L"[System]: ");
		break;
	case 9: //error message
		chatMsg[0].append(L"[Script Error]: ");
		break;
	case 10: //hidden name
		chatMsg[0].append(L"[********]: ");
		break;
	default: //from watcher or unknown
		if(player < 11 || player > 19)
			chatMsg[0].append(L"[---]: ");
	}
	chatMsg[0].append(msg);
	wchar_t msg_front[256];
	myswprintf(msg_front, L"[Chat]%ls", chatMsg[0].c_str());
	AddLog(msg_front);
}
void Game::ClearChatMsg() {
	for(int i = 7; i >= 0; --i) {
		chatTiming[i] = 0;
	}
}
void Game::AddDebugMsg(const char* msg) {
	if (gameConf.enable_log & 0x1) {
		wchar_t wbuf[1024];
		BufferIO::DecodeUTF8(msg, wbuf);
		AddChatMsg(wbuf, 9);
	}
	if (gameConf.enable_log & 0x2) {
		char msgbuf[1040];
		mysnprintf(msgbuf, "[Script Error]: %s", msg);
		ErrorLog(msgbuf);
	}
}
void Game::ErrorLog(const char* msg) {
#ifdef _WIN32
	OutputDebugStringA(msg);
#else
	std::fprintf(stderr, "%s\n", msg);
#endif
	FILE* fp = myfopen(FileSystem::UserDataPath("error.log").c_str(), "a");
	if(!fp)
		return;
	time_t nowtime = std::time(nullptr);
	char timebuf[40];
	std::strftime(timebuf, sizeof timebuf, "%Y-%m-%d %H:%M:%S", std::localtime(&nowtime));
	std::fprintf(fp, "[%s]%s\n", timebuf, msg);
	std::fclose(fp);
}
void Game::initUtils() {
	//user files
	FileSystem::MakeDirRecursive(FileSystem::UserDataPath("replay").c_str());
	FileSystem::MakeDirRecursive(FileSystem::UserDataPath("screenshots").c_str());
	//files in ygopro-starter-pack
	FileSystem::MakeDirRecursive(FileSystem::UserDataPath("deck").c_str());
	if(!custom_workdir.empty())
		return;
	//cards from extra pack
	FileSystem::MakeDir("expansions");
	FileSystem::MakeDir("single");
	//original files
	FileSystem::MakeDir("script");
	FileSystem::MakeDir("skin");
	FileSystem::MakeDir("textures");
	//subdirs in textures
	FileSystem::MakeDir("textures/act");
	FileSystem::MakeDir("textures/attack");
	FileSystem::MakeDir("textures/bg");
	FileSystem::MakeDir("textures/bg_deck");
	FileSystem::MakeDir("textures/bg_menu");
	FileSystem::MakeDir("textures/cover");
	FileSystem::MakeDir("textures/cover2");
	FileSystem::MakeDir("textures/pscale");
	//sound
#ifdef YGOPRO_USE_AUDIO
	FileSystem::MakeDir("sound");
	FileSystem::MakeDir("sound/BGM");
	FileSystem::MakeDir("sound/BGM/advantage");
	FileSystem::MakeDir("sound/BGM/deck");
	FileSystem::MakeDir("sound/BGM/disadvantage");
	FileSystem::MakeDir("sound/BGM/duel");
	FileSystem::MakeDir("sound/BGM/lose");
	FileSystem::MakeDir("sound/BGM/menu");
	FileSystem::MakeDir("sound/BGM/win");
	//custom sound
	FileSystem::MakeDir("sound/custom");
	FileSystem::MakeDir("sound/BGM/custom");
#endif
	//locales
	FileSystem::MakeDir("locales");
	//pics
	FileSystem::MakeDir("pics");
	FileSystem::MakeDir("pics/field");
}
void Game::ClearTextures() {
	matManager.mCard.setTexture(0, 0);
	ClearCardInfo(0, true);
	btnPSAU->setImage(nullptr);
	btnPSDU->setImage(nullptr);
	for(int i=0; i<=4; ++i) {
		btnCardSelect[i]->setImage(nullptr);
		btnCardDisplay[i]->setImage(nullptr);
	}
	btnImagePending.clear();
	btnCardImgInfo.clear();
	btnFacedownImgInfo.clear();
	btnFacedownImgInfo[btnPSAD] = {0, false};
	btnFacedownImgInfo[btnPSDD] = {0, true};
	imageManager.ClearTexture();
}
void Game::CloseGameButtons() {
	btnChainIgnore->setVisible(false);
	btnChainAlways->setVisible(false);
	btnChainWhenAvail->setVisible(false);
	btnCancelOrFinish->setVisible(false);
	btnSpectatorSwap->setVisible(false);
	btnShuffle->setVisible(false);
	wSurrender->setVisible(false);
}
void Game::CloseGameWindow() {
	CloseGameButtons();
	if(cardinfo_locked && cardinfo_autolock_win)
		UnlockCardInfo(false);
	for(auto wit = fadingList.begin(); wit != fadingList.end(); ++wit) {
		if(wit->isFadein)
			wit->autoFadeoutFrame = 1;
	}
	wACMessage->setVisible(false);
	wANAttribute->setVisible(false);
	wANCard->setVisible(false);
	wANNumber->setVisible(false);
	wANRace->setVisible(false);
	wCardSelect->setVisible(false);
	wCardDisplay->setVisible(false);
	ResetCardGridState(0, true);
	ResetCardGridState(1, true);
	wCmdMenu->setVisible(false);
	wFTSelect->setVisible(false);
	wHand->setVisible(false);
	hand_select_hover = -1;
	wMessage->setVisible(false);
	wOptions->setVisible(false);
	wPhase->setVisible(false);
	wPosSelect->setVisible(false);
	wQuery->setVisible(false);
	wReplayControl->setVisible(false);
	wReplayControl->setDrawBorder(false);
	wReplayControl->setDrawBackground(false);
	wReplaySave->setVisible(false);
	stHintMsg->setVisible(false);
	stTip->setVisible(false);
}
void Game::CloseDuelWindow() {
	CloseGameWindow();
	wCardImg->setVisible(false);
	wInfos->setVisible(false);
	wChat->setVisible(false);
	btnSideOK->setVisible(false);
	btnSideShuffle->setVisible(false);
	btnSideSort->setVisible(false);
	btnSideReload->setVisible(false);
	btnLeaveGame->setVisible(false);
	btnSpectatorSwap->setVisible(false);
	lstLog->clear();
	logParam.clear();
	lstHostList->clear();
	DuelClient::hosts.clear();
	DuelClient::hosts_srvpro.clear();
	ClearTextures();
	ResizeChatInputWindow();
	closeDoneSignal.Set();
}
int Game::LocalPlayer(int player) const {
	int pid = player ? 1 : 0;
	return dInfo.isFirst ? pid : 1 - pid;
}
int Game::OppositePlayer(int player) {
	auto player_side_bit = dInfo.isTag ? 0x2 : 0x1;
	return player ^ player_side_bit;
}
int Game::ChatLocalPlayer(int player) {
	if(player > 3)
		return player;
	bool is_self;
	if(dInfo.isStarted || is_siding) {
		if(dInfo.isInDuel)
			// when in duel
			player = dInfo.isFirst ? player : OppositePlayer(player);
		else {
			// when changing side or waiting tp result
			auto selftype_boundary = dInfo.isTag ? 2 : 1;
			if(DuelClient::selftype >= selftype_boundary && DuelClient::selftype < 4)
				player = OppositePlayer(player);
		}
		if (DuelClient::selftype >= 4) {
			is_self = false;
		} else if (dInfo.isTag) {
			is_self =  (player & 0x2) == 0 && (player & 0x1) == (DuelClient::selftype & 0x1);
		} else {
			is_self = player == 0;
		}
	} else {
		// when in lobby
		is_self = player == DuelClient::selftype;
	}
	if(dInfo.isTag && (player == 1 || player == 2)) {
		player = 3 - player;
	}
	return player | (is_self ? 0x10 : 0);
}
const wchar_t* Game::LocalName(int local_player) {
	return local_player == 0 ? dInfo.hostname : dInfo.clientname;
}
static std::unordered_map<irr::gui::IGUIElement*, irr::core::recti> g_baseGuiRects;
static std::unordered_map<irr::gui::IGUIElement*, irr::s32> g_baseTabHeights;

void Game::SwapYesNoButtons(bool no_first) {
	const float uiScale = std::min(xScale, yScale);
	auto applyRect = [&](irr::gui::IGUIElement* el, const irr::core::recti& base) {
		if(!el)
			return;
		g_baseGuiRects[el] = base;
		el->setRelativePosition(irr::core::recti(
			static_cast<irr::s32>(base.UpperLeftCorner.X * uiScale + 0.5f),
			static_cast<irr::s32>(base.UpperLeftCorner.Y * uiScale + 0.5f),
			static_cast<irr::s32>(base.LowerRightCorner.X * uiScale + 0.5f),
			static_cast<irr::s32>(base.LowerRightCorner.Y * uiScale + 0.5f)));
	};
	const irr::core::recti qLeft  = gameConf.modern_ui ? irr::core::recti(74, 98, 158, 122) : irr::core::recti(100, 105, 150, 130);
	const irr::core::recti qRight = gameConf.modern_ui ? irr::core::recti(178, 98, 262, 122) : irr::core::recti(200, 105, 250, 130);
	const irr::core::recti sLeft  = gameConf.modern_ui ? irr::core::recti(74, 92, 158, 116) : irr::core::recti(100, 105, 150, 130);
	const irr::core::recti sRight = gameConf.modern_ui ? irr::core::recti(178, 92, 262, 116) : irr::core::recti(200, 105, 250, 130);
	const irr::core::recti dLeft(70, 80, 140, 105);
	const irr::core::recti dRight(170, 80, 240, 105);
	if(no_first) {
		applyRect(btnYes, qRight);
		applyRect(btnNo, qLeft);
		applyRect(btnSurrenderYes, sRight);
		applyRect(btnSurrenderNo, sLeft);
		applyRect(btnRSYes, dRight);
		applyRect(btnRSNo, dLeft);
		applyRect(btnDMOK, dRight);
		applyRect(btnDMCancel, dLeft);
	} else {
		applyRect(btnYes, qLeft);
		applyRect(btnNo, qRight);
		applyRect(btnSurrenderYes, sLeft);
		applyRect(btnSurrenderNo, sRight);
		applyRect(btnRSYes, dLeft);
		applyRect(btnRSNo, dRight);
		applyRect(btnDMOK, dLeft);
		applyRect(btnDMCancel, dRight);
	}
}

static void ScaleGuiChildren(irr::gui::IGUIElement* parent, float scale, irr::s32 listItemHeight) {
	if(!parent)
		return;
	const auto& children = parent->getChildren();
	for(auto it = children.begin(); it != children.end(); ++it) {
		irr::gui::IGUIElement* child = *it;
		if(!child || child->isSubElement())
			continue;
		auto type = child->getType();
		if(type != irr::gui::EGUIET_TAB) {
			auto found = g_baseGuiRects.find(child);
			if(found == g_baseGuiRects.end()) {
				found = g_baseGuiRects.emplace(child, child->getRelativePosition()).first;
			}
			const irr::core::recti& b = found->second;
			child->setRelativePosition(irr::core::recti(
				static_cast<irr::s32>(b.UpperLeftCorner.X * scale + 0.5f),
				static_cast<irr::s32>(b.UpperLeftCorner.Y * scale + 0.5f),
				static_cast<irr::s32>(b.LowerRightCorner.X * scale + 0.5f),
				static_cast<irr::s32>(b.LowerRightCorner.Y * scale + 0.5f)));
		}
		if(type == irr::gui::EGUIET_TAB_CONTROL) {
			auto* tc = static_cast<irr::gui::IGUITabControl*>(child);
			auto tf = g_baseTabHeights.find(child);
			if(tf == g_baseTabHeights.end()) {
				irr::s32 h = tc->getTabHeight();
				tf = g_baseTabHeights.emplace(child, h > 0 ? h : 20).first;
			}
			tc->setTabHeight(static_cast<irr::s32>(tf->second * scale + 0.5f));
		} else if(type == irr::gui::EGUIET_LIST_BOX) {
			static_cast<irr::gui::IGUIListBox*>(child)->setItemHeight(listItemHeight);
		}
		ScaleGuiChildren(child, scale, listItemHeight);
	}
}

void Game::ApplyResolutionPreset(int preset) {
	switch(preset) {
		case 720:
			gameConf.resolution_preset = 720;
			gameConf.window_width = 1280;
			gameConf.window_height = 720;
			break;
		case 900:
			gameConf.resolution_preset = 900;
			gameConf.window_width = 1600;
			gameConf.window_height = 900;
			break;
		case 1080:
			gameConf.resolution_preset = 1080;
			gameConf.window_width = 1920;
			gameConf.window_height = 1080;
			break;
		case 1440:
			gameConf.resolution_preset = 1440;
			gameConf.window_width = 2560;
			gameConf.window_height = 1440;
			break;
		default:
			return;
	}
	gameConf.window_maximized = false;
	int targetW = gameConf.window_width;
	int targetH = gameConf.window_height;
#ifdef _WIN32
	if(hWnd) {
		int scrW = GetSystemMetrics(SM_CXSCREEN);
		int scrH = GetSystemMetrics(SM_CYSCREEN);
		if(gameConf.window_width >= scrW && gameConf.window_height >= scrH) {
			// HTmod: 高度 +1 像素落在屏幕底边外，绕过 OpenGL 驱动的隐式独占全屏，防止吞掉鼠标指针
			targetW = scrW;
			targetH = scrH + 1;
			SetWindowLongPtr(hWnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
			SetWindowPos(hWnd, HWND_TOP, 0, 0, targetW, targetH, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
		} else {
			DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE;
			SetWindowLongPtr(hWnd, GWL_STYLE, style);
			RECT rc = { 0, 0, gameConf.window_width, gameConf.window_height };
			DWORD exStyle = static_cast<DWORD>(GetWindowLongPtr(hWnd, GWL_EXSTYLE));
			AdjustWindowRectEx(&rc, style, FALSE, exStyle);
			int winW = rc.right - rc.left;
			int winH = rc.bottom - rc.top;
			int posX = (scrW - winW) / 2;
			int posY = (scrH - winH) / 2;
			if(posX < 0) posX = 0;
			if(posY < 0) posY = 0;
			SetWindowPos(hWnd, HWND_NOTOPMOST, posX, posY, winW, winH, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
		}
	}
	if(driver) {
		driver->OnResize(irr::core::dimension2d<irr::u32>(targetW, targetH));
	}
#else
	if(device) {
		device->restoreWindow();
		device->setWindowSize(irr::core::dimension2d<irr::u32>(targetW, targetH));
	}
#endif
	if(device && device->getCursorControl()) {
		device->getCursorControl()->setVisible(true);
	}
}
void Game::OnResize() {
#ifdef _WIN32
	WINDOWPLACEMENT plc;
	plc.length = sizeof(WINDOWPLACEMENT);
	if(GetWindowPlacement(hWnd, &plc))
		gameConf.window_maximized = (plc.showCmd == SW_SHOWMAXIMIZED);
#endif // _WIN32
	if(!gameConf.window_maximized) {
		gameConf.window_width = window_size.Width;
		gameConf.window_height = window_size.Height;
	}

	const char* medPath = mediumFontPath[0] ? mediumFontPath : gameConf.textfont;
	const char* regPath = regularFontPath[0] ? regularFontPath : medPath;
	irr::gui::CGUITTFont* old_numFont = numFont;
	irr::gui::CGUITTFont* old_adFont = adFont;
	irr::gui::CGUITTFont* old_lpcFont = lpcFont;
	irr::gui::CGUITTFont* old_textFont = textFont;
	numFont = CreateResolvedTTFont(env, gameConf.numfont, (yScale > 0.5 ? 16 * yScale : 8));
	adFont = CreateResolvedTTFont(env, gameConf.numfont, (yScale > 0.75 ? 12 * yScale : 9));
	lpcFont = CreateResolvedTTFont(env, gameConf.numfont, (gameConf.modern_ui ? 26 : 48) * yScale);
	textFont = CreateResolvedTTFont(env, medPath, (yScale > 0.642 ? static_cast<irr::u32>(gameConf.textfontsize * yScale * 0.92f + 0.5f) : 9));
	old_numFont->drop();
	old_adFont->drop();
	old_lpcFont->drop();
	old_textFont->drop();
	float uiScale = std::min(xScale, yScale);
	irr::u32 scaledTitleSize = std::max<irr::u32>(12, static_cast<irr::u32>(gameConf.textfontsize * uiScale * 0.92f + 0.5f));
	irr::u32 scaledGuiSize = std::max<irr::u32>(12, static_cast<irr::u32>(gameConf.textfontsize * uiScale * 0.82f + 0.5f));
	irr::gui::CGUITTFont* old_titleFont = titleFont;
	irr::gui::CGUITTFont* old_guiFont = guiFont;
	irr::gui::CGUITTFont* new_titleFont = CreateResolvedTTFont(env, medPath, scaledTitleSize);
	irr::gui::CGUITTFont* new_guiFont = CreateResolvedTTFont(env, regPath, scaledGuiSize);
	if(new_titleFont)
		titleFont = new_titleFont;
	if(new_guiFont)
		guiFont = new_guiFont;
	env->getSkin()->setFont(guiFont, irr::gui::EGDF_DEFAULT);
	env->getSkin()->setFont(guiFont, irr::gui::EGDF_BUTTON);
	env->getSkin()->setFont(titleFont ? titleFont : guiFont, irr::gui::EGDF_WINDOW);
	if(stName)
		stName->setOverrideFont(titleFont ? titleFont : guiFont);
	if(stText)
		stText->setOverrideFont(nullptr);
	if(ebChatInput)
		ebChatInput->setOverrideFont(nullptr);
	irr::gui::IGUIButton* titleBtns[] = { btnLanMode, btnSingleMode, btnReplayMode, btnDeckEdit, btnModeExit };
	for(auto* btn : titleBtns) {
		if(btn)
			btn->setOverrideFont(titleFont ? titleFont : guiFont);
	}
	if(old_titleFont && old_titleFont != titleFont)
		old_titleFont->drop();
	if(old_guiFont && old_guiFont != guiFont)
		old_guiFont->drop();
	env->getSkin()->setSize(irr::gui::EGDS_WINDOW_BUTTON_WIDTH, static_cast<irr::s32>(15 * uiScale + 0.5f));
	env->getSkin()->setSize(irr::gui::EGDS_CHECK_BOX_WIDTH, static_cast<irr::s32>(18 * uiScale + 0.5f));
	irr::s32 barWidth = (xScale > 1) ? static_cast<irr::s32>(gameConf.textfontsize * xScale) : gameConf.textfontsize;
	env->getSkin()->setSize(irr::gui::EGDS_SCROLLBAR_SIZE, barWidth);
	wInfos->setTabHeight(static_cast<irr::s32>(24 * uiScale + 0.5f));
	irr::s32 listItemH = static_cast<irr::s32>(guiFont->getDimension(L"A").Height) + 6;
	irr::gui::IGUIElement* scaledPanels[] = {
		wMainMenu, wDeckManage, wCategories, wLinkMarks,
		wLanWindow, wCreateHost, wHostPrepare, wReplay, wSinglePlay,
		wHand, wFTSelect, wMessage, wACMessage, wQuery, wSurrender, wOptions, wServerList,
		wANNumber, wANCard, wANAttribute, wANRace, wReplaySave, wDeckCode, wDMQuery,
		tabHelper, tabSystem
	};
	for(auto* panel : scaledPanels) {
		ScaleGuiChildren(panel, uiScale, listItemH);
	}
	lstLog->setItemHeight(listItemH);

	imageManager.ClearTexture();
	imageManager.ResizeTexture();

	for(auto& it : btnCardImgInfo) {
		auto button = it.first;
		std::pair<int, bool>& imgInfo = it.second;
		btnImagePending[button] = imgInfo;
	}
	for(auto& it : btnFacedownImgInfo) {
		auto button = it.first;
		std::pair<int, bool>& imgInfo = it.second;
		if(imgInfo.second)
			button->setImage(imageManager.tButtonFacedownDefense[imgInfo.first]);
		else
			button->setImage(imageManager.tButtonFacedown[imgInfo.first]);
	}

	std::unordered_map<irr::gui::IGUIElement*, irr::core::recti> preResizeFadingRects;
	if(!fadingList.empty()) {
		for(const auto& fu : fadingList) {
			if(fu.guiFading)
				preResizeFadingRects[fu.guiFading] = fu.guiFading->getRelativePosition();
		}
	}

	wMainMenu->setRelativePosition(ResizeWin(370, 200, 650, 415));
	wDeckEdit->setRelativePosition(Resize(309, 5, 605, 130));
	cbDBDecks->setRelativePosition(Resize(80, 35, 220, 60));
	btnClearDeck->setRelativePosition(Resize(115, 99, 165, 120));
	btnSortDeck->setRelativePosition(Resize(60, 99, 110, 120));
	btnShuffleDeck->setRelativePosition(Resize(5, 99, 55, 120));
	btnSaveDeck->setRelativePosition(Resize(225, 35, 290, 60));
	btnSaveDeckAs->setRelativePosition(Resize(225, 65, 290, 90));
	ebDeckname->setRelativePosition(Resize(80, 65, 220, 90));
	cbDBCategory->setRelativePosition(Resize(80, 5, 220, 30));
	btnManageDeck->setRelativePosition(Resize(225, 5, 290, 30));
	wDeckManage->setRelativePosition(ResizeWin(310, 135, 800, 515));
	scrPackCards->setRelativePosition(Resize(775, 161, 795, 629));

	wSort->setRelativePosition(Resize(930, 132, 1020, 156));
	cbSortType->setRelativePosition(Resize(10, 2, 85, 22));
	wFilter->setRelativePosition(Resize(610, 5, 1020, 130));
	scrFilter->setRelativePosition(Resize(999, 161, 1019, 629));
	cbCardType->setRelativePosition(Resize(60, 25 / 6, 120, 20 + 25 / 6));
	cbCardType2->setRelativePosition(Resize(125, 25 / 6, 195, 20 + 25 / 6));
	cbRace->setRelativePosition(Resize(60, 40 + 75 / 6, 195, 60 + 75 / 6));
	cbAttribute->setRelativePosition(Resize(60, 20 + 50 / 6, 195, 40 + 50 / 6));
	cbLimit->setRelativePosition(Resize(260, 25 / 6, 390, 20 + 25 / 6));
	ebStar->setRelativePosition(Resize(60, 60 + 100 / 6, 95, 80 + 100 / 6));
	ebScale->setRelativePosition(Resize(155, 60 + 100 / 6, 195, 80 + 100 / 6));
	ebAttack->setRelativePosition(Resize(260, 20 + 50 / 6, 340, 40 + 50 / 6));
	ebDefense->setRelativePosition(Resize(260, 40 + 75 / 6, 340, 60 + 75 / 6));
	ebCardName->setRelativePosition(Resize(260, 60 + 100 / 6, 390, 80 + 100 / 6));
	btnEffectFilter->setRelativePosition(Resize(345, 20 + 50 / 6, 390, 60 + 75 / 6));
	btnStartFilter->setRelativePosition(Resize(260, 80 + 125 / 6, 390, 100 + 125 / 6));
	if(btnClearFilter)
		btnClearFilter->setRelativePosition(Resize(205, 80 + 125 / 6, 255, 100 + 125 / 6));
	btnMarksFilter->setRelativePosition(Resize(60, 80 + 125 / 6, 195, 100 + 125 / 6));

	irr::core::recti btncatepos = btnEffectFilter->getAbsolutePosition();
	{
		auto found = g_baseGuiRects.find(wCategories);
		if(found == g_baseGuiRects.end())
			found = g_baseGuiRects.emplace(wCategories, wCategories->getRelativePosition()).first;
		irr::s32 catW = static_cast<irr::s32>(found->second.getWidth() * uiScale + 0.5f);
		irr::s32 catH = static_cast<irr::s32>(245 * uiScale + 0.5f);
		irr::core::recti btncatepos = btnEffectFilter->getAbsolutePosition();
		wCategories->setRelativePosition(irr::core::recti(
			btncatepos.LowerRightCorner.X - catW,
			btncatepos.LowerRightCorner.Y - btncatepos.getHeight() / 2,
			btncatepos.LowerRightCorner.X,
			btncatepos.LowerRightCorner.Y - btncatepos.getHeight() / 2 + catH));
	}

	wLinkMarks->setRelativePosition(ResizeWin(700, 30, 820, 150));
	stDBCategory->setRelativePosition(Resize(10, 9, 100, 29));
	stDeck->setRelativePosition(Resize(10, 39, 100, 59));
	stCategory->setRelativePosition(Resize(10, 2 + 25 / 6, 70, 22 + 25 / 6));
	stLimit->setRelativePosition(Resize(205, 2 + 25 / 6, 280, 22 + 25 / 6));
	stAttribute->setRelativePosition(Resize(10, 22 + 50 / 6, 70, 42 + 50 / 6));
	stRace->setRelativePosition(Resize(10, 42 + 75 / 6, 70, 62 + 75 / 6));
	stAttack->setRelativePosition(Resize(205, 22 + 50 / 6, 280, 42 + 50 / 6));
	stDefense->setRelativePosition(Resize(205, 42 + 75 / 6, 280, 62 + 75 / 6));
	stStar->setRelativePosition(Resize(10, 62 + 100 / 6, 70, 82 + 100 / 6));
	stSearch->setRelativePosition(Resize(205, 62 + 100 / 6, 280, 82 + 100 / 6));
	stScale->setRelativePosition(Resize(105, 62 + 100 / 6, 165, 82 + 100 / 6));
	btnSideOK->setRelativePosition(Resize(400, 40, 710, 80));
	btnSideShuffle->setRelativePosition(Resize(310, 100, 370, 130));
	btnSideSort->setRelativePosition(Resize(375, 100, 435, 130));
	btnSideReload->setRelativePosition(Resize(440, 100, 500, 130));
	btnDeleteDeck->setRelativePosition(Resize(225, 95, 290, 120));
	btnDeckCode->setRelativePosition(Resize(5, 65, 75, 90));

	wLanWindow->setRelativePosition(ResizeWin(220, 100, 800, 520));
	wServerList->setRelativePosition(ResizeWin(25, 80, 325, 400));
	wCreateHost->setRelativePosition(ResizeWin(320, 100, 700, 520));
	wHostPrepare->setRelativePosition(ResizeWin(270, 120, 750, 440));
	wReplay->setRelativePosition(ResizeWin(220, 100, 800, 520));
	wSinglePlay->setRelativePosition(ResizeWin(220, 100, 800, 520));

	LayoutHandSelectWindow();
	if(gameConf.modern_ui) {
		const irr::s32 raceH = 38 + ((RACES_COUNT + 3) / 4) * 24 + 12;
		wFTSelect->setRelativePosition(ResizeWin(529, 254, 797, 346));
		wMessage->setRelativePosition(ResizeWin(495, 217, 831, 343));
		wACMessage->setRelativePosition(ResizeWin(503, 246, 823, 290));
		wQuery->setRelativePosition(ResizeWin(495, 214, 831, 346));
		wSurrender->setRelativePosition(ResizeWin(495, 217, 831, 343));
		wOptions->setRelativePosition(ResizeWin(488, 210, 838, 350));
		wANNumber->setRelativePosition(ResizeWin(547, 185, 779, 401));
		wANCard->setRelativePosition(ResizeWin(506, 125, 820, 435));
		wANAttribute->setRelativePosition(ResizeWin(491, 200, 835, 306));
		wANRace->setRelativePosition(ResizeWin(473, 195, 853, 195 + raceH));
	} else {
		wFTSelect->setRelativePosition(ResizeWin(550, 240, 780, 340));
		wMessage->setRelativePosition(ResizeWin(490, 200, 840, 340));
		wACMessage->setRelativePosition(ResizeWin(490, 240, 840, 300));
		wQuery->setRelativePosition(ResizeWin(490, 200, 840, 340));
		wSurrender->setRelativePosition(ResizeWin(490, 200, 840, 340));
		wOptions->setRelativePosition(ResizeWin(490, 200, 840, 340));
		wANNumber->setRelativePosition(ResizeWin(550, 180, 780, 430));
		wANCard->setRelativePosition(ResizeWin(510, 120, 820, 420));
		wANAttribute->setRelativePosition(ResizeWin(500, 200, 830, 285));
		wANRace->setRelativePosition(ResizeWin(480, 200, 850, 410));
	}
	wReplaySave->setRelativePosition(ResizeWin(510, 200, 820, 320));
	wDeckCode->setRelativePosition(ResizeWin(510, 200, 820, 320));
	wDMQuery->setRelativePosition(ResizeWin(400, 200, 710, 320));
	if(wPosSelect->isVisible())
		ResizePosSelectButtons();
	if(wCardSelect->isVisible())
		ResizeCardSelectButtons(wCardSelect, stCardPos, btnCardSelect, scrCardList, btnSelectOK, dField.selectable_cards);
	if(wCardDisplay->isVisible())
		ResizeCardSelectButtons(wCardDisplay, stDisplayPos, btnCardDisplay, scrDisplayList, btnDisplayOK, dField.display_cards);

	if(gameConf.modern_ui) {
		stHintMsg->setDrawBorder(false);
		stHintMsg->setDrawBackground(false);
		stHintMsg->setRelativePosition(irr::core::recti(-200, -200, -199, -199));
	} else {
		stHintMsg->setDrawBorder(true);
		stHintMsg->setDrawBackground(true);
		stHintMsg->setRelativePosition(ResizeWin(500, 60, 820, 90));
	}

	//sound / music volume bar & helper/system tab layout
	irr::core::recti infoWinRect = Resize(1, 275, 301, 639);
	irr::s32 infoW = infoWinRect.getWidth();
	irr::s32 infoBodyH = infoWinRect.getHeight() - (wInfos->getTabHeight() + 2);
	irr::s32 tabPadX = std::max<irr::s32>(10, static_cast<irr::s32>(10 * uiScale + 0.5f));
	irr::s32 tabPadY = std::max<irr::s32>(10, static_cast<irr::s32>(10 * uiScale + 0.5f));
	irr::s32 tabSbW = std::max<irr::s32>(18, env->getSkin()->getSize(irr::gui::EGDS_SCROLLBAR_SIZE));
	irr::s32 tabSbGap = std::max<irr::s32>(4, static_cast<irr::s32>(4 * uiScale + 0.5f));
	irr::s32 tabContentW = std::max<irr::s32>(100, infoW - tabPadX * 2 - tabSbW - tabSbGap);
	irr::s32 ctrlRight = tabContentW - 4;
	auto fitTabCtrlRight = [&](irr::gui::IGUIElement* ctrl) {
		if(!ctrl) return;
		irr::core::recti r = ctrl->getRelativePosition();
		ctrl->setRelativePosition(irr::core::recti(r.UpperLeftCorner.X, r.UpperLeftCorner.Y, std::max<irr::s32>(r.UpperLeftCorner.X + 40, ctrlRight), r.LowerRightCorner.Y));
	};
	fitTabCtrlRight(cbLFlist);
	fitTabCtrlRight(scrSoundVolume);
	fitTabCtrlRight(scrMusicVolume);
	fitTabCtrlRight(cbLocale);
	fitTabCtrlRight(cbSkin);
	fitTabCtrlRight(cbResolution);
	fitTabCtrlRight(cbAntialias);
	fitTabCtrlRight(scrResizePopupMenu);
	fitTabCtrlRight(scrFieldAlpha);

	irr::s32 tabStepSmall = std::max<irr::s32>(20, static_cast<irr::s32>(30 * uiScale + 0.5f));
	irr::core::recti tabHelperPos(tabPadX, tabPadY, tabPadX + tabContentW, infoBodyH - tabPadY);
	tabHelper->setRelativePosition(tabHelperPos);
	scrTabHelper->setRelativePosition(irr::core::recti(infoW - tabPadX - tabSbW, tabPadY, infoW - tabPadX, infoBodyH - tabPadY));
	scrTabHelper->setSmallStep(tabStepSmall);
	scrTabHelper->setLargeStep(std::max<irr::s32>(tabStepSmall * 2, tabHelperPos.getHeight() / 2));
	irr::s32 tabHelperLastY = elmTabHelperLast->getRelativePosition().LowerRightCorner.Y;
	if(tabHelperLastY > tabHelperPos.getHeight()) {
		scrTabHelper->setMax(tabHelperLastY - tabHelperPos.getHeight() + tabPadY);
		scrTabHelper->setPos(0);
		scrTabHelper->setVisible(true);
	}
	else
		scrTabHelper->setVisible(false);

	irr::core::recti tabSystemPos(tabPadX, tabPadY, tabPadX + tabContentW, infoBodyH - tabPadY);
	tabSystem->setRelativePosition(tabSystemPos);
	scrTabSystem->setRelativePosition(irr::core::recti(infoW - tabPadX - tabSbW, tabPadY, infoW - tabPadX, infoBodyH - tabPadY));
	scrTabSystem->setSmallStep(tabStepSmall);
	scrTabSystem->setLargeStep(std::max<irr::s32>(tabStepSmall * 2, tabSystemPos.getHeight() / 2));
	irr::s32 tabSystemLastY = elmTabSystemLast->getRelativePosition().LowerRightCorner.Y;
	if(tabSystemLastY > tabSystemPos.getHeight()) {
		scrTabSystem->setMax(tabSystemLastY - tabSystemPos.getHeight() + tabPadY);
		scrTabSystem->setPos(0);
		scrTabSystem->setVisible(true);
	} else
		scrTabSystem->setVisible(false);

	wCardImg->setRelativePosition(ResizeCardImgWin(1, 1, 20, 18));
	imgCard->setRelativePosition(ResizeCardImgWin(10, 9, 0, 0));
	wInfos->setRelativePosition(Resize(1, 275, 301, 639));
	irr::s32 infoTabH = wInfos->getTabHeight();
	irr::core::recti infoBox = wInfos->getRelativePosition();
	for(irr::u32 i = 0; i < wInfos->getTabCount(); ++i) {
		if(auto* tab = wInfos->getTab(i)) {
			tab->setRelativePosition(irr::core::recti(0, infoTabH + 2, infoBox.getWidth(), infoBox.getHeight()));
		}
	}
	irr::s32 infoPadX = std::max<irr::s32>(10, static_cast<irr::s32>(10 * uiScale + 0.5f));
	irr::s32 infoPadTop = std::max<irr::s32>(10, static_cast<irr::s32>(10 * uiScale + 0.5f));
	irr::s32 nameH = std::max<irr::s32>(26, static_cast<irr::s32>(26 * uiScale + 0.5f));
	stName->setRelativePosition(irr::core::recti(infoPadX, infoPadTop, infoBox.getWidth() - infoPadX, infoPadTop + nameH));
	irr::s32 logBottom = std::max<irr::s32>(tabPadY + 60, static_cast<irr::s32>(290 * yScale));
	lstLog->setRelativePosition(irr::core::recti(tabPadX, tabPadY, infoW - tabPadX, logBottom));
	{
		irr::core::recti logRect = lstLog->getRelativePosition();
		irr::s32 logW = logRect.getWidth();
		irr::s32 logH = logRect.getHeight();
		const auto& logChildren = lstLog->getChildren();
		for(auto it = logChildren.begin(); it != logChildren.end(); ++it) {
			irr::gui::IGUIElement* ch = *it;
			if(ch && ch->getType() == irr::gui::EGUIET_SCROLL_BAR) {
				ch->setRelativePosition(irr::core::recti(std::max<irr::s32>(0, logW - tabSbW), 0, logW, logH));
				break;
			}
		}
	}
	if(showingcode)
		ShowCardInfo(showingcode, true);
	else
		ClearCardInfo(0, true);
	btnClearLog->setRelativePosition(Resize(160, 300, 260, 325));

	wPhase->setRelativePosition(Resize(493, 287, 829, 311));
	btnPhaseStatus->setRelativePosition(Resize(0, 0, 54, 24));
	btnBP->setRelativePosition(Resize(140, 0, 194, 24));
	btnM2->setRelativePosition(Resize(140, 0, 194, 24));
	btnEP->setRelativePosition(Resize(280, 0, 334, 24));

	ResizeChatInputWindow();
	ResizeCmdMenu();

	irr::u32 miniFontSize = std::max<irr::u32>(10, static_cast<irr::u32>(gameConf.textfontsize * uiScale * 0.73f + 0.5f));
	irr::gui::CGUITTFont* oldZoneMini = zoneMiniFont;
	if(auto* f = CreateResolvedTTFont(env, regPath, miniFontSize))
		zoneMiniFont = f;
	if(btnSetcodeDrawer)
		btnSetcodeDrawer->setOverrideFont(nullptr);
	LayoutMiniControlBar();
	if(oldZoneMini && oldZoneMini != zoneMiniFont)
		oldZoneMini->drop();

	btnBigCardOriginalSize->setRelativePosition(Resize(205, 100, 295, 135));
	btnBigCardZoomIn->setRelativePosition(Resize(205, 140, 295, 175));
	btnBigCardZoomOut->setRelativePosition(Resize(205, 180, 295, 215));
	btnBigCardClose->setRelativePosition(Resize(205, 230, 295, 265));

	for(auto& fu : fadingList) {
		if(!fu.guiFading)
			continue;
		const irr::core::recti updatedRect = fu.guiFading->getRelativePosition();
		const auto it = preResizeFadingRects.find(fu.guiFading);
		const bool rectChanged = (it != preResizeFadingRects.end() && updatedRect != it->second);
		if((rectChanged || fu.fadingFrame == 0) && updatedRect.getWidth() > 0 && updatedRect.getHeight() > 0) {
			fu.fadingSize = updatedRect;
			fu.fadingUL = fu.fadingSize.UpperLeftCorner;
			fu.fadingLR = fu.fadingSize.LowerRightCorner;
			fu.fadingDiff.X = fu.fadingSize.getWidth() / 10;
			fu.fadingDiff.Y = (fu.fadingSize.getHeight() - 4) / 10;
			if(fu.fadingFrame > 0)
				fu.fadingFrame = 1;
		}
	}
}
void Game::ResizeChatInputWindow() {
	irr::s32 x = wInfos->getRelativePosition().LowerRightCorner.X + 6;
	if(is_building) x = 802 * xScale;

	irr::s32 fontH = guiFont ? (irr::s32)guiFont->getDimension(L"测").Height : 16;
	irr::s32 editH = fontH + 8; // 文字高度 + 上下各 4px 内边距
	if(editH < 20) editH = 20;
	irr::s32 chatH = editH + 6; // 外层窗口高度（上下各留 3px）

	wChat->setRelativePosition(irr::core::recti(x, window_size.Height - chatH, window_size.Width, window_size.Height));
	ebChatInput->setRelativePosition(irr::core::recti(3, 3, window_size.Width - x - 6, 3 + editH));
}
void Game::ResizeCmdMenu() {
	irr::s32 width = GetPopupMenuButtonWidth();
	irr::s32 height = GetPopupMenuButtonHeight();
	if(gameConf.modern_ui) {
		float mul = (xScale < yScale) ? xScale : yScale;
		width = std::max<irr::s32>(width, static_cast<irr::s32>(88.0f * mul));
		height = std::max<irr::s32>(height, static_cast<irr::s32>(28.0f * mul));
	}
	wCmdMenu->setRelativePosition(irr::core::recti(0, 0, width, 0));
	btnActivate->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnSummon->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnSPSummon->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnMSet->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnSSet->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnRepos->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnAttack->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnShowList->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnOperation->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnReset->setRelativePosition(irr::core::recti(0, 0, width, height));
}
void Game::ResizePosSelectButtons() {
	float _xScale = gameConf.resize_select_window ? xScale : 1.0f;
	float _yScale = gameConf.resize_select_window ? yScale : 1.2f;
	irr::s32 imgHeight = CARD_IMG_HEIGHT * 0.5f * _yScale + 0.5f;
	irr::s32 gap = 5 * _xScale + 0.5f;
	irr::s32 btnPosWidth = imgHeight + gap * 2; // Square buttons, width = height
	irr::s32 stride = btnPosWidth + gap;
	int totalWidth = 0, visCount = 0;
	if(btnPSAU->isVisible()) { totalWidth += btnPosWidth; visCount++; }
	if(btnPSAD->isVisible()) { totalWidth += btnPosWidth; visCount++; }
	if(btnPSDU->isVisible()) { totalWidth += btnPosWidth; visCount++; }
	if(btnPSDD->isVisible()) { totalWidth += btnPosWidth; visCount++; }
	totalWidth += (visCount - 1) * gap;
	irr::s32 posY = 19 + 16 * _yScale;
	irr::s32 windowWidth = 30 * _xScale * 2 + stride * 3 - gap;
	irr::s32 windowHeight = posY + 155 * _yScale;
	if(gameConf.modern_ui) {
		const float uiScale = std::min(xScale, yScale);
		const irr::s32 padX = std::max<irr::s32>(12, static_cast<irr::s32>(14.0f * uiScale + 0.5f));
		const irr::s32 padY = std::max<irr::s32>(10, static_cast<irr::s32>(12.0f * uiScale + 0.5f));
		const irr::s32 barH = std::max<irr::s32>(static_cast<irr::s32>(15 * uiScale + 0.5f) + 9, static_cast<irr::s32>(27.0f * uiScale + 0.5f));
		posY = barH + padY;
		windowWidth = std::max<irr::s32>(static_cast<irr::s32>(270.0f * uiScale + 0.5f), totalWidth + padX * 2);
		windowHeight = posY + btnPosWidth + padY;
	}
	irr::s32 posX = (windowWidth - totalWidth) / 2;
	if(btnPSAU->isVisible()) {
		btnPSAU->setRelativePosition(irr::core::recti(posX, posY, posX + btnPosWidth, posY + btnPosWidth));
		posX += btnPosWidth + gap;
	}
	if(btnPSAD->isVisible()) {
		btnPSAD->setRelativePosition(irr::core::recti(posX, posY, posX + btnPosWidth, posY + btnPosWidth));
		posX += btnPosWidth + gap;
	}
	if(btnPSDU->isVisible()) {
		btnPSDU->setRelativePosition(irr::core::recti(posX, posY, posX + btnPosWidth, posY + btnPosWidth));
		posX += btnPosWidth + gap;
	}
	if(btnPSDD->isVisible()) {
		btnPSDD->setRelativePosition(irr::core::recti(posX, posY, posX + btnPosWidth, posY + btnPosWidth));
		posX += btnPosWidth + gap;
	}
	wPosSelect->setRelativePosition(irr::core::recti(663 * xScale - windowWidth / 2, 303 * yScale - windowHeight / 2, 663 * xScale + windowWidth / 2, 303 * yScale + windowHeight / 2));
}
void Game::ResizeCardSelectButtons(irr::gui::IGUIWindow* window,
								   irr::gui::IGUIStaticText** labels,
								   irr::gui::IGUIButton** images,
								   irr::gui::IGUIScrollBar* scrollbar,
								   irr::gui::IGUIButton* buttonOK,
								   const std::vector<ClientCard*>& cards) {
	if(gameConf.modern_ui && (window == wCardSelect || window == wCardDisplay)) {
		int which = (window == wCardSelect) ? 0 : 1;
		window->setDrawTitlebar(false);
		window->setDrawBackground(false);
		for(int i = 0; i < 5; ++i) {
			if(labels[i]) labels[i]->setVisible(false);
			if(images[i]) images[i]->setVisible(false);
		}
		if(scrollbar)
			scrollbar->setVisible(false);
		if(buttonOK) {
			buttonOK->setDrawBorder(false);
			buttonOK->setRelativePosition(irr::core::recti(-100, -100, -99, -99));
		}
		if(stCardListTip)
			stCardListTip->setVisible(false);
		CardGridLayout layout = BuildCardGridLayout(which);
		const float uiScale = std::min(xScale, yScale);
		irr::s32 fieldLeft = static_cast<irr::s32>(306.0f * xScale + 0.5f);
		if(dInfo.isStarted && !is_building) {
			const ZoneSummaryLayout zL = GetZoneSummaryLayout();
			const irr::s32 cardInfoGap = std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * uiScale + 0.5f));
			fieldLeft = std::max<irr::s32>(fieldLeft, zL.cardInfo.LowerRightCorner.X + cardInfoGap);
		}
		irr::s32 fieldRight = static_cast<irr::s32>(window_size.Width) - std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * xScale + 0.5f));
		irr::s32 fieldTop = static_cast<irr::s32>(56.0f * yScale + 0.5f);
		irr::s32 fieldBot = static_cast<irr::s32>(window_size.Height) - std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * yScale + 0.5f));
		irr::s32 cx = static_cast<irr::s32>(663.0f * xScale + 0.5f);
		irr::s32 cy = static_cast<irr::s32>(342.0f * yScale + 0.5f);
		irr::s32 winX = cx - layout.winW / 2;
		irr::s32 winY = cy - layout.winH / 2;
		if(winX + layout.winW > fieldRight)
			winX = fieldRight - layout.winW;
		if(winX < fieldLeft)
			winX = fieldLeft;
		if(winY + layout.winH > fieldBot)
			winY = fieldBot - layout.winH;
		if(winY < fieldTop)
			winY = fieldTop;
		if(winX < 4) winX = 4;
		if(winY < 4) winY = 4;
		window->setRelativePosition(irr::core::recti(winX, winY, winX + layout.winW, winY + layout.winH));
		CardGridLayout finalLayout = BuildCardGridLayout(which);
		card_grid[which].scrollY = std::max<irr::s32>(0, std::min<irr::s32>(finalLayout.maxScroll, card_grid[which].scrollY));
		card_grid[which].userMoved = false;
		return;
	}
	if(window) {
		window->setDrawTitlebar(true);
		window->setDrawBackground(true);
	}
	if(buttonOK)
		buttonOK->setDrawBorder(true);
	float _xScale = gameConf.resize_select_window ? xScale : 1.0f;
	float _yScale = gameConf.resize_select_window ? yScale : 1.2f;
	irr::s32 gap = 5 * _xScale + 0.5f;
	irr::s32 btnWidth = CARD_IMG_WIDTH * 0.55f * _yScale + 0.5f;
	irr::s32 btnHeight = CARD_IMG_HEIGHT * 0.55f * _yScale + 0.5f;
	irr::s32 stride = btnWidth + gap;
	int startpos = 30 * _xScale;
	int ct = 5;
	if (cards.size() < 5) {
		startpos = 30 * _xScale + stride * (5 - (int)cards.size()) / 2;
		ct = cards.size();
	}
	irr::s32 top = 19 + 11 * _yScale;
	irr::s32 labelHeight = 20 * _yScale;
	irr::s32 minTextHeight = gameConf.textfontsize * 1.4f + 0.5f;
	if (labelHeight < minTextHeight) labelHeight = minTextHeight;
	irr::s32 btnTop = top + labelHeight + gap;
	for (int i = 0; i < ct; ++i) {
		labels[i]->setRelativePosition(irr::core::recti(startpos + stride * i, top, startpos + stride * i + btnWidth, top + labelHeight));
		images[i]->setRelativePosition(irr::core::recti(startpos + stride * i, btnTop, startpos + stride * i + btnWidth, btnTop + btnHeight));
	}
	irr::s32 barTop = btnTop + btnHeight + gap;
	irr::s32 barWidth = stride * ct - gap;
	irr::s32 barHeight = 20 * _yScale;
	if (barHeight > 25) barHeight = 25;
	scrollbar->setRelativePosition(irr::core::recti(startpos, barTop, startpos + barWidth, barTop + barHeight));
	irr::s32 btnOKWidth = 80 * _xScale;
	irr::s32 btnOKHeight = 25 * _yScale;
	if (btnOKHeight < minTextHeight) btnOKHeight = minTextHeight;
	buttonOK->setRelativePosition(irr::core::recti(startpos + barWidth / 2 - btnOKWidth / 2, barTop + barHeight + gap * 2, startpos + barWidth / 2 + btnOKWidth / 2, barTop + barHeight + gap * 2 + btnOKHeight));
	irr::s32 windowWidth = 30 * _xScale * 2 + stride * 5 - gap;
	irr::s32 windowHeight = top + labelHeight + btnHeight + barHeight + btnOKHeight + gap * 6;
	window->setRelativePosition(irr::core::recti(663 * xScale - windowWidth / 2, 263 * yScale - windowHeight / 2, 663 * xScale + windowWidth / 2, 263 * yScale + windowHeight / 2));
}
irr::core::recti Game::Resize(irr::s32 x, irr::s32 y, irr::s32 x2, irr::s32 y2) {
	x = x * xScale;
	y = y * yScale;
	x2 = x2 * xScale;
	y2 = y2 * yScale;
	return irr::core::recti(x, y, x2, y2);
}
irr::core::recti Game::Resize(irr::s32 x, irr::s32 y, irr::s32 x2, irr::s32 y2, irr::s32 dx, irr::s32 dy, irr::s32 dx2, irr::s32 dy2) {
	x = x * xScale + dx;
	y = y * yScale + dy;
	x2 = x2 * xScale + dx2;
	y2 = y2 * yScale + dy2;
	return irr::core::recti(x, y, x2, y2);
}
irr::core::vector2di Game::Resize(irr::s32 x, irr::s32 y) {
	x = x * xScale;
	y = y * yScale;
	return irr::core::vector2di(x, y);
}
irr::core::vector2di Game::ResizeReverse(irr::s32 x, irr::s32 y) {
	x = x / xScale;
	y = y / yScale;
	return irr::core::vector2di(x, y);
}
irr::core::recti Game::ResizeWin(irr::s32 x, irr::s32 y, irr::s32 x2, irr::s32 y2) {
	float s = std::min(xScale, yScale);
	irr::s32 w = static_cast<irr::s32>((x2 - x) * s + 0.5f);
	irr::s32 h = static_cast<irr::s32>((y2 - y) * s + 0.5f);
	irr::s32 cx = static_cast<irr::s32>((x + (x2 - x) * 0.5f) * xScale + 0.5f);
	irr::s32 cy = static_cast<irr::s32>((y + (y2 - y) * 0.5f) * yScale + 0.5f);
	return irr::core::recti(cx - w / 2, cy - h / 2, cx - w / 2 + w, cy - h / 2 + h);
}
irr::core::recti Game::ResizePhaseHint(irr::s32 x, irr::s32 y, irr::s32 x2, irr::s32 y2, irr::s32 width) {
	x = x * xScale - width / 2;
	y = y * yScale;
	x2 = x2 * xScale;
	y2 = y2 * yScale;
	return irr::core::recti(x, y, x2, y2);
}
irr::core::recti Game::ResizeCardImgWin(irr::s32 x, irr::s32 y, irr::s32 mx, irr::s32 my) {
	float mul = xScale;
	if(xScale > yScale)
		mul = yScale;
	irr::s32 w = CARD_IMG_WIDTH * mul + mx * xScale;
	irr::s32 h = CARD_IMG_HEIGHT * mul + my * yScale;
	x = x * xScale;
	y = y * yScale;
	return irr::core::recti(x, y, x + w, y + h);
}
irr::core::recti Game::ResizeCardHint(irr::s32 x, irr::s32 y, irr::s32 x2, irr::s32 y2) {
	return ResizeCardMid(x, y, x2, y2, (x + x2) * 0.5, (y + y2) * 0.5);
}
irr::core::vector2di Game::ResizeCardHint(irr::s32 x, irr::s32 y) {
	return ResizeCardMid(x, y, x + CARD_IMG_WIDTH * 0.5, y + CARD_IMG_HEIGHT * 0.5);
}
irr::core::recti Game::ResizeCardMid(irr::s32 x, irr::s32 y, irr::s32 x2, irr::s32 y2, irr::s32 midx, irr::s32 midy) {
	float mul = xScale;
	if(xScale > yScale)
		mul = yScale;
	irr::s32 cx = midx * xScale;
	irr::s32 cy = midy * yScale;
	x = cx + (x - midx) * mul;
	y = cy + (y - midy) * mul;
	x2 = cx + (x2 - midx) * mul;
	y2 = cy + (y2 - midy) * mul;
	return irr::core::recti(x, y, x2, y2);
}
irr::core::vector2di Game::ResizeCardMid(irr::s32 x, irr::s32 y, irr::s32 midx, irr::s32 midy) {
	float mul = xScale;
	if(xScale > yScale)
		mul = yScale;
	irr::s32 cx = midx * xScale;
	irr::s32 cy = midy * yScale;
	x = cx + (x - midx) * mul;
	y = cy + (y - midy) * mul;
	return irr::core::vector2di(x, y);
}
irr::core::recti Game::ResizeFit(irr::s32 x, irr::s32 y, irr::s32 x2, irr::s32 y2) {
	float mul = xScale;
	if(xScale > yScale)
		mul = yScale;
	x = x * mul;
	y = y * mul;
	x2 = x2 * mul;
	y2 = y2 * mul;
	return irr::core::recti(x, y, x2, y2);
}

void Game::FixMacOSBundleWorkingDirectory() {
#ifdef __APPLE__
	CFBundleRef main_bundle = CFBundleGetMainBundle();
	if(!main_bundle) {
		return;
	}
	CFURLRef bundle_url = CFBundleCopyBundleURL(main_bundle);
	if(!bundle_url) {
		return;
	}
	CFURLRef bundle_base_url = CFURLCreateCopyDeletingLastPathComponent(nullptr, bundle_url);
	if(!bundle_base_url) {
		CFRelease(bundle_url);
		return;
	}
	CFStringRef bundle_ext = CFURLCopyPathExtension(bundle_url);
	if(bundle_ext) {
		char path[PATH_MAX];
		if(CFStringCompare(bundle_ext, CFSTR("app"), kCFCompareCaseInsensitive) == kCFCompareEqualTo
			&& CFURLGetFileSystemRepresentation(bundle_base_url, true, (UInt8*)path, PATH_MAX)) {
			chdir(path);
		}
		CFRelease(bundle_ext);
	}
	CFRelease(bundle_url);
	CFRelease(bundle_base_url);
#endif //__APPLE__
}
void Game::SetWindowsIcon() {
#ifdef _WIN32
	HINSTANCE hInstance = (HINSTANCE)GetModuleHandleW(nullptr);
	HICON hSmallIcon = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR);
	HICON hBigIcon = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR);
	SendMessageW(hWnd, WM_SETICON, ICON_SMALL, (LPARAM)hSmallIcon);
	SendMessageW(hWnd, WM_SETICON, ICON_BIG, (LPARAM)hBigIcon);
#endif
}
void Game::SetWindowsScale(float scale) {
	device->restoreWindow();
	device->setWindowSize(irr::core::dimension2du(GAME_WINDOW_WIDTH * scale, GAME_WINDOW_HEIGHT * scale));
}
void Game::FlashWindow() {
#ifdef _WIN32
	FLASHWINFO fi;
	fi.cbSize = sizeof(FLASHWINFO);
	fi.hwnd = hWnd;
	fi.dwFlags = FLASHW_TRAY | FLASHW_TIMERNOFG;
	fi.uCount = 0;
	fi.dwTimeout = 0;
	FlashWindowEx(&fi);
#endif
}
void Game::takeScreenshot() {
	std::wstring screenshotDir = FileSystem::UserDataPathW(L"screenshots");
	if(!FileSystem::IsDirExists(screenshotDir.c_str()) && !FileSystem::MakeDirRecursive(screenshotDir.c_str()))
		return;
	irr::video::IImage* const image = driver->createScreenShot();
	if(image) {
		irr::c8 filename[1024];
		std::string dirUtf8 = FileSystem::UserDataPath("screenshots");
		std::snprintf(filename, sizeof(filename), "%s/ygopro_%u.png", dirUtf8.c_str(), device->getTimer()->getRealTime());
		if (!driver->writeImageToFile(image, filename))
			device->getLogger()->log(L"Failed to take screenshot.", irr::ELL_WARNING);
		image->drop();
	} else
		device->getLogger()->log(L"Failed to take screenshot.", irr::ELL_WARNING);
}
bool Game::CheckRegEx(const std::wstring& text, const std::wstring& exp, bool exact) {
	if(!gameConf.search_regex)
		return false;
	bool result;
	try {
		if(exact)
			result = std::regex_match(text, std::wregex(exp));
		else
			result = std::regex_search(text, std::wregex(exp));
	} catch(...) {
		result = false;
	}
	return result;
}
const char* Game::GetLocaleDir(const char* dir) {
	if(!gameConf.locale || !wcscmp(gameConf.locale, L"default"))
		return dir;
	BufferIO::DecodeUTF8(dir, orig_dir);
	myswprintf(locale_buf, L"locales/%ls/%ls", gameConf.locale, orig_dir);
	BufferIO::EncodeUTF8(locale_buf, locale_buf_utf8);
	return locale_buf_utf8;
}
const wchar_t* Game::GetLocaleDirWide(const char* dir) {
	BufferIO::DecodeUTF8(dir, orig_dir);
	if(!gameConf.locale || !wcscmp(gameConf.locale, L"default"))
		return orig_dir;
	myswprintf(locale_buf, L"locales/%ls/%ls", gameConf.locale, orig_dir);
	return locale_buf;
}
void Game::SetCursor(irr::gui::ECURSOR_ICON icon) {
	irr::gui::ICursorControl* cursor = device->getCursorControl();
	if(cursor->getActiveIcon() != icon) {
		cursor->setActiveIcon(icon);
	}
}
void Game::InjectEnvToRegistry(intptr_t pduel) {
#ifdef _WIN32
	LPWCH env_block = GetEnvironmentStringsW();
	if (!env_block) return;

	const wchar_t* prefix = L"YGOPRO_ENV_";
	const size_t prefix_len = wcslen(prefix);

	for (LPWCH var = env_block; *var != L'\0'; ) {
		// 是 YGOPRO_ENV_ 开头
		if (wcsncmp(var, prefix, prefix_len) == 0) {
			const wchar_t* equal_pos = wcschr(var, L'=');
			if (equal_pos && equal_pos > var + prefix_len) {
				// 拆 key 和 value（UTF-16）
				std::wstring key_w(var + prefix_len, equal_pos - (var + prefix_len));        // foo
				std::wstring value_w(equal_pos + 1);                    // bar

				char key_utf8[256]{};
				char value_utf8[1024]{};

				// 转成 UTF-8：key = env_foo
				BufferIO::EncodeUTF8((L"env_" + key_w).c_str(), key_utf8);
				BufferIO::EncodeUTF8(value_w.c_str(), value_utf8);

				set_registry_value(pduel, key_utf8, value_utf8);
			}
		}
		var += wcslen(var) + 1;
	}

	FreeEnvironmentStringsW(env_block);
#else
	const std::string prefix = "YGOPRO_ENV_";
	for (char** env = GetEnviron(); *env != nullptr; ++env) {
		std::string entry(*env);
		if (entry.compare(0, prefix.size(), prefix) == 0) {  // 以 prefix 开头
			auto eq_pos = entry.find('=');
			if (eq_pos == std::string::npos) continue;

			std::string name = entry.substr(0, eq_pos);   // YGOPRO_ENV_foo
			std::string value = entry.substr(eq_pos + 1); // bar

			std::string key = "env_" + name.substr(prefix.size()); // env_foo
			set_registry_value(pduel, key.c_str(), value.c_str());
		}
	}
#endif
}

bool Game::SpawnAsync(const std::wstring& exePath, const std::vector<std::wstring>& args) {
#ifdef _WIN32
	std::wstring cmdLine = L"\"" + exePath + L"\"";
	for (const auto& arg : args) {
		cmdLine += L" \"" + arg + L"\"";
	}

	STARTUPINFOW si;
	PROCESS_INFORMATION pi;
	ZeroMemory(&si, sizeof(si));
	si.cb = sizeof(si);
	ZeroMemory(&pi, sizeof(pi));

	// CreateProcessW can modify the command line buffer, so we need to create a mutable copy of it
	// TODO: Move to C++17 and use cmdLine.data() directly without copying to a vector
	std::vector<wchar_t> cmdBuffer(cmdLine.begin(), cmdLine.end());
	cmdBuffer.push_back(L'\0');

	if (!CreateProcessW(exePath.c_str(), cmdBuffer.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
		return false;
	}

	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	return true;
#else
	std::string exePathUTF8 = BufferIO::EncodeUTF8String(exePath);

	std::vector<std::string> utf8Args;
	utf8Args.emplace_back(exePathUTF8);
	for (const auto& arg : args) {
		utf8Args.push_back(BufferIO::EncodeUTF8String(arg));
	}

	std::vector<char*> execArgs;
	execArgs.reserve(utf8Args.size() + 1);
	for (auto& arg : utf8Args) {
		execArgs.push_back(const_cast<char*>(arg.c_str()));
	}
	execArgs.push_back(nullptr);

	pid_t pid{}; // ignore pid return value, use SIG_IGN to prevent zombie process
	return posix_spawn(&pid, exePathUTF8.c_str(), nullptr, nullptr, execArgs.data(), GetEnviron()) == 0;
#endif
}
namespace {
bool DrawerCardHasSetcode(const CardDataC& cd, uint32_t target) {
	uint16_t settype = static_cast<uint16_t>(target & 0x0fff);
	uint16_t setsubtype = static_cast<uint16_t>(target & 0xf000);
	for(int i = 0; i < SIZE_SETCODE; ++i) {
		uint16_t val = cd.setcode[i];
		if(!val)
			break;
		if((val & 0x0fff) == settype && (val & setsubtype) == setsubtype)
			return true;
	}
	return false;
}

int DrawerCardCategoryRank(uint32_t type) {
	if(type & TYPE_FUSION) return 0;
	if(type & TYPE_SYNCHRO) return 1;
	if(type & TYPE_XYZ) return 2;
	if(type & TYPE_LINK) return 3;
	if(type & TYPE_RITUAL) return 4;
	if(type & TYPE_MONSTER) return 5;
	if(type & TYPE_SPELL) return 6;
	if(type & TYPE_TRAP) return 7;
	return 8;
}

void SortDrawerCards(std::vector<uint32_t>& cards, uint32_t pin_code = 0) {
	auto& datas = dataManager.GetDataTable();
	std::sort(cards.begin(), cards.end(), [&](uint32_t a, uint32_t b) {
		if(pin_code) {
			if(a == pin_code && b != pin_code) return true;
			if(b == pin_code && a != pin_code) return false;
		}
		auto ita = datas.find(a);
		auto itb = datas.find(b);
		if(ita == datas.end() || itb == datas.end())
			return a < b;
		const auto& ca = ita->second;
		const auto& cb = itb->second;
		int ra = DrawerCardCategoryRank(ca.type);
		int rb = DrawerCardCategoryRank(cb.type);
		if(ra != rb) return ra < rb;
		if(ca.type & TYPE_MONSTER) {
			if(ca.level != cb.level) return ca.level > cb.level;
			if(ca.attack != cb.attack) return ca.attack > cb.attack;
		} else {
			if(ca.type != cb.type) return ca.type < cb.type;
		}
		return a < b;
	});
}
} // namespace

irr::core::recti Game::GetSetcodeDrawerRect() const {
	float uiScale = std::min(xScale, yScale);
	irr::core::recti infoRect = wInfos ? wInfos->getAbsolutePosition() : irr::core::recti(0, 0, 300, 600);
	irr::s32 left = infoRect.LowerRightCorner.X + std::max<irr::s32>(4, static_cast<irr::s32>(4 * uiScale + 0.5f));
	irr::s32 top = infoRect.UpperLeftCorner.Y + (wInfos ? wInfos->getTabHeight() : 28);
	irr::s32 bottom = std::max<irr::s32>(top + 180, infoRect.LowerRightCorner.Y);
	irr::s32 targetRight = static_cast<irr::s32>(486 * xScale + 0.5f);
	irr::s32 maxRight = static_cast<irr::s32>(window_size.Width) - 8;
	irr::s32 right = std::min(targetRight, maxRight);
	irr::s32 width = std::max<irr::s32>(165, right - left);
	if(left + width > maxRight)
		width = std::max<irr::s32>(150, maxRight - left);
	return irr::core::recti(left, top, left + width, bottom);
}

void Game::BuildSetcodeDrawerCards(uint32_t setcode) {
	setcode_drawer_cards.clear();
	setcode_drawer_scroll = 0;
	setcode_drawer_hover = -1;
	if(!setcode)
		return;
	auto& datas = dataManager.GetDataTable();
	std::unordered_map<uint32_t, bool> seen_orig;
	for(const auto& kv : datas) {
		const auto& cd = kv.second;
		if(cd.type & TYPE_TOKEN)
			continue;
		uint32_t orig = cd.get_original_code();
		if(cd.code != orig && datas.count(orig))
			continue;
		if(seen_orig[orig])
			continue;
		bool matched = DrawerCardHasSetcode(cd, setcode);
		if(!matched && cd.rule_code) {
			auto rit = datas.find(cd.rule_code);
			if(rit != datas.end())
				matched = DrawerCardHasSetcode(rit->second, setcode);
		}
		if(matched) {
			seen_orig[orig] = true;
			setcode_drawer_cards.push_back(cd.code);
		}
	}
	SortDrawerCards(setcode_drawer_cards);
}

void Game::OpenSetcodeDrawerForCurrentCard() {
	if(!dInfo.isStarted || is_building || !showingcode)
		return;
	auto& datas = dataManager.GetDataTable();
	auto cit = datas.find(showingcode);
	if(cit == datas.end())
		return;
	auto target = cit;
	if(cit->second.rule_code && datas.count(cit->second.rule_code))
		target = datas.find(cit->second.rule_code);

	std::vector<SetcodeDrawerTab> tabs;
	for(int i = 0; i < SIZE_SETCODE; ++i) {
		uint16_t sc = target->second.setcode[i];
		if(!sc)
			break;
		const wchar_t* sname = dataManager.GetSetName(sc);
		if(!sname || !sname[0] || sname == dataManager.unknown_string)
			continue;
		bool dup = false;
		for(const auto& t : tabs) {
			if(t.setcode == sc) {
				dup = true;
				break;
			}
		}
		if(!dup)
			tabs.push_back({ sc, sname });
	}
	if(tabs.empty())
		return;

	setcode_drawer_tabs = std::move(tabs);
	setcode_drawer_tab_index = 0;
	setcode_drawer_title = setcode_drawer_tabs[0].title;
	setcode_drawer_selected = showingcode;
	BuildSetcodeDrawerCards(setcode_drawer_tabs[0].setcode);
	setcode_drawer_open = true;
	setcode_drawer_dragging = false;
}

void Game::OpenSetcodeDrawerByText(const std::wstring& query) {
	if(!dInfo.isStarted || is_building || query.empty())
		return;
	auto setcodes = dataManager.GetSetCodes(query);
	std::vector<uint32_t> exact_codes;
	for(uint32_t sc : setcodes) {
		const wchar_t* sname = dataManager.GetSetName(sc);
		if(sname && query == sname)
			exact_codes.push_back(sc);
	}
	const auto& use_codes = !exact_codes.empty() ? exact_codes : setcodes;

	if(!use_codes.empty()) {
		setcode_drawer_tabs.clear();
		for(uint32_t sc : use_codes) {
			const wchar_t* sname = dataManager.GetSetName(sc);
			setcode_drawer_tabs.push_back({ sc, (sname && sname[0]) ? std::wstring(sname) : query });
		}
		setcode_drawer_tab_index = 0;
		setcode_drawer_title = setcode_drawer_tabs[0].title;
		setcode_drawer_selected = showingcode;
		BuildSetcodeDrawerCards(setcode_drawer_tabs[0].setcode);
		setcode_drawer_open = true;
		setcode_drawer_dragging = false;
		return;
	}

	// 非字段：回退为精准卡名 + 效果文提及该卡名的关联卡
	setcode_drawer_tabs.clear();
	setcode_drawer_tab_index = 0;
	setcode_drawer_title = query;
	setcode_drawer_cards.clear();
	setcode_drawer_scroll = 0;
	setcode_drawer_hover = -1;
	setcode_drawer_selected = showingcode;

	std::wstring oq = dataManager.GetSysString(8);
	std::wstring cq = dataManager.GetSysString(9);
	while(!oq.empty() && (oq.back() == L'\r' || oq.back() == L'\n')) oq.pop_back();
	while(!cq.empty() && (cq.back() == L'\r' || cq.back() == L'\n')) cq.pop_back();
	std::wstring quoted = oq + query + cq;

	auto& datas = dataManager.GetDataTable();
	std::unordered_map<uint32_t, bool> seen_orig;
	uint32_t exact_card_code = 0;
	for(const auto& kv : datas) {
		const auto& cd = kv.second;
		if(cd.type & TYPE_TOKEN)
			continue;
		uint32_t orig = cd.get_original_code();
		if(cd.code != orig && datas.count(orig))
			continue;
		if(seen_orig[orig])
			continue;
		const wchar_t* cname = dataManager.GetName(cd.code);
		const wchar_t* ctext = dataManager.GetText(cd.code);
		bool is_exact = (cname && query == cname);
		bool match_name = (cname && DataManager::CardNameContains(cname, query.c_str()));
		bool match_text = (ctext && std::wstring(ctext).find(quoted) != std::wstring::npos);
		if(is_exact || match_name || match_text) {
			seen_orig[orig] = true;
			setcode_drawer_cards.push_back(cd.code);
			if(is_exact && !exact_card_code)
				exact_card_code = cd.code;
		}
	}
	SortDrawerCards(setcode_drawer_cards, exact_card_code);
	if(!setcode_drawer_cards.empty()) {
		setcode_drawer_open = true;
		setcode_drawer_dragging = false;
	}
}

void Game::SelectSetcodeDrawerTab(size_t index) {
	if(index >= setcode_drawer_tabs.size())
		return;
	setcode_drawer_tab_index = index;
	setcode_drawer_title = setcode_drawer_tabs[index].title;
	BuildSetcodeDrawerCards(setcode_drawer_tabs[index].setcode);
}

void Game::SwitchSetcodeDrawerTab() {
	if(setcode_drawer_tabs.size() <= 1)
		return;
	SelectSetcodeDrawerTab((setcode_drawer_tab_index + 1) % setcode_drawer_tabs.size());
}

void Game::CloseSetcodeDrawer() {
	setcode_drawer_open = false;
	setcode_drawer_dragging = false;
	setcode_drawer_hover_close = false;
	setcode_drawer_hover_tab = -1;
	setcode_drawer_hover = -1;
}

bool Game::HandleSetcodeDrawerEvent(const irr::SEvent& event) {
	if(!dInfo.isStarted || is_building) {
		if(setcode_drawer_open)
			CloseSetcodeDrawer();
		return false;
	}
	if(wBigCard && wBigCard->isVisible())
		return false;

	if(event.EventType == irr::EET_GUI_EVENT) {
		if(event.GUIEvent.EventType == irr::gui::EGET_BUTTON_CLICKED && event.GUIEvent.Caller
			&& event.GUIEvent.Caller->getID() == BUTTON_SETCODE_DRAWER) {
			soundManager.PlaySoundEffect(SOUND_BUTTON);
			if(setcode_drawer_open && setcode_drawer_selected == showingcode)
				CloseSetcodeDrawer();
			else
				OpenSetcodeDrawerForCurrentCard();
			return true;
		}
		return false;
	}

	if(event.EventType != irr::EET_MOUSE_INPUT_EVENT)
		return false;

	irr::core::vector2di mousepos(event.MouseInput.X, event.MouseInput.Y);
	float uiScale = std::min(xScale, yScale);
	irr::s32 fontH = static_cast<irr::s32>(guiFont->getDimension(L"A").Height);
	irr::s32 headerH = std::max<irr::s32>(30, fontH + 12);
	bool hasTabs = setcode_drawer_tabs.size() > 1;
	irr::s32 tabBarH = hasTabs ? std::max<irr::s32>(26, fontH + 10) : 0;
	irr::s32 rowH = std::max<irr::s32>(fontH * 3 + 12, static_cast<irr::s32>(56 * uiScale + 0.5f));
	irr::s32 sbW = std::max<irr::s32>(8, static_cast<irr::s32>(8 * uiScale + 0.5f));

	if(setcode_drawer_open) {
		irr::core::recti panelRect = GetSetcodeDrawerRect();
		irr::core::recti headerRect(panelRect.UpperLeftCorner.X + 1, panelRect.UpperLeftCorner.Y + 1,
			panelRect.LowerRightCorner.X - 1, panelRect.UpperLeftCorner.Y + headerH);
		irr::s32 closeSize = headerH - 8;
		irr::core::recti closeRect(headerRect.LowerRightCorner.X - closeSize - 6, headerRect.UpperLeftCorner.Y + 4,
			headerRect.LowerRightCorner.X - 6, headerRect.LowerRightCorner.Y - 4);
		irr::core::recti tabBarRect(panelRect.UpperLeftCorner.X + 4, headerRect.LowerRightCorner.Y + 3,
			panelRect.LowerRightCorner.X - 4, headerRect.LowerRightCorner.Y + tabBarH);
		irr::s32 listTop = hasTabs ? (tabBarRect.LowerRightCorner.Y + 4) : (headerRect.LowerRightCorner.Y + 4);
		irr::core::recti listRect(panelRect.UpperLeftCorner.X + 4, listTop,
			panelRect.LowerRightCorner.X - sbW - 6, panelRect.LowerRightCorner.Y - 4);
		irr::core::recti sbRect(panelRect.LowerRightCorner.X - sbW - 4, listRect.UpperLeftCorner.Y,
			panelRect.LowerRightCorner.X - 4, listRect.LowerRightCorner.Y);

		auto hitTestTab = [&](const irr::core::vector2di& pt) -> irr::s32 {
			if(!hasTabs || !tabBarRect.isPointInside(pt))
				return -1;
			irr::s32 n = static_cast<irr::s32>(setcode_drawer_tabs.size());
			irr::s32 gap = 4;
			irr::s32 totalW = tabBarRect.getWidth() - gap * (n - 1);
			irr::s32 tabW = std::max<irr::s32>(1, totalW / n);
			for(irr::s32 t = 0; t < n; ++t) {
				irr::s32 tx1 = tabBarRect.UpperLeftCorner.X + t * (tabW + gap);
				irr::s32 tx2 = (t == n - 1) ? tabBarRect.LowerRightCorner.X : (tx1 + tabW);
				irr::core::recti tr(tx1, tabBarRect.UpperLeftCorner.Y, tx2, tabBarRect.LowerRightCorner.Y);
				if(tr.isPointInside(pt))
					return t;
			}
			return -1;
		};

		irr::s32 totalH = static_cast<irr::s32>(setcode_drawer_cards.size()) * rowH;
		irr::s32 listH = std::max<irr::s32>(1, listRect.getHeight());
		irr::s32 maxScroll = std::max<irr::s32>(0, totalH - listH);
		setcode_drawer_scroll = std::max<irr::s32>(0, std::min<irr::s32>(setcode_drawer_scroll, maxScroll));

		auto updateDragScroll = [&](irr::s32 my) {
			if(maxScroll <= 0) {
				setcode_drawer_scroll = 0;
				return;
			}
			irr::s32 thumbH = std::max<irr::s32>(24, static_cast<irr::s32>(static_cast<float>(listH) * listH / totalH));
			irr::s32 trackH = std::max<irr::s32>(1, listH - thumbH);
			float ratio = static_cast<float>(my - sbRect.UpperLeftCorner.Y - thumbH / 2) / static_cast<float>(trackH);
			ratio = std::max(0.0f, std::min(1.0f, ratio));
			setcode_drawer_scroll = static_cast<irr::s32>(ratio * maxScroll + 0.5f);
		};

		if(setcode_drawer_dragging) {
			if(event.MouseInput.Event == irr::EMIE_MOUSE_MOVED) {
				updateDragScroll(mousepos.Y);
				return true;
			}
			if(event.MouseInput.Event == irr::EMIE_LMOUSE_LEFT_UP) {
				setcode_drawer_dragging = false;
				return true;
			}
		}

		if(panelRect.isPointInside(mousepos)) {
			switch(event.MouseInput.Event) {
			case irr::EMIE_MOUSE_MOVED: {
				setcode_drawer_hover_close = closeRect.isPointInside(mousepos);
				setcode_drawer_hover_tab = hitTestTab(mousepos);
				if(listRect.isPointInside(mousepos)) {
					irr::s32 idx = (mousepos.Y - listRect.UpperLeftCorner.Y + setcode_drawer_scroll) / rowH;
					setcode_drawer_hover = (idx >= 0 && idx < static_cast<irr::s32>(setcode_drawer_cards.size())) ? idx : -1;
				} else {
					setcode_drawer_hover = -1;
				}
				return true;
			}
			case irr::EMIE_MOUSE_WHEEL: {
				irr::s32 step = static_cast<irr::s32>(rowH * 0.85f);
				setcode_drawer_scroll -= static_cast<irr::s32>(event.MouseInput.Wheel * step);
				setcode_drawer_scroll = std::max<irr::s32>(0, std::min<irr::s32>(setcode_drawer_scroll, maxScroll));
				return true;
			}
			case irr::EMIE_LMOUSE_PRESSED_DOWN: {
				if(closeRect.isPointInside(mousepos)) {
					soundManager.PlaySoundEffect(SOUND_BUTTON);
					CloseSetcodeDrawer();
					return true;
				}
				irr::s32 clickedTab = hitTestTab(mousepos);
				if(clickedTab >= 0) {
					if(static_cast<size_t>(clickedTab) != setcode_drawer_tab_index) {
						soundManager.PlaySoundEffect(SOUND_BUTTON);
						SelectSetcodeDrawerTab(static_cast<size_t>(clickedTab));
					}
					return true;
				}
				if(sbRect.isPointInside(mousepos) && maxScroll > 0) {
					setcode_drawer_dragging = true;
					updateDragScroll(mousepos.Y);
					return true;
				}
				if(listRect.isPointInside(mousepos)) {
					irr::s32 idx = (mousepos.Y - listRect.UpperLeftCorner.Y + setcode_drawer_scroll) / rowH;
					if(idx >= 0 && idx < static_cast<irr::s32>(setcode_drawer_cards.size())) {
						uint32_t code = setcode_drawer_cards[idx];
						setcode_drawer_selected = code;
						if(cardinfo_locked)
							LockCardInfo(static_cast<int>(code));
						else
							ShowCardInfo(static_cast<int>(code));
						soundManager.PlaySoundEffect(SOUND_BUTTON);
					}
					return true;
				}
				return true;
			}
			case irr::EMIE_LMOUSE_LEFT_UP:
			case irr::EMIE_RMOUSE_PRESSED_DOWN:
			case irr::EMIE_RMOUSE_LEFT_UP:
				return true;
			default:
				break;
			}
		} else if(event.MouseInput.Event == irr::EMIE_MOUSE_MOVED) {
			setcode_drawer_hover_close = false;
			setcode_drawer_hover_tab = -1;
			setcode_drawer_hover = -1;
		}
	}

	// 点击效果文里的「xxx」或点击「系列：xxx」文字
	if(event.MouseInput.Event == irr::EMIE_LMOUSE_PRESSED_DOWN) {
		if(ShouldShowCardTextSearchLinks()) {
			std::wstring clicked_text;
			if(GetCardTextSearchTextAt(mousepos, clicked_text)) {
				soundManager.PlaySoundEffect(SOUND_BUTTON);
				OpenSetcodeDrawerByText(clicked_text);
				return true;
			}
		}
		bool setNameVisible = stSetName && stSetName->isVisible() && (duel_cardinfo_docked
			? (wDuelCardInfo && wDuelCardInfo->isVisible())
			: (wInfos && wInfos->isVisible() && wInfos->getActiveTab() == 0));
		if(setNameVisible) {
			const wchar_t* stxt = stSetName->getText();
			if(stxt && stxt[0] && stSetName->getAbsolutePosition().isPointInside(mousepos)) {
				soundManager.PlaySoundEffect(SOUND_BUTTON);
				OpenSetcodeDrawerForCurrentCard();
				return true;
			}
		}
	}
	return false;
}
Game::ZoneSummaryLayout Game::GetZoneSummaryLayout() const {
	ZoneSummaryLayout L;
	float sx = std::max(1u, window_size.Width) / 2560.0f;
	float sy = std::max(1u, window_size.Height) / 1440.0f;
	float s = std::min(sx, sy);
	auto pxX = [&](float v) -> irr::s32 { return static_cast<irr::s32>(v * sx + 0.5f); };
	auto pxY = [&](float v) -> irr::s32 { return static_cast<irr::s32>(v * sy + 0.5f); };
	auto pxS = [&](float v) -> irr::s32 { return static_cast<irr::s32>(v * s + 0.5f); };

	L.panelRad = std::max<irr::s32>(6, pxS(12));
	L.btnRad = std::max<irr::s32>(4, pxS(8));
	L.iconSize = std::max<irr::s32>(18, pxS(34));
	L.hoverLift = std::max<irr::s32>(2, pxS(5));

	// 顶部迷你操作条（左侧齐平下方卡片信息框，右侧按与左侧大图框相同的间距对称贴齐我方 LP 血条区）
	irr::s32 ctrlL = pxX(456);
	irr::s32 cardImgR = wCardImg ? wCardImg->getRelativePosition().LowerRightCorner.X : pxX(450);
	irr::s32 lpCardL = static_cast<irr::s32>(320 * xScale);
	irr::s32 sideGap = std::max<irr::s32>(3, ctrlL - cardImgR);
	irr::s32 ctrlR = std::max<irr::s32>(ctrlL + pxX(120), lpCardL - sideGap);
	L.ctrlFull = irr::core::recti(ctrlL, pxY(13), ctrlR, pxY(125));
	irr::s32 cPadX = std::max<irr::s32>(5, pxX(10));
	irr::s32 cPadY = std::max<irr::s32>(4, pxY(8));
	irr::s32 cRowGap = std::max<irr::s32>(3, pxY(6));
	irr::s32 cRowH = std::max<irr::s32>(14, (L.ctrlFull.getHeight() - cPadY * 2 - cRowGap) / 2);
	L.ctrlCompact = irr::core::recti(
		L.ctrlFull.UpperLeftCorner.X, L.ctrlFull.UpperLeftCorner.Y,
		L.ctrlFull.LowerRightCorner.X, L.ctrlFull.UpperLeftCorner.Y + cPadY * 2 + cRowH);
	L.segTrack = irr::core::recti(
		L.ctrlFull.UpperLeftCorner.X + cPadX,
		L.ctrlFull.UpperLeftCorner.Y + cPadY + cRowH + cRowGap,
		L.ctrlFull.LowerRightCorner.X - cPadX,
		L.ctrlFull.LowerRightCorner.Y - cPadY);

	// 上方常驻「卡片信息」框（底边齐平左侧大图框，右侧向左收紧消除多余空白）
	L.cardInfo = irr::core::recti(pxX(456), pxY(133), pxX(1016), pxY(614));

	// 下方 wInfos 页签区与内容区
	irr::core::recti wiRect = wInfos
		? wInfos->getAbsolutePosition()
		: irr::core::recti(0, pxY(619), pxX(752), static_cast<irr::s32>(window_size.Height));
	irr::s32 tabH = wInfos ? wInfos->getTabHeight() : std::max<irr::s32>(20, pxY(54));
	L.infoBody = irr::core::recti(
		wiRect.UpperLeftCorner.X, wiRect.UpperLeftCorner.Y + tabH + 2,
		wiRect.LowerRightCorner.X, wiRect.LowerRightCorner.Y);
	irr::s32 drLeft = L.infoBody.LowerRightCorner.X + std::max<irr::s32>(4, pxX(9));
	irr::s32 drRight = std::max<irr::s32>(drLeft + 140, static_cast<irr::s32>(486.0f * xScale + 0.5f));
	L.revealDrawer = irr::core::recti(drLeft, L.infoBody.UpperLeftCorner.Y, drRight, L.infoBody.LowerRightCorner.Y);

	auto* hf = guiFont;

	// 页签栏最右：全局 [我方 | 对手] 切换胶囊
	irr::s32 oppTextW = hf ? static_cast<irr::s32>(hf->getDimension(L"对手").Width) : pxX(54);
	irr::s32 gtHalfW = std::max<irr::s32>(pxX(64), oppTextW + std::max<irr::s32>(8, pxX(16)));
	irr::s32 gtH = std::max<irr::s32>(18, std::min<irr::s32>(tabH - 4, pxY(42)));
	irr::s32 gtCy = wiRect.UpperLeftCorner.Y + tabH / 2;
	irr::s32 gtRight = wiRect.LowerRightCorner.X - std::max<irr::s32>(3, pxX(5));
	irr::s32 gtLeft = gtRight - (gtHalfW * 2 + 4);
	L.globalToggleMe = irr::core::recti(gtLeft + 2, gtCy - gtH / 2 + 2, gtLeft + 2 + gtHalfW, gtCy + gtH / 2 - 2);
	L.globalToggleOpp = irr::core::recti(gtLeft + 2 + gtHalfW, gtCy - gtH / 2 + 2, gtRight - 2, gtCy + gtH / 2 - 2);

	// 信息面板三行：已展示(8×1) / 表侧额外(3×1 固定) + 除外(5×1 固定) / 墓地(8×2)
	irr::s32 outPadX = std::max<irr::s32>(5, pxX(10));
	irr::s32 outPadY = std::max<irr::s32>(5, pxY(10));
	irr::s32 rowGap = std::max<irr::s32>(4, pxY(10));
	irr::s32 colGap = std::max<irr::s32>(4, pxX(8));
	irr::s32 innerL = L.infoBody.UpperLeftCorner.X + outPadX;
	irr::s32 innerT = L.infoBody.UpperLeftCorner.Y + outPadY;
	irr::s32 innerR = L.infoBody.LowerRightCorner.X - outPadX;
	irr::s32 innerB = L.infoBody.LowerRightCorner.Y - outPadY;
	irr::s32 innerW = std::max<irr::s32>(120, innerR - innerL);
	irr::s32 innerH = std::max<irr::s32>(160, innerB - innerT);

	irr::s32 hdrH = std::max<irr::s32>(26, pxY(52));
	L.iconSize = std::min<irr::s32>(L.iconSize, std::max<irr::s32>(14, hdrH - 8));
	irr::s32 pPadX = std::max<irr::s32>(3, pxX(6));
	irr::s32 pPadY = std::max<irr::s32>(4, pxY(10));
	irr::s32 cGapX = std::max<irr::s32>(2, pxX(4));
	irr::s32 cGapY = std::max<irr::s32>(4, pxY(10));

	irr::s32 avail2W = innerW - colGap - pPadX * 4 - cGapX * 6;
	irr::s32 cw = std::max<irr::s32>(16, avail2W / 8);
	irr::s32 ch = std::max<irr::s32>(22, static_cast<irr::s32>(cw * 254.0f / 177.0f + 0.5f));
	irr::s32 maxChV = (innerH - rowGap * 2 - hdrH * 3 - pPadY * 6 - cGapY) / 4;
	if(ch > maxChV) {
		ch = std::max<irr::s32>(22, maxChV);
		cw = std::max<irr::s32>(16, static_cast<irr::s32>(ch * 177.0f / 254.0f + 0.5f));
	}

	irr::s32 spareH = innerH - (rowGap * 2 + hdrH * 3 + pPadY * 6 + ch * 4 + cGapY);
	irr::s32 extraPerRow = std::max<irr::s32>(0, spareH / 4);
	irr::s32 r1H = hdrH + pPadY * 2 + ch + extraPerRow;
	irr::s32 r2H = hdrH + pPadY * 2 + ch + extraPerRow;
	irr::s32 r2T = innerT + r1H + rowGap;
	irr::s32 r3T = r2T + r2H + rowGap;

	irr::s32 exW = pPadX * 2 + cw * 3 + cGapX * 2;
	L.reveal.panel = irr::core::recti(innerL, innerT, innerR, innerT + r1H);
	L.extra.panel = irr::core::recti(innerL, r2T, innerL + exW, r2T + r2H);
	L.banish.panel = irr::core::recti(innerL + exW + colGap, r2T, innerR, r2T + r2H);
	L.grave.panel = irr::core::recti(innerL, r3T, innerR, innerB);

	irr::s32 hPad = std::max<irr::s32>(4, pxX(8));
	irr::s32 badgeH = std::max<irr::s32>(18, pxY(36));
	irr::s32 twoDigitW = hf ? static_cast<irr::s32>(hf->getDimension(L"99").Width) : pxX(32);
	irr::s32 badgeW = std::max<irr::s32>(pxX(38), twoDigitW + std::max<irr::s32>(6, pxX(14)));

	auto setupZone = [&](ZonePanelMetrics& m, int cols, int rows) {
		m.header = irr::core::recti(m.panel.UpperLeftCorner.X, m.panel.UpperLeftCorner.Y,
			m.panel.LowerRightCorner.X, m.panel.UpperLeftCorner.Y + hdrH);
		irr::s32 cy = (m.header.UpperLeftCorner.Y + m.header.LowerRightCorner.Y) / 2;
		m.countBadge = irr::core::recti(
			m.panel.LowerRightCorner.X - hPad - badgeW, cy - badgeH / 2,
			m.panel.LowerRightCorner.X - hPad, cy + badgeH / 2);
		m.cols = cols;
		m.rows = rows;
		m.cardW = cw;
		m.cardH = ch;
		irr::s32 fitGapX = (cols > 1) ? ((m.panel.getWidth() - pPadX * 2 - cols * cw) / (cols - 1)) : 0;
		m.gapX = std::max<irr::s32>(1, fitGapX);
		m.gapY = (rows > 1) ? cGapY : 0;
		irr::s32 gridW = cols * cw + (cols - 1) * m.gapX;
		irr::s32 gridH = rows * ch + (rows - 1) * m.gapY;
		irr::s32 bodyTop = m.header.LowerRightCorner.Y;
		irr::s32 bodyH = m.panel.LowerRightCorner.Y - bodyTop;
		m.gridX = m.panel.UpperLeftCorner.X + (m.panel.getWidth() - gridW) / 2;
		m.gridY = bodyTop + (bodyH - gridH) / 2;
	};

	setupZone(L.reveal, 8, 1);
	setupZone(L.extra, 3, 1);
	setupZone(L.banish, 5, 1);
	setupZone(L.grave, 8, 2);
	return L;
}

std::vector<ClientCard*> Game::GetZoneFaceupExtra(int player) const {
	std::vector<ClientCard*> res;
	if(player != 0 && player != 1)
		return res;
	for(ClientCard* card : dField.extra[player]) {
		if(card && (card->position & POS_FACEUP))
			res.push_back(card);
	}
	return res;
}

void Game::UpdateDuelCardInfoDock(bool wantDocked) {
	if(!wDuelCardInfo || !wInfos)
		return;
	auto* tab0 = wInfos->getTab(0);
	auto reparent = [](irr::gui::IGUIElement* child, irr::gui::IGUIElement* target) {
		if(!child || !target || child->getParent() == target)
			return;
		child->grab();
		target->addChild(child);
		child->drop();
	};
	irr::gui::IGUIElement* children[] = {
		stName, stInfo, stDataInfo, stSetName, stText, scrCardText, btnSetcodeDrawer
	};

	if(wantDocked != duel_cardinfo_docked) {
		float sx = std::max(1u, window_size.Width) / 2560.0f;
		float sy = std::max(1u, window_size.Height) / 1440.0f;
		float uiScale = std::min(xScale, yScale);
		if(wantDocked) {
			ZoneSummaryLayout L = GetZoneSummaryLayout();
			wDuelCardInfo->setRelativePosition(L.cardInfo);
			if(auto* root = wDuelCardInfo->getParent())
				root->sendToBack(wDuelCardInfo);
			for(auto* ch : children)
				reparent(ch, wDuelCardInfo);
			if(tab0)
				tab0->setText(L"信息面板");
			duel_cardinfo_docked = true;
			if(stName) {
				irr::s32 fontH = guiFont ? static_cast<irr::s32>(guiFont->getDimension(L"A").Height) : 16;
				irr::s32 cPadX = std::max<irr::s32>(8, static_cast<irr::s32>(14 * sx + 0.5f));
				irr::s32 cPadY = std::max<irr::s32>(7, static_cast<irr::s32>(12 * sy + 0.5f));
				irr::s32 nameH = std::max<irr::s32>(24, fontH + 12);
				stName->setRelativePosition(irr::core::recti(cPadX, cPadY, L.cardInfo.getWidth() - cPadX, cPadY + nameH));
			}
			if(showingcode)
				ShowCardInfo(showingcode, true);
		} else {
			for(auto* ch : children)
				reparent(ch, tab0);
			if(tab0)
				tab0->setText(dataManager.GetSysString(1270));
			if(btnSetcodeDrawer)
				btnSetcodeDrawer->setVisible(false);
			duel_cardinfo_docked = false;
			if(stName) {
				irr::core::recti infoBox = wInfos->getRelativePosition();
				irr::s32 infoPadX = std::max<irr::s32>(10, static_cast<irr::s32>(10 * uiScale + 0.5f));
				irr::s32 infoPadTop = std::max<irr::s32>(10, static_cast<irr::s32>(10 * uiScale + 0.5f));
				irr::s32 nameH = std::max<irr::s32>(26, static_cast<irr::s32>(26 * uiScale + 0.5f));
				stName->setRelativePosition(irr::core::recti(infoPadX, infoPadTop, infoBox.getWidth() - infoPadX, infoPadTop + nameH));
			}
			if(showingcode)
				ShowCardInfo(showingcode, true);
		}
	}

	bool showDocked = duel_cardinfo_docked && wInfos->isVisible() && !(wBigCard && wBigCard->isVisible());
	if(wDuelCardInfo->isVisible() != showDocked)
		wDuelCardInfo->setVisible(showDocked);
}

void Game::LayoutLeaveGameButton() {
	if(!btnLeaveGame)
		return;
	if(is_building) {
		irr::core::recti cardRc = wCardImg ? wCardImg->getRelativePosition() : ResizeCardImgWin(1, 1, 20, 18);
		irr::core::recti infoRc = wInfos ? wInfos->getRelativePosition() : Resize(1, 275, 301, 639);
		irr::core::recti deckRc = wDeckEdit ? wDeckEdit->getRelativePosition() : Resize(309, 5, 605, 130);
		irr::s32 gap = std::max<irr::s32>(6, deckRc.UpperLeftCorner.X - infoRc.LowerRightCorner.X);
		irr::s32 left = cardRc.LowerRightCorner.X + gap;
		irr::s32 right = infoRc.LowerRightCorner.X;
		if(right - left < std::max<irr::s32>(60, static_cast<irr::s32>(70 * xScale + 0.5f)))
			right = deckRc.UpperLeftCorner.X - std::max<irr::s32>(4, gap / 2);
		irr::s32 top = deckRc.UpperLeftCorner.Y;
		irr::s32 btnH = std::max<irr::s32>(36, static_cast<irr::s32>(60 * yScale + 0.5f));
		btnLeaveGame->setRelativePosition(irr::core::recti(left, top, right, top + btnH));
		btnLeaveGame->setOverrideFont(titleFont ? titleFont : guiFont);
		leave_btn_deck_mode = true;
	} else {
		ZoneSummaryLayout L = GetZoneSummaryLayout();
		float sx = std::max(1u, window_size.Width) / 2560.0f;
		float sy = std::max(1u, window_size.Height) / 1440.0f;
		auto pxX = [&](float v) -> irr::s32 { return static_cast<irr::s32>(v * sx + 0.5f); };
		auto pxY = [&](float v) -> irr::s32 { return static_cast<irr::s32>(v * sy + 0.5f); };
		irr::s32 ctrlL = L.ctrlFull.UpperLeftCorner.X;
		irr::s32 ctrlT = L.ctrlFull.UpperLeftCorner.Y;
		irr::s32 ctrlW = L.ctrlFull.getWidth();
		irr::s32 ctrlH = L.ctrlFull.getHeight();
		irr::s32 padX = std::max<irr::s32>(5, pxX(10));
		irr::s32 padY = std::max<irr::s32>(4, pxY(8));
		irr::s32 rowGap = std::max<irr::s32>(3, pxY(6));
		irr::s32 rowH = std::max<irr::s32>(14, (ctrlH - padY * 2 - rowGap) / 2);
		irr::s32 g2 = std::max<irr::s32>(4, pxX(8));
		irr::s32 w2 = (ctrlW - padX * 2 - g2) / 2;
		irr::core::recti topLeft(ctrlL + padX, ctrlT + padY, ctrlL + padX + w2, ctrlT + padY + rowH);
		btnLeaveGame->setRelativePosition(topLeft);
		btnLeaveGame->setOverrideFont(guiFont);
		leave_btn_deck_mode = false;
	}
}

void Game::LayoutMiniControlBar() {
	zone_layout_size = window_size;
	ZoneSummaryLayout L = GetZoneSummaryLayout();
	float sx = std::max(1u, window_size.Width) / 2560.0f;
	float sy = std::max(1u, window_size.Height) / 1440.0f;
	auto pxX = [&](float v) -> irr::s32 { return static_cast<irr::s32>(v * sx + 0.5f); };
	auto pxY = [&](float v) -> irr::s32 { return static_cast<irr::s32>(v * sy + 0.5f); };

	irr::s32 ctrlL = L.ctrlFull.UpperLeftCorner.X;
	irr::s32 ctrlT = L.ctrlFull.UpperLeftCorner.Y;
	irr::s32 ctrlR = L.ctrlFull.LowerRightCorner.X;
	irr::s32 ctrlW = L.ctrlFull.getWidth();
	irr::s32 ctrlH = L.ctrlFull.getHeight();
	irr::s32 padX = std::max<irr::s32>(5, pxX(10));
	irr::s32 padY = std::max<irr::s32>(4, pxY(8));
	irr::s32 rowGap = std::max<irr::s32>(3, pxY(6));
	irr::s32 rowH = std::max<irr::s32>(14, (ctrlH - padY * 2 - rowGap) / 2);

	irr::s32 r1T = ctrlT + padY;
	irr::s32 r1B = r1T + rowH;
	irr::s32 g2 = std::max<irr::s32>(4, pxX(8));
	irr::s32 w2 = (ctrlW - padX * 2 - g2) / 2;
	irr::core::recti topRight(ctrlL + padX + w2 + g2, r1T, ctrlR - padX, r1B);

	auto setBtn = [&](irr::gui::IGUIButton* btn, const irr::core::recti& rc, const wchar_t* text = nullptr, irr::gui::CGUITTFont* fontOverride = nullptr) {
		if(!btn)
			return;
		btn->setRelativePosition(rc);
		btn->setOverrideFont(fontOverride ? fontOverride : guiFont);
		if(text)
			btn->setText(text);
	};

	LayoutLeaveGameButton();
	setBtn(btnShuffle, topRight);
	irr::core::recti cancelRc = Resize(493, 315, 547, 339);
	if(wPhase && btnPhaseStatus && btnPhaseStatus->getRelativePosition().getWidth() > 0) {
		auto wp = wPhase->getRelativePosition();
		auto m1 = btnPhaseStatus->getRelativePosition();
		irr::s32 gap = std::max<irr::s32>(3, pxY(8));
		irr::s32 top = wp.UpperLeftCorner.Y + m1.LowerRightCorner.Y + gap;
		irr::s32 btnW = m1.getWidth();
		auto* cfFont = guiFont;
		if(cfFont) {
			irr::s32 wCancel = static_cast<irr::s32>(cfFont->getDimension(dataManager.GetSysString(1295)).Width);
			irr::s32 wFinish = static_cast<irr::s32>(cfFont->getDimension(dataManager.GetSysString(1296)).Width);
			irr::s32 textW = std::max<irr::s32>(wCancel, wFinish) + std::max<irr::s32>(10, pxX(18));
			btnW = std::max<irr::s32>(btnW, textW);
		}
		irr::s32 cx = wp.UpperLeftCorner.X + (m1.UpperLeftCorner.X + m1.LowerRightCorner.X) / 2;
		irr::s32 left = cx - btnW / 2;
		irr::s32 right = left + btnW;
		irr::s32 maxRight = static_cast<irr::s32>(553.0f * xScale + 0.5f);
		if(right > maxRight) {
			irr::s32 shift = right - maxRight;
			left -= shift;
			right -= shift;
		}
		irr::s32 minLeft = wInfos ? (wInfos->getRelativePosition().LowerRightCorner.X + std::max<irr::s32>(4, pxX(8))) : 0;
		if(left < minLeft) {
			right += (minLeft - left);
			left = minLeft;
		}
		cancelRc = irr::core::recti(left, top, right, top + m1.getHeight());
	}
	setBtn(btnCancelOrFinish, cancelRc, nullptr, guiFont);
	setBtn(btnSpectatorSwap, topRight);

	irr::s32 r2T = r1B + rowGap;
	irr::s32 r2B = r2T + rowH;
	irr::s32 r2L = ctrlL + padX;
	irr::s32 r2R = ctrlR - padX;
	irr::s32 r2Avail = std::max<irr::s32>(30, r2R - r2L - g2 * 2);
	irr::s32 wIgn = std::max<irr::s32>(10, static_cast<irr::s32>(r2Avail * 0.31f + 0.5f));
	irr::s32 wAvl = std::max<irr::s32>(10, static_cast<irr::s32>(r2Avail * 0.31f + 0.5f));
	setBtn(btnChainIgnore, irr::core::recti(r2L, r2T, r2L + wIgn, r2B), L"忽略");
	setBtn(btnChainWhenAvail, irr::core::recti(r2L + wIgn + g2, r2T, r2L + wIgn + g2 + wAvl, r2B), L"可用");
	setBtn(btnChainAlways, irr::core::recti(r2L + wIgn + wAvl + g2 * 2, r2T, r2R, r2B), L"全时点");

	if(wReplayControl) {
		wReplayControl->setRelativePosition(L.ctrlFull);
		wReplayControl->setDrawBorder(false);
		wReplayControl->setDrawBackground(false);
		irr::s32 rr1T = padY;
		irr::s32 rr1B = padY + rowH;
		irr::s32 rr2T = rr1B + rowGap;
		irr::s32 rr2B = ctrlH - padY;
		irr::s32 g3 = std::max<irr::s32>(3, pxX(6));
		irr::s32 wSwap = static_cast<irr::s32>((ctrlW - padX * 2 - g3 * 2) * 0.44f + 0.5f);
		irr::s32 wSide = std::max<irr::s32>(10, (ctrlW - padX * 2 - g3 * 2 - wSwap) / 2);
		irr::s32 rg2 = std::max<irr::s32>(4, pxX(8));
		irr::s32 rw2 = std::max<irr::s32>(10, (ctrlW - padX * 2 - rg2) / 2);
		setBtn(btnReplayStart, irr::core::recti(padX, rr1T, padX + wSide, rr1B));
		setBtn(btnReplayPause, irr::core::recti(padX, rr1T, padX + wSide, rr1B));
		setBtn(btnReplaySwap, irr::core::recti(padX + wSide + g3, rr1T, padX + wSide + g3 + wSwap, rr1B));
		setBtn(btnReplayExit, irr::core::recti(padX + wSide + g3 * 2 + wSwap, rr1T, ctrlW - padX, rr1B));
		setBtn(btnReplayUndo, irr::core::recti(padX, rr2T, padX + rw2, rr2B));
		setBtn(btnReplayStep, irr::core::recti(padX + rw2 + rg2, rr2T, ctrlW - padX, rr2B));
	}

	if(wDuelCardInfo) {
		wDuelCardInfo->setRelativePosition(L.cardInfo);
		if(duel_cardinfo_docked && stName) {
			irr::s32 fontH = guiFont ? static_cast<irr::s32>(guiFont->getDimension(L"A").Height) : 16;
			irr::s32 cPadX = std::max<irr::s32>(8, pxX(14));
			irr::s32 cPadY = std::max<irr::s32>(7, pxY(12));
			irr::s32 nameH = std::max<irr::s32>(24, fontH + 12);
			stName->setRelativePosition(irr::core::recti(cPadX, cPadY, L.cardInfo.getWidth() - cPadX, cPadY + nameH));
			if(showingcode)
				ShowCardInfo(showingcode, true);
		}
	}
}

void Game::ClearZonePendingHandSources() {
	zone_pending_hand_sources.clear();
}

void Game::CloseZoneRevealDrawer() {
	zone_reveal_drawer_open = false;
	zone_reveal_drawer_dragging = false;
	zone_reveal_drawer_hover = -1;
}

void Game::SyncZoneDrawerMutex() {
	if(setcode_drawer_open && !zone_last_setcode_open && zone_reveal_drawer_open)
		CloseZoneRevealDrawer();
	zone_last_setcode_open = setcode_drawer_open;
}

void Game::ToggleZoneRevealDrawer() {
	if(!dInfo.isStarted || is_building || dInfo.isReplay || dInfo.player_type == 7 || zone_revealed_cards.empty()) {
		CloseZoneRevealDrawer();
		return;
	}
	if(zone_reveal_drawer_open) {
		CloseZoneRevealDrawer();
		return;
	}
	if(setcode_drawer_open)
		CloseSetcodeDrawer();
	zone_last_setcode_open = false;
	zone_reveal_drawer_open = true;
	zone_reveal_drawer_dragging = false;
	zone_reveal_drawer_scroll = 0;
	zone_reveal_drawer_hover = -1;
}

void Game::ClearZoneRevealed() {
	zone_revealed_cards.clear();
	zone_pending_hand_sources.clear();
	zone_view_player = 1;
	CloseZoneRevealDrawer();
	zone_reveal_drawer_scroll = 0;
}

void Game::OnOpponentMoveToHand(const ClientCard* card, uint32_t code, uint32_t prevLoc, uint32_t prevPos) {
	if(!card || dInfo.isReplay || dInfo.player_type == 7)
		return;
	int curTurn = dInfo.turn;
	for(int i = static_cast<int>(zone_pending_hand_sources.size()) - 1; i >= 0; --i) {
		if(zone_pending_hand_sources[i].turn != curTurn || zone_pending_hand_sources[i].card == card)
			zone_pending_hand_sources.erase(zone_pending_hand_sources.begin() + i);
	}
	if(prevLoc & LOCATION_OVERLAY) {
		if(code != 0) {
			zone_revealed_cards.emplace_back(code, static_cast<uint8_t>(2), curTurn);
			zone_pending_hand_sources.emplace_back(card, code, static_cast<uint8_t>(2), curTurn, true);
		} else {
			zone_pending_hand_sources.emplace_back(card, 0u, static_cast<uint8_t>(2), curTurn, false);
		}
		return;
	}
	if(prevLoc == LOCATION_DECK || (prevLoc == LOCATION_EXTRA && !(prevPos & POS_FACEUP))) {
		zone_pending_hand_sources.emplace_back(card, 0u, static_cast<uint8_t>(0), curTurn, false);
		return;
	}
	bool isPublicRecover = (prevLoc == LOCATION_GRAVE)
		|| ((prevLoc == LOCATION_REMOVED || prevLoc == LOCATION_EXTRA || (prevLoc & LOCATION_ONFIELD))
			&& (prevPos & POS_FACEUP));
	if(isPublicRecover) {
		if(code != 0) {
			zone_revealed_cards.emplace_back(code, static_cast<uint8_t>(2), curTurn);
			zone_pending_hand_sources.emplace_back(card, code, static_cast<uint8_t>(2), curTurn, true);
		} else {
			zone_pending_hand_sources.emplace_back(card, 0u, static_cast<uint8_t>(2), curTurn, false);
		}
		return;
	}
	if(prevLoc == LOCATION_REMOVED && !(prevPos & POS_FACEUP)) {
		zone_pending_hand_sources.emplace_back(card, 0u, static_cast<uint8_t>(2), curTurn, false);
	}
}

void Game::OnOpponentConfirmHandCard(const ClientCard* card, uint32_t code, int controler, uint32_t location) {
	if(!card || code == 0 || controler != 1 || location != LOCATION_HAND)
		return;
	if(dInfo.isReplay || dInfo.player_type == 7)
		return;
	int curTurn = dInfo.turn;
	for(int i = static_cast<int>(zone_pending_hand_sources.size()) - 1; i >= 0; --i) {
		if(zone_pending_hand_sources[i].turn != curTurn)
			zone_pending_hand_sources.erase(zone_pending_hand_sources.begin() + i);
	}
	uint8_t tag = 1; // 默认：展示
	for(int i = static_cast<int>(zone_pending_hand_sources.size()) - 1; i >= 0; --i) {
		if(zone_pending_hand_sources[i].card == card) {
			bool skipDup = zone_pending_hand_sources[i].alreadyRecorded && (zone_pending_hand_sources[i].code == code);
			tag = zone_pending_hand_sources[i].tag;
			zone_pending_hand_sources.erase(zone_pending_hand_sources.begin() + i);
			if(skipDup)
				return;
			break;
		}
	}
	zone_revealed_cards.emplace_back(code, tag, curTurn);
}

void Game::ResetZoneSummary() {
	if(duel_cardinfo_docked)
		UpdateDuelCardInfoDock(false);
	if(!zone_summary_active)
		return;
	zone_summary_active = false;
	zone_hover_panel = -1;
	zone_hover_slot = -1;
	zone_hover_part = 0;
	zone_last_setcode_open = false;
	ClearZoneRevealed();
	ResetAttackEffects();
}

void Game::OpenZoneFullWindow(int player, int location) {
	if(!dInfo.isStarted || is_building)
		return;
	if(player != 0 && player != 1)
		return;
	if((dField.panel && dField.panel->isVisible())
		|| (wCardSelect && wCardSelect->isVisible())
		|| (wCardDisplay && wCardDisplay->isVisible()))
		return;
	bool isViewer = dInfo.isReplay || dInfo.player_type == 7;
	if(location == LOCATION_GRAVE && dField.cant_check_grave && !isViewer)
		return;
	if(!isViewer) {
		if(dInfo.curMsg != MSG_WAITING
			&& dInfo.curMsg != MSG_SELECT_BATTLECMD
			&& dInfo.curMsg != MSG_SELECT_IDLECMD
			&& dInfo.curMsg != MSG_SELECT_CHAIN)
			return;
	}
	std::vector<ClientCard*> cards;
	int sysId = 1004;
	if(location == LOCATION_GRAVE) {
		cards = dField.grave[player];
		sysId = 1004;
	} else if(location == LOCATION_REMOVED) {
		cards = dField.remove[player];
		sysId = 1005;
	} else if(location == LOCATION_EXTRA) {
		cards = GetZoneFaceupExtra(player);
		sysId = 1006;
	} else {
		return;
	}
	if(cards.empty())
		return;
	if(wCmdMenu && wCmdMenu->isVisible())
		dField.HideMenu();
	dField.command_controler = player;
	dField.command_location = location;
	dField.command_sequence = 0;
	dField.selectable_cards.assign(cards.rbegin(), cards.rend());
	wchar_t formatBuffer[128];
	if(location == LOCATION_EXTRA)
		myswprintf(formatBuffer, L"表侧额外(%zu)", cards.size());
	else
		myswprintf(formatBuffer, L"%ls(%zu)", dataManager.GetSysString(sysId), cards.size());
	wCardSelect->setText(formatBuffer);
	if(!isViewer)
		dField.list_command = COMMAND_LIST;
	dField.ShowSelectCard(true);
}

bool Game::HandleDuelCardInfoEvent(const irr::SEvent& event) {
	if(!dInfo.isStarted || is_building || !duel_cardinfo_docked)
		return false;
	if(!wDuelCardInfo || !wDuelCardInfo->isVisible() || (wBigCard && wBigCard->isVisible()))
		return false;

	// 拖动滚动条或点击箭头/轨道时，无论左下角停在哪个页签都实时刷新正文
	if(event.EventType == irr::EET_GUI_EVENT
		&& event.GUIEvent.EventType == irr::gui::EGET_SCROLL_BAR_CHANGED
		&& event.GUIEvent.Caller == scrCardText) {
		if(stText && showingtext) {
			const auto& tsize = stText->getRelativePosition();
			irr::u32 pos = static_cast<irr::u32>(std::max<irr::s32>(0, scrCardText->getPos()));
			SetStaticText(stText, static_cast<irr::u32>(std::max<irr::s32>(1, tsize.getWidth())), guiFont, showingtext, pos);
		}
		return true;
	}

	// 鼠标悬停在上方卡片信息框内任意位置时，直接滚轮翻页（2 行/格）
	if(event.EventType == irr::EET_MOUSE_INPUT_EVENT && event.MouseInput.Event == irr::EMIE_MOUSE_WHEEL) {
		irr::core::vector2di mousepos(event.MouseInput.X, event.MouseInput.Y);
		if(!wDuelCardInfo->getAbsolutePosition().isPointInside(mousepos))
			return false;
		auto hitVisible = [&](irr::gui::IGUIElement* el) {
			return el && el->isVisible() && el->getAbsolutePosition().isPointInside(mousepos);
		};
		if(hitVisible(dField.panel) || hitVisible(wCardSelect) || hitVisible(wCardDisplay)
			|| hitVisible(wCmdMenu) || hitVisible(wSurrender) || hitVisible(wOptions)
			|| hitVisible(wMessage) || hitVisible(wQuery) || hitVisible(wACMessage))
			return false;
		ScrollCardInfoText(event.MouseInput.Wheel);
		return true;
	}
	return false;
}

bool Game::HandleZoneSummaryEvent(const irr::SEvent& event) {
	if(!dInfo.isStarted || is_building) {
		ResetZoneSummary();
		return false;
	}
	if(wBigCard && wBigCard->isVisible())
		return false;
	SyncZoneDrawerMutex();
	bool isViewer = dInfo.isReplay || dInfo.player_type == 7;
	if(isViewer || zone_revealed_cards.empty())
		CloseZoneRevealDrawer();
	if(event.EventType != irr::EET_MOUSE_INPUT_EVENT)
		return false;

	auto ev = event.MouseInput.Event;
	if(ev != irr::EMIE_MOUSE_MOVED
		&& ev != irr::EMIE_LMOUSE_PRESSED_DOWN
		&& ev != irr::EMIE_LMOUSE_LEFT_UP
		&& ev != irr::EMIE_MMOUSE_LEFT_UP
		&& ev != irr::EMIE_RMOUSE_PRESSED_DOWN
		&& ev != irr::EMIE_RMOUSE_LEFT_UP
		&& ev != irr::EMIE_MOUSE_WHEEL)
		return false;

	irr::core::vector2di mousepos(event.MouseInput.X, event.MouseInput.Y);
	auto hitVisible = [&](irr::gui::IGUIElement* el) {
		return el && el->isVisible() && el->getAbsolutePosition().isPointInside(mousepos);
	};
	if(hitVisible(dField.panel) || hitVisible(wCardSelect) || hitVisible(wCardDisplay)
		|| hitVisible(wCmdMenu) || hitVisible(wSurrender) || hitVisible(wOptions)
		|| hitVisible(wMessage) || hitVisible(wQuery) || hitVisible(wACMessage)) {
		zone_hover_panel = -1;
		zone_hover_slot = -1;
		zone_hover_part = 0;
		zone_reveal_drawer_hover = -1;
		zone_reveal_drawer_dragging = false;
		return false;
	}

	auto previewCard = [&](uint32_t code, bool clicked) {
		if(!code)
			return;
		if(clicked) {
			soundManager.PlaySoundEffect(SOUND_BUTTON);
			ToggleCardInfoLock(static_cast<int>(code));
		} else {
			ShowCardInfo(static_cast<int>(code));
		}
	};

	ZoneSummaryLayout L = GetZoneSummaryLayout();

	// 已展示完整历史只读侧栏交互
	if(zone_reveal_drawer_open) {
		const auto& dr = L.revealDrawer;
		float sx = std::max(1u, window_size.Width) / 2560.0f;
		float sy = std::max(1u, window_size.Height) / 1440.0f;
		irr::s32 drHdrH = std::max<irr::s32>(26, static_cast<irr::s32>(52.0f * sy + 0.5f));
		irr::s32 drPad = std::max<irr::s32>(5, static_cast<irr::s32>(10.0f * sx + 0.5f));
		irr::s32 drRowH = std::max<irr::s32>(52, static_cast<irr::s32>(104.0f * sy + 0.5f));
		irr::s32 drRowGap = std::max<irr::s32>(4, static_cast<irr::s32>(8.0f * sy + 0.5f));
		irr::s32 drStep = drRowH + drRowGap;
		irr::s32 drSbW = std::max<irr::s32>(6, static_cast<irr::s32>(9.0f * sx + 0.5f));
		irr::s32 drCloseSz = std::max<irr::s32>(16, drHdrH - drPad * 2);
		irr::s32 drCy = dr.UpperLeftCorner.Y + drHdrH / 2;
		irr::core::recti drCloseRc(dr.LowerRightCorner.X - drPad - drCloseSz, drCy - drCloseSz / 2,
			dr.LowerRightCorner.X - drPad, drCy + drCloseSz / 2);
		irr::core::recti drListRc(dr.UpperLeftCorner.X + drPad, dr.UpperLeftCorner.Y + drHdrH + drPad / 2,
			dr.LowerRightCorner.X - drPad - drSbW - 4, dr.LowerRightCorner.Y - drPad);
		irr::core::recti drTrackRc(dr.LowerRightCorner.X - drPad - drSbW, drListRc.UpperLeftCorner.Y,
			dr.LowerRightCorner.X - drPad, drListRc.LowerRightCorner.Y);

		int drTotal = static_cast<int>(zone_revealed_cards.size());
		irr::s32 viewH = std::max<irr::s32>(1, drListRc.getHeight());
		irr::s32 contentH = (drTotal > 0) ? (drTotal * drRowH + (drTotal - 1) * drRowGap) : 0;
		irr::s32 maxScroll = std::max<irr::s32>(0, contentH - viewH);
		zone_reveal_drawer_scroll = std::max<irr::s32>(0, std::min<irr::s32>(maxScroll, zone_reveal_drawer_scroll));
		irr::s32 trackH = std::max<irr::s32>(1, drTrackRc.getHeight());
		irr::s32 thumbH = (maxScroll > 0) ? std::max<irr::s32>(20, trackH * viewH / std::max<irr::s32>(1, contentH)) : trackH;
		irr::s32 travel = std::max<irr::s32>(0, trackH - thumbH);
		irr::s32 thumbY = drTrackRc.UpperLeftCorner.Y + ((maxScroll > 0 && travel > 0)
			? static_cast<irr::s32>(static_cast<long long>(travel) * zone_reveal_drawer_scroll / maxScroll) : 0);
		irr::core::recti drThumbRc(drTrackRc.UpperLeftCorner.X, thumbY, drTrackRc.LowerRightCorner.X, thumbY + thumbH);

		if(zone_reveal_drawer_dragging) {
			if(ev == irr::EMIE_LMOUSE_LEFT_UP || !event.MouseInput.isLeftPressed()) {
				zone_reveal_drawer_dragging = false;
				return true;
			}
			if(ev == irr::EMIE_MOUSE_MOVED && maxScroll > 0 && travel > 0) {
				irr::s32 relY = mousepos.Y - zone_reveal_drawer_drag_offset - drTrackRc.UpperLeftCorner.Y;
				relY = std::max<irr::s32>(0, std::min<irr::s32>(travel, relY));
				zone_reveal_drawer_scroll = static_cast<irr::s32>(static_cast<long long>(relY) * maxScroll / travel);
			}
			return true;
		}
		if(dr.isPointInside(mousepos)) {
			if(stTip && stTip->isVisible())
				stTip->setVisible(false);
			zone_hover_panel = -1;
			zone_hover_slot = -1;
			zone_hover_part = 0;
			zone_reveal_drawer_hover = -1;
			if(ev == irr::EMIE_MOUSE_WHEEL && event.MouseInput.Wheel != 0.0f && maxScroll > 0) {
				irr::s32 wheelStep = std::max<irr::s32>(24, drStep * 3 / 5);
				irr::s32 delta = (event.MouseInput.Wheel > 0.0f) ? -wheelStep : wheelStep;
				zone_reveal_drawer_scroll = std::max<irr::s32>(0, std::min<irr::s32>(maxScroll, zone_reveal_drawer_scroll + delta));
				return true;
			}
			if(drCloseRc.isPointInside(mousepos)) {
				zone_reveal_drawer_hover = -2;
				if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN) {
					soundManager.PlaySoundEffect(SOUND_BUTTON);
					CloseZoneRevealDrawer();
				}
				return true;
			}
			if(maxScroll > 0 && drTrackRc.isPointInside(mousepos)) {
				if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN) {
					if(drThumbRc.isPointInside(mousepos)) {
						zone_reveal_drawer_drag_offset = mousepos.Y - drThumbRc.UpperLeftCorner.Y;
					} else if(travel > 0) {
						zone_reveal_drawer_drag_offset = thumbH / 2;
						irr::s32 relY = mousepos.Y - zone_reveal_drawer_drag_offset - drTrackRc.UpperLeftCorner.Y;
						relY = std::max<irr::s32>(0, std::min<irr::s32>(travel, relY));
						zone_reveal_drawer_scroll = static_cast<irr::s32>(static_cast<long long>(relY) * maxScroll / travel);
					}
					zone_reveal_drawer_dragging = true;
				}
				return true;
			}
			if(drListRc.isPointInside(mousepos)) {
				irr::s32 localY = mousepos.Y - drListRc.UpperLeftCorner.Y + zone_reveal_drawer_scroll;
				int row = (localY >= 0) ? (localY / drStep) : -1;
				if(row >= 0 && row < drTotal && (localY % drStep) < drRowH) {
					const auto& item = zone_revealed_cards[drTotal - 1 - row];
					zone_reveal_drawer_hover = row;
					if(ev == irr::EMIE_MOUSE_MOVED)
						previewCard(item.code, false);
					else if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN)
						previewCard(item.code, true);
				}
			}
			return true;
		}
		if(ev == irr::EMIE_MOUSE_MOVED)
			zone_reveal_drawer_hover = -1;
	}

	auto isOrChildOf = [](irr::gui::IGUIElement* el, irr::gui::IGUIElement* root) {
		for(auto* p = el; p; p = p->getParent()) {
			if(p == root)
				return true;
		}
		return false;
	};

	// 拦截上方卡片信息框空白处的点击穿透（放行滚动条与「系列」按钮以及悬停提示）
	if(duel_cardinfo_docked && wDuelCardInfo && wDuelCardInfo->isVisible()
		&& L.cardInfo.isPointInside(mousepos)) {
		if(ev == irr::EMIE_MOUSE_MOVED) {
			zone_hover_panel = -1;
			zone_hover_slot = -1;
			zone_hover_part = 0;
			return false;
		}
		auto* focused = env ? env->getFocus() : nullptr;
		if(isOrChildOf(focused, scrCardText) || isOrChildOf(focused, btnSetcodeDrawer)
			|| hitVisible(scrCardText) || hitVisible(btnSetcodeDrawer))
			return false;
		return true;
	}

	if(!wInfos || !wInfos->isVisible() || wInfos->getActiveTab() != 0) {
		if(ev == irr::EMIE_MOUSE_MOVED) {
			zone_hover_panel = -1;
			zone_hover_slot = -1;
			zone_hover_part = 0;
		}
		return false;
	}

	// 页签栏右侧：全局 [我方 | 对手] 切换胶囊
	if(L.globalToggleMe.isPointInside(mousepos)) {
		zone_hover_panel = 4;
		zone_hover_slot = -1;
		zone_hover_part = 2;
		if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN && zone_view_player != 0) {
			zone_view_player = 0;
			soundManager.PlaySoundEffect(SOUND_BUTTON);
		}
		return true;
	}
	if(L.globalToggleOpp.isPointInside(mousepos)) {
		zone_hover_panel = 4;
		zone_hover_slot = -1;
		zone_hover_part = 3;
		if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN && zone_view_player != 1) {
			zone_view_player = 1;
			soundManager.PlaySoundEffect(SOUND_BUTTON);
		}
		return true;
	}

	// 第 1 行：已展示（回放/观战中不启用；纯只读历史）
	if(L.reveal.panel.isPointInside(mousepos)) {
		if(ev == irr::EMIE_MOUSE_WHEEL) {
			ScrollCardInfoText(event.MouseInput.Wheel);
			return true;
		}
		if(stTip && stTip->isVisible())
			stTip->setVisible(false);
		zone_hover_panel = 0;
		zone_hover_slot = -1;
		zone_hover_part = 0;
		if(isViewer) {
			if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN && cardinfo_locked)
				UnlockCardInfo(false);
			return true;
		}

		int total = static_cast<int>(zone_revealed_cards.size());
		if(total > 0 && L.reveal.countBadge.isPointInside(mousepos)) {
			zone_hover_part = 4;
			if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN) {
				soundManager.PlaySoundEffect(SOUND_BUTTON);
				ToggleZoneRevealDrawer();
			}
			return true;
		}
		int maxSlots = L.reveal.cols * L.reveal.rows;
		bool hasOverflow = total > maxSlots;
		int shown = hasOverflow ? (maxSlots - 1) : total;
		int slotCount = hasOverflow ? maxSlots : shown;
		bool hitSlot = false;
		for(int i = slotCount - 1; i >= 0; --i) {
			if(!L.reveal.GetSlotRect(i).isPointInside(mousepos))
				continue;
			hitSlot = true;
			if(hasOverflow && i == maxSlots - 1) {
				zone_hover_slot = i;
				zone_hover_part = 1;
				if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN) {
					soundManager.PlaySoundEffect(SOUND_BUTTON);
					ToggleZoneRevealDrawer();
				}
			} else {
				const auto& item = zone_revealed_cards[total - 1 - i];
				if(item.code) {
					zone_hover_slot = i;
					zone_hover_part = 1;
					if(ev == irr::EMIE_MOUSE_MOVED)
						previewCard(item.code, false);
					else if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN)
						previewCard(item.code, true);
				}
			}
			break;
		}
		if(!hitSlot && ev == irr::EMIE_LMOUSE_PRESSED_DOWN && cardinfo_locked)
			UnlockCardInfo(false);
		return true;
	}

	// 第 2、3 行：表侧额外(3) / 除外(5) / 墓地(8×2)
	auto handlePile = [&](int panelIdx, const ZonePanelMetrics& m, int location) -> bool {
		if(!m.panel.isPointInside(mousepos))
			return false;
		if(ev == irr::EMIE_MOUSE_WHEEL) {
			ScrollCardInfoText(event.MouseInput.Wheel);
			return true;
		}
		if(stTip && stTip->isVisible())
			stTip->setVisible(false);
		zone_hover_panel = panelIdx;
		zone_hover_slot = -1;
		zone_hover_part = 0;

		if(m.countBadge.isPointInside(mousepos)) {
			zone_hover_part = 4;
			if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN) {
				soundManager.PlaySoundEffect(SOUND_BUTTON);
				OpenZoneFullWindow(zone_view_player, location);
			}
			return true;
		}
		if(location == LOCATION_GRAVE && dField.cant_check_grave && !isViewer) {
			if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN && cardinfo_locked)
				UnlockCardInfo(false);
			return true;
		}

		std::vector<ClientCard*> faceupExtra;
		const std::vector<ClientCard*>* vecPtr = nullptr;
		if(location == LOCATION_GRAVE)
			vecPtr = &dField.grave[zone_view_player];
		else if(location == LOCATION_REMOVED)
			vecPtr = &dField.remove[zone_view_player];
		else {
			faceupExtra = GetZoneFaceupExtra(zone_view_player);
			vecPtr = &faceupExtra;
		}
		const auto& vec = *vecPtr;
		int total = static_cast<int>(vec.size());
		int maxSlots = m.cols * m.rows;
		bool hasOverflow = total > maxSlots;
		int shown = hasOverflow ? (maxSlots - 1) : total;
		int slotCount = hasOverflow ? maxSlots : shown;
		bool hitSlot = false;
		for(int i = slotCount - 1; i >= 0; --i) {
			if(!m.GetSlotRect(i).isPointInside(mousepos))
				continue;
			hitSlot = true;
			if(hasOverflow && i == maxSlots - 1) {
				zone_hover_slot = i;
				zone_hover_part = 1;
				if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN) {
					soundManager.PlaySoundEffect(SOUND_BUTTON);
					OpenZoneFullWindow(zone_view_player, location);
				}
			} else {
				ClientCard* card = vec[total - 1 - i];
				bool isFd = card && (card->position & POS_FACEDOWN) != 0;
				bool hidden = !card || card->code == 0 || (isFd && zone_view_player == 1 && !dInfo.isReplay);
				if(!hidden) {
					zone_hover_slot = i;
					zone_hover_part = 1;
					if(ev == irr::EMIE_MOUSE_MOVED)
						previewCard(card->code, false);
					else if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN)
						previewCard(card->code, true);
				} else if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN && cardinfo_locked) {
					UnlockCardInfo(false);
				}
			}
			break;
		}
		if(!hitSlot && ev == irr::EMIE_LMOUSE_PRESSED_DOWN && cardinfo_locked)
			UnlockCardInfo(false);
		return true;
	};

	if(handlePile(1, L.extra, LOCATION_EXTRA))
		return true;
	if(handlePile(2, L.banish, LOCATION_REMOVED))
		return true;
	if(handlePile(3, L.grave, LOCATION_GRAVE))
		return true;

	if(ev == irr::EMIE_MOUSE_MOVED) {
		zone_hover_panel = -1;
		zone_hover_slot = -1;
		zone_hover_part = 0;
	}
	return false;
}

void Game::ResetCardGridState(int which, bool clearPosition) {
	if(which < 0 || which > 1)
		return;
	auto& st = card_grid[which];
	const auto& cards = (which == 0) ? dField.selectable_cards : dField.display_cards;
	if(st.hoverOrigIndex >= 0 && st.hoverOrigIndex < static_cast<int>(cards.size())) {
		if(cards[st.hoverOrigIndex])
			dField.SetShowMark(cards[st.hoverOrigIndex], false);
	}
	st.scrollY = 0;
	st.hoverItem = -1;
	st.hoverOrigIndex = -1;
	st.pendingUnselectOrigIndex = -1;
	st.lastClickOrigIndex = -1;
	st.lastClickTimeMs = 0;
	st.lastClickWasDeselect = false;
	st.draggingSb = false;
	st.dragSbOffset = 0;
	st.draggingWin = false;
	if(clearPosition)
		st.userMoved = false;
}

Game::CardGridLayout Game::BuildCardGridLayout(int which) const {
	CardGridLayout L;
	L.isSelect = (which == 0);
	irr::gui::IGUIWindow* window = L.isSelect ? wCardSelect : wCardDisplay;
	const auto& cards = L.isSelect ? dField.selectable_cards : dField.display_cards;

	auto isCardOpp = [](const ClientCard* pcard) -> bool {
		if(!pcard)
			return false;
		if(pcard->location == LOCATION_OVERLAY && pcard->overlayTarget)
			return pcard->overlayTarget->controler != 0;
		return pcard->controler != 0;
	};

	const bool preserveOrder = L.isSelect && (dInfo.curMsg == MSG_SORT_CARD || dField.select_continuous);
	for(auto* c : cards) {
		if(isCardOpp(c))
			++L.oppCount;
		else
			++L.meCount;
	}
	L.splitBySide = (!preserveOrder && L.meCount > 0 && L.oppCount > 0);
	if(L.isSelect && dField.select_continuous) {
		L.singleSide = -1;
	} else if(L.splitBySide) {
		L.singleSide = -1;
	} else if(L.meCount > 0 && L.oppCount == 0) {
		L.singleSide = 0;
	} else if(L.oppCount > 0 && L.meCount == 0) {
		L.singleSide = 1;
	} else {
		L.singleSide = -1;
	}

	const float uiScale = std::min(xScale, yScale);
	irr::s32 fieldLeft = static_cast<irr::s32>(306.0f * xScale + 0.5f);
	if(dInfo.isStarted && !is_building) {
		const ZoneSummaryLayout zL = GetZoneSummaryLayout();
		const irr::s32 cardInfoGap = std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * uiScale + 0.5f));
		fieldLeft = std::max<irr::s32>(fieldLeft, zL.cardInfo.LowerRightCorner.X + cardInfoGap);
	}
	const irr::s32 fieldRight = static_cast<irr::s32>(window_size.Width) - std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * xScale + 0.5f));
	const irr::s32 fieldTop = static_cast<irr::s32>(56.0f * yScale + 0.5f);
	const irr::s32 fieldBot = static_cast<irr::s32>(window_size.Height) - std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * yScale + 0.5f));
	const irr::s32 availW = std::max<irr::s32>(320, fieldRight - fieldLeft);
	const irr::s32 availH = std::max<irr::s32>(240, fieldBot - fieldTop);

	auto* hdrFont = titleFont ? titleFont : guiFont;
	auto* miniFont = zoneMiniFont ? zoneMiniFont : guiFont;
	auto* tagFont = miniFont;
	const irr::s32 hdrTxtH = hdrFont ? static_cast<irr::s32>(hdrFont->getDimension(L"墓地").Height) : static_cast<irr::s32>(16.0f * uiScale + 0.5f);
	const irr::s32 tagTxtH = tagFont ? static_cast<irr::s32>(tagFont->getDimension(L"墓地[18]").Height) : static_cast<irr::s32>(12.0f * uiScale + 0.5f);

	L.padX = std::max<irr::s32>(10, static_cast<irr::s32>(14.0f * uiScale + 0.5f));
	L.padY = std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * uiScale + 0.5f));
	L.gapX = std::max<irr::s32>(6, static_cast<irr::s32>(8.0f * uiScale + 0.5f));
	L.gapY = std::max<irr::s32>(6, static_cast<irr::s32>(9.0f * uiScale + 0.5f));
	L.sbW = std::max<irr::s32>(6, static_cast<irr::s32>(7.0f * uiScale + 0.5f));
	const irr::s32 sbGap = std::max<irr::s32>(6, static_cast<irr::s32>(8.0f * uiScale + 0.5f));
	L.panelRad = std::min<irr::s32>(12, std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * uiScale + 0.5f)));
	L.headerH = std::max<irr::s32>(static_cast<irr::s32>(36.0f * uiScale + 0.5f), hdrTxtH + L.padY + 6);
	L.footerH = std::max<irr::s32>(static_cast<irr::s32>(38.0f * uiScale + 0.5f), hdrTxtH + L.padY + 10);
	L.labelH = std::max<irr::s32>(static_cast<irr::s32>(17.0f * uiScale + 0.5f), tagTxtH + 4);
	const irr::s32 labelGap = std::max<irr::s32>(2, static_cast<irr::s32>(3.0f * uiScale + 0.5f));
	const irr::s32 secHdrH = std::max<irr::s32>(static_cast<irr::s32>(24.0f * uiScale + 0.5f), hdrTxtH + 8);
	const irr::s32 secGap = std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * uiScale + 0.5f));
	const irr::s32 secBodyGap = std::max<irr::s32>(4, L.gapY / 2);
	const irr::s32 glowPad = 4;

	constexpr int MAX_COLS = 8;
	constexpr int MAX_VISIBLE_ROWS = 3;
	const int totalCards = static_cast<int>(cards.size());
	const int maxSecCards = L.splitBySide ? std::max<int>(L.meCount, L.oppCount) : totalCards;
	L.cols = std::max<int>(1, std::min<int>(MAX_COLS, maxSecCards));

	const int meRows = L.splitBySide ? ((L.meCount + L.cols - 1) / L.cols) : 0;
	const int oppRows = L.splitBySide ? ((L.oppCount + L.cols - 1) / L.cols) : 0;
	const int totalRows = L.splitBySide ? (meRows + oppRows) : std::max<int>(1, (totalCards + L.cols - 1) / L.cols);

	const irr::s32 sbReserve = L.sbW + sbGap;
	const irr::s32 maxWFromWidth = (availW - L.padX * 2 - sbReserve - L.gapX * (MAX_COLS - 1)) / MAX_COLS;
	const irr::s32 maxViewH = std::max<irr::s32>(120, availH - L.headerH - L.footerH - L.padY * 2 + glowPad * 2);
	const irr::s32 extraSecH = L.splitBySide ? (secHdrH * 2 + secGap + secBodyGap * 2) : 0;
	// 单卡宽高严格固定，不随选项数量、行数或敌我分栏波动
	const irr::s32 maxCellH = std::max<irr::s32>(64, (maxViewH - glowPad * 2 - L.gapY * (MAX_VISIBLE_ROWS - 1)) / MAX_VISIBLE_ROWS);
	const irr::s32 maxCardHFromHeight = std::max<irr::s32>(48, maxCellH - L.labelH - labelGap);
	const irr::s32 maxWFromHeight = static_cast<irr::s32>(maxCardHFromHeight * static_cast<float>(CARD_IMG_WIDTH) / CARD_IMG_HEIGHT);

	L.cardW = std::max<irr::s32>(44, std::min<irr::s32>(maxWFromWidth, maxWFromHeight));
	L.cardH = static_cast<irr::s32>(L.cardW * static_cast<float>(CARD_IMG_HEIGHT) / CARD_IMG_WIDTH + 0.5f);
	const irr::s32 cellH = L.labelH + labelGap + L.cardH;

	const irr::s32 gridW = L.cols * L.cardW + std::max<irr::s32>(0, L.cols - 1) * L.gapX;
	irr::s32 contentH = 0;
	if(!L.splitBySide) {
		contentH = glowPad * 2 + totalRows * cellH + std::max<irr::s32>(0, totalRows - 1) * L.gapY;
	} else {
		contentH = glowPad * 2 + secHdrH + secBodyGap + meRows * cellH + std::max<irr::s32>(0, meRows - 1) * L.gapY
			+ secGap + secHdrH + secBodyGap + oppRows * cellH + std::max<irr::s32>(0, oppRows - 1) * L.gapY;
	}
	L.contentH = contentH;

	const irr::s32 visibleRowsCap = std::min<irr::s32>(maxViewH,
		glowPad * 2 + MAX_VISIBLE_ROWS * cellH + (MAX_VISIBLE_ROWS - 1) * L.gapY + extraSecH);
	const bool needScroll = (contentH > visibleRowsCap);
	const irr::s32 viewH = needScroll ? visibleRowsCap : std::max<irr::s32>(cellH + glowPad * 2, contentH);
	L.maxScroll = needScroll ? std::max<irr::s32>(0, contentH - viewH) : 0;

	irr::s32 titleMinW = static_cast<irr::s32>(360.0f * uiScale + 0.5f);
	if(window && hdrFont) {
		const wchar_t* title = window->getText();
		if(title && title[0]) {
			irr::s32 tw = static_cast<irr::s32>(hdrFont->getDimension(title).Width);
			irr::s32 chromeW = static_cast<irr::s32>(210.0f * uiScale + 0.5f);
			titleMinW = std::max<irr::s32>(titleMinW, tw + chromeW);
		}
	}
	const irr::s32 viewPadX = std::max<irr::s32>(4, L.padX - glowPad);
	const irr::s32 viewPadY = std::max<irr::s32>(2, L.padY - glowPad);
	constexpr int MIN_WIN_COLS = 4;
	const irr::s32 minGridW = MIN_WIN_COLS * L.cardW + (MIN_WIN_COLS - 1) * L.gapX;
	const irr::s32 effectiveGridW = std::max<irr::s32>(gridW, minGridW);
	const irr::s32 rawW = std::max<irr::s32>(titleMinW, effectiveGridW + glowPad * 2 + viewPadX * 2 + (needScroll ? sbReserve : 0));
	L.winW = std::min<irr::s32>(availW, rawW);
	L.winH = std::min<irr::s32>(availH, L.headerH + viewPadY + viewH + viewPadY + L.footerH);

	if(window) {
		L.winRect = window->getAbsolutePosition();
		if(L.winRect.getWidth() <= 0 || L.winRect.getHeight() <= 0)
			L.winRect = irr::core::recti(0, 0, L.winW, L.winH);
	} else {
		L.winRect = irr::core::recti(0, 0, L.winW, L.winH);
	}

	const irr::s32 wx = L.winRect.UpperLeftCorner.X;
	const irr::s32 wy = L.winRect.UpperLeftCorner.Y;
	const irr::s32 curW = L.winRect.getWidth();
	const irr::s32 curH = L.winRect.getHeight();

	L.headerRect = irr::core::recti(wx, wy, wx + curW, wy + L.headerH);
	const irr::s32 hdrAccentH = std::max<irr::s32>(2, static_cast<irr::s32>(2.5f * uiScale + 0.5f));
	const irr::s32 closeSz = std::max<irr::s32>(18, L.headerH - L.padY * 2 + 2);
	const irr::s32 hCy = (wy + hdrAccentH + 1 + wy + L.headerH) / 2;
	L.closeBtnRect = irr::core::recti(wx + curW - L.padX - closeSz, hCy - closeSz / 2,
		wx + curW - L.padX, hCy + closeSz / 2);

	const irr::s32 viewTop = wy + L.headerH + viewPadY;
	const irr::s32 viewBot = std::max<irr::s32>(viewTop + 1, wy + curH - L.footerH - viewPadY);
	const irr::s32 viewLeft = wx + viewPadX;
	const irr::s32 viewRight = wx + curW - viewPadX - (needScroll ? sbReserve : 0);
	L.viewRect = irr::core::recti(viewLeft, viewTop, std::max<irr::s32>(viewLeft + 1, viewRight), viewBot);

	if(needScroll) {
		L.sbTrackRect = irr::core::recti(wx + curW - L.padX - L.sbW, viewTop + glowPad, wx + curW - L.padX, std::max<irr::s32>(viewTop + glowPad + 1, viewBot - glowPad));
		const irr::s32 actualViewH = std::max<irr::s32>(1, L.viewRect.getHeight());
		const irr::s32 actualMaxScroll = std::max<irr::s32>(0, L.contentH - actualViewH);
		L.maxScroll = actualMaxScroll;
		const irr::s32 clampedScroll = std::max<irr::s32>(0, std::min<irr::s32>(actualMaxScroll, card_grid[which].scrollY));
		const irr::s32 trackH = std::max<irr::s32>(1, L.sbTrackRect.getHeight());
		const irr::s32 thumbH = std::max<irr::s32>(24, trackH * actualViewH / std::max<irr::s32>(1, L.contentH));
		const irr::s32 travel = std::max<irr::s32>(0, trackH - thumbH);
		const irr::s32 thumbY = L.sbTrackRect.UpperLeftCorner.Y + ((actualMaxScroll > 0 && travel > 0)
			? static_cast<irr::s32>(static_cast<long long>(travel) * clampedScroll / actualMaxScroll) : 0);
		L.sbThumbRect = irr::core::recti(L.sbTrackRect.UpperLeftCorner.X, thumbY, L.sbTrackRect.LowerRightCorner.X, thumbY + thumbH);
	}

	L.footerRect = irr::core::recti(wx, wy + curH - L.footerH, wx + curW, wy + curH);
	const irr::s32 okW = std::max<irr::s32>(static_cast<irr::s32>(96.0f * uiScale + 0.5f), static_cast<irr::s32>(108.0f * uiScale + 0.5f));
	const irr::s32 okH = std::max<irr::s32>(24, L.footerH - L.padY - 2);
	const irr::s32 fCx = wx + curW / 2;
	const irr::s32 fCy = L.footerRect.UpperLeftCorner.Y + L.footerH / 2;
	L.okBtnRect = irr::core::recti(fCx - okW / 2, fCy - okH / 2, fCx + okW / 2, fCy + okH / 2);

	const irr::s32 viewW = std::max<irr::s32>(1, L.viewRect.getWidth());
	const irr::s32 gridOffsetX = std::max<irr::s32>(glowPad, (viewW - gridW) / 2);

	L.items.reserve(cards.size());
	if(!L.splitBySide) {
		for(int i = 0; i < totalCards; ++i) {
			const int r = i / L.cols;
			const int c = i % L.cols;
			const irr::s32 x = gridOffsetX + c * (L.cardW + L.gapX);
			const irr::s32 y = glowPad + r * (cellH + L.gapY);
			CardGridItem item;
			item.origIndex = i;
			item.section = isCardOpp(cards[i]) ? 1 : 0;
			item.labelRect = irr::core::recti(x, y, x + L.cardW, y + L.labelH);
			item.cardRect = irr::core::recti(x, y + L.labelH + labelGap, x + L.cardW, y + cellH);
			item.cellRect = irr::core::recti(x, y, x + L.cardW, y + cellH);
			L.items.push_back(item);
		}
	} else {
		irr::s32 curY = glowPad;
		auto appendSection = [&](bool wantOpp) {
			CardGridSection sec;
			sec.isOpp = wantOpp;
			sec.count = wantOpp ? L.oppCount : L.meCount;
			sec.headerRect = irr::core::recti(gridOffsetX, curY, gridOffsetX + std::max<irr::s32>(gridW, viewW - gridOffsetX * 2), curY + secHdrH);
			L.sections.push_back(sec);
			curY += secHdrH + secBodyGap;
			int idxInSec = 0;
			for(int i = 0; i < totalCards; ++i) {
				if(isCardOpp(cards[i]) != wantOpp)
					continue;
				const int r = idxInSec / L.cols;
				const int c = idxInSec % L.cols;
				const irr::s32 x = gridOffsetX + c * (L.cardW + L.gapX);
				const irr::s32 y = curY + r * (cellH + L.gapY);
				CardGridItem item;
				item.origIndex = i;
				item.section = wantOpp ? 1 : 0;
				item.labelRect = irr::core::recti(x, y, x + L.cardW, y + L.labelH);
				item.cardRect = irr::core::recti(x, y + L.labelH + labelGap, x + L.cardW, y + cellH);
				item.cellRect = irr::core::recti(x, y, x + L.cardW, y + cellH);
				L.items.push_back(item);
				++idxInSec;
			}
			const int rows = (idxInSec + L.cols - 1) / L.cols;
			curY += rows * cellH + std::max<irr::s32>(0, rows - 1) * L.gapY;
		};
		appendSection(false);
		curY += secGap;
		appendSection(true);
	}
	return L;
}

bool Game::HandleCardGridEvent(const irr::SEvent& event) {
	if(!gameConf.modern_ui || !dInfo.isStarted || is_building)
		return false;
	if(wBigCard && wBigCard->isVisible())
		return false;
	if(event.EventType != irr::EET_MOUSE_INPUT_EVENT)
		return false;

	const auto ev = event.MouseInput.Event;
	if(ev != irr::EMIE_MOUSE_MOVED
		&& ev != irr::EMIE_LMOUSE_PRESSED_DOWN
		&& ev != irr::EMIE_LMOUSE_DOUBLE_CLICK
		&& ev != irr::EMIE_LMOUSE_TRIPLE_CLICK
		&& ev != irr::EMIE_LMOUSE_LEFT_UP
		&& ev != irr::EMIE_MMOUSE_LEFT_UP
		&& ev != irr::EMIE_RMOUSE_PRESSED_DOWN
		&& ev != irr::EMIE_RMOUSE_LEFT_UP
		&& ev != irr::EMIE_MOUSE_WHEEL)
		return false;

	const bool selVis = (wCardSelect && wCardSelect->isVisible());
	const bool dispVis = (wCardDisplay && wCardDisplay->isVisible());
	if(!selVis && !dispVis)
		return false;

	const irr::core::vector2di mousepos(event.MouseInput.X, event.MouseInput.Y);

	// 若有更高优先级的模态弹窗覆盖当前鼠标位置，则不拦截事件
	irr::gui::IGUIElement* modals[] = {
		wSurrender, wOptions, wQuery, wMessage, wACMessage, wCmdMenu
	};
	bool anyDragging = card_grid[0].draggingSb || card_grid[0].draggingWin
		|| card_grid[1].draggingSb || card_grid[1].draggingWin;
	if(!anyDragging) {
		for(auto* m : modals) {
			if(m && m->isVisible() && m->getAbsolutePosition().isPointInside(mousepos))
				return false;
		}
	}

	// 决定处理顺序：先处理正在拖拽的弹窗，否则按打开顺序从顶到底
	int order[2] = { -1, -1 };
	int orderCount = 0;
	if(selVis && dispVis) {
		if(card_grid[1].openSeq >= card_grid[0].openSeq) {
			order[0] = 1; order[1] = 0;
		} else {
			order[0] = 0; order[1] = 1;
		}
		orderCount = 2;
	} else if(selVis) {
		order[0] = 0; orderCount = 1;
	} else {
		order[0] = 1; orderCount = 1;
	}

	auto isWindowFading = [&](irr::gui::IGUIWindow* win) -> bool {
		for(const auto& fu : fadingList) {
			if(fu.guiFading == win && fu.fadingFrame > 0)
				return true;
		}
		return false;
	};

	auto clearHover = [&](int which) {
		auto& st = card_grid[which];
		const auto& cards = (which == 0) ? dField.selectable_cards : dField.display_cards;
		if(st.hoverOrigIndex >= 0 && st.hoverOrigIndex < static_cast<int>(cards.size())) {
			if(cards[st.hoverOrigIndex])
				dField.SetShowMark(cards[st.hoverOrigIndex], false);
		}
		st.hoverItem = -1;
		st.hoverOrigIndex = -1;
	};

	// 处理进行中的滚动条/标题栏拖拽
	for(int k = 0; k < orderCount; ++k) {
		const int which = order[k];
		auto& st = card_grid[which];
		irr::gui::IGUIWindow* win = (which == 0) ? wCardSelect : wCardDisplay;
		if(st.draggingSb) {
			if(ev == irr::EMIE_LMOUSE_LEFT_UP || !event.MouseInput.isLeftPressed()) {
				st.draggingSb = false;
				return true;
			}
			if(ev == irr::EMIE_MOUSE_MOVED) {
				CardGridLayout L = BuildCardGridLayout(which);
				const irr::s32 trackH = std::max<irr::s32>(1, L.sbTrackRect.getHeight());
				const irr::s32 thumbH = std::max<irr::s32>(24, L.sbThumbRect.getHeight());
				const irr::s32 travel = std::max<irr::s32>(0, trackH - thumbH);
				if(L.maxScroll > 0 && travel > 0) {
					irr::s32 relY = mousepos.Y - st.dragSbOffset - L.sbTrackRect.UpperLeftCorner.Y;
					relY = std::max<irr::s32>(0, std::min<irr::s32>(travel, relY));
					st.scrollY = static_cast<irr::s32>(static_cast<long long>(relY) * L.maxScroll / travel);
				}
			}
			return true;
		}
		if(st.draggingWin) {
			if(ev == irr::EMIE_LMOUSE_LEFT_UP || !event.MouseInput.isLeftPressed()) {
				st.draggingWin = false;
				return true;
			}
			if(ev == irr::EMIE_MOUSE_MOVED && win) {
				auto rc = win->getRelativePosition();
				irr::s32 w = rc.getWidth();
				irr::s32 h = rc.getHeight();
				irr::s32 nx = mousepos.X - st.dragWinOffset.X;
				irr::s32 ny = mousepos.Y - st.dragWinOffset.Y;
				irr::s32 maxX = std::max<irr::s32>(4, static_cast<irr::s32>(window_size.Width) - w - 4);
				irr::s32 maxY = std::max<irr::s32>(4, static_cast<irr::s32>(window_size.Height) - 36);
				nx = std::max<irr::s32>(4, std::min<irr::s32>(maxX, nx));
				ny = std::max<irr::s32>(4, std::min<irr::s32>(maxY, ny));
				win->setRelativePosition(irr::core::recti(nx, ny, nx + w, ny + h));
				st.userMoved = true;
			}
			return true;
		}
	}

	for(int k = 0; k < orderCount; ++k) {
		const int which = order[k];
		irr::gui::IGUIWindow* win = (which == 0) ? wCardSelect : wCardDisplay;
		if(!win || !win->getAbsolutePosition().isPointInside(mousepos))
			continue;

		// 清理另一个窗口的悬停态
		if(orderCount == 2)
			clearHover(order[1 - k]);

		if(isWindowFading(win))
			return true;

		auto& st = card_grid[which];
		const auto& cards = (which == 0) ? dField.selectable_cards : dField.display_cards;
		irr::gui::IGUIButton* okBtn = (which == 0) ? btnSelectOK : btnDisplayOK;
		const bool okVisible = (okBtn && okBtn->isVisible());
		const bool isActionMsg = (dInfo.curMsg == MSG_SELECT_CARD || dInfo.curMsg == MSG_SELECT_UNSELECT_CARD
			|| dInfo.curMsg == MSG_SELECT_SUM || dInfo.curMsg == MSG_SORT_CARD);
		const bool isCmdSelect = ((dInfo.curMsg == MSG_SELECT_IDLECMD || dInfo.curMsg == MSG_SELECT_BATTLECMD
			|| dInfo.curMsg == MSG_SELECT_CHAIN) && dField.list_command != COMMAND_LIST);
		const bool isInteractiveSelect = (which == 0) && !dInfo.isReplay && (dInfo.player_type != 7) && (isActionMsg || isCmdSelect);
		const bool showCloseBtn = !isInteractiveSelect && okVisible;

		CardGridLayout L = BuildCardGridLayout(which);
		st.scrollY = std::max<irr::s32>(0, std::min<irr::s32>(L.maxScroll, st.scrollY));

		if(stTip && stTip->isVisible())
			stTip->setVisible(false);

		// 右键：查看窗口快捷关闭；选卡窗口交给原版 CancelOrFinish
		if(ev == irr::EMIE_RMOUSE_PRESSED_DOWN) {
			if(which == 1 || dInfo.isReplay)
				return true;
			return false;
		}
		if(ev == irr::EMIE_RMOUSE_LEFT_UP) {
			if(which == 1) {
				soundManager.PlaySoundEffect(SOUND_BUTTON);
				dField.OnDisplayCardOK();
				return true;
			}
			if(dInfo.isReplay) {
				soundManager.PlaySoundEffect(SOUND_BUTTON);
				dField.OnSelectCardOK();
				return true;
			}
			return false;
		}

		// 滚轮滚动
		if(ev == irr::EMIE_MOUSE_WHEEL && event.MouseInput.Wheel != 0.0f) {
			if(L.maxScroll > 0) {
				const irr::s32 rowStep = L.labelH + L.cardH + L.gapY;
				const irr::s32 wheelStep = std::max<irr::s32>(28, rowStep * 3 / 5);
				const irr::s32 delta = (event.MouseInput.Wheel > 0.0f) ? -wheelStep : wheelStep;
				st.scrollY = std::max<irr::s32>(0, std::min<irr::s32>(L.maxScroll, st.scrollY + delta));
			}
			return true;
		}

		// 关闭按钮 (×)
		if(showCloseBtn && L.closeBtnRect.isPointInside(mousepos)) {
			clearHover(which);
			st.hoverItem = -3;
			if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN) {
				soundManager.PlaySoundEffect(SOUND_BUTTON);
				if(which == 0)
					dField.OnSelectCardOK();
				else
					dField.OnDisplayCardOK();
			}
			return true;
		}

		// 标题栏拖拽
		if(L.headerRect.isPointInside(mousepos)) {
			clearHover(which);
			if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN) {
				st.draggingWin = true;
				st.dragWinOffset = mousepos - win->getAbsolutePosition().UpperLeftCorner;
				if(win->getParent())
					win->getParent()->bringToFront(win);
				st.openSeq = ++card_grid_seq;
			}
			return true;
		}

		// 底部确定按钮
		if(okVisible && L.okBtnRect.isPointInside(mousepos)) {
			clearHover(which);
			st.hoverItem = -2;
			if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN) {
				soundManager.PlaySoundEffect(SOUND_BUTTON);
				if(which == 0)
					dField.OnSelectCardOK();
				else
					dField.OnDisplayCardOK();
			}
			return true;
		}

		// 滚动条点击/拖拽
		if(L.maxScroll > 0 && L.sbTrackRect.isPointInside(mousepos)) {
			clearHover(which);
			if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN) {
				const irr::s32 trackH = std::max<irr::s32>(1, L.sbTrackRect.getHeight());
				const irr::s32 thumbH = std::max<irr::s32>(24, L.sbThumbRect.getHeight());
				const irr::s32 travel = std::max<irr::s32>(0, trackH - thumbH);
				if(L.sbThumbRect.isPointInside(mousepos)) {
					st.dragSbOffset = mousepos.Y - L.sbThumbRect.UpperLeftCorner.Y;
				} else if(travel > 0) {
					st.dragSbOffset = thumbH / 2;
					irr::s32 relY = mousepos.Y - st.dragSbOffset - L.sbTrackRect.UpperLeftCorner.Y;
					relY = std::max<irr::s32>(0, std::min<irr::s32>(travel, relY));
					st.scrollY = static_cast<irr::s32>(static_cast<long long>(relY) * L.maxScroll / travel);
				}
				st.draggingSb = true;
			}
			return true;
		}

		// 卡片网格命中检测
		int hitIdx = -1;
		if(L.viewRect.isPointInside(mousepos)) {
			const irr::s32 localX = mousepos.X - L.viewRect.UpperLeftCorner.X;
			const irr::s32 localY = mousepos.Y - L.viewRect.UpperLeftCorner.Y + st.scrollY;
			const irr::core::vector2di localPt(localX, localY);
			for(int i = 0; i < static_cast<int>(L.items.size()); ++i) {
				if(L.items[i].cellRect.isPointInside(localPt)) {
					hitIdx = i;
					break;
				}
			}
		}

		if(hitIdx >= 0) {
			const int origIdx = L.items[hitIdx].origIndex;
			ClientCard* mcard = (origIdx >= 0 && origIdx < static_cast<int>(cards.size())) ? cards[origIdx] : nullptr;
			if(st.hoverOrigIndex != origIdx) {
				if(st.hoverOrigIndex >= 0 && st.hoverOrigIndex < static_cast<int>(cards.size()) && cards[st.hoverOrigIndex])
					dField.SetShowMark(cards[st.hoverOrigIndex], false);
				st.hoverOrigIndex = origIdx;
				if(mcard) {
					dField.SetShowMark(mcard, true);
					if(mcard->code)
						ShowCardInfo(mcard->code);
					else if(which == 0 && dField.select_continuous && mcard->chain_code)
						ShowCardInfo(mcard->chain_code);
					else
						ClearCardInfo(mcard->controler);
				}
			}
			st.hoverItem = hitIdx;
			const int cardCode = mcard
				? (mcard->code ? mcard->code : ((which == 0 && dField.select_continuous && mcard->chain_code) ? mcard->chain_code : 0))
				: 0;
			if(ev == irr::EMIE_MMOUSE_LEFT_UP && cardCode > 0) {
				soundManager.PlaySoundEffect(SOUND_BUTTON);
				ToggleCardInfoLock(cardCode);
				return true;
			}
			if((ev == irr::EMIE_LMOUSE_PRESSED_DOWN || ev == irr::EMIE_LMOUSE_DOUBLE_CLICK) && mcard) {
				auto isCardConfirmableNow = [&]() -> bool {
					if(dInfo.curMsg == MSG_SELECT_CARD)
						return mcard->is_selected && dField.select_ready;
					if(dInfo.curMsg == MSG_SELECT_SUM)
						return mcard->is_selected && dField.select_ready;
					if(dInfo.curMsg == MSG_SORT_CARD)
						return dField.select_min == dField.select_max
							&& origIdx < static_cast<int>(dField.sort_list.size())
							&& dField.sort_list[origIdx] > 0;
					if(dInfo.curMsg == MSG_SELECT_UNSELECT_CARD)
						return st.pendingUnselectOrigIndex == origIdx;
					return false;
				};
				auto isCardSelectedBefore = [&]() -> bool {
					if(dInfo.curMsg == MSG_SELECT_CARD || dInfo.curMsg == MSG_SELECT_SUM)
						return mcard->is_selected;
					if(dInfo.curMsg == MSG_SORT_CARD)
						return origIdx < static_cast<int>(dField.sort_list.size()) && dField.sort_list[origIdx] > 0;
					if(dInfo.curMsg == MSG_SELECT_UNSELECT_CARD)
						return st.pendingUnselectOrigIndex == origIdx;
					return false;
				};

				if(ev == irr::EMIE_LMOUSE_DOUBLE_CLICK) {
					// 兜底：若系统判定为双击（如用户自定义系统双击间隔 > 500ms）且上次按下刚把它取消，则补选并确认
					if(isInteractiveSelect && gameConf.confirm_card_select && origIdx == st.lastClickOrigIndex) {
						if(st.lastClickWasDeselect)
							dField.OnSelectCardIndex(origIdx);
						if(isCardConfirmableNow()) {
							st.lastClickOrigIndex = -1;
							st.lastClickTimeMs = 0;
							st.lastClickWasDeselect = false;
							dField.OnSelectCardOK();
						}
					}
					return true;
				}

				soundManager.PlaySoundEffect(SOUND_BUTTON);
				if(isInteractiveSelect) {
					if(cardCode > 0)
						ShowCardInfo(cardCode);
				} else {
					if(cardCode > 0)
						ToggleCardInfoLock(cardCode);
				}
				if(isInteractiveSelect) {
					const bool useConfirm = gameConf.confirm_card_select;
					const irr::u32 nowMs = (device && device->getTimer()) ? device->getTimer()->getRealTime() : 0;
					const bool withinDblWindow = useConfirm
						&& (origIdx == st.lastClickOrigIndex)
						&& (nowMs >= st.lastClickTimeMs)
						&& ((nowMs - st.lastClickTimeMs) <= 500);
					if(withinDblWindow) {
						// 若第 1 下刚把原本已选中的卡取消了，第 2 下先补选回来再判断是否可确认
						if(st.lastClickWasDeselect)
							dField.OnSelectCardIndex(origIdx);
						if(isCardConfirmableNow()) {
							st.lastClickOrigIndex = -1;
							st.lastClickTimeMs = 0;
							st.lastClickWasDeselect = false;
							dField.OnSelectCardOK();
							return true;
						}
					}
					const bool wasConfirmable = isCardConfirmableNow();
					dField.OnSelectCardIndex(origIdx);
					const bool nowSelected = isCardSelectedBefore();
					st.lastClickOrigIndex = origIdx;
					st.lastClickTimeMs = nowMs;
					st.lastClickWasDeselect = (wasConfirmable && !nowSelected);
				}
			}
		} else {
			clearHover(which);
			if(ev == irr::EMIE_LMOUSE_PRESSED_DOWN && cardinfo_locked)
				UnlockCardInfo(false);
		}
		return true;
	}

	if(ev == irr::EMIE_MOUSE_MOVED) {
		if(selVis) clearHover(0);
		if(dispVis) clearHover(1);
	}
	return false;
}

Game::HandSelectLayout Game::BuildHandSelectLayout() const {
	HandSelectLayout L;
	const float uiScale = std::min(xScale, yScale);
	auto* hdrFont = titleFont ? titleFont : guiFont;
	const irr::s32 hdrTxtH = hdrFont ? static_cast<irr::s32>(hdrFont->getDimension(L"猜拳").Height)
		: static_cast<irr::s32>(16.0f * uiScale + 0.5f);

	L.panelRad = std::min<irr::s32>(14, std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * uiScale + 0.5f)));
	L.padX = std::max<irr::s32>(12, static_cast<irr::s32>(16.0f * uiScale + 0.5f));
	L.padY = std::max<irr::s32>(10, static_cast<irr::s32>(14.0f * uiScale + 0.5f));
	L.gap = std::max<irr::s32>(10, static_cast<irr::s32>(14.0f * uiScale + 0.5f));
	L.headerH = std::max<irr::s32>(static_cast<irr::s32>(36.0f * uiScale + 0.5f),
		hdrTxtH + std::max<irr::s32>(16, static_cast<irr::s32>(18.0f * uiScale + 0.5f)));
	L.tileSize = std::max<irr::s32>(76, static_cast<irr::s32>(96.0f * uiScale + 0.5f));

	const irr::s32 maxFieldW = std::max<irr::s32>(260, static_cast<irr::s32>(window_size.Width) - static_cast<irr::s32>(330.0f * xScale));
	const irr::s32 maxTileByW = (maxFieldW - L.padX * 2 - L.gap * 2) / 3;
	if(maxTileByW > 48 && L.tileSize > maxTileByW)
		L.tileSize = maxTileByW;

	L.winW = L.padX * 2 + L.tileSize * 3 + L.gap * 2;
	L.winH = L.headerH + L.padY * 2 + L.tileSize;

	if(wHand) {
		L.winRect = wHand->getAbsolutePosition();
		if(L.winRect.getWidth() <= 0 || L.winRect.getHeight() <= 0)
			L.winRect = irr::core::recti(0, 0, L.winW, L.winH);
	} else {
		L.winRect = irr::core::recti(0, 0, L.winW, L.winH);
	}

	const irr::s32 wx = L.winRect.UpperLeftCorner.X;
	const irr::s32 wy = L.winRect.UpperLeftCorner.Y;
	const irr::s32 curW = L.winRect.getWidth();
	const irr::s32 curH = L.winRect.getHeight();
	L.headerRect = irr::core::recti(wx, wy, wx + curW, wy + L.headerH);

	const irr::s32 rowW = L.tileSize * 3 + L.gap * 2;
	const irr::s32 startX = wx + (curW - rowW) / 2;
	const irr::s32 bodyTop = wy + L.headerH;
	const irr::s32 bodyH = std::max<irr::s32>(L.tileSize, curH - L.headerH);
	const irr::s32 startY = bodyTop + (bodyH - L.tileSize) / 2;
	for(int i = 0; i < 3; ++i) {
		const irr::s32 tx = startX + i * (L.tileSize + L.gap);
		L.tileRect[i] = irr::core::recti(tx, startY, tx + L.tileSize, startY + L.tileSize);
	}
	return L;
}

void Game::LayoutHandSelectWindow() {
	if(!wHand)
		return;
	if(!gameConf.modern_ui) {
		wHand->setDrawTitlebar(false);
		wHand->setDrawBackground(true);
		wHand->setRelativePosition(ResizeWin(500, 450, 825, 605));
		for(int i = 0; i < 3; ++i) {
			if(btnHand[i])
				btnHand[i]->setVisible(true);
		}
		return;
	}
	wHand->setDrawTitlebar(false);
	wHand->setDrawBackground(false);
	for(int i = 0; i < 3; ++i) {
		if(btnHand[i])
			btnHand[i]->setVisible(false);
	}
	const HandSelectLayout L = BuildHandSelectLayout();
	const irr::s32 fieldLeft = static_cast<irr::s32>(312.0f * xScale);
	const irr::s32 fieldRight = std::max<irr::s32>(fieldLeft + L.winW, static_cast<irr::s32>(window_size.Width) - static_cast<irr::s32>(12.0f * xScale));
	const irr::s32 fieldTop = static_cast<irr::s32>(62.0f * yScale);
	const irr::s32 fieldBottom = std::max<irr::s32>(fieldTop + L.winH, static_cast<irr::s32>(window_size.Height) - static_cast<irr::s32>(14.0f * yScale));
	const irr::s32 cx = static_cast<irr::s32>(662.5f * xScale + 0.5f);
	const irr::s32 cy = static_cast<irr::s32>(527.5f * yScale + 0.5f);
	const irr::s32 wx = std::max<irr::s32>(fieldLeft, std::min<irr::s32>(fieldRight - L.winW, cx - L.winW / 2));
	const irr::s32 wy = std::max<irr::s32>(fieldTop, std::min<irr::s32>(fieldBottom - L.winH, cy - L.winH / 2));
	wHand->setRelativePosition(irr::core::recti(wx, wy, wx + L.winW, wy + L.winH));
}

bool Game::HandleHandSelectEvent(const irr::SEvent& event) {
	if(!gameConf.modern_ui || is_building)
		return false;
	if(wBigCard && wBigCard->isVisible())
		return false;
	if(!wHand || !wHand->isVisible()) {
		hand_select_hover = -1;
		return false;
	}
	if(event.EventType != irr::EET_MOUSE_INPUT_EVENT)
		return false;

	const auto ev = event.MouseInput.Event;
	if(ev != irr::EMIE_MOUSE_MOVED
		&& ev != irr::EMIE_LMOUSE_PRESSED_DOWN
		&& ev != irr::EMIE_LMOUSE_DOUBLE_CLICK
		&& ev != irr::EMIE_LMOUSE_LEFT_UP
		&& ev != irr::EMIE_RMOUSE_PRESSED_DOWN
		&& ev != irr::EMIE_RMOUSE_LEFT_UP)
		return false;

	const irr::core::vector2di mousepos(event.MouseInput.X, event.MouseInput.Y);
	irr::gui::IGUIElement* modals[] = {
		wSurrender, wOptions, wQuery, wMessage, wACMessage, wCmdMenu
	};
	for(auto* m : modals) {
		if(m && m->isVisible() && m->getAbsolutePosition().isPointInside(mousepos)) {
			if(ev == irr::EMIE_MOUSE_MOVED)
				hand_select_hover = -1;
			return false;
		}
	}

	const HandSelectLayout L = BuildHandSelectLayout();
	if(!L.winRect.isPointInside(mousepos)) {
		if(ev == irr::EMIE_MOUSE_MOVED)
			hand_select_hover = -1;
		return false;
	}

	bool fading = false;
	for(const auto& fu : fadingList) {
		if(fu.guiFading == wHand && fu.fadingFrame > 0) {
			fading = true;
			break;
		}
	}
	if(fading) {
		hand_select_hover = -1;
		return true;
	}

	int hit = -1;
	for(int i = 0; i < 3; ++i) {
		if(L.tileRect[i].isPointInside(mousepos)) {
			hit = i;
			break;
		}
	}
	hand_select_hover = hit;

	if((ev == irr::EMIE_LMOUSE_PRESSED_DOWN || ev == irr::EMIE_LMOUSE_DOUBLE_CLICK) && hit >= 0) {
		dField.OnSelectHand(hit + 1);
		return true;
	}
	return true;
}

void Game::FitSystemPopupWindow(irr::gui::IGUIElement* element) {
	if(!gameConf.modern_ui || !element || !guiFont)
		return;
	const bool isQuery = (element == wQuery);
	const bool isSurrender = (element == wSurrender);
	const bool isMessage = (element == wMessage);
	const bool isAC = (element == wACMessage);
	if(!isQuery && !isSurrender && !isMessage && !isAC)
		return;

	irr::gui::IGUIStaticText* stCtrl = isQuery ? stQMessage
		: (isSurrender ? stSurrenderMessage : (isMessage ? stMessage : stACMessage));
	if(!stCtrl)
		return;

	std::wstring raw = stCtrl->getText() ? std::wstring(stCtrl->getText()) : std::wstring();
	auto it = popup_raw_text.find(stCtrl);
	if(it != popup_raw_text.end() && it->second.second == raw)
		raw = it->second.first;

	const float uiScale = std::min(xScale, yScale);
	irr::s32 fieldLeft = std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * xScale + 0.5f));
	irr::s32 fieldTop = std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * yScale + 0.5f));
	if(dInfo.isStarted && !is_building) {
		fieldLeft = static_cast<irr::s32>(306.0f * xScale + 0.5f);
		const ZoneSummaryLayout zL = GetZoneSummaryLayout();
		const irr::s32 cardInfoGap = std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * uiScale + 0.5f));
		fieldLeft = std::max<irr::s32>(fieldLeft, zL.cardInfo.LowerRightCorner.X + cardInfoGap);
		fieldTop = static_cast<irr::s32>(56.0f * yScale + 0.5f);
	}
	const irr::s32 fieldRight = static_cast<irr::s32>(window_size.Width) - std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * xScale + 0.5f));
	const irr::s32 fieldBot = static_cast<irr::s32>(window_size.Height) - std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * yScale + 0.5f));
	const irr::s32 availW = std::max<irr::s32>(260, fieldRight - fieldLeft);
	const irr::s32 availH = std::max<irr::s32>(120, fieldBot - fieldTop);

	// 实测原始文案（按显式换行拆分）的最宽单行宽度
	irr::s32 maxLineW = 0;
	{
		size_t start = 0;
		while(start <= raw.size()) {
			size_t nl = raw.find(L'\n', start);
			std::wstring line = (nl == std::wstring::npos) ? raw.substr(start) : raw.substr(start, nl - start);
			while(!line.empty() && line.back() == L'\r')
				line.pop_back();
			if(!line.empty()) {
				irr::s32 lw = static_cast<irr::s32>(guiFont->getDimension(line.c_str()).Width);
				if(lw > maxLineW)
					maxLineW = lw;
			}
			if(nl == std::wstring::npos)
				break;
			start = nl + 1;
		}
	}

	const irr::s32 cx = (dInfo.isStarted && !is_building)
		? static_cast<irr::s32>(663.0f * xScale + 0.5f)
		: static_cast<irr::s32>(window_size.Width / 2);

	if(isAC) {
		const irr::s32 padX = std::max<irr::s32>(14, static_cast<irr::s32>(18.0f * uiScale + 0.5f));
		const irr::s32 padY = std::max<irr::s32>(9, static_cast<irr::s32>(11.0f * uiScale + 0.5f));
		const irr::s32 minW = static_cast<irr::s32>(320.0f * uiScale + 0.5f);
		const irr::s32 maxW = std::min<irr::s32>(availW, static_cast<irr::s32>(480.0f * uiScale + 0.5f));
		const irr::s32 winW = std::max<irr::s32>(std::min<irr::s32>(minW, maxW),
			std::min<irr::s32>(maxW, maxLineW + padX * 2 + 12));
		const irr::s32 wrapW = std::max<irr::s32>(80, winW - padX * 2);
		stACMessage->setRelativePosition(irr::core::recti(0, 0, wrapW + 16, 40));
		std::wstring wrapped = SetStaticText(stACMessage, static_cast<irr::u32>(wrapW), guiFont, raw.c_str());
		const irr::s32 txtH = static_cast<irr::s32>(guiFont->getDimension(wrapped.c_str()).Height);
		const irr::s32 winH = std::min<irr::s32>(availH,
			std::max<irr::s32>(static_cast<irr::s32>(44.0f * uiScale + 0.5f), txtH + padY * 2));
		stACMessage->setRelativePosition(irr::core::recti(0, 0, winW, winH));
		const irr::s32 cy = static_cast<irr::s32>(268.0f * yScale + 0.5f);
		irr::s32 wx = std::max<irr::s32>(fieldLeft, std::min<irr::s32>(fieldRight - winW, cx - winW / 2));
		irr::s32 wy = std::max<irr::s32>(fieldTop, std::min<irr::s32>(fieldBot - winH, cy - winH / 2));
		wACMessage->setRelativePosition(irr::core::recti(wx, wy, wx + winW, wy + winH));
		return;
	}

	const irr::s32 barH = std::max<irr::s32>(static_cast<irr::s32>(15.0f * uiScale + 0.5f) + 9,
		static_cast<irr::s32>(27.0f * uiScale + 0.5f));
	const irr::s32 padX = std::max<irr::s32>(12, static_cast<irr::s32>(16.0f * uiScale + 0.5f));
	const irr::s32 topGap = std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * uiScale + 0.5f));
	const irr::s32 midGap = std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * uiScale + 0.5f));
	const irr::s32 botPad = std::max<irr::s32>(10, static_cast<irr::s32>(12.0f * uiScale + 0.5f));
	const irr::s32 btnH = std::max<irr::s32>(22, static_cast<irr::s32>(24.0f * uiScale + 0.5f));
	const irr::s32 btnW = isMessage
		? std::max<irr::s32>(76, static_cast<irr::s32>(92.0f * uiScale + 0.5f))
		: std::max<irr::s32>(70, static_cast<irr::s32>(84.0f * uiScale + 0.5f));
	const irr::s32 btnGap = std::max<irr::s32>(14, static_cast<irr::s32>(20.0f * uiScale + 0.5f));

	const irr::s32 minW = static_cast<irr::s32>(336.0f * uiScale + 0.5f);
	const irr::s32 maxW = std::min<irr::s32>(availW, static_cast<irr::s32>(440.0f * uiScale + 0.5f));
	const irr::s32 winW = std::max<irr::s32>(std::min<irr::s32>(minW, maxW),
		std::min<irr::s32>(maxW, maxLineW + padX * 2 + 16));

	const irr::s32 textAreaW = std::max<irr::s32>(100, winW - padX * 2);
	stCtrl->setRelativePosition(irr::core::recti(padX, barH + topGap, padX + textAreaW, barH + topGap + 40));
	std::wstring wrapped = SetStaticText(stCtrl, static_cast<irr::u32>(std::max<irr::s32>(80, textAreaW - 4)), guiFont, raw.c_str());
	const irr::s32 txtH = static_cast<irr::s32>(guiFont->getDimension(wrapped.c_str()).Height);
	const irr::s32 minTextH = static_cast<irr::s32>((isQuery ? 52.0f : 46.0f) * uiScale + 0.5f);
	const irr::s32 maxTextH = std::max<irr::s32>(minTextH, availH - barH - topGap - midGap - btnH - botPad);
	const irr::s32 textH = std::min<irr::s32>(maxTextH,
		std::max<irr::s32>(minTextH, txtH + std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * uiScale + 0.5f))));

	stCtrl->setRelativePosition(irr::core::recti(padX, barH + topGap, padX + textAreaW, barH + topGap + textH));

	const irr::s32 btnY = barH + topGap + textH + midGap;
	if(isMessage) {
		const irr::s32 bx = (winW - btnW) / 2;
		if(btnMsgOK)
			btnMsgOK->setRelativePosition(irr::core::recti(bx, btnY, bx + btnW, btnY + btnH));
	} else {
		irr::gui::IGUIButton* bYes = isQuery ? btnYes : btnSurrenderYes;
		irr::gui::IGUIButton* bNo = isQuery ? btnNo : btnSurrenderNo;
		const irr::s32 totalBtnW = btnW * 2 + btnGap;
		const irr::s32 leftX = (winW - totalBtnW) / 2;
		const irr::s32 rightX = leftX + btnW + btnGap;
		const irr::core::recti rcLeft(leftX, btnY, leftX + btnW, btnY + btnH);
		const irr::core::recti rcRight(rightX, btnY, rightX + btnW, btnY + btnH);
		if(gameConf.swap_yes_no_button) {
			if(bYes) bYes->setRelativePosition(rcRight);
			if(bNo)  bNo->setRelativePosition(rcLeft);
		} else {
			if(bYes) bYes->setRelativePosition(rcLeft);
			if(bNo)  bNo->setRelativePosition(rcRight);
		}
	}

	const irr::s32 winH = std::min<irr::s32>(availH, btnY + btnH + botPad);
	const irr::s32 cy = static_cast<irr::s32>(280.0f * yScale + 0.5f);
	irr::s32 wx = std::max<irr::s32>(fieldLeft, std::min<irr::s32>(fieldRight - winW, cx - winW / 2));
	irr::s32 wy = std::max<irr::s32>(fieldTop, std::min<irr::s32>(fieldBot - winH, cy - winH / 2));
	element->setRelativePosition(irr::core::recti(wx, wy, wx + winW, wy + winH));
}

void Game::ClearAttackGuide(bool fade) {
	if(!atk_beam_active)
		return;
	if(fade) {
		if(atk_beam_fade == 0)
			atk_beam_fade = std::max(1, atk_beam_fade_max);
	} else {
		atk_beam_active = false;
		atk_beam_fade = 0;
		atk_fx_attacker = nullptr;
		atk_fx_target = nullptr;
	}
}

void Game::ResetAttackEffects() {
	is_attacking = 0;
	atk_anim_frame = 0;
	atk_beam_active = false;
	atk_beam_fade = 0;
	atk_fx_direct = false;
	atk_fx_attacker = nullptr;
	atk_fx_target = nullptr;
	atk_motion_active = false;
	atk_motion_frame = 0;
	atk_impact_fired = false;
	atk_heavy_hit = false;
	atk_motion_attacker = nullptr;
	atk_motion_defender = nullptr;
	atk_hitflash_frame = 0;
	for(int i = 0; i < 3; ++i)
		atk_trails[i].life = 0;
	atk_impact_frame = 0;
	cam_shake_frame = 0;
	lpc_anim_frame = 0;
	lpc_heavy = false;
	lpc_has_world_pos = false;
	lpc_is_direct = false;
	atk_recent_dmg_mask = 0;
	atk_recent_direct = false;
}

void Game::UpdateAttackMotion() {
	// 残影与受击闪白每帧衰减（不依赖 atk_motion_active）
	for(int i = 0; i < 3; ++i) {
		if(atk_trails[i].life > 0)
			--atk_trails[i].life;
	}
	if(atk_hitflash_frame > 0)
		--atk_hitflash_frame;

	if(!atk_motion_active)
		return;

	auto isOnMZone = [&](int p, const ClientCard* target) -> bool {
		if(!target || (p != 0 && p != 1))
			return false;
		for(ClientCard* c : dField.mzone[p]) {
			if(c == target)
				return true;
		}
		return false;
	};

	if(!isOnMZone(atk_fx_player, atk_motion_attacker)) {
		atk_motion_active = false;
		atk_motion_attacker = nullptr;
		atk_motion_defender = nullptr;
		ClearAttackGuide(true);
		return;
	}
	ClientCard* atk = atk_motion_attacker;
	ClientCard* def = isOnMZone(1 - atk_fx_player, atk_motion_defender) ? atk_motion_defender : nullptr;

	auto easeOutCubic = [](float t) -> float {
		float u = 1.0f - std::max(0.0f, std::min(1.0f, t));
		return 1.0f - u * u * u;
	};
	auto easeInCubic = [](float t) -> float {
		float u = std::max(0.0f, std::min(1.0f, t));
		return u * u * u;
	};
	auto easeInOutCubic = [](float t) -> float {
		float u = std::max(0.0f, std::min(1.0f, t));
		if(u < 0.5f)
			return 4.0f * u * u * u;
		float f = -2.0f * u + 2.0f;
		return 1.0f - f * f * f * 0.5f;
	};
	auto easeOutQuad = [](float t) -> float {
		float u = 1.0f - std::max(0.0f, std::min(1.0f, t));
		return 1.0f - u * u;
	};
	auto lerpV = [](const irr::core::vector3df& a, const irr::core::vector3df& b, float t) -> irr::core::vector3df {
		return a + (b - a) * t;
	};

	++atk_motion_frame;
	const int tLiftEnd = std::max(1, atk_f_lift);
	const int tHoldEnd = tLiftEnd + std::max(1, atk_f_hold);
	const int tLungeEnd = tHoldEnd + std::max(1, atk_f_lunge);
	const int tHitEnd = tLungeEnd + std::max(1, atk_f_hit);
	const int tTotal = tHitEnd + std::max(1, atk_f_return);

	const float pitchSign = (atk_fx_player == 0) ? -1.0f : 1.0f;
	const irr::core::vector3df apexPos = atk_windup_pos + irr::core::vector3df(0.0f, 0.0f, 0.06f);
	irr::core::vector3df lungeRot = atk_home_rot;
	if(atk_can_pitch) {
		lungeRot.X = atk_home_rot.X - pitchSign * 0.14f;
		lungeRot.Z = atk_home_rot.Z + atk_yaw_delta;
	}
	float recoilDist = atk_heavy_hit ? 0.30f : 0.22f;
	float recoilPitch = atk_heavy_hit ? 0.18f : 0.13f;
	irr::core::vector3df defRecoilEndPos = atk_def_home_pos + atk_motion_dir * recoilDist + irr::core::vector3df(0.0f, 0.0f, atk_heavy_hit ? 0.16f : 0.12f);
	irr::core::vector3df defRecoilEndRot = atk_def_home_rot;
	if(atk_def_can_pitch)
		defRecoilEndRot.X = atk_def_home_rot.X - pitchSign * recoilPitch;

	atk->is_moving = false;
	atk->aniFrame = 0;

	if(atk_motion_frame <= tLiftEnd) {
		// 阶段 1：EaseOutCubic 浮起 + 抬头 + 斜向朝目标偏转
		float e = easeOutCubic(static_cast<float>(atk_motion_frame) / static_cast<float>(tLiftEnd));
		atk->curPos = lerpV(atk_home_pos, atk_windup_pos, e);
		atk->curRot = atk_home_rot;
		if(atk_can_pitch) {
			atk->curRot.X = atk_home_rot.X + pitchSign * 0.22f * e;
			atk->curRot.Z = atk_home_rot.Z + atk_yaw_delta * e;
		}
	} else if(atk_motion_frame <= tHoldEnd) {
		// 阶段 2：顶点短悬停蓄力
		float t = static_cast<float>(atk_motion_frame - tLiftEnd) / static_cast<float>(std::max(1, atk_f_hold));
		atk->curPos = lerpV(atk_windup_pos, apexPos, easeOutQuad(t));
		atk->curRot = atk_home_rot;
		if(atk_can_pitch) {
			atk->curRot.X = atk_home_rot.X + pitchSign * 0.24f;
			atk->curRot.Z = atk_home_rot.Z + atk_yaw_delta;
		}
	} else if(atk_motion_frame <= tLungeEnd) {
		// 阶段 3：EaseInCubic 爆发俯冲 + 能量残影
		float t = static_cast<float>(atk_motion_frame - tHoldEnd) / static_cast<float>(std::max(1, atk_f_lunge));
		float e = easeInCubic(t);
		atk->curPos = lerpV(apexPos, atk_lunge_pos, e);
		atk->curRot = atk_home_rot;
		if(atk_can_pitch) {
			atk->curRot.X = atk_home_rot.X + pitchSign * (0.24f - 0.38f * e);
			atk->curRot.Z = atk_home_rot.Z + atk_yaw_delta;
		}
		if(t >= 0.35f && atk_motion_frame < tLungeEnd && atk->code) {
			atk_trails[2] = atk_trails[1];
			atk_trails[1] = atk_trails[0];
			atk_trails[0].code = atk->code;
			atk_trails[0].pos = atk->curPos;
			atk_trails[0].rot = atk->curRot;
			atk_trails[0].maxLife = 6;
			atk_trails[0].life = 6;
		}
	} else if(atk_motion_frame <= tHitEnd) {
		// 阶段 4：撞击滞留顿帧（引导线消散 + 战术菱形脉冲 + 轻重震屏 + 受击闪白后仰）
		if(!atk_impact_fired) {
			atk_impact_fired = true;
			ClearAttackGuide(true);
			const bool isQuick = (atk_f_lunge <= 5);
			atk_impact_pos = def ? atk_def_home_pos : atk_end;
			atk_impact_dir = atk_motion_dir;
			atk_impact_frame = 1;
			atk_impact_max = atk_heavy_hit ? (isQuick ? 10 : 12) : (isQuick ? 8 : 10);
			cam_shake_max = atk_heavy_hit ? (isQuick ? 7 : 9) : (isQuick ? 5 : 6);
			cam_shake_frame = cam_shake_max;
			cam_shake_amp = atk_heavy_hit ? (def ? 0.17f : 0.21f) : (def ? 0.10f : 0.14f);
			if(def) {
				atk_hitflash_max = atk_heavy_hit ? 5 : 4;
				atk_hitflash_frame = atk_hitflash_max;
			}
		}
		int hf = atk_motion_frame - tLungeEnd;
		float jAmp = atk_heavy_hit ? 0.055f : 0.036f;
		float jitter = (hf == 1) ? jAmp : ((hf == 2) ? -jAmp * 0.45f : 0.0f);
		atk->curPos = atk_lunge_pos + atk_motion_dir * jitter;
		atk->curRot = lungeRot;
		if(def) {
			def->is_moving = false;
			def->aniFrame = 0;
			float defT = std::min(1.0f, static_cast<float>(hf) / 3.0f);
			float e = easeOutQuad(defT);
			def->curPos = lerpV(atk_def_home_pos, defRecoilEndPos, e);
			def->curRot = lerpV(atk_def_home_rot, defRecoilEndRot, e);
		}
	} else if(atk_motion_frame < tTotal) {
		// 阶段 5：EaseInOutCubic 慢起步平稳回位（消除瞬间弹回感）
		float t = static_cast<float>(atk_motion_frame - tHitEnd) / static_cast<float>(std::max(1, atk_f_return));
		float e = easeInOutCubic(t);
		atk->curPos = lerpV(atk_lunge_pos, atk_home_pos, e);
		atk->curRot = lerpV(lungeRot, atk_home_rot, e);
		if(def) {
			def->is_moving = false;
			def->aniFrame = 0;
			def->curPos = lerpV(defRecoilEndPos, atk_def_home_pos, e);
			def->curRot = lerpV(defRecoilEndRot, atk_def_home_rot, e);
		}
	} else {
		// 精确归零对齐
		atk->curPos = atk_home_pos;
		atk->curRot = atk_home_rot;
		if(def) {
			def->curPos = atk_def_home_pos;
			def->curRot = atk_def_home_rot;
		}
		atk_motion_active = false;
		atk_motion_attacker = nullptr;
		atk_motion_defender = nullptr;
	}

	atk->mTransform.setTranslation(atk->curPos);
	atk->mTransform.setRotationRadians(atk->curRot);
	if(def && atk_motion_frame > tLungeEnd) {
		def->mTransform.setTranslation(def->curPos);
		def->mTransform.setRotationRadians(def->curRot);
	}
}

void Game::UpdateCameraShake() {
	if(!camera || !driver)
		return;
	if(cam_shake_frame > 0) {
		static const float kShakeX[8] = { 1.00f, -0.85f, 0.72f, -0.56f, 0.42f, -0.28f, 0.16f, -0.08f };
		static const float kShakeY[8] = { -0.52f, 0.76f, -0.48f, 0.44f, -0.30f, 0.20f, -0.11f, 0.05f };
		int denom = std::max(1, cam_shake_max);
		float decay = static_cast<float>(cam_shake_frame) / static_cast<float>(denom);
		int idx = std::max(0, std::min(7, denom - cam_shake_frame));
		float ox = kShakeX[idx] * cam_shake_amp * decay;
		float oy = kShakeY[idx] * cam_shake_amp * decay;
		irr::core::matrix4 mView;
		mView.buildCameraLookAtMatrixLH(
			irr::core::vector3df(gameConf.cam_x + ox, gameConf.cam_y + oy, gameConf.cam_z),
			irr::core::vector3df(gameConf.cam_look_x + ox, gameConf.cam_look_y + oy, gameConf.cam_look_z),
			irr::core::vector3df(0, 0, 1));
		camera->setViewMatrixAffector(mView);
		driver->setTransform(irr::video::ETS_VIEW, mView);
		--cam_shake_frame;
		cam_shake_dirty = true;
	} else if(cam_shake_dirty) {
		irr::core::matrix4 mView;
		mView.buildCameraLookAtMatrixLH(
			irr::core::vector3df(gameConf.cam_x, gameConf.cam_y, gameConf.cam_z),
			irr::core::vector3df(gameConf.cam_look_x, gameConf.cam_look_y, gameConf.cam_look_z),
			irr::core::vector3df(0, 0, 1));
		camera->setViewMatrixAffector(mView);
		driver->setTransform(irr::video::ETS_VIEW, mView);
		cam_shake_dirty = false;
	}
}
}
