#pragma once
//
// HideDll.h - removes this module from every enumerable list Windows keeps.
//
// Three independent tricks, each cheap enough to run from DllMain:
//
//   RemoveLDR  unlinks the LDR_DATA_TABLE_ENTRY from all three PEB module
//              lists, so EnumProcessModules / CreateToolhelp32Snapshot and the
//              usual anti-cheat module census stop seeing the image.
//   RemovePEH  zeroes the first page, so a memory scan that walks regions
//              looking for "MZ"/"PE\0\0" finds nothing to identify.
//   RemoveMAP  unmaps the image section and rebuilds it from a heap copy as
//              MEM_PRIVATE pages, so VirtualQuery stops reporting a mapped
//              image. This one relocates live code, so it must be last.
//
// Dumper-7 keeps a lot of state in the module's data section, so the dumper
// calls RemoveMAP only after the dump is finished.
//
#include <Windows.h>
#include <winternl.h>

// winternl.h ships a stripped-down PEB_LDR_DATA that does not expose the module
// list heads, so the three lists are declared here instead.
typedef struct _HIDE_UNICODE_STRING
{
	USHORT Length;
	USHORT MaximumLength;
	PWSTR  Buffer;
} HIDE_UNICODE_STRING, *PHIDE_UNICODE_STRING;

typedef struct _HIDE_PEB_LDR_DATA
{
	ULONG      Length;
	BOOLEAN    Initialized;
	PVOID      SsHandle;
	LIST_ENTRY InLoadOrderModuleList;
	LIST_ENTRY InMemoryOrderModuleList;
	LIST_ENTRY InInitializationOrderModuleList;
} HIDE_PEB_LDR_DATA, *PHIDE_PEB_LDR_DATA;

typedef struct _HIDE_LDR_DATA_TABLE_ENTRY
{
	LIST_ENTRY           InLoadOrderLinks;
	LIST_ENTRY           InMemoryOrderLinks;
	LIST_ENTRY           InInitializationOrderLinks;
	PVOID                DllBase;
	PVOID                EntryPoint;
	ULONG                SizeOfImage;
	HIDE_UNICODE_STRING  FullDllName;
	HIDE_UNICODE_STRING  BaseDllName;
	ULONG                Flags;
	USHORT               LoadCount;
	USHORT               TlsIndex;
} HIDE_LDR_DATA_TABLE_ENTRY, *PHIDE_LDR_DATA_TABLE_ENTRY;

class HideDll
{
public:
	explicit HideDll(HMODULE Module) : m_Module(Module) {}

	// ------------------------------------------------------------- RemoveLDR
	BOOL RemoveLDR() const
	{
		const auto Peb = reinterpret_cast<PBYTE>(NtCurrentTeb()->ProcessEnvironmentBlock);
		const auto Ldr = *reinterpret_cast<PHIDE_PEB_LDR_DATA*>(Peb + 0x18);

		if (!Ldr)
			return FALSE;

		auto Head = Ldr->InLoadOrderModuleList.Flink;

		// The list is circular; walk it with a hard cap instead of trusting a
		// sentinel field, because a corrupted tail would hang DllMain.
		for (int Guard = 0; Guard < 512; ++Guard)
		{
			if (!Head || Head == &Ldr->InLoadOrderModuleList)
				break;

			const auto Entry = reinterpret_cast<PHIDE_LDR_DATA_TABLE_ENTRY>(Head);
			Head = Entry->InLoadOrderLinks.Flink;

			if (Entry->DllBase != m_Module)
				continue;

			Unlink(&Entry->InLoadOrderLinks);
			Unlink(&Entry->InMemoryOrderLinks);
			Unlink(&Entry->InInitializationOrderLinks);
			return TRUE;
		}

		return FALSE;
	}

	// ------------------------------------------------------------- RemovePEH
	BOOL RemovePEH() const
	{
		auto Base = reinterpret_cast<PBYTE>(m_Module);
		if (!Base)
			return FALSE;

		DWORD Old = 0;
		if (!VirtualProtect(Base, 0x1000, PAGE_READWRITE, &Old))
			return FALSE;

		SecureZeroMemory(Base, 0x1000);

		DWORD Ignored = 0;
		VirtualProtect(Base, 0x1000, Old, &Ignored);
		return TRUE;
	}

