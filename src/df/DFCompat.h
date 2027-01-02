#pragma once
//
// DFCompat - Delta Force adaptation layer for Dumper-7.
//
// Dumper-7 assumes a stock Unreal Engine: it locates GObjects / GNames by
// walking the classic FUObjectArray / FNamePool structures and resolves every
// UObject field through the offsets produced by its signature-based
// OffsetFinder. Delta Force breaks all three assumptions:
//
//   * the object array is not where (or what) UE expects, and the client is
//     protected against foreign module enumeration;
//   * every FNameEntry string is XOR-encrypted with a key derived from the
//     entry length, so the pool can not be validated with plain "None";
//   * the whole UObject graph is re-laid-out, so every Off:: value is wrong.
//
// This layer replaces only the *data sources*. The Generator layer (and thus
// the produced SDK) stays byte-for-byte Dumper-7 compatible.
//
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

namespace DF
{
	// ---------------------------------------------------------------- state
	extern uint64_t g_ImageBase;
	extern uint64_t g_ImageSize;
	extern uint64_t g_Pool;        // address of FNameEntryAllocator body
	extern bool     bReady;
	extern bool     g_PhaseFailed;
	extern bool     bVerbose;

	/* >0 while a __try/__except guard is live on the dumper thread. The vectored
	   handler must let those exceptions through so the SEH guard can recover
	   instead of killing the thread. Plain global: manually mapped DLLs have no
	   TLS slot, so a thread_local would read the host's TLS data instead. */
	extern int g_GuardDepth;
	/* Thread id of the dumper's own worker. Only its faults belong in the log;
	   the host game raises SEH exceptions on its own threads all the time. */
	extern DWORD g_DumperThreadId;

	// ---------------------------------------------------------------- paths
	// Resolved from the module handle of this DLL, so they work no matter what
	// the host's working directory is.
	void                        SetDllDirFromModule(HMODULE Module);
	void                        EnsureDirs();
	void                        RedirectStdio();
	const wchar_t*              DllDir();
	const std::filesystem::path& SdkRootPath();

	// ---------------------------------------------------------------- console
	/* The dumper runs inside the game, so it has no console of its own. These
	   give it one: a scrolling trace area plus a status line pinned to the last
	   visible row, which is where dump progress lives. */
	void ConsoleInit();
	void ConsoleShutdown();
	void ConsoleWrite(const char* Text);
	void ConsoleStatus(const char* Text);

	// ------------------------------------------------------------ diagnostics
	// Logs the faulting rip of every access violation the dumper swallows, so a
	// SEH-protected bad read still leaves a trace of where it came from.
	void        InstallVeh();
	// Re-resolves every slot of this manual-mapped module's import table through
	// the real GetProcAddress (the injector leaves api-ms-win-* forwarders such
	// as KERNEL32!InitOnceBeginInitialize pointing at their import-name RVA).
	void        HealImports(HMODULE SelfModule);
	// Set before every stage so a crash in the log always names the stage that
	// died. The vectored handler in Main.cpp writes it out before killing the
	// dumper thread (the game itself is never brought down).
	void        SetPhase(const char* Phase);
	const char* CurrentPhase();

	struct ObjRec
	{
		uint64_t Address;
		uint64_t Class;
		uint64_t Outer;
		uint32_t NameId;
	};

	extern std::vector<ObjRec> g_Objects;

	// ----------------------------------------------------------------- init
	void  Init();                  // resolve image base/size, open log, locate pool
	void  Log(const char* Fmt, ...);
	void  LogW(const wchar_t* Fmt, ...);

	// ------------------------------------------------------------- memory io
	bool  Read(uint64_t Address, void* Buffer, size_t Size);
	template <typename T>
	inline T Rd(uint64_t Address, T Default = T())
	{
		T value = Default;
		if (!Read(Address, &value, sizeof(T)))
			return Default;
		return value;
	}

	// ----------------------------------------------------------- name system
	uint8_t XorKey(uint32_t Len);
	bool    DecodeEntry(uint64_t Entry, std::wstring& Out);
	bool    NameW(uint32_t Id, std::wstring& Out);
	bool    LocatePool();

	// -------------------------------------------------------- object system
	bool BuildObjectTable();

	// ------------------------------------------------------- offset plumbing
	void ApplyOffsets();           // fills every Off:: value for this client
	void InitFNameStatics();       // installs FName::ToStr / GetNameEntryFromName

	// UClass::ClassCastFlags and friends are not known ahead of time; these
	// probe them from live data instead of trusting a version constant.
	void ProbeClassOffsets();
	void ProbeFunctionOffsets();
	void ProbeEnumOffsets();

	// The SDK generator needs UObject::InternalIndex to be consistent with the
	// table we hand out; store the scan index inside the record lookup.
	int32_t IndexOfObject(uint64_t Address);

	// ------------------------------------------------- Dumper-7 integration
	// Every one of these is called from a patched Dumper-7 entry point.
	bool        IsDeltaForce();
	uint64_t    PoolAddress();
	void*       ObjectAt(int32_t Index);
	void*       NameEntryById(int32_t Id);
	uint8_t*    FakeObjectArray();
	std::wstring ToStr(const void* Name);

	// Body of the generated SDK's 'uintptr_t InSDKUtils::GetImageBase()'. The SDK
	// offsets we bake are relative to THIS module (the fake object table lives in
	// here), so GetImageBase has to resolve this module too.
	const char* GetImageBaseBody();

	// Reads a pointer-sized field and returns it only when it really points at a
	// live object (non-null, readable, and carrying a vtable inside the game
	// image). Dumper-7 walks SuperStruct / Children / ChildProperties / Next
	// chains with raw dereferences; on a client this loosely typed that walk
	// ends in an access violation, so those four get routed through here.
	uint64_t    SafeObjectPtr(uint64_t Slot);
}
