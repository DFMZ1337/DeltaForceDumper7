// Entry point of the Delta Force SDK dumper.
//
// The body of MainThread() is Dumper-7's original entry point with five
// deliberate changes:
//   * stdout/stderr are redirected into a log next to the DLL instead of a
//     console, so nothing pops up on the desktop;
//   * the module is unhooked from the PEB/LDR and its PE headers are wiped
//     right after the log path is resolved (HideDll);
//   * the engine layer is swapped for DF:: (DFCompat.cpp) which hard-codes the
//     Delta Force layouts instead of sigscanning for them;
//   * the SDK lands in <DLL directory>\DeltaForceSDK and game name/version are
//     hard-coded because ProcessEvent on KismetSystemLibrary is not reachable;
//   * a vectored exception handler turns a fault inside the dumper into a log
//     line plus a dead dumper thread -- the game process keeps running.

#include <Windows.h>
#include <cstdio>
#include <iostream>
#include <chrono>
#include <string>

#include "df/DFCompat.h"
#include "df/HideDll.h"

#include "Generators/CppGenerator.h"
#include "Generators/MappingGenerator.h"
#include "Generators/IDAMappingGenerator.h"
#include "Generators/DumpspaceGenerator.h"

#include "Generators/Generator.h"

// 0 = stay visible in the loader list while the dump is being brought up.
#ifndef HIDE_DLL
#define HIDE_DLL 0
#endif

namespace
{
	// Only this thread's faults are ours. The host game raises SEH exceptions of
	// its own all the time (ACE, the engine, third-party DRMs); terminating those
	// threads would take the game down with us.
	DWORD g_DumperThreadId = 0;

