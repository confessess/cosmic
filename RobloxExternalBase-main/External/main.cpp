#include <filesystem>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <conio.h>
#include <windows.h>
#include <avrt.h>
#include <thread>
#include <chrono>
#include <atomic>
#include <algorithm>
#include "src/memory/memory.h"
#include "src/sdk/offsets.h"
#include "src/sdk/offsets_remote.h"
#include "src/sdk/client_version.h"
#include "src/sdk/builds.h"
#include "src/sdk/sdk.h"
#include "src/sdk/structs.h"
#include "src/sdk/w2s.h"
#include "src/core/cache/cache.h"
#include "src/core/downgrade/downgrade.h"
#include "src/core/globals/globals.h"
#include "src/core/tp_handler/tp_handler.h"
#include "src/core/features/visuals/visuals.h"
#include "src/core/features/aimbot/aimbot.h"
#include "src/core/features/exploits/exploits.h"
#include "src/core/features/local/fly.h"
#include "src/core/features/test/test.h"
#include "src/render/render.h"
#include "src/ui/loader.h"
#include "src/core/auth.h"
#include "src/core/config/config.h"
#include "src/core/config/whitelist.h"

#pragma comment(lib, "avrt.lib")

namespace
{
	constexpr const char* app = "RobloxPlayerBeta.exe";
	constexpr const wchar_t* apptitle = L"Roblox";
	constexpr int kMenuKey = VK_RSHIFT;
	constexpr int kMinFields = 20;

	HWND g_console = nullptr;
	uintptr_t g_dmCache = 0;

