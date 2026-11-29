#include <filesystem>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <conio.h>
#include <windows.h>
#include <thread>
#include <chrono>
#include <atomic>
#include "src/memory/memory.h"
#include "src/sdk/offsets.h"
#include "src/sdk/sdk.h"
#include "src/core/cache/cache.h"
#include "src/core/globals/globals.h"
#include "src/core/tp_handler/tp_handler.h"
#include "src/core/features/visuals/visuals.h"
#include "src/core/features/aimbot/aimbot.h"
#include "src/core/features/exploits/exploits.h"
#include "src/core/features/test/test.h"
#include "src/render/render.h"
#include "src/sdk/offsets_remote.h"
#include "src/sdk/client_version.h"
#include "src/ui/loader.h"
#include "src/core/auth.h"
#include "src/core/config/config.h"
#include "src/core/config/whitelist.h"

namespace
{
	constexpr const char* app = "RobloxPlayerBeta.exe";
	constexpr const wchar_t* apptitle = L"Roblox";
	constexpr int kMenuKey = VK_RSHIFT; // 0xA1

	HWND g_console = nullptr;

	void showLog()
	{
		if (!g_console) {
			if (!AllocConsole()) return;

			FILE* f = nullptr;
			freopen_s(&f, "CONOUT$", "w", stdout);
			freopen_s(&f, "CONOUT$", "w", stderr);

			g_console = GetConsoleWindow();
			if (g_console) SetConsoleTitleW(L"Cosmic");
		}

		if (g_console) ShowWindow(g_console, SW_SHOW);
	}

	void clearLog()
	{
		if (!g_console) return;

		HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
		CONSOLE_SCREEN_BUFFER_INFO info{};
		if (!GetConsoleScreenBufferInfo(h, &info)) return;

		const DWORD cells = DWORD(info.dwSize.X) * DWORD(info.dwSize.Y);
		DWORD written = 0;
		const COORD home{ 0, 0 };

		FillConsoleOutputCharacterW(h, L' ', cells, home, &written);
		FillConsoleOutputAttribute(h, info.wAttributes, cells, home, &written);
		SetConsoleCursorPosition(h, home);
	}

	void pauseLog()
	{
		if (!g_console) return;

		printf("\n  press enter to close\n");
		FlushConsoleInputBuffer(GetStdHandle(STD_INPUT_HANDLE));
		_getch();
	}

	bool isgamerunning(const wchar_t* windowTitle)
	{
		return FindWindowW(nullptr, windowTitle) != nullptr;
	}

	void thread()
	{
		while (Globals::running) {
			auto character = Globals::localPlayer.GetModelRef();
			if (character.Addr == 0) {
				std::this_thread::sleep_for(std::chrono::milliseconds(50));
				continue;
			}

			auto humanoid = character.FindChildByClass("Humanoid");
			if (humanoid.Addr == 0) {
				std::this_thread::sleep_for(std::chrono::milliseconds(50));
				continue;
			}

			if (variables::Local::speedEnabled) {
				RBX::ModifyWalkSpeed(humanoid, variables::Local::walkSpeed);
			}

			if (variables::Local::jumpEnabled) {
				RBX::ModifyJumpPower(humanoid, variables::Local::jumpPower);
			}

			static bool lastDesyncState = false;
			if (variables::Local::desyncEnabled != lastDesyncState) {
				auto baseAddr = memory->get_module_address();
				if (baseAddr) {
					auto desyncAddr = baseAddr + Desync::PhysicsSenderMaxBandwidthBps;
					if (variables::Local::desyncEnabled) {
						memory->write<float>(desyncAddr, 0.0f);
					}
					else {
						memory->write<float>(desyncAddr, 5.431432847722991e-41f);
					}
					lastDesyncState = variables::Local::desyncEnabled;
				}
			}

			std::this_thread::sleep_for(std::chrono::milliseconds(50));
		}
	}

	bool init()
	{
		if (!memory->find_process_id(app)) {
			printf("unable to get pid.\nmake sure to launch roblox first.\n");
			pauseLog();
			return false;
		}

		if (!memory->attach_to_process(app)) {
			printf("unable to attach roblox.\n");
			return false;
		}

		if (!memory->find_module_address(app)) {
			printf("unable to find main module address.\n");
			return false;
		}

		auto baseAddr = memory->get_module_address();
		if (!baseAddr) {
			printf("base address is null.\n");
			return false;
		}

		auto fakeDataModelAddr = baseAddr + Offsets::FakeDataModel::Pointer;
		auto fakeDataModel = memory->read<uintptr_t>(fakeDataModelAddr);
		if (!fakeDataModel) {
			printf("fake datamodel pointer is null.\n");
			return false;
		}

		auto dataModelAddr = fakeDataModel + Offsets::FakeDataModel::RealDataModel;
		auto dataModelPtr = memory->read<uintptr_t>(dataModelAddr);
		if (!dataModelPtr) {
			printf("datamodel pointer is null.\n");
			return false;
		}

		auto visualEngineAddr = baseAddr + Offsets::VisualEngine::Pointer;
		auto visualEngine = memory->read<uintptr_t>(visualEngineAddr);
		if (!visualEngine) {
			printf("visualengine pointer is null.\n");
			return false;
		}

		Globals::dataModel = RBX::RbxInstance(dataModelPtr);
		Globals::renderEngine = RBX::RenderEngine(visualEngine);
		Globals::workspace = Globals::dataModel.FindChildByClass("Workspace");
		Globals::players = Globals::dataModel.FindChildByClass("Players");
		Globals::camera = Globals::workspace.FindChildByClass("Camera");

		auto localPlayerAddr = memory->read<uintptr_t>(Globals::players.Addr + Offsets::Player::LocalPlayer);
		Globals::localPlayer = RBX::RbxInstance(localPlayerAddr);

		return true;
	}
}