	LONG WINAPI DfVectoredHandler(PEXCEPTION_POINTERS Info)
	{
		if (GetCurrentThreadId() != g_DumperThreadId)
			return EXCEPTION_CONTINUE_SEARCH;

		// A __try/__except guard is live: let SEH unwind and let the guard recover.
		if (DF::g_GuardDepth > 0)
			return EXCEPTION_CONTINUE_SEARCH;

		const DWORD Code = Info->ExceptionRecord->ExceptionCode;

		// 0xC0000005 AV, 0xC0000094 int div by zero, 0xC00000FD stack overflow
		if (Code != 0xC0000005 && Code != 0xC0000094 && Code != 0xC00000FD)
			return EXCEPTION_CONTINUE_SEARCH;

		// Resolve the faulting module from inside the process: external module
		// enumeration is blocked by the anti-cheat, so the address stays a
		// mystery otherwise.
		wchar_t ModName[MAX_PATH] = { 0 };
		HMODULE ModBase = nullptr;

		if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			reinterpret_cast<LPCWSTR>(Info->ExceptionRecord->ExceptionAddress), &ModBase) && ModBase != nullptr)
		{
			GetModuleFileNameW(ModBase, ModName, MAX_PATH);

			if (wchar_t* Slash = wcsrchr(ModName, L'\\'))
				wmemmove(Slash + 1, ModName, wcslen(ModName) + 1);
		}

		const unsigned long long Rva = ModBase
			? static_cast<unsigned long long>(reinterpret_cast<uint64_t>(Info->ExceptionRecord->ExceptionAddress) - reinterpret_cast<uint64_t>(ModBase))
			: 0ull;

		DF::Log("\n!! FAULT 0x%08X at 0x%p mod=%ls rva=0x%llX phase=%s\n",
			Code,
			Info->ExceptionRecord->ExceptionAddress,
			ModName[0] ? ModName : L"?",
			Rva,
			DF::CurrentPhase());

		if (Code == 0xC0000005 && Info->ExceptionRecord->NumberParameters >= 2)
		{
			DF::Log("!! access op=%llu addr=0x%p\n",
				static_cast<unsigned long long>(Info->ExceptionRecord->ExceptionInformation[0]),
				reinterpret_cast<void*>(Info->ExceptionRecord->ExceptionInformation[1]));
		}

		DF::Log("!! dumper thread stopped; game left running\n");

		TerminateThread(GetCurrentThread(), 1);
		return EXCEPTION_CONTINUE_SEARCH;
	}

	DWORD MainThread(HMODULE Module)
	{
		g_DumperThreadId = GetCurrentThreadId();

		/* Give the dump a window to talk in: a scrolling trace plus a status line
		   pinned to the bottom row with live progress. */
		DF::ConsoleInit();

		/* A second copy of the dumper must not start: every copy scanned its own
		   object table, and two threads walking the client's reflection data at
		   once is exactly how the "impossible" mid-dump faults were produced
		   while several test builds were stacked in one process. */
		static HANDLE InstanceMutex = CreateMutexW(nullptr, FALSE, L"Global\\DeltaForceSDKDumper");

		if (InstanceMutex != nullptr && GetLastError() == ERROR_ALREADY_EXISTS)
		{
			/* The previous dumper thread is terminated on every fault, and its
			   mutex becomes abandoned. Only abort when the previous instance is
			   actually still running. */
			const DWORD WaitResult = WaitForSingleObject(InstanceMutex, 0);

			if (WaitResult == WAIT_ABANDONED || WaitResult == WAIT_OBJECT_0)
			{
				ReleaseMutex(InstanceMutex);
				DF::Log("[!] previous dumper instance was dead, reusing this process\n");
			}
			else
			{
				DF::Log("[!] another dumper instance is already running, aborting this one\n");
				return 0;
			}
		}

		AddVectoredExceptionHandler(1, &DfVectoredHandler);

		DF::SetPhase("df-init");
		DF::Init();

		DF::Log("=== Delta Force SDK Dumper ===\n");
		DF::Log("DLL        : %ws\n", DF::DllDir());
		DF::Log("ImageBase  : 0x%p\n", reinterpret_cast<void*>(DF::g_ImageBase));
		DF::Log("ImageSize  : 0x%llX\n", DF::g_ImageSize);
		DF::Log("NamePool   : 0x%llX\n", DF::g_Pool);
		DF::Log("Objects    : %zu\n\n", DF::g_Objects.size());

		std::cerr << "### Delta Force SDK Dumper ###\n";
		std::cerr << "SDK root  : " << DF::SdkRootPath().string() << "\n";
		std::cerr << "ImageBase : " << reinterpret_cast<void*>(DF::g_ImageBase) << "\n";
		std::cerr << "NamePool  : " << reinterpret_cast<void*>(DF::PoolAddress()) << "\n";
		std::cerr << "Objects   : " << DF::g_Objects.size() << "\n\n";
		std::cerr.flush();

		Settings::Generator::SDKGenerationPath = DF::SdkRootPath().parent_path().string();
		CppGenerator::MainFolderName = DF::SdkRootPath().filename().string();

		auto DumpStartTime = std::chrono::high_resolution_clock::now();

		DF::SetPhase("init-engine-core");
		Generator::InitEngineCore();

		DF::SetPhase("init-internal");
		Generator::InitInternal();
		if (DF::g_PhaseFailed)
		{
			DF::Log("[!] init-internal failed; skipping generation\n");
			std::cerr << "[!] init-internal failed, see DFDLLDumper.log" << std::endl;
			return 0;
		}

		DF::SetPhase("generate");
		Settings::Generator::GameName    = "Delta Force";
		Settings::Generator::GameVersion = "PC";

		std::cerr << "GameName    : " << Settings::Generator::GameName << "\n";
		std::cerr << "GameVersion : " << Settings::Generator::GameVersion << "\n";
		std::cerr << "SDK output  : " << DF::SdkRootPath() << "\n\n";
		std::cerr.flush();

		DF::SetPhase("generate-cpp");
		try
		{
			Generator::Generate<CppGenerator>();
		}
		catch (const std::exception& Ex)
		{
			DF::Log("[!] CppGenerator threw: %s\n", Ex.what());
		}
		catch (...)
		{
			DF::Log("[!] CppGenerator threw unknown\n");
		}

		DF::SetPhase("generate-mapping");
		try
		{
			Generator::Generate<MappingGenerator>();
		}
		catch (...) { DF::Log("[!] MappingGenerator threw\n"); }

		DF::SetPhase("generate-ida");
		try
		{
			Generator::Generate<IDAMappingGenerator>();
		}
		catch (...) { DF::Log("[!] IDAMappingGenerator threw\n"); }

		DF::SetPhase("generate-dumpspace");
		try
		{
			Generator::Generate<DumpspaceGenerator>();
		}
		catch (...) { DF::Log("[!] DumpspaceGenerator threw\n"); }

		auto DumpFinishTime = std::chrono::high_resolution_clock::now();
		std::chrono::duration<double, std::milli> DumpTime = DumpFinishTime - DumpStartTime;

		std::cerr << "\nGenerating SDK took (" << DumpTime.count() << "ms)\n";
		std::cerr.flush();
		DF::Log("\nSDK written to %ws (%.0f ms)\n", DF::SdkRootPath().c_str(), DumpTime.count());
		DF::SetPhase("idle");

		// Stay resident until F6 is pressed, then leave cleanly so the injected
		// image can be unloaded again.
		while (true)
		{
			if (GetAsyncKeyState(VK_F6) & 1 || Settings::Config::bShouldAutoUnload)
			{
				std::cerr.flush();
				FreeLibraryAndExitThread(Module, 0);
			}

			Sleep(100);
		}

		return 0;
	}
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved)
{
	if (reason == DLL_PROCESS_ATTACH)
	{
		DisableThreadLibraryCalls(hModule);

		// The module handle from the loader is the only path source that survives
		// HideDll, and the log must exist before the PE headers are wiped.
		DF::SetDllDirFromModule(hModule);
		DF::Log("=== DFDLLDumper attach (module 0x%p) ===\n", hModule);
		DF::InstallVeh();

		// HIDE_DLL=0 keeps the module visible in the loader list; flip it to 1 once
		// the dump itself is proven to work inside the target.
#if HIDE_DLL
		HideDll Guard(hModule);
		Guard.RemoveLDR();
		Guard.RemoveMAP();
		Guard.RemovePEH();
#endif

		CreateThread(nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(MainThread), hModule, 0, nullptr);
	}

	return TRUE;
}