	struct OffSnap { uintptr_t* slot; uintptr_t value; };
	std::vector<OffSnap> g_offSnap;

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
		(void)_getch();
	}

	bool isgamerunning(const wchar_t* windowTitle)
	{
		return FindWindowW(nullptr, windowTitle) != nullptr;
	}

	std::filesystem::path offsetsDir(const std::string& tag)
	{
		return Builds::OffsetsRoot() / tag;
	}

	void snapshotOffsets()
	{
		for (auto& e : Offsets::Registry()) g_offSnap.push_back({ e.ptr, *e.ptr });
	}

	void restoreOffsets()
	{
		for (auto& s : g_offSnap) *s.slot = s.value;
		Offsets::ClientVersion = Offsets::InstalledVersion;
		Offsets::AppliedVersion = Offsets::InstalledVersion;
		Structs::ClientVersion = Offsets::InstalledVersion;
		Offsets::RolledBack = false;
	}

	uintptr_t resolveDataModel()
	{
		if (g_dmCache) return g_dmCache;

		const auto base = memory->get_module_address();
		if (!base) return 0;

		const auto ve = memory->read<uintptr_t>(base + Offsets::VisualEngine::Pointer);
		if (!ve) return 0;

		const auto fdm = memory->read<uintptr_t>(ve + Offsets::VisualEngine::FakeDataModel);
		if (!memory_t::is_valid(fdm)) return 0;

		const auto dm = memory->read<uintptr_t>(fdm + Offsets::FakeDataModel::RealDataModel);
		if (memory_t::is_valid(dm) &&
			memory_t::is_valid(memory->read<uintptr_t>(dm + Offsets::Instance::ChildrenStart)) &&
			memory_t::is_valid(memory->read<uintptr_t>(dm + Offsets::Instance::ClassDescriptor))) {
			g_dmCache = dm;
			return dm;
		}

		// fallback: walk the fake datamodel for a DataModel-shaped child
		for (uintptr_t off = 0x40; off <= 0x400; off += 8) {
			const auto v = memory->read<uintptr_t>(fdm + off);
			if (!memory_t::is_valid(v)) continue;

			if (!memory_t::is_valid(memory->read<uintptr_t>(v + Offsets::Instance::ChildrenStart))) continue;
			if (!memory_t::is_valid(memory->read<uintptr_t>(v + Offsets::Instance::ClassDescriptor))) continue;

			RBX::RbxInstance cand(v);
			if (cand.FindChildByClass("Workspace").Addr) {
				printf("[dm] fallback offset 0x%llx\n", (unsigned long long)off);
				g_dmCache = v;
				return v;
			}
		}
		return 0;
	}

	bool validate()
	{
		showLog();

		const auto base = memory->get_module_address();
		if (!base) { printf("[validate] no module base\n"); return false; }

		const auto dm = resolveDataModel();
		if (!dm) { printf("[validate] no datamodel\n"); return false; }

		RBX::RbxInstance d(dm);
		const auto ws = d.FindChildByClass("Workspace");
		const auto pl = d.FindChildByClass("Players");
		if (!ws.Addr || !pl.Addr) {
			printf("[validate] dm=%llx workspace=%llx players=%llx\n",
				(unsigned long long)dm, (unsigned long long)ws.Addr, (unsigned long long)pl.Addr);
			return false;
		}

		const auto lp = memory->read<uintptr_t>(pl.Addr + Offsets::Player::LocalPlayer);
		if (!lp) { printf("[validate] no localplayer\n"); return false; }

		printf("[validate] dm=%llx ok\n", (unsigned long long)dm);
		return true;
	}

	bool applySet(const std::string& tag)
	{
		restoreOffsets();

		std::string why;
		if (Offsets::ApplyLocalDump((offsetsDir(tag).string() + "\\"), why) < kMinFields) {
			printf("[offsets] %s\n", why.c_str());
			return false;
		}

		Offsets::AppliedVersion = tag;
		Offsets::ClientVersion = tag;
		Structs::ClientVersion = tag;
		Offsets::RolledBack = (tag != Offsets::InstalledVersion);

		if (!validate()) {
			printf("[offsets] %s failed validation\n", tag.c_str());
			return false;
		}

		printf("[offsets] active build: %s%s\n", tag.c_str(),
			Offsets::RolledBack ? " (downgraded)" : "");

		if (Offsets::CacheResolved(tag)) printf("[offsets] cached %s\n", tag.c_str());
		return true;
	}

	bool attach()
	{
		g_dmCache = 0;
		if (!memory->find_process_id(app)) return false;
		if (!memory->attach_to_process(app)) return false;
		if (!memory->find_module_address(app)) return false;
		return true;
	}

	bool waitForGame(int seconds)
	{
		for (int i = 0; i < seconds * 2; ++i) {
			if (!isgamerunning(apptitle)) { Sleep(500); continue; }
			if (memory->IsConnected() && validate()) return true;
			Sleep(500);
		}
		return false;
	}

	bool init()
	{
		if (!attach()) {
			printf("unable to attach roblox.\n");
			return false;
		}

		const auto base = memory->get_module_address();
		if (!base) return false;

		const auto dm = resolveDataModel();
		if (!dm) { printf("datamodel pointer is null.\n"); return false; }

		const auto ve = memory->read<uintptr_t>(base + Offsets::VisualEngine::Pointer);
		if (!ve) { printf("visualengine pointer is null.\n"); return false; }

		Globals::dataModel = RBX::RbxInstance(dm);
		Globals::renderEngine = RBX::RenderEngine(ve);
		Globals::workspace = Globals::dataModel.FindChildByClass("Workspace");
		Globals::players = Globals::dataModel.FindChildByClass("Players");
		Globals::camera = Globals::workspace.FindChildByClass("Camera");

		const auto lp = memory->read<uintptr_t>(Globals::players.Addr + Offsets::Player::LocalPlayer);
		Globals::localPlayer = RBX::RbxInstance(lp);
		return true;
	}

	void thread()
	{
		while (Globals::running) {
			auto character = Globals::localPlayer.GetModelRef();
			if (character.Addr == 0) { Sleep(50); continue; }

			auto humanoid = character.FindChildByClass("Humanoid");
			if (humanoid.Addr == 0) { Sleep(50); continue; }

			if (variables::Local::speedEnabled) RBX::ModifyWalkSpeed(humanoid, variables::Local::walkSpeed);
			if (variables::Local::jumpEnabled) RBX::ModifyJumpPower(humanoid, variables::Local::jumpPower);

			static bool lastDesyncState = false;
			if (variables::Local::desyncEnabled != lastDesyncState) {
				auto baseAddr = memory->get_module_address();
				if (baseAddr) {
					auto desyncAddr = baseAddr + Desync::PhysicsSenderMaxBandwidthBps;
					if (variables::Local::desyncEnabled) memory->write<float>(desyncAddr, 0.0f);
					else memory->write<float>(desyncAddr, 5.431432847722991e-41f);
					lastDesyncState = variables::Local::desyncEnabled;
				}
			}
			Sleep(50);
		}
	}
}

