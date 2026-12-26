#include "config.h"
#include "game.h"
#include "data_manager.h"
#include "file_system.h"
#include "netserver.h"
#include "duelclient.h"
#include <event2/thread.h>
#include <clocale>
#include <cstdlib>
#include <memory>
#ifdef _WIN32
#include <WinSock2.h>
#include <windows.h>
#include <shellapi.h>
#else
#include <signal.h>
#endif

#if defined(_WIN32) && (!defined(WDK_NTDDI_VERSION) || (WDK_NTDDI_VERSION < 0x0A000005)) // Redstone 4, Version 1803, Build 17134.
#error "This program requires the Windows 10 SDK version 1803 or above to compile on Windows. Otherwise, non-ASCII characters will not be displayed or processed correctly."
#endif

unsigned int enable_log = 0x3;
bool exit_on_return = false;
bool auto_watch_mode = false;
bool open_file = false;
wchar_t open_file_name[256] = L"";
bool bot_mode = false;
std::vector<std::wstring> expansions_list;
std::vector<std::wstring> extra_script_list;
std::wstring custom_workdir;
std::wstring custom_userdata_dir;
std::wstring custom_assets_dir;

static void ParsePracticeHandArg(const wchar_t* arg, std::vector<uint32_t>& out) {
	out.clear();
	if(!arg)
		return;
	const wchar_t* p = arg;
	while(*p) {
		while(*p == L',' || *p == L' ' || *p == L';')
			++p;
		if(!*p)
			break;
		wchar_t* end = nullptr;
		unsigned long code = std::wcstoul(p, &end, 10);
		if(end == p)
			break;
		if(code > 0)
			out.push_back(static_cast<uint32_t>(code));
		p = end;
	}
}

static void PrintVersionJson() {
#if defined(_WIN32)
	const char* platform = "windows";
#elif defined(__APPLE__)
	const char* platform = "macos";
#else
	const char* platform = "linux";
#endif
#if defined(_M_ARM64) || defined(__aarch64__)
	const char* arch = "arm64";
#elif defined(_M_X64) || defined(__x86_64__) || defined(_M_AMD64)
	const char* arch = "x86_64";
#elif defined(_M_IX86) || defined(__i386__)
	const char* arch = "x86";
#else
	const char* arch = "unknown";
#endif
#if defined(__AVX2__)
	const char* simd = "avx2";
#elif defined(__SSE2__) || defined(_M_X64) || defined(__x86_64__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
	const char* simd = "sse2";
#elif defined(__ARM_NEON) || defined(_M_ARM64)
	const char* simd = "neon";
#else
	const char* simd = "generic";
#endif
	char buf[512];
	int len = std::snprintf(
		buf, sizeof(buf),
		"{\"app\":\"YGOPro-HTmod\",\"htmod_version\":\"%s\",\"pro_version\":%u,\"pro_version_hex\":\"0x%X\",\"platform\":\"%s\",\"arch\":\"%s\",\"simd\":\"%s\",\"capabilities\":[\"workdir\",\"userdata\",\"assets\",\"expansions\",\"version_json\"]}\n",
		HTMOD_VERSION,
		static_cast<unsigned int>(PRO_VERSION),
		static_cast<unsigned int>(PRO_VERSION),
		platform,
		arch,
		simd);
	if(len <= 0)
		return;
	if(len >= static_cast<int>(sizeof(buf)))
		len = static_cast<int>(sizeof(buf)) - 1;
#ifdef _WIN32
	HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
	if(hOut && hOut != INVALID_HANDLE_VALUE) {
		DWORD written = 0;
		WriteFile(hOut, buf, static_cast<DWORD>(len), &written, nullptr);
	}
#else
	std::fwrite(buf, 1, static_cast<size_t>(len), stdout);
	std::fflush(stdout);
#endif
}

void ClickButton(irr::gui::IGUIElement* btn) {
	irr::SEvent event;
	event.EventType = irr::EET_GUI_EVENT;
	event.GUIEvent.EventType = irr::gui::EGET_BUTTON_CLICKED;
	event.GUIEvent.Caller = btn;
	ygo::mainGame->device->postEventFromUser(event);
}

static int mymain(int wargc, const wchar_t* const wargv[]) {
	for(int i = 1; i < wargc; ++i) {
		if(!std::wcscmp(wargv[i], L"--version-json")) {
			PrintVersionJson();
			return EXIT_SUCCESS;
		}
		if(!std::wcscmp(wargv[i], L"--workdir") && i + 1 < wargc) {
			custom_workdir = FileSystem::NormalizeDir(wargv[++i]);
		} else if(!std::wcscmp(wargv[i], L"--userdata") && i + 1 < wargc) {
			custom_userdata_dir = FileSystem::NormalizeDir(wargv[++i]);
		} else if(!std::wcscmp(wargv[i], L"--assets") && i + 1 < wargc) {
			custom_assets_dir = FileSystem::NormalizeDir(wargv[++i]);
		}
	}
	if(!custom_workdir.empty()) {
		if(!FileSystem::SetCurrentDir(custom_workdir.c_str())) {
			std::fprintf(stderr, "Failed to change working directory to --workdir path.\n");
			return EXIT_FAILURE;
		}
	} else {
#ifdef __APPLE__
		ygo::Game::FixMacOSBundleWorkingDirectory();
#endif //__APPLE__
#ifdef _WIN32
		if (wargc == 2 && (ygo::IsExtension(wargv[1], L".ydk") || ygo::IsExtension(wargv[1], L".yrp"))) { // open file from explorer
			wchar_t exepath[MAX_PATH];
			GetModuleFileNameW(nullptr, exepath, MAX_PATH);
			wchar_t* p = std::wcsrchr(exepath, L'\\');
			if (p) {
				*p = 0;
				SetCurrentDirectoryW(exepath);
			}
		}
#endif //_WIN32
	}
	if(!custom_userdata_dir.empty()) {
		FileSystem::MakeDirRecursive(custom_userdata_dir.c_str());
	}
#ifdef _WIN32
	WORD wVersionRequested;
	WSADATA wsaData;
	wVersionRequested = MAKEWORD(2, 2);
	WSAStartup(wVersionRequested, &wsaData);
	evthread_use_windows_threads();
#else
	evthread_use_pthreads();
	signal(SIGCHLD, SIG_IGN);
#endif //_WIN32
	ygo::Game _game;
	ygo::mainGame = &_game;
	if(!ygo::mainGame->Initialize())
		return EXIT_FAILURE;

	bool keep_on_return = false;
	bool deckCategorySpecified = false;
	bool expansions_specified = false;
	enum StartupAction {
		STARTUP_NONE,
		STARTUP_DECK_EDIT,
		STARTUP_CREATE_HOST,
		STARTUP_JOIN_HOST,
		STARTUP_REPLAY,
		STARTUP_SINGLE,
		STARTUP_PRACTICE
	};
	StartupAction startup_action = STARTUP_NONE;
	expansions_list.push_back(L"./expansions");
	for(int i = 1; i < wargc; ++i) {
		if (wargc == 2) {
			if (ygo::IsExtension(wargv[1], L".ydk")) {
				ygo::mainGame->open_file = true;
				BufferIO::CopyWideString(wargv[1], ygo::mainGame->open_file_name);
				ygo::mainGame->exit_on_return = true;
				startup_action = STARTUP_DECK_EDIT;
				break;
			}
			if (ygo::IsExtension(wargv[1], L".yrp")) {
				ygo::mainGame->open_file = true;
				BufferIO::CopyWideString(wargv[1], ygo::mainGame->open_file_name);
				ygo::mainGame->exit_on_return = true;
				startup_action = STARTUP_REPLAY;
				break;
			}
		}
		if(wargv[i][0] == L'-' && wargv[i][1] == L'e' && wargv[i][2] != L'\0') {
			char file[1024];
			BufferIO::EncodeUTF8(wargv[i] + 2, file);
			ygo::dataManager.LoadDB(file);
			continue;
		}
		if(!std::wcscmp(wargv[i], L"-e")) { // extra database
			++i;
			if(i < wargc) {
				char file[1024];
				BufferIO::EncodeUTF8(wargv[i], file);
				ygo::dataManager.LoadDB(file);
			}
			continue;
		} else if(!std::wcscmp(wargv[i], L"-n")) { // nickName
			++i;
			if(i < wargc)
				ygo::mainGame->ebNickName->setText(wargv[i]);
			continue;
		} else if(!std::wcscmp(wargv[i], L"-h")) { // Host address
			++i;
			if(i < wargc) {
				ygo::mainGame->ebJoinHost->setText(wargv[i]);
			}
			continue;
		} else if(!std::wcscmp(wargv[i], L"-p")) { // host Port
			++i;
			if(i < wargc) {
				auto port = _wtoi(wargv[i]);
				auto hostText = ygo::mainGame->ebJoinHost->getText();
				if(port && hostText) {
					wchar_t newHostStr[100];
					myswprintf(newHostStr, L"%ls:%d", hostText, port);
					ygo::mainGame->ebJoinHost->setText(newHostStr);
				}
			}
			continue;
		} else if(!std::wcscmp(wargv[i], L"-w")) { // host passWord
			++i;
			if(i < wargc)
				ygo::mainGame->ebJoinPass->setText(wargv[i]);
			continue;
		} else if(!std::wcscmp(wargv[i], L"-k")) { // Keep on return
			ygo::mainGame->exit_on_return = false;
			keep_on_return = true;
		} else if(!std::wcscmp(wargv[i], L"--auto-watch")) { // Auto watch mode
			auto_watch_mode = true;
		} else if(!std::wcscmp(wargv[i], L"--deck-category")) {
			++i;
			if(i < wargc) {
				deckCategorySpecified = true;
				BufferIO::CopyWideString(wargv[i], ygo::mainGame->gameConf.lastcategory);
			}
		} else if(!std::wcscmp(wargv[i], L"-d")) { // Deck
			++i;
			if(!deckCategorySpecified)
				ygo::mainGame->gameConf.lastcategory[0] = 0;
			if(i + 1 < wargc) { // select deck
				BufferIO::CopyWideString(wargv[i], ygo::mainGame->gameConf.lastdeck);
				continue;
			} else { // open deck
				ygo::mainGame->exit_on_return = !keep_on_return;
				if(i < wargc) {
					ygo::mainGame->open_file = true;
					if(deckCategorySpecified) {
#ifdef _WIN32
						myswprintf(ygo::mainGame->open_file_name, L"%ls\\%ls", ygo::mainGame->gameConf.lastcategory, wargv[i]);
#else
						myswprintf(ygo::mainGame->open_file_name, L"%ls/%ls", ygo::mainGame->gameConf.lastcategory, wargv[i]);
#endif
					} else {
						BufferIO::CopyWideString(wargv[i], ygo::mainGame->open_file_name);
					}
				}
				startup_action = STARTUP_DECK_EDIT;
				break;
			}
		} else if(!std::wcscmp(wargv[i], L"-c")) { // Create host
			ygo::mainGame->exit_on_return = !keep_on_return;
			startup_action = STARTUP_CREATE_HOST;
			break;
		} else if(!std::wcscmp(wargv[i], L"-j")) { // Join host
			ygo::mainGame->exit_on_return = !keep_on_return;
			startup_action = STARTUP_JOIN_HOST;
			break;
		} else if(!std::wcscmp(wargv[i], L"-r")) { // Replay
			ygo::mainGame->exit_on_return = !keep_on_return;
			++i;
			if(i < wargc) {
				ygo::mainGame->open_file = true;
				BufferIO::CopyWideString(wargv[i], ygo::mainGame->open_file_name);
			}
			startup_action = STARTUP_REPLAY;
			break;
		} else if(!std::wcscmp(wargv[i], L"-s")) { // Single
			ygo::mainGame->exit_on_return = !keep_on_return;
			++i;
			if(i < wargc) {
				ygo::mainGame->open_file = true;
				BufferIO::CopyWideString(wargv[i], ygo::mainGame->open_file_name);
			}
			startup_action = STARTUP_SINGLE;
			break;
		} else if(!std::wcscmp(wargv[i], L"--expansions")) { // specify expansions
			++i;
			if(i < wargc) {
				if(!expansions_specified) {
					expansions_list.clear();
					expansions_specified = true;
				}
				expansions_list.push_back(wargv[i]);
			}
			continue;
		} else if (!std::wcscmp(wargv[i], L"--extra-script")) { // specify extra script
			++i;
			if(i < wargc) {
				extra_script_list.push_back(wargv[i]);
			}
			continue;
		} else if(!std::wcscmp(wargv[i], L"--practice-port")) {
			++i;
			if(i < wargc) {
				auto port = _wtoi(wargv[i]);
				if(port > 0 && port <= 65535) {
					ygo::mainGame->practice_mode = true;
					ygo::mainGame->practice_port = static_cast<unsigned short>(port);
					ygo::mainGame->exit_on_return = !keep_on_return;
					startup_action = STARTUP_PRACTICE;
				}
			}
			continue;
		} else if(!std::wcscmp(wargv[i], L"--practice-turn")) {
			++i;
			if(i < wargc) {
				int turn = _wtoi(wargv[i]);
				if(turn >= 0 && turn <= 2)
					ygo::mainGame->practice_turn = turn;
			}
			continue;
		} else if(!std::wcscmp(wargv[i], L"--practice-p0-hand")) {
			++i;
			if(i < wargc)
				ParsePracticeHandArg(wargv[i], ygo::mainGame->practice_p0_hand);
			continue;
		} else if(!std::wcscmp(wargv[i], L"--practice-p1-hand")) {
			++i;
			if(i < wargc)
				ParsePracticeHandArg(wargv[i], ygo::mainGame->practice_p1_hand);
			continue;
		} else if(!std::wcscmp(wargv[i], L"--workdir") || !std::wcscmp(wargv[i], L"--userdata") || !std::wcscmp(wargv[i], L"--assets")) {
			++i;
			continue;
		}
	}

	ygo::mainGame->LoadExpansionsAll();

	switch(startup_action) {
	case STARTUP_DECK_EDIT:
		ClickButton(ygo::mainGame->btnDeckEdit);
		break;
	case STARTUP_CREATE_HOST:
		ygo::mainGame->HideElement(ygo::mainGame->wMainMenu);
		ClickButton(ygo::mainGame->btnHostConfirm);
		break;
	case STARTUP_JOIN_HOST:
		ygo::mainGame->HideElement(ygo::mainGame->wMainMenu);
		ClickButton(ygo::mainGame->btnJoinHost);
		break;
	case STARTUP_REPLAY:
		ClickButton(ygo::mainGame->btnReplayMode);
		if(ygo::mainGame->open_file)
			ClickButton(ygo::mainGame->btnLoadReplay);
		break;
	case STARTUP_SINGLE:
		ClickButton(ygo::mainGame->btnSingleMode);
		if(ygo::mainGame->open_file)
			ClickButton(ygo::mainGame->btnLoadSinglePlay);
		break;
	case STARTUP_PRACTICE: {
		ygo::mainGame->HideElement(ygo::mainGame->wMainMenu);
		unsigned short actual_port = 0;
		if(ygo::NetServer::StartServer(ygo::mainGame->practice_port, 0x7f000001u, &actual_port, false)) {
			ygo::DuelClient::StartClient(0x7f000001u, actual_port ? actual_port : ygo::mainGame->practice_port, true);
		}
		break;
	}
	case STARTUP_NONE:
	default:
		break;
	}
	ygo::mainGame->MainLoop();
#ifdef _WIN32
	WSACleanup();
#else

#endif //_WIN32
	return EXIT_SUCCESS;
}

#ifdef _WIN32

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
	std::setlocale(LC_CTYPE, ".UTF-8");
	int wargc = 0;
	std::unique_ptr<wchar_t*[], void(*)(wchar_t**)> wargv(CommandLineToArgvW(GetCommandLineW(), &wargc), [](wchar_t** raw_ptr) {
		LocalFree(raw_ptr);
	});
	if(!wargv)
		return EXIT_FAILURE;
	return mymain(wargc, wargv.get());
}

#else

int main(int argc, char* argv[]) {
#ifdef __APPLE__
	std::setlocale(LC_CTYPE, "UTF-8");
#else
	std::setlocale(LC_CTYPE, "");
#endif
	std::vector<std::wstring> wide_arguments;
	wide_arguments.reserve(argc);
	for(int i = 0; i < argc; ++i)
		wide_arguments.emplace_back(BufferIO::DecodeUTF8String(argv[i]));
	std::vector<const wchar_t*> wargv;
	wargv.reserve(argc);
	for(const auto& argument : wide_arguments)
		wargv.emplace_back(argument.c_str());
	return mymain(argc, wargv.data());
}

#endif //_WIN32
