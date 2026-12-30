//
// DFCompat.cpp - Delta Force adaptation layer for Dumper-7.
//
#include "DFCompat.h"

#include <Windows.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cwchar>
#include <algorithm>
#include <thread>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <filesystem>

#include "Settings.h"
#include "Engine/Public/OffsetFinder/Offsets.h"

// MSVC helper: address of the image that contains this code.
extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace DF
{
	// ------------------------------------------------------------------ state
	uint64_t g_ImageBase = 0;
	uint64_t g_ImageSize = 0;
	uint64_t g_Pool      = 0;
	bool     bReady      = false;
	bool     g_PhaseFailed = false;
	// thread_local: the SEH guard only ever protects the calling thread, and
	// an interlocked counter here dominated the dump's alignment pass.
	thread_local int g_GuardDepth = 0;
	bool     bVerbose    = true;

	std::vector<ObjRec> g_Objects;

	// internal bookkeeping
	namespace
	{
		wchar_t   g_LogPath[MAX_PATH] = { 0 };
		wchar_t   g_DllDir[MAX_PATH]  = { 0 };
		std::mutex g_LogMutex;
		std::mutex g_NameMutex;
		std::unordered_map<uint32_t, std::wstring> g_NameCache;
		std::unordered_map<std::wstring, uint64_t> g_PathCache;
		uint32_t  g_PoolChunkShift = 18;   // id >> 18 == chunk
		uint32_t  g_PoolChunkMask  = 0x3FFFF;
		uint32_t  g_EntryStride    = 2;
		int32_t   g_ObjectCount    = 0;    // fake FUObjectArray header
		int32_t   g_ObjectMax      = 0;
		uint8_t   g_FakeObjArray[0x40] = { 0 };

		void EnsureDirsImpl()
		{
			if (g_LogPath[0])
				return;

			HMODULE self = reinterpret_cast<HMODULE>(&__ImageBase);
			DWORD n = GetModuleFileNameW(self, g_LogPath, MAX_PATH);
			if (n == 0 || n >= MAX_PATH)
			{
				wcsncpy_s(g_LogPath, L"DFDLLDumper.log", _TRUNCATE);
				wcsncpy_s(g_DllDir, L".", _TRUNCATE);
				return;
			}

			// split directory from the module path
			wchar_t* slash = wcsrchr(g_LogPath, L'\\');
			if (slash)
			{
				*slash = 0;
				wcsncpy_s(g_DllDir, g_LogPath, _TRUNCATE);
				wcsncpy_s(g_LogPath, MAX_PATH, g_DllDir, _TRUNCATE);
				wcscat_s(g_LogPath, L"\\DFDLLDumper.log");
			}
			else
			{
				wcsncpy_s(g_DllDir, L".", _TRUNCATE);
				wcsncpy_s(g_LogPath, L"DFDLLDumper.log", _TRUNCATE);
			}
		}
	}

	void EnsureDirs()
	{
		EnsureDirsImpl();
	}

	// The module handle handed to DllMain is the only reliable source: __ImageBase
	// stops resolving as soon as HideDll drops the loader entry.
	void SetDllDirFromModule(HMODULE Module)
	{
		if (g_LogPath[0])
			return;

		wchar_t Path[MAX_PATH] = { 0 };
		DWORD n = GetModuleFileNameW(Module, Path, MAX_PATH);
		if (n == 0 || n >= MAX_PATH)
		{
			wchar_t Cur[MAX_PATH] = { 0 };
			if (!GetCurrentDirectoryW(MAX_PATH, Cur))
				wcscpy_s(Cur, L"C:");
			wcsncpy_s(g_DllDir, Cur, _TRUNCATE);
			swprintf_s(g_LogPath, L"%s\\DFDLLDumper.log", Cur);
			return;
		}

		wchar_t* slash = wcsrchr(Path, L'\\');
		if (slash)
			*slash = 0;

		wcsncpy_s(g_DllDir, Path, _TRUNCATE);
		swprintf_s(g_LogPath, L"%s\\DFDLLDumper.log", Path);
	}

	// std::cerr / printf inside Dumper-7 all end up in the log this way.
	void RedirectStdio()
	{
		EnsureDirsImpl();
		if (!g_LogPath[0])
			return;

		FILE* f = nullptr;
		_wfreopen_s(&f, g_LogPath, L"a", stdout);
		_wfreopen_s(&f, g_LogPath, L"a", stderr);
	}

	namespace
	{
		const char* g_Phase = "boot";
	}

	void SetPhase(const char* Phase)
	{
		g_Phase = Phase;
		Log("[phase] %s\n", Phase);

		char Status[256] = { 0 };
		_snprintf_s(Status, sizeof(Status), _TRUNCATE, "phase: %s", Phase);
		ConsoleStatus(Status);
	}

	const char* CurrentPhase()
	{
		return g_Phase;
	}

	const wchar_t* DllDir()
	{
		EnsureDirsImpl();
		return g_DllDir;
	}

	const std::filesystem::path& SdkRootPath()
	{
		EnsureDirsImpl();
		static std::filesystem::path Root;
		if (Root.empty())
			Root = std::filesystem::path(g_DllDir) / L"DeltaForceSDK";
		return Root;
	}
	const wchar_t* DllDirectory()
	{
		EnsureDirsImpl();
		return g_DllDir;
	}

	void Log(const char* Fmt, ...)
	{
		if (!bVerbose)
			return;

		/*
		 * Every line here costs a CreateFile/WriteFile/CloseHandle triple.  The
		 * per-object and per-struct traces fire tens of thousands of times on a
		 * 112k-struct client, which buries the log and stalls the dump inside the
		 * client's own file monitoring, so they are filtered by format-string
		 * prefix instead of by editing the call sites.  Phase markers still land.
		 */
		static const char* const kHotPrefixes[] =
		{
			"[dep", "[em-e]", "[cyc]", "[oe]",
			"[sm] enter", "[sm] collect ", "[sm] sizes ",
			"[cg] cls ", "[cg] stage ", "[cg] fn ",
			"[pkg] %llu objects", "[pkg] package map limit", "[pkg] scan #",
		};

		for (const char* Prefix : kHotPrefixes)
		{
			if (strncmp(Fmt, Prefix, strlen(Prefix)) == 0)
				return;
		}

		EnsureDirsImpl();

		char msg[1024] = { 0 };
		va_list ap;
		va_start(ap, Fmt);
		_vsnprintf_s(msg, sizeof(msg), _TRUNCATE, Fmt, ap);
		va_end(ap);

		SYSTEMTIME st;
		GetLocalTime(&st);

		char line[1200] = { 0 };
		_snprintf_s(line, sizeof(line), _TRUNCATE, "[%02d:%02d:%02d.%03d] %s\r\n",
			st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, msg);

		std::lock_guard<std::mutex> lock(g_LogMutex);
		HANDLE h = CreateFileW(g_LogPath, FILE_APPEND_DATA,
			FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
			FILE_ATTRIBUTE_NORMAL, nullptr);
		if (h != INVALID_HANDLE_VALUE)
		{
			DWORD written = 0;
			WriteFile(h, line, (DWORD)strlen(line), &written, nullptr);
			CloseHandle(h);
		}

		/* Same text on the console when one is attached. */
		ConsoleWrite(line);
	}

	// ---------------------------------------------------------------- console
	namespace
	{
		HANDLE g_hConsole = INVALID_HANDLE_VALUE;
	}

	void ConsoleInit()
	{
		if (g_hConsole != INVALID_HANDLE_VALUE)
			return;

		if (!AllocConsole())
		{
			/* The process already owns a console - an earlier dumper instance in
			   this same game process created one and its window is still up. Reuse
			   it instead of silently losing all progress output. */
			HANDLE Existing = GetStdHandle(STD_OUTPUT_HANDLE);
			if (Existing != INVALID_HANDLE_VALUE && Existing != nullptr)
				g_hConsole = Existing;
			return;
		}

		SetConsoleTitleW(L"Delta Force SDK Dumper");

		FILE* Dummy = nullptr;
		freopen_s(&Dummy, "CONOUT$", "w", stdout);
		freopen_s(&Dummy, "CONOUT$", "w", stderr);
		freopen_s(&Dummy, "CONIN$", "r", stdin);

		g_hConsole = GetStdHandle(STD_OUTPUT_HANDLE);
		if (g_hConsole == INVALID_HANDLE_VALUE || g_hConsole == nullptr)
			return;

		/* A tall scrollback keeps the trace from rotating away while the bottom
		   status line is being rewritten in place. */
		CONSOLE_SCREEN_BUFFER_INFO Info{};
		if (GetConsoleScreenBufferInfo(g_hConsole, &Info))
		{
			COORD Size{ Info.dwSize.X, 3000 };
			SetConsoleScreenBufferSize(g_hConsole, Size);
		}
	}

	void ConsoleWrite(const char* Text)
	{
		if (g_hConsole == INVALID_HANDLE_VALUE || Text == nullptr)
			return;

		DWORD Written = 0;
		WriteConsoleA(g_hConsole, Text, static_cast<DWORD>(strlen(Text)), &Written, nullptr);
	}

	void ConsoleStatus(const char* Text)
	{
		if (g_hConsole == INVALID_HANDLE_VALUE || Text == nullptr)
			return;

		CONSOLE_SCREEN_BUFFER_INFO Info{};
		if (!GetConsoleScreenBufferInfo(g_hConsole, &Info))
			return;

		/* Rewrite the last visible row and restore the cursor, so the status stays
		   pinned while everything above it scrolls. */
		const COORD Saved = Info.dwCursorPosition;
		const COORD Pos{ 0, Info.srWindow.Bottom };

		DWORD Written = 0;
		FillConsoleOutputCharacterA(g_hConsole, ' ', Info.dwSize.X, Pos, &Written);
		SetConsoleCursorPosition(g_hConsole, Pos);

		DWORD Length = static_cast<DWORD>(strlen(Text));
		const DWORD MaxLength = Info.dwSize.X > 1 ? static_cast<DWORD>(Info.dwSize.X) - 1 : 0;
		if (Length > MaxLength)
			Length = MaxLength;

		WriteConsoleA(g_hConsole, Text, Length, &Written, nullptr);
		SetConsoleCursorPosition(g_hConsole, Saved);

		SetConsoleTitleA(Text);
	}

	void LogW(const wchar_t* Fmt, ...)
	{
		wchar_t wbuf[512] = { 0 };
		va_list ap;
		va_start(ap, Fmt);
		_vsnwprintf_s(wbuf, 512, _TRUNCATE, Fmt, ap);
		va_end(ap);

		char buf[1024] = { 0 };
		WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, buf, sizeof(buf) - 1, nullptr, nullptr);
		Log("%s", buf);
	}

	namespace
	{
		// The dumper catches its own bad reads with SEH, which would otherwise hide
		// where it really blew up. Log the faulting rip once per fault, capped so a
		// wild pointer that fires every iteration cannot flood the log.
		LONG CALLBACK DumpVeh(EXCEPTION_POINTERS* Info)
		{
			if (!Info || !Info->ExceptionRecord)
				return EXCEPTION_CONTINUE_SEARCH;

			if (Info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION)
				return EXCEPTION_CONTINUE_SEARCH;

			// A protected read is already recovering from this one; logging it
			// would flood the log with every wild pointer the scan probes.
			if (g_GuardDepth > 0)
				return EXCEPTION_CONTINUE_SEARCH;

			static volatile LONG s_Count = 0;
			if (InterlockedIncrement(&s_Count) > 24)
				return EXCEPTION_CONTINUE_SEARCH;

			char line[256] = { 0 };
			_snprintf_s(line, sizeof(line), _TRUNCATE,
				"[veh] av rip=%p op=%llu addr=%p\r\n",
				Info->ExceptionRecord->ExceptionAddress,
				static_cast<unsigned long long>(Info->ExceptionRecord->ExceptionInformation[0]),
				reinterpret_cast<void*>(Info->ExceptionRecord->ExceptionInformation[1]));

			HANDLE h = CreateFileW(g_LogPath, FILE_APPEND_DATA,
				FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
				FILE_ATTRIBUTE_NORMAL, nullptr);
			if (h == INVALID_HANDLE_VALUE)
				return EXCEPTION_CONTINUE_SEARCH;

			SetFilePointer(h, 0, nullptr, FILE_END);
			DWORD written = 0;
			WriteFile(h, line, static_cast<DWORD>(strlen(line)), &written, nullptr);
			CloseHandle(h);

			return EXCEPTION_CONTINUE_SEARCH;
		}
	}

	void InstallVeh()
	{
		AddVectoredExceptionHandler(1, DumpVeh);
	}

	// -------------------------------------------------------------- memory io
	bool Read(uint64_t Address, void* Buffer, size_t Size)
	{
		if (Address == 0 || Buffer == nullptr || Size == 0)
			return false;
		// 本进程读数不该走 ReadProcessMemory: 每次都是一次系统调用, 而且 ACE 会
		// hook NtReadVirtualMemory 逐次检查; 对齐阶段每个 struct 要打几千次 Read,
		// 走 rpm 会慢到 1.6 秒/struct. 直接解引用 + SEH 兜住野指针即可.
		//
		// 关键: 必须先抬高 g_GuardDepth. Main.cpp 的向量化异常处理器会把本线程
		// 未受保护的 AV 直接当成致命错误 TerminateThread, 而野指针读取正是靠这里
		// 的 __except 恢复的; 不抬高的话第一次探测野地址就会杀掉整个 dump 线程.
		//
		// 这个计数器换成了 thread_local: 异常只会在当前线程抛出, 所以保护范围按
		// 线程算就够了. 原来的 InterlockedIncrement/Decrement 是两次带全屏障的
		// lock xadd, 而一次对齐要打上万次 Read, 光是这两条原子指令就让对齐阶段
		// 慢到 64ms/struct (112k structs 要跑两小时). thread_local 自增是普通
		// 内存操作, 同一段代码能快一个数量级.
		++g_GuardDepth;

		bool ok = false;
		__try
		{
			memcpy(Buffer, reinterpret_cast<const void*>(Address), Size);
			ok = true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			ok = false;
		}

		--g_GuardDepth;
		return ok;
	}

	// ----------------------------------------------------------- name system
	// The client XORs every name string with a key derived from the entry
	// length; the same polynomial covers both ansi and wide entries.
	uint8_t XorKey(uint32_t Len)
	{
		uint32_t k = 0;
		switch (Len % 9)
		{
		case 0:  k = Len + (Len & 0x1F) + 0x80;        break;
		case 1:  k = Len + (Len ^ 0xDF) + 0x80;        break;
		case 2:  k = Len + (Len | 0xCF) + 0x80;        break;
		case 3:  k = 33 * Len + 0x80;                  break;
		case 4:  k = Len + (Len >> 2) + 0x80;          break;
		case 5:  k = 3 * (Len - 41);                   break;
		case 6:  k = Len + ((4 * Len) | 5) + 0x80;     break;
		case 7:  k = Len + ((Len >> 4) | 7) + 0x80;    break;
		default: k = Len + (Len ^ 0xC) + 0x80;         break;
		}
		return static_cast<uint8_t>((k & 0xFF) | 0x7F);
	}

	/*
	 * Two masks are in use: the length-derived 0xFF, and a plain high-bit mask
	 * 0x80 (that one decodes "ÐáãëáçåÍåôáÄáôá" to "PackageMetaData" and
	 * "Åøåãõôå" to "Execute").  The length formula can only ever yield 0x7F or
	 * 0xFF, so rather than guess which mask a given entry used, accept a byte
	 * that is printable as-is, else retry it with the high bit cleared.  Returns
	 * 0 when neither reading is printable, which ends the name.
	 */
	inline wchar_t PrintableByte(uint8_t ch)
	{
		if (ch >= 0x20 && ch <= 0x7E)
			return static_cast<wchar_t>(ch);

		const uint8_t alt = static_cast<uint8_t>(ch ^ 0x80);
		if (alt >= 0x20 && alt <= 0x7E)
			return static_cast<wchar_t>(alt);

		return 0;
	}

	bool DecodeEntry(uint64_t Entry, std::wstring& Out)
	{
		uint16_t hdr = 0;
		if (!Read(Entry, &hdr, sizeof(hdr)))
			return false;

		// bits 6..15 hold the length; bit0 selects the slot width.  Real Unreal
		// identifiers never come close to 64 chars, and the pool's own layout
		// punctuation ("_0".."_30" suffixes aside) is short, so a bigger length
		// is a misparse that would drag neighbouring entries into the name.
		uint32_t len = static_cast<uint32_t>((hdr >> 6) & 0x3FF);
		if (len == 0 || len > 64)
			return false;

		const uint8_t key = XorKey(len);

		// The client never stores UTF-16 in the pool: every entry is a byte
		// string.  bit0 of the header only selects the slot width, so a
		// "wide" entry carries len*2 payload bytes that still decode one
		// ascii byte at a time.  Decoding them two-at-a-time as UTF-16 is
		// what produced names like "扏敪瑣牁档瑥" for "ObjectArchetype".
		const uint32_t bytes = (hdr & 1) ? (len * 2) : len;

		uint8_t buf[192] = { 0 };
		if (bytes >= sizeof(buf))
			return false;
		if (!Read(Entry + 2, buf, bytes))
			return false;

		Out.clear();
		Out.reserve(bytes);
		for (uint32_t i = 0; i < bytes; i++)
		{
			const wchar_t ch = PrintableByte(static_cast<uint8_t>(buf[i] ^ key));
			if (ch == 0)
				break;
			Out.push_back(ch);
		}

		return !Out.empty();
	}

	bool NameW(uint32_t Id, std::wstring& Out)
	{
		{
			std::lock_guard<std::mutex> lock(g_NameMutex);
			auto it = g_NameCache.find(Id);
			if (it != g_NameCache.end())
			{
				Out = it->second;
				return !Out.empty();
			}
		}

		if (!g_Pool)
			return false;

		const uint32_t chunk = Id >> g_PoolChunkShift;
		const uint32_t off   = Id & g_PoolChunkMask;

		const uint64_t block = Rd<uint64_t>(g_Pool + 8ull * (static_cast<uint64_t>(chunk) + 1), 0);
		if (block < 0x10000 || block > 0x00007FFFFFFFFFFFULL)
			return false;

		std::wstring name;
		if (!DecodeEntry(block + static_cast<uint64_t>(g_EntryStride) * off, name))
			return false;

		// strip a package prefix ("/Script/Engine.Actor" -> "Actor")
		const size_t slash = name.rfind(L'/');
		if (slash != std::wstring::npos)
			name = name.substr(slash + 1);

		{
			std::lock_guard<std::mutex> lock(g_NameMutex);
			g_NameCache[Id] = name;
		}
		Out = std::move(name);
		return !Out.empty();
	}

	namespace
	{
		bool ValidatePool(uint64_t Pool)
		{
			const uint64_t saved = g_Pool;
			g_Pool = Pool;
			{
				std::lock_guard<std::mutex> lock(g_NameMutex);
				g_NameCache.clear();
			}

			/* Only id 0 is load bearing: the pool always starts with the "None"
			   entry. The neighbour ids ("N0ne"/"Nome") shift between client
			   builds, so requiring them rejects pools that are actually valid. */
			const wchar_t* want[1] = { L"None" };
			const uint32_t ids[1]  = { 0u };

			for (int i = 0; i < 1; i++)
			{
				std::wstring s;
				if (!NameW(ids[i], s) || s != want[i])
				{
					g_Pool = saved;
					return false;
				}
			}
			return true;
		}

		uint64_t PeImageSize(uint64_t Base)
		{
			const uint16_t dos = Rd<uint16_t>(Base + 0x3C, 0);
			if (!dos)
				return 0;
			const uint64_t nt = Base + dos;
			if (Rd<uint32_t>(nt, 0) != 0x00004550)   // "PE\0\0"
				return 0;
			if (Rd<uint16_t>(nt + 0x18, 0) != 0x20B) // PE32+
				return 0;
			return Rd<uint32_t>(nt + 0x18 + 0x38, 0);
		}

		bool WalkWritableSections(uint64_t Base, bool (*Callback)(uint64_t Start, uint32_t Size, void* User), void* User)
		{
			const uint16_t dos = Rd<uint16_t>(Base + 0x3C, 0);
			if (!dos)
				return false;
			const uint64_t nt = Base + dos;

			const uint16_t numSections = Rd<uint16_t>(nt + 0x06, 0);
			const uint16_t optSize     = Rd<uint16_t>(nt + 0x14, 0);
			uint64_t section = nt + 0x18 + optSize;

			for (uint32_t i = 0; i < numSections && i < 96; i++, section += 0x28)
			{
				const uint32_t vsize  = Rd<uint32_t>(section + 0x08, 0);
				const uint32_t va     = Rd<uint32_t>(section + 0x0C, 0);
				const uint32_t chars  = Rd<uint32_t>(section + 0x24, 0);
				if (vsize == 0 || (chars & 0x80000000) == 0)   // not writable
					continue;
				if (!Callback(Base + va, vsize, User))
					continue;
			}
			return true;
		}
	}

	bool LocatePool()
	{
		if (g_ImageBase == 0)
			return false;

		// Fast path: the pool lives in the writable data of the main image and
		// its base has been stable across client builds. Validate, then fall
		// back to a structural scan.
		const uint64_t candidates[] =
		{
			g_ImageBase + 0x1ECE8700,
			g_ImageBase + 0x1ECE3C40,
			g_ImageBase + 0x1ECE3640,
			g_ImageBase + 0x1ECE4700,
		};

		for (uint64_t c : candidates)
		{
			if (ValidatePool(c))
			{
				Log("[name] pool @ 0x%llX (known slot, offset 0x%llX)",
					static_cast<unsigned long long>(g_Pool),
					static_cast<unsigned long long>(g_Pool - g_ImageBase));
				return true;
			}
		}

		/* A client patch moves the global but keeps it inside the same data
		   section, usually within a few kilobytes. Probe around the old slots
		   first: the narrow windows keep the probe count low, which matters
		   because every candidate read goes through the anti-cheat hooks. */
		Log("[name] known slots failed, probing around them...");

		{
			const uint64_t windows[] = { 0x10000ull, 0x80000ull, 0x400000ull };

			for (uint64_t window : windows)
			{
				for (uint64_t c : candidates)
				{
					const uint64_t lo = (c > window) ? (c - window) : c;
					const uint64_t hi = c + window;

					for (uint64_t p = lo; p <= hi; p += 8)
					{
						if (ValidatePool(p))
						{
							Log("[name] pool @ 0x%llX (offset 0x%llX, probed +/-0x%llX)",
								static_cast<unsigned long long>(g_Pool),
								static_cast<unsigned long long>(g_Pool - g_ImageBase),
								static_cast<unsigned long long>(window));
							return true;
						}
					}
				}
			}

			Log("[name] near-slot probe failed, falling back to a full scan");
		}

		Log("[name] known slots failed, scanning writable sections...");

		struct ScanCtx
		{
			bool Found = false;
			uint64_t Result = 0;
		} ctx;

		WalkWritableSections(g_ImageBase,
			[](uint64_t Start, uint32_t Size, void* User) -> bool
			{
				ScanCtx* c = static_cast<ScanCtx*>(User);

				Log("[scan] section %llX size %X",
					static_cast<unsigned long long>(Start), Size);

				constexpr size_t kChunk = 0x100000;
				std::vector<uint8_t> buf(kChunk + 0x20);

				for (size_t base = 0; base < Size; base += kChunk)
				{
					const size_t want = (std::min)(kChunk + 0x20,
						static_cast<size_t>(Size) - base);

					if (!Read(Start + base, buf.data(), want))
						continue;

					for (size_t off = 0; off + 0x20 <= want; off += 8)
					{
						const uint64_t blk = *reinterpret_cast<const uint64_t*>(buf.data() + off + 8);
						if (blk < 0x10000 || blk > 0x00007FFFFFFFFFFFULL)
							continue;

						uint16_t hdr = 0;
						if (!Read(blk, &hdr, sizeof(hdr)))
							continue;

						const uint32_t len = (hdr >> 6) & 0x3FF;
						if (hdr == 0 || len < 3 || len > 200)
							continue;

						if (ValidatePool(Start + base + off))
						{
							c->Found = true;
							c->Result = Start + base + off;
							return false;
						}
					}
				}
				return true;
			}, &ctx);

		if (ctx.Found)
		{
			Log("[name] pool @ 0x%llX (scanned, offset 0x%llX)",
				static_cast<unsigned long long>(g_Pool),
				static_cast<unsigned long long>(g_Pool - g_ImageBase));
			return true;
		}

		Log("[name] FAILED to locate FName pool");
		return false;
	}

	// -------------------------------------------------------- object system
	namespace
	{
		struct Region
		{
			uint64_t Base;
			uint64_t Size;
		};

		std::vector<Region> CollectRegions()
		{
			std::vector<Region> regions;
			MEMORY_BASIC_INFORMATION mbi = {};
			uint64_t addr = 0;

			while (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)))
			{
				const uint64_t base = reinterpret_cast<uint64_t>(mbi.BaseAddress);
				const uint64_t size = static_cast<uint64_t>(mbi.RegionSize);
				if (size == 0)
					break;

				const DWORD prot = mbi.Protect & 0xFF;
				const bool usable =
					mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE &&
					(mbi.Protect & PAGE_GUARD) == 0 &&
					(prot == PAGE_READWRITE || prot == PAGE_WRITECOPY ||
					 prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY);
				if (usable && size >= 0x1000)
					regions.push_back({ base, size });

				const uint64_t next = base + size;
				if (next <= addr)
					break;
				addr = next;
			}
			return regions;
		}
	}

	bool BuildObjectTable()
	{
		g_Objects.clear();
		g_PathCache.clear();

		if (g_ImageBase == 0 || g_ImageSize == 0)
		{
			Log("[obj] image base/size unknown");
			return false;
		}

		const DWORD t0 = GetTickCount();
		const std::vector<Region> regions = CollectRegions();
		Log("[obj] scanning %zu writable regions...", regions.size());

		unsigned nThreads = std::thread::hardware_concurrency();
		if (nThreads == 0)
			nThreads = 4;
		if (nThreads > 12)
			nThreads = 12;

		const size_t kChunk = 1u << 20;
		std::vector<std::vector<ObjRec>> locals(nThreads);
		std::vector<std::thread> workers;
		workers.reserve(nThreads);

		const uint64_t imgEnd = g_ImageBase + g_ImageSize;

		for (unsigned t = 0; t < nThreads; t++)
		{
			workers.emplace_back([&, t]()
			{
				std::vector<uint8_t> buf(kChunk + 0x80, 0);
				std::vector<ObjRec>& out = locals[t];

				for (size_t ri = t; ri < regions.size(); ri += nThreads)
				{
					uint64_t p = regions[ri].Base;
					const uint64_t end = p + regions[ri].Size;

					while (p + 0x40 < end)
					{
						const size_t want = static_cast<size_t>(
							std::min<uint64_t>(kChunk, end - p));

						SIZE_T got = 0;
						if (!ReadProcessMemory(GetCurrentProcess(),
								reinterpret_cast<LPCVOID>(p), buf.data(), want, &got) ||
							got < 0x48)
						{
							p += want > 0 ? want : 0x1000;
							continue;
						}

						for (size_t off = 0; off + 0x30 <= got; off += 8)
						{
							const uint64_t vt = *reinterpret_cast<const uint64_t*>(buf.data() + off);
							if (vt < g_ImageBase || vt >= imgEnd)
								continue;

							const uint64_t cls = *reinterpret_cast<const uint64_t*>(buf.data() + off + 0x08);
							if (cls < 0x10000 || cls > 0x00007FFFFFFFFFFFULL)
								continue;

							/*
							 * The class pointer has to be a live object of its own: it must
							 * carry a vtable inside the game image. Without this check a
							 * random 8-byte word that merely looks like a pointer makes
							 * UEClass::GetCastFlags() read unmapped memory and take the
							 * whole dump down. Scans 1.2M candidates, so it stays cheap:
							 * one fault-tolerant 8-byte read per accepted candidate.
							 */
							uint64_t clsVt = 0;
							if (!Read(cls, &clsVt, sizeof(clsVt)) || clsVt < g_ImageBase || clsVt >= imgEnd)
								continue;

							/*
							 * A real UClass carries its EClassCastFlags at +0xE0 as a
							 * bit mask. The upper bound must stay wide enough to keep
							 * the high bits alive: UPackage is EClassCastFlags::Package
							 * (0x400000000) and AActor is 0x1000000000, so capping at
							 * 0xFFFFFFFF silently dropped every package object and made
							 * GetOutermost().GetIndex() return -1 for the entire dump.
							 */
							uint64_t clsFlags = 0;
							if (!Read(cls + 0xE0, &clsFlags, sizeof(clsFlags)) || clsFlags == 0 || clsFlags >= 0x2000000000ull)
								continue;

							const uint32_t nameId = *reinterpret_cast<const uint32_t*>(buf.data() + off + 0x1C);
							if (nameId == 0 || nameId >= 0x04000000)
								continue;

							const uint64_t outer = *reinterpret_cast<const uint64_t*>(buf.data() + off + 0x10);
							if (outer != 0 && (outer < 0x10000 || outer > 0x00007FFFFFFFFFFFULL))
								continue;

							out.push_back({ p + off, cls, outer, nameId });
						}

						p += want;
					}
				}
			});
		}

		for (auto& w : workers)
			w.join();

		size_t total = 0;
		for (auto& v : locals)
			total += v.size();

		g_Objects.reserve(total);
		for (auto& v : locals)
			g_Objects.insert(g_Objects.end(), v.begin(), v.end());

		// De-duplicate by address; the parallel chunks can only overlap on
		// region boundaries, but the guard keeps the table clean anyway.
		std::sort(g_Objects.begin(), g_Objects.end(),
			[](const ObjRec& a, const ObjRec& b) { return a.Address < b.Address; });
		g_Objects.erase(
			std::unique(g_Objects.begin(), g_Objects.end(),
				[](const ObjRec& a, const ObjRec& b) { return a.Address == b.Address; }),
			g_Objects.end());

		g_ObjectCount = static_cast<int32_t>(g_Objects.size());
		g_ObjectMax   = g_ObjectCount;

		Log("[obj] table built: %zu objects in %lu ms",
			g_Objects.size(), GetTickCount() - t0);
		return !g_Objects.empty();
	}

	int32_t IndexOfObject(uint64_t Address)
	{
		if (Address == 0)
			return -1;
		auto it = std::lower_bound(g_Objects.begin(), g_Objects.end(), Address,
			[](const ObjRec& rec, uint64_t addr) { return rec.Address < addr; });
		if (it == g_Objects.end() || it->Address != Address)
			return -1;
		return static_cast<int32_t>(it - g_Objects.begin());
	}

	// ------------------------------------------------------- offset plumbing
	namespace
	{
		uint64_t FindObjectFast(const wchar_t* Name)
		{
			for (const ObjRec& rec : g_Objects)
			{
				std::wstring n;
				if (!NameW(rec.NameId, n))
					continue;
				if (n == Name)
					return rec.Address;
			}
			return 0;
		}

		// Locate the UClass whose name matches, used as an anchor for probing.
		uint64_t FindClassObject(const wchar_t* Name)
		{
			for (const ObjRec& rec : g_Objects)
			{
				std::wstring n;
				if (!NameW(rec.NameId, n))
					continue;
				if (n != Name)
					continue;

				// a UClass instance is an instance of the "Class" class
				std::wstring clsName;
				const uint64_t cls = Rd<uint64_t>(rec.Address + 0x08, 0);
				if (cls == 0)
					continue;
				const uint32_t clsNameId = Rd<uint32_t>(cls + 0x1C, 0);
				if (clsNameId == 0)
					continue;
				if (!NameW(clsNameId, clsName))
					continue;
				if (clsName == L"Class" || clsName == L"BlueprintGeneratedClass" ||
					clsName == L"WidgetBlueprintGeneratedClass" ||
					clsName == L"Class" || clsName == L"DynamicClass")
					return rec.Address;
			}
			return 0;
		}
	}

	void ProbeClassOffsets()
	{
		const uint64_t objectClass = FindClassObject(L"Object");
		const uint64_t classClass  = FindClassObject(L"Class");
		const uint64_t actorClass  = FindClassObject(L"Actor");

		Log("[probe] Object=0x%llX Class=0x%llX Actor=0x%llX",
			static_cast<unsigned long long>(objectClass),
			static_cast<unsigned long long>(classClass),
			static_cast<unsigned long long>(actorClass));

		if (classClass == 0 || actorClass == 0)
		{
			Log("[probe] anchors missing, keeping default UClass layout");
			return;
		}

		const uint64_t kClassFlag = static_cast<uint64_t>(EClassCastFlags::Class);   // 0x20
		const uint64_t kActorFlag = static_cast<uint64_t>(EClassCastFlags::Actor);   // 0x1000000000

		for (int32_t off = 0xB8; off <= 0x140; off += 8)
		{
			const uint64_t classFlags = Rd<uint64_t>(classClass + off, 0);
			const uint64_t actorFlags = Rd<uint64_t>(actorClass + off, 0);

			if ((classFlags & kClassFlag) == 0)
				continue;
			if ((actorFlags & kActorFlag) == 0)
				continue;

			// EClassCastFlags never sets bits above 2^41 in this engine build
			if ((classFlags >> 42) != 0 || (actorFlags >> 42) != 0)
				continue;

			Off::UClass::CastFlags = off;
			Log("[probe] UClass::CastFlags = 0x%X (Class=0x%llX Actor=0x%llX)",
				off, static_cast<unsigned long long>(classFlags),
				static_cast<unsigned long long>(actorFlags));
			return;
		}

		Log("[probe] UClass::CastFlags not found, keeping 0x%X", Off::UClass::CastFlags);
	}

	void ProbeFunctionOffsets()
	{
		// UFunction::FunctionFlags is a uint32 whose bits come from the
		// EFunctionFlags enum. Find a UFunction instance and scan its body.
		uint64_t sample = 0;
		for (const ObjRec& rec : g_Objects)
		{
			std::wstring clsName;
			const uint64_t cls = Rd<uint64_t>(rec.Address + 0x08, 0);
			if (cls == 0)
				continue;
			const uint32_t clsNameId = Rd<uint32_t>(cls + 0x1C, 0);
			if (clsNameId == 0 || !NameW(clsNameId, clsName))
				continue;
			if (clsName == L"Function")
			{
				sample = rec.Address;
				break;
			}
		}

		if (sample == 0)
		{
			Log("[probe] no UFunction sample, keeping defaults");
			return;
		}

		// Valid EFunctionFlags bits stop around 0x4000; a field whose value
		// has bits only in that range and is non-zero is our candidate.
		for (int32_t off = 0x80; off <= 0xC0; off += 4)
		{
			const uint32_t v = Rd<uint32_t>(sample + off, 0);
			if (v == 0 || (v & ~0x0000FFFFu) != 0)
				continue;
			Off::UFunction::FunctionFlags = off;
			Log("[probe] UFunction::FunctionFlags = 0x%X (value 0x%X)", off, v);
			return;
		}
	}

	void ProbeEnumOffsets()
	{
		// UEnum::Names is a TArray<TPair<FName,int64>>; its Num field must be a
		// small positive integer at the standard +0x40 slot.
		uint64_t sample = 0;
		for (const ObjRec& rec : g_Objects)
		{
			std::wstring clsName;
			const uint64_t cls = Rd<uint64_t>(rec.Address + 0x08, 0);
			if (cls == 0)
				continue;
			const uint32_t clsNameId = Rd<uint32_t>(cls + 0x1C, 0);
			if (clsNameId == 0 || !NameW(clsNameId, clsName))
				continue;
			if (clsName == L"Enum")
			{
				sample = rec.Address;
				break;
			}
		}

		if (sample == 0)
		{
			Log("[probe] no UEnum sample, keeping defaults");
			return;
		}

		// Prefer the standard slot first: a wrong offset reads a garbage TArray
		// whose "values" all decode to the same junk name, and that then blows
		// up the O(n^2) duplicate scan inside EnumManager.
		static const int32_t Candidates[] = { 0x40, 0x38, 0x48, 0x30, 0x50, 0x58, 0x60 };

		for (const int32_t off : Candidates)
		{
			const uint64_t data = Rd<uint64_t>(sample + off, 0);
			const int32_t num   = Rd<int32_t>(sample + off + 8, 0);
			const int32_t max   = Rd<int32_t>(sample + off + 12, 0);

			if (data < 0x10000 || data > 0x00007FFFFFFFFFFFULL)
				continue;
			if (num <= 0 || num > 512 || max < num || max > 1024)
				continue;

			// The first entry has to decode to a real, printable ASCII name.
			const uint32_t firstId = Rd<uint32_t>(data, 0);
			if (firstId == 0 || firstId > 0x04000000)
				continue;

			std::wstring firstName;
			if (!NameW(firstId, firstName) || firstName.empty())
				continue;

			bool bPrintable = true;
			for (size_t i = 0; i < firstName.size() && i < 16; ++i)
			{
				const wchar_t c = firstName[i];
				if (c < 0x20 || c > 0x7E)
				{
					bPrintable = false;
					break;
				}
			}
			if (!bPrintable)
				continue;

			Off::UEnum::Names = off;
			Log("[probe] UEnum::Names = 0x%X (Num=%d, first=%ls)", off, num, firstName.c_str());
			return;
		}

		Log("[probe] UEnum::Names not found, keeping 0x40");
	}

	void ApplyOffsets()
	{
		// ---- UObject ------------------------------------------------------
		Off::UObject::Vft   = 0x00;
		Off::UObject::Class = 0x08;
		Off::UObject::Outer = 0x10;
		Off::UObject::Name  = 0x1C;
		Off::UObject::Flags = -1;   // not exposed by this client build
		Off::UObject::Index = 0x24;

		// ---- UField / UStruct ---------------------------------------------
		Off::UField::Next            = 0x28;
		Off::UStruct::SuperStruct    = 0x48;
		Off::UStruct::Children       = 0x58;
		Off::UStruct::ChildProperties= 0x70;
		Off::UStruct::Size           = 0x40;
		Off::UStruct::MinAlignment   = 0x50;
		Off::UStruct::StructBaseChain= -1;

		// Delta Force keeps every member in the FField chain (ChildProperties).
		// Without this flag UEStruct::GetProperties() walks the empty UField chain
		// and every generated struct ends up as a single Pad_NN blob.
		Settings::Internal::bUseFProperty = true;

		// ---- UClass -------------------------------------------------------
		Off::UClass::CastFlags            = 0xE0;   // refined by ProbeClassOffsets
		Off::UClass::ClassDefaultObject   = 0x140;
		Off::UClass::ImplementedInterfaces= -1;

		// ---- UFunction ----------------------------------------------------
		Off::UFunction::FunctionFlags = 0x88;       // refined by ProbeFunctionOffsets
		Off::UFunction::ExecFunction  = -1;

		// ---- UEnum --------------------------------------------------------
		Off::UEnum::Names          = 0x40;
		Off::UEnum::UnderlyingType = -1;

		// ---- FField -------------------------------------------------------
		Off::FField::Vft              = 0x00;
		Off::FField::Class            = 0x20;
		Off::FField::Owner            = 0x08;
		Off::FField::Next             = 0x18;
		Off::FField::Name             = 0x28;
		Off::FField::Flags            = 0x30;
		Off::FField::EditorOnlyMetadata = -1;

		Off::FFieldClass::Name       = 0x00;
		Off::FFieldClass::Id         = 0x08;
		Off::FFieldClass::CastFlags  = 0x10;
		Off::FFieldClass::ClassFlags = 0x18;
		Off::FFieldClass::SuperClass = 0x20;

		// ---- FProperty ----------------------------------------------------
		Off::Property::ArrayDim        = 0x38;
		Off::Property::ElementSize     = 0x3C;
		Off::Property::PropertyFlags   = 0x48;
		Off::Property::Offset_Internal = 0x54;

		const int32_t kPayload = 0x90;
		Off::ByteProperty::Enum                 = kPayload;
		Off::BoolProperty::Base                 = kPayload;
		Off::ObjectProperty::PropertyClass      = kPayload;
		Off::ClassProperty::MetaClass           = kPayload;
		Off::StructProperty::Struct             = kPayload;
		Off::ArrayProperty::Inner               = kPayload;
		Off::DelegateProperty::SignatureFunction= kPayload;
		Off::MapProperty::Base                  = kPayload;
		Off::SetProperty::ElementProp           = kPayload;
		Off::EnumProperty::Base                 = kPayload;
		Off::FieldPathProperty::FieldClass      = kPayload;
		Off::OptionalProperty::ValueProperty    = kPayload;

		PropertySizes::DelegateProperty             = 0x10;
		PropertySizes::FieldPathProperty            = 0x20;
		PropertySizes::MulticastInlineDelegateProperty = 0x10;

		// ---- FName --------------------------------------------------------
		Off::FName::CompIdx = 0x00;
		Off::FName::Number  = 0x04;

		// ---- FUObjectArray ------------------------------------------------
		// The upstream array is gone; we publish a synthetic header so that
		// Num()/Max() and the ByIndex trampoline read from our scanned table.
		Off::FUObjectArray::bIsChunked = false;
		Off::FUObjectArray::FixedLayout.ObjectsOffset    = 0x00;
		Off::FUObjectArray::FixedLayout.NumObjectsOffset = 0x08;
		Off::FUObjectArray::FixedLayout.MaxObjectsOffset = 0x0C;
		Off::FUObjectArray::ChunkedFixedLayout = FChunkedFixedUObjectArrayLayout{};

		// ---- InSDK values (baked into the generated SDK) ------------------
		// The SDK's 'GetImageBase()' is emitted for THIS module (the dumper DLL), so
		// GObjects points at our in-module fake object array; every value below is an
		// offset relative to the DLL image base. Linking a generated SDK into a client
		// without this DLL loaded will dereference null, same as an all-zero table.
		const uint64_t SelfBase = reinterpret_cast<uint64_t>(&__ImageBase);
		Off::InSDK::ObjArray::GObjects              = static_cast<int32>(reinterpret_cast<uint64_t>(g_FakeObjArray) - SelfBase);
		Off::InSDK::ObjArray::ChunkSize             = 0x0;
		Off::InSDK::ObjArray::FUObjectItemSize      = 0x18;
		Off::InSDK::ObjArray::FUObjectItemInitialOffset = 0x0;
		// GNames: our fake array lives in THIS module, but the real FName pool lives in
		// the game image, so a single int32 image-relative offset cannot express both.
		// GNames stays 0; FName::ToString / AppendString based paths are therefore dead,
		// while GObjects-driven paths (StaticClass/GetDefaultObj/GetClass/GetClass chain)
		// work. Use the reference FName implementation from DFL if you need names.
		Off::InSDK::NameArray::GNames               = 0x0;
		Off::InSDK::NameArray::FNamePoolBlockOffsetBits = 0;
		Off::InSDK::NameArray::FNameEntryStride     = 0;
		Off::InSDK::Name::bIsUsingAppendStringOverToString = false;
		Off::InSDK::Name::bIsAppendStringInlinedAndUsed    = false;
		Off::InSDK::Name::AppendNameToString        = 0;
		Off::InSDK::Name::GetNameEntryFromName      = 0;
		Off::InSDK::Name::FNameSize                 = 0x8;
		Off::InSDK::ProcessEvent::PEIndex           = 0;
		Off::InSDK::ProcessEvent::PEOffset          = 0;
		Off::InSDK::World::GWorld                   = 0;
		Off::InSDK::Properties::PropertySize        = 0x0;
		Off::InSDK::Text::TextDatOffset             = 0x0;
		Off::InSDK::Text::InTextDataStringOffset    = 0x0;
		Off::InSDK::Text::TextSize                  = 0x0;
		Off::InSDK::ULevel::Actors                  = 0;
		Off::InSDK::UDataTable::RowMap              = 0;
		Off::InSDK::Find::FindFunctionCheckedOffset = -1;

		Log("[offset] Delta Force layout applied");
	}

	void InitFNameStatics()
	{
		// The generator only needs FName -> string, which goes through ToStr.
		// Both function pointers are installed in UnrealTypes.cpp so that the
		// private statics stay private; nothing to do here yet.
	}

	// ------------------------------------------------------------------ init
	void Init()
	{
		if (bReady)
			return;

		EnsureDirsImpl();

		const HMODULE exe = GetModuleHandleW(nullptr);
		g_ImageBase = reinterpret_cast<uint64_t>(exe);
		g_ImageSize = PeImageSize(g_ImageBase);

		Log("================================================================");
		Log("[init] Delta Force dumper booting");
		Log("[init] image base = 0x%llX, size = 0x%llX",
			static_cast<unsigned long long>(g_ImageBase),
			static_cast<unsigned long long>(g_ImageSize));

		if (g_ImageBase == 0 || g_ImageSize == 0)
		{
			Log("[init] FATAL: image base/size unresolved");
			return;
		}

		// Try the pool before the object scan: name resolution is needed to
		// validate the layout anchors later on.
		if (!LocatePool())
			Log("[init] WARNING: name pool missing, names will be wrong");

		if (!BuildObjectTable())
			Log("[init] WARNING: object table empty");

		ApplyOffsets();
		ProbeClassOffsets();
		ProbeFunctionOffsets();
		ProbeEnumOffsets();

		// Publish the synthetic FUObjectArray header now that the counts are
		// final; ObjectArray reads Num()/Max() straight out of these fields.
		*reinterpret_cast<int32_t*>(g_FakeObjArray + 0x00) = 0;
		*reinterpret_cast<int32_t*>(g_FakeObjArray + 0x08) = g_ObjectCount;
		*reinterpret_cast<int32_t*>(g_FakeObjArray + 0x0C) = g_ObjectMax;

		bReady = true;
		Log("[init] ready, %d objects", g_ObjectCount);
	}

	uint8_t* FakeObjectArray()
	{
		return g_FakeObjArray;
	}

	// ------------------------------------------------- Dumper-7 integration
	bool IsDeltaForce()
	{
		// This DLL is built for one client only. The exported switch exists so
		// that a future port can gate the adaptation layer without recompiling
		// the whole engine layer.
		static const bool value = []() -> bool
		{
			const HMODULE exe = GetModuleHandleW(nullptr);
			if (!exe)
				return false;
			wchar_t path[MAX_PATH] = { 0 };
			if (GetModuleFileNameW(exe, path, MAX_PATH) == 0)
				return false;
			return true;
		}();
		return value;
	}

	uint64_t PoolAddress()
	{
		return g_Pool;
	}

	void* ObjectAt(int32_t Index)
	{
		if (Index < 0 || Index >= static_cast<int32_t>(g_Objects.size()))
			return nullptr;

		const uint64_t Address = g_Objects[Index].Address;

		/* The client frees objects while it streams, so a slot captured at scan
		   time can be stale by the time the generator walks it. Re-check that the
		   vtable still points into the client image before handing it out. */
		uint64_t Vft = 0;
		if (!Read(Address, &Vft, sizeof(Vft)))
			return nullptr;

		if (Vft < g_ImageBase || Vft >= g_ImageBase + g_ImageSize)
			return nullptr;

		return reinterpret_cast<void*>(Address);
	}

	void* NameEntryById(int32_t Id)
	{
		if (!g_Pool || Id < 0)
			return nullptr;

		const uint32_t chunk = static_cast<uint32_t>(Id) >> g_PoolChunkShift;
		const uint32_t off   = static_cast<uint32_t>(Id) & g_PoolChunkMask;

		const uint64_t block = Rd<uint64_t>(g_Pool + 8ull * (static_cast<uint64_t>(chunk) + 1), 0);
		if (block < 0x10000 || block > 0x00007FFFFFFFFFFFULL)
			return nullptr;

		return reinterpret_cast<void*>(block + static_cast<uint64_t>(g_EntryStride) * off);
	}

	std::wstring ToStr(const void* Name)
	{
		if (Name == nullptr)
			return L"None";

		int32_t compIdx = 0;
		if (!Read(reinterpret_cast<uint64_t>(Name), &compIdx, sizeof(compIdx)))
			return L"None";

		if (compIdx < 0 || compIdx > 0x04000000)
			return L"None";

		std::wstring out;
		if (!NameW(static_cast<uint32_t>(compIdx), out))
			return L"None";

		return out;
	}

	uint64_t SafeObjectPtr(uint64_t Slot)
	{
		uint64_t Value = 0;
		if (!Read(Slot, &Value, sizeof(Value)))
			return 0;

		if (Value < 0x10000 || Value > 0x00007FFFFFFFFFFFULL)
			return 0;

		/*
		 * A real UObject or FField starts with a vtable that lives in the game
		 * image. Anything else that happens to sit in these chain slots is a
		 * stale or repurposed pointer, and following it is what crashes the
		 * dump on a client this heavily modified.
		 */
		uint64_t Vt = 0;
		if (!Read(Value, &Vt, sizeof(Vt)))
			return 0;

		if (Vt < g_ImageBase || Vt >= g_ImageBase + g_ImageSize)
			return 0;

		return Value;
	}

	// The generated SDK's 'uintptr_t InSDKUtils::GetImageBase()' body. Every offset
	// baked into Off::InSDK is relative to THIS module (the fake object table sits
	// in here), so the SDK has to resolve this module rather than the client exe.
	// Falling back to the host module would silently produce offsets that point
	// into unrelated memory the moment the SDK is linked.
	const char* GetImageBaseBody()
	{
		static std::string Body;
		if (!Body.empty())
			return Body.c_str();

		char Path[MAX_PATH] = { 0 };
		HMODULE Self = reinterpret_cast<HMODULE>(&__ImageBase);

		if (GetModuleFileNameA(Self, Path, MAX_PATH) == 0)
		{
			Body = "{\n\treturn reinterpret_cast<uintptr_t>(GetModuleHandle(0));\n}\n";
			return Body.c_str();
		}

		const char* Name = strrchr(Path, '\\');
		Name = Name ? Name + 1 : Path;

		char Buffer[MAX_PATH + 160] = { 0 };
		sprintf_s(Buffer, "{\n\treturn reinterpret_cast<uintptr_t>(GetModuleHandleA(\"%s\"));\n}\n", Name);
		Body = Buffer;

		Log("[df] sdk image base = %s\n", Name);
		return Body.c_str();
	}
}