std::int32_t main(int argc, char** argv)
{
	if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
		SetProcessDPIAware();

	timeBeginPeriod(1);
	SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
	{
		DWORD mmTask = 0;
		AvSetMmThreadCharacteristicsW(L"Games", &mmTask);
	}

	Config::Data cfg;
	Config::Load(cfg);

	showLog();

	Loader::LoaderWindow loader;
	loader.SetVerifier([](const std::string& u, const std::string& k, std::string& err) {
		if (Auth::Check(u, k)) return true;
		err = Auth::ErrorText();
		return false;
		});

	loader.SetResolver([&cfg](std::string& tag, std::string& reason) -> Loader::VersionState {
		const auto installed = GetInstalledClientVersion();
		if (installed.empty()) {
			reason = "could not read installed client version";
			return Loader::VersionState::Unavailable;
		}

		Offsets::InstalledVersion = installed;
		snapshotOffsets();

		// built-in table: this is the bootstrap, and also the normal path
		// while the client stays on this build. Mark every field so a
		// successful start caches the whole table to disk.
		if (Offsets::ClientVersion == installed) {
			Offsets::AppliedVersion = installed;
			Offsets::ResolvedNames.clear();
			for (auto& e : Offsets::Registry()) Offsets::ResolvedNames.push_back(e.name);
			printf("[offsets] built-in table for %s\n", installed.c_str());
			return Loader::VersionState::Ok;
		}

		// keep the window tidy before anything else
		Builds::Trim(3, installed);

		{
			std::string why;
			if (Offsets::ApplyLocalDump((offsetsDir(installed).string() + "\\"), why) >= kMinFields)
				return Loader::VersionState::Ok;
		}

		if (cfg.autoOffsets) {
			if (Offsets::RefreshFromRemote(installed, Offsets::CollectVersions(), reason, false,
				GetInstalledClientBuildTime()) >= kMinFields)
				return Loader::VersionState::Ok;
		}

		if (!cfg.autoDowngrade) {
			reason = "no offsets for " + installed + ", auto downgrade is off";
			return Loader::VersionState::Unavailable;
		}

		auto paired = Builds::Load();

		// already-downloaded builds first, newest first inside each group
		std::stable_sort(paired.begin(), paired.end(),
			[](const Builds::Entry& a, const Builds::Entry& b) {
				const bool ac = Downgrade::Available(a.tag);
				const bool bc = Downgrade::Available(b.tag);
				if (ac != bc) return ac;
				return a.added > b.added;
			});

		for (const auto& p : paired) {
			if (p.tag == installed) continue;
			if (!std::filesystem::exists(offsetsDir(p.tag) / "Offsets.hpp")) continue;

			tag = p.tag;
			reason = Downgrade::Available(p.tag)
				? "no offsets for " + installed
				: "no offsets for " + installed + ", build needs downloading";
			return Loader::VersionState::NeedsDowngrade;
		}

		reason = "no offsets for " + installed + " and no stored build";
		return Loader::VersionState::Unavailable;
		});

	bool authed = false;
	if (loader.Initialize()) authed = loader.RunBlocking();
	else authed = true;
	if (!authed) return 0;

	if (!isgamerunning(apptitle)) {
		showLog();
		printf("\n  Roblox is not running.\n  Open a game, then launch Cosmic again.\n\n");
		pauseLog();
		return 1;
	}

	std::string target = Offsets::InstalledVersion;

	if (loader.WantsDowngrade()) {
		target = loader.DowngradeTag();

		showLog();
		printf("\n  switching to %s\n\n", target.c_str());

		Downgrade::KillRoblox();

		std::filesystem::path exe;
		if (!Downgrade::Install(target, exe) || !Downgrade::Launch(exe)) {
			printf("  could not launch %s.\n", target.c_str());
			pauseLog();
			return 1;
		}

		for (int i = 0; i < 240 && !memory->IsConnected(); ++i)
			if (!attach()) Sleep(500);

		if (!memory->IsConnected()) {
			showLog();
			printf("unable to attach roblox.\n");
			pauseLog();
			return 1;
		}

		printf("  waiting for a game to load...\n");
		waitForGame(180);

		if (!applySet(target)) {
			showLog();
			printf("\n  could not apply offsets for %s.\n\n", target.c_str());
			pauseLog();
			return 1;
		}
	}
	else {
		if (!attach()) {
			showLog();
			printf("unable to attach roblox.\n");
			pauseLog();
			return 1;
		}
		if (!validate()) {
			showLog();
			printf("\n  offsets resolved but the chain does not validate.\n\n");
			pauseLog();
			return 1;
		}
		if (Offsets::CacheResolved(target)) printf("[offsets] cached %s\n", target.c_str());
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
		printf("[+] attached to %s\n[*] press right shift to toggle the menu\n\n",
			Offsets::AppliedVersion.c_str());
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

	const double frameBudget = 1.0 / 240.0;
	auto frameStart = std::chrono::steady_clock::now();

	LARGE_INTEGER qf{};
	QueryPerformanceFrequency(&qf);

	while (memory->IsConnected() && Globals::running) {
		if (!isgamerunning(apptitle)) break;

		if (GetForegroundWindow() == FindWindowW(nullptr, apptitle) &&
			(GetAsyncKeyState(kMenuKey) & 1)) {
			variables::menuOpen = !variables::menuOpen;
		}

		if (Globals::renderEngine.Addr == 0 || Globals::players.Addr == 0 || Globals::localPlayer.Addr == 0) {
			Sleep(50);
			continue;
		}

		LARGE_INTEGER q0{}, q1{}, q2{};
		QueryPerformanceCounter(&q0);

		overlay.BeginFrame();

		ImDrawList* drawList = ImGui::GetBackgroundDrawList();
		W2S::Capture();
		PlayerCache::updateplayers();
		Fly::Update();

		const auto viewMatrix = Globals::renderEngine.GetViewMat();

		Visuals::RenderESP(drawList, viewMatrix);
		Aimbot::RunAimbot(viewMatrix);
		Aimbot::RunTrigger(viewMatrix);
		Test::Run(viewMatrix);

		QueryPerformanceCounter(&q1);

		overlay.RenderMenu();
		overlay.EndFrame();

		QueryPerformanceCounter(&q2);

		const auto ms = [&](const LARGE_INTEGER& a, const LARGE_INTEGER& b) {
			return static_cast<float>(static_cast<double>(b.QuadPart - a.QuadPart)
				* 1000.0 / static_cast<double>(qf.QuadPart));
			};

		Perf::readMs.store(Perf::readMs.load() * 0.9f + ms(q0, q1) * 0.1f);
		Perf::frameMs.store(Perf::frameMs.load() * 0.9f + ms(q0, q2) * 0.1f);
		++Perf::frames;

		for (;;) {
			const double spent = std::chrono::duration<double>(
				std::chrono::steady_clock::now() - frameStart).count();
			if (spent >= frameBudget) break;
			if (frameBudget - spent > 0.0015) Sleep(1);
			else Sleep(0);
		}
		frameStart = std::chrono::steady_clock::now();
	}

	Globals::running = false;
	Aimbot::Stop();
	Fly::Release();
	timeEndPeriod(1);
	if (tpThread.joinable()) tpThread.join();
	if (localThread.joinable()) localThread.join();
	if (animThread.joinable()) animThread.detach();

	overlay.Cleanup();
	return 0;
}