std::int32_t main(int argc, char** argv)
{
	if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
		SetProcessDPIAware();
	}

	timeBeginPeriod(1);

	Config::Data cfg;
	Config::Load(cfg);

	Loader::LoaderWindow loader;

	loader.SetVerifier([](const std::string& u, const std::string& k, std::string& err)
		{
			if (Auth::Check(u, k)) return true;
			err = Auth::ErrorText();
			return false;
		});

	bool authed = false;

	if (loader.Initialize()) {
		authed = loader.RunBlocking();
	}
	else {
		authed = true;
	}

	if (!authed) return 0;

	if (!isgamerunning(apptitle)) {
		showLog();
		printf("\n  Roblox is not running.\n  Open a game, then launch Cosmic again.\n\n");
		pauseLog();
		return 1;
	}

	const auto builds = Offsets::CollectVersions();
	const auto version = (argc > 1) ? std::string(argv[1]) : GetInstalledClientVersion();

	if (version.empty()) {
		showLog();
		printf("could not read installed client version.\n");
		pauseLog();
		return 1;
	}

	std::string reason;
	if (Offsets::RefreshFromRemote(version, builds, reason) < 20) {
		showLog();
		printf("\n  This external is not updated for %s.\n  %s\n\n", version.c_str(), reason.c_str());
		if (!builds.empty()) {
			printf("  Newest available:\n");
			for (size_t i = 0; i < builds.size() && i < 5; ++i)
				printf("    %s  %s\n", builds[i].tag.c_str(), builds[i].when.c_str());
			printf("\n  Force one with:  External.exe <version>\n");
		}
		pauseLog();
		return 1;
	}

	if (!init()) {
		showLog();
		pauseLog();
		return 1;
	}

	Whitelist::Load();

	if (cfg.consoleOpen) {
		showLog();
		clearLog();
		printf("[+] attached\n[*] press right shift to toggle the menu\n\n");
	}

	OverlayWindow overlay;
	if (!overlay.Initialize()) {
		showLog();
		std::cout << "[!] failed to initialize overlay\n";
		return -1;
	}

	std::thread tpThread(Core::tp_handler::thread);
	std::thread localThread(thread);
	std::thread animThread(animation_changer);

	// 240 instead of 120: above any common panel refresh, so the overlay always
	// has a newer frame than the game rather than every other one
	const double frameBudget = 1.0 / 240.0;
	auto frameStart = std::chrono::steady_clock::now();

	while (memory->IsConnected() && Globals::running) {
		if (!isgamerunning(apptitle)) break;

		if (GetForegroundWindow() == FindWindowW(nullptr, apptitle) &&
			(GetAsyncKeyState(kMenuKey) & 1)) {
			variables::menuOpen = !variables::menuOpen;
		}

		if (Globals::renderEngine.Addr == 0 || Globals::players.Addr == 0 || Globals::localPlayer.Addr == 0) {
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
			continue;
		}

		overlay.BeginFrame();
		overlay.RenderMenu();

		ImDrawList* drawList = ImGui::GetBackgroundDrawList();

		// positions and matrix gathered back to back, in the same frame they are
		// drawn with, so a box is never projected against a matrix newer than
		// the position it belongs to. pipeline delay is covered by the lead value.
		PlayerCache::updateplayers();
		const auto viewMatrix = Globals::renderEngine.GetViewMat();

		// always called: it releases the lock and restores mouse acceleration
		// when the feature is off, so a stale hold can't leave it disabled
		Aimbot::RunAimbot(viewMatrix);
		Aimbot::RunTrigger(viewMatrix);
		Test::Run(viewMatrix);
		if (variables::ESP::enabled) Visuals::RenderESP(drawList, viewMatrix);

		overlay.EndFrame();

		for (;;) {
			const double spent = std::chrono::duration<double>(
				std::chrono::steady_clock::now() - frameStart).count();
			if (spent >= frameBudget) break;
			Sleep(0);
		}
		frameStart = std::chrono::steady_clock::now();
	}

	Globals::running = false;
	Aimbot::Stop();
	timeEndPeriod(1);
	if (tpThread.joinable()) tpThread.join();
	if (localThread.joinable()) localThread.join();
	if (animThread.joinable()) animThread.detach();

	overlay.Cleanup();
	return 0;
}