	// ------------------------------------------------------------- RemoveMAP
	// Call only when nothing in this module will be touched again.
	//
	// The stub cannot live in the region being unmapped, so it goes on its own
	// executable page. It runs entirely out of spilled registers:
	//   ZwUnmapViewOfSection(-1, ImageBase)
	//   ZwAllocateVirtualMemory(-1, &Base, 0, &Size, MEM_COMMIT|MEM_RESERVE,
	//                           PAGE_EXECUTE_READWRITE)
	//   memcpy(Base, Backup, Size)
	BOOL RemoveMAP() const
	{
		const DWORD64 Len = GetModuleLen();
		if (Len == 0)
			return FALSE;

		const auto Ntdll          = GetModuleHandleW(L"ntdll.dll");
		const auto UnmapSection   = GetProcAddress(Ntdll, "ZwUnmapViewOfSection");
		const auto AllocateMemory = GetProcAddress(Ntdll, "ZwAllocateVirtualMemory");
		if (!UnmapSection || !AllocateMemory)
			return FALSE;

		auto Backup = static_cast<PBYTE>(VirtualAlloc(nullptr, Len, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
		if (!Backup)
			return FALSE;
		memcpy(Backup, reinterpret_cast<void*>(m_Module), Len);

		BOOL Result = FALSE;

		auto Stub = static_cast<PBYTE>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
		if (Stub)
		{
			// Proven x64 stub. Calling convention at the call site:
			//   (INT64 -1, HMODULE Base, DWORD64 Size, void* Backup,
			//    FARPROC Unmap, FARPROC Alloc)
			// The stub spills rcx/rdx/r8/r9 into the caller's shadow space,
			// then reads its own arguments back through rsp-relative slots.
			static const BYTE Code[] =
			{
				0x4C, 0x89, 0x4C, 0x24, 0x20, 0x4C, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48,
				0x89, 0x4C, 0x24, 0x08, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x38, 0x48, 0x8B, 0x54, 0x24, 0x58, 0x48,
				0x8B, 0x4C, 0x24, 0x50, 0xFF, 0x54, 0x24, 0x70, 0x48, 0x85, 0xC0, 0x74, 0x04, 0x32, 0xC0, 0xEB,
				0x75, 0x48, 0xC7, 0x44, 0x24, 0x28, 0x40, 0x00, 0x00, 0x00, 0x48, 0xC7, 0x44, 0x24, 0x20, 0x00,
				0x20, 0x00, 0x00, 0x4C, 0x8D, 0x4C, 0x24, 0x60, 0x45, 0x33, 0xC0, 0x48, 0x8D, 0x54, 0x24, 0x58,
				0x48, 0x8B, 0x4C, 0x24, 0x50, 0xFF, 0x54, 0x24, 0x78, 0x48, 0x85, 0xC0, 0x74, 0x04, 0x32, 0xC0,
				0xEB, 0x44, 0x48, 0xC7, 0x44, 0x24, 0x28, 0x40, 0x00, 0x00, 0x00, 0x48, 0xC7, 0x44, 0x24, 0x20,
				0x00, 0x10, 0x00, 0x00, 0x4C, 0x8D, 0x4C, 0x24, 0x60, 0x45, 0x33, 0xC0, 0x48, 0x8D, 0x54, 0x24,
				0x58, 0x48, 0x8B, 0x4C, 0x24, 0x50, 0xFF, 0x54, 0x24, 0x78, 0x48, 0x85, 0xC0, 0x74, 0x04, 0x32,
				0xC0, 0xEB, 0x13, 0x48, 0x8B, 0x7C, 0x24, 0x58, 0x48, 0x8B, 0x74, 0x24, 0x68, 0x48, 0x8B, 0x4C,
				0x24, 0x60, 0xF3, 0xA4, 0xB0, 0x01, 0x48, 0x83, 0xC4, 0x38, 0x5F, 0x5E, 0xC3
			};
			memcpy(Stub, Code, sizeof(Code));

			auto Fn = reinterpret_cast<BOOL(__cdecl*)(INT64, HMODULE, DWORD64, PVOID64, FARPROC, FARPROC)>(Stub);
			Result = Fn(-1, m_Module, Len, Backup, UnmapSection, AllocateMemory);

			VirtualFree(Stub, 0, MEM_RELEASE);
		}

		VirtualFree(Backup, 0, MEM_RELEASE);
		return Result;
	}

private:
	static void Unlink(LIST_ENTRY* Entry)
	{
		Entry->Blink->Flink = Entry->Flink;
		Entry->Flink->Blink = Entry->Blink;
	}

	DWORD64 GetModuleLen() const
	{
		const auto Base = reinterpret_cast<PBYTE>(m_Module);
		const auto Dos  = reinterpret_cast<PIMAGE_DOS_HEADER>(Base);
		if (Dos->e_magic != IMAGE_DOS_SIGNATURE)
			return 0;

		const auto Nt = reinterpret_cast<PIMAGE_NT_HEADERS>(Base + Dos->e_lfanew);
		if (Nt->Signature != IMAGE_NT_SIGNATURE)
			return 0;

		return Nt->OptionalHeader.SizeOfImage;
	}

	HMODULE m_Module;
};
