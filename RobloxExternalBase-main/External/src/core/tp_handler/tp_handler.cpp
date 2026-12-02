#include "tp_handler.h"

#include <chrono>
#include <thread>
#include <windows.h>

#include "../globals/globals.h"
#include "../../memory/memory.h"
#include "../../sdk/offsets.h"
#include "../../sdk/sdk.h"

namespace {
	void reset_globals()
	{
		Globals::dataModel = RBX::RbxInstance(0);
		Globals::renderEngine = RBX::RenderEngine(0);
		Globals::workspace = RBX::RbxInstance(0);
		Globals::players = RBX::RbxInstance(0);
		Globals::camera = RBX::RbxInstance(0);
		Globals::localPlayer = RBX::RbxInstance(0);
	}

	// same chain main.cpp uses. the FakeDataModel static no longer points at
	// the fake datamodel on this build, so it comes off the visual engine
	uintptr_t findDataModel()
	{
		const auto base = memory->get_module_address();
		if (!base) return 0;

		const auto ve = memory->read<uintptr_t>(base + Offsets::VisualEngine::Pointer);
		if (!ve) return 0;

		const auto fdm = memory->read<uintptr_t>(ve + Offsets::VisualEngine::FakeDataModel);
		if (!memory_t::is_valid(fdm)) return 0;

		auto shaped = [](uintptr_t v) {
			if (!memory_t::is_valid(v)) return false;
			RBX::RbxInstance c(v);
			return c.FindChildByClass("Workspace").Addr != 0 &&
				c.FindChildByClass("Players").Addr != 0;
			};

		const auto direct = memory->read<uintptr_t>(fdm + Offsets::FakeDataModel::RealDataModel);
		if (shaped(direct)) return direct;

		for (uintptr_t off = 0x40; off <= 0x400; off += 8) {
			const auto v = memory->read<uintptr_t>(fdm + off);
			if (shaped(v)) return v;
		}
		return 0;
	}
}

void Core::tp_handler::thread()
{
	while (Globals::running) {
		if (!memory->IsConnected()) {
			Globals::running = false;
			break;
		}

		if (!FindWindowW(NULL, L"Roblox")) {
			Globals::running = false;
			break;
		}

		auto baseAddr = memory->get_module_address();
		if (!baseAddr) {
			reset_globals();
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
			continue;
		}

		auto visualEngine = memory->read<uintptr_t>(baseAddr + Offsets::VisualEngine::Pointer);
		auto dataModelPtr = findDataModel();

		if (!dataModelPtr || !visualEngine) {
			reset_globals();
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
			continue;
		}

		Globals::dataModel = RBX::RbxInstance(dataModelPtr);
		Globals::renderEngine = RBX::RenderEngine(visualEngine);
		Globals::workspace = Globals::dataModel.FindChildByClass("Workspace");
		Globals::players = Globals::dataModel.FindChildByClass("Players");

		if (Globals::workspace.Addr == 0 || Globals::players.Addr == 0) {
			Globals::camera = RBX::RbxInstance(0);
			Globals::localPlayer = RBX::RbxInstance(0);
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
			continue;
		}

		Globals::camera = RBX::RbxInstance(
			memory->read<uintptr_t>(Globals::workspace.Addr + Offsets::Workspace::CurrentCamera));

		auto localPlayerAddr = memory->read<uintptr_t>(Globals::players.Addr + Offsets::Player::LocalPlayer);
		Globals::localPlayer = RBX::RbxInstance(localPlayerAddr);

		std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}
}