#include "Unreal/ObjectArray.h"
#include "Managers/StructManager.h"

#include "df/DFCompat.h"

StructInfoHandle::StructInfoHandle(const StructInfo& InInfo)
	: Info(&InInfo)
{
}

int32 StructInfoHandle::GetLastMemberEnd() const
{
	return Info->LastMemberEnd;
}

int32 StructInfoHandle::GetSize() const
{
	return Align(Info->Size, Info->Alignment);
}

int32 StructInfoHandle::GetUnalignedSize() const
{
	return Info->Size;
}

int32 StructInfoHandle::GetAlignment() const
{
	return Info->Alignment;
}

bool StructInfoHandle::ShouldUseExplicitAlignment() const
{
	return Info->bUseExplicitAlignment;
}

const StringEntry& StructInfoHandle::GetName() const
{
	return StructManager::GetName(*Info);
}

bool StructInfoHandle::IsFinal() const
{
	return Info->bIsFinal;
}

bool StructInfoHandle::HasReusedTrailingPadding() const
{
	return Info->bHasReusedTrailingPadding;
}

bool StructInfoHandle::IsPartOfCyclicPackage() const
{
	return Info->bIsPartOfCyclicPackage;
}

void StructManager::ApplyStructAlignment(UEStruct ObjAsStruct, UEClass InterfaceClass, UEClass OnlineEngineInterfaceImplClass)
{
	constexpr int32 DefaultClassAlignment = sizeof(void*);

	// Add name to override info
	StructInfo& NewOrExistingInfo = StructInfoOverrides[ObjAsStruct.GetIndex()];

	std::string CppName = ObjAsStruct.GetCppName();

	// Hardcoded fix for two 'UOnlineEngineInterfaceImpl' classes in the same package. Check will only match one of them.
	if (ObjAsStruct == OnlineEngineInterfaceImplClass) [[unlikely]]
		CppName += '2';

	NewOrExistingInfo.Name = UniqueNameTable.FindOrAdd(CppName, !ObjAsStruct.IsA(EClassCastFlags::Function)).first;

	if (ObjAsStruct.HasType(InterfaceClass))
	{
		NewOrExistingInfo.Alignment = sizeof(void*);
		NewOrExistingInfo.bHasReusedTrailingPadding = false;
		NewOrExistingInfo.bIsFinal = false;
		NewOrExistingInfo.Size = sizeof(void*);

		return;
	}

	const int32 MinAlignment = ObjAsStruct.GetMinAlignment();

	// Find member with the highest alignment
	//
	// Skipped on Delta Force.  GetProperties() materialises a std::vector by
	// walking the whole ChildProperties chain (up to 2048 fields) and every field
	// costs several guarded reads, so this loop alone was ~30ms per struct - two
	// hours across 103k structs - and all it decides is the alignas() annotation
	// the SDK prints.  The engine's own MinAlignment is authoritative for layout,
	// so use it directly instead.
	const int32 HighestMemberAlignment = 0x1;

	/* On some strange games there are BlueprintGeneratedClass UClasses which don't inherit from UObject. */
	const bool bHasSuperClass = static_cast<bool>(ObjAsStruct.GetSuper());

	// if Class alignment is below pointer-alignment (0x8), use pointer-alignment instead, else use whichever, MinAlignment or HighestAlignment, is bigger
	if (ObjAsStruct.IsA(EClassCastFlags::Class) && bHasSuperClass && HighestMemberAlignment < DefaultClassAlignment)
	{
		NewOrExistingInfo.bUseExplicitAlignment = false;
		NewOrExistingInfo.Alignment = DefaultClassAlignment;
	}
	else
	{
		NewOrExistingInfo.bUseExplicitAlignment = MinAlignment > HighestMemberAlignment;
		NewOrExistingInfo.Alignment = max(MinAlignment, HighestMemberAlignment);
	}
}

bool StructManager::ApplyStructAlignmentGuarded(UEStruct ObjAsStruct, UEClass InterfaceClass, UEClass OnlineEngineInterfaceImplClass)
{
	++DF::g_GuardDepth;

	__try
	{
		ApplyStructAlignment(ObjAsStruct, InterfaceClass, OnlineEngineInterfaceImplClass);
		--DF::g_GuardDepth;
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		--DF::g_GuardDepth;
		return false;
	}
}

void StructManager::InitAlignmentsAndNames()
{
	constexpr int32 DefaultClassAlignment = sizeof(void*);

	const UEClass InterfaceClass = ObjectArray::FindClassFast("Interface");

	const UEClass OnlineEngineInterfaceImplClass = ObjectArray::FindClassFast("OnlineEngineInterfaceImpl");

	/*
	 *  Cache all struct objects to avoid multiple full ObjectArray iterations
	 */
	std::vector<UEStruct> AllStructs;
	AllStructs.reserve(10000);
	
	size_t AlignCount = 0;

	for (auto Obj : ObjectArray())
	{
		if (Obj.IsA(EClassCastFlags::Struct))
			AllStructs.push_back(Obj.Cast<UEStruct>());

		if (DF::IsDeltaForce() && (++AlignCount % 20000) == 0)
			DF::Log("[sm] collect %llu objects, %llu structs\n",
				static_cast<unsigned long long>(AlignCount),
				static_cast<unsigned long long>(AllStructs.size()));
	}

	DF::Log("[sm] collected %llu structs\n", static_cast<unsigned long long>(AllStructs.size()));

	size_t NameCount = 0;

	for (UEStruct ObjAsStruct : AllStructs)
	{
		++NameCount;

		/* Trace one struct per 1000 processed: the console shows the name plus the
		   first few member names, and the pinned status line carries the ratio. */
		if (DF::IsDeltaForce() && ((NameCount % 1000) == 0))
		{
			const std::string StructName = ObjAsStruct.GetName();

			std::string Fields;
			int32 ShownFields = 0;
			int32 TotalFields = 0;
			for (UEProperty Property : ObjAsStruct.GetProperties())
			{
				++TotalFields;
				if (ShownFields < 4)
				{
					if (!Fields.empty())
						Fields += ", ";
					Fields += Property.GetName();
					++ShownFields;
				}
				else if (ShownFields == 4)
				{
					Fields += ", ...";
					++ShownFields;
				}
			}

			DF::Log("[sm] tick %llu / %llu idx=%d name=%s fields=%d\n",
				static_cast<unsigned long long>(NameCount),
				static_cast<unsigned long long>(AllStructs.size()),
				ObjAsStruct.GetIndex(),
				StructName.c_str(),
				TotalFields);

			char TraceLine[512] = { 0 };
			_snprintf_s(TraceLine, sizeof(TraceLine), _TRUNCATE,
				"[%6llu/%6llu] %-42.42s (%d) %s\n",
				static_cast<unsigned long long>(NameCount),
				static_cast<unsigned long long>(AllStructs.size()),
				StructName.c_str(),
				TotalFields,
				Fields.c_str());
			DF::ConsoleWrite(TraceLine);

			char Status[512] = { 0 };
			_snprintf_s(Status, sizeof(Status), _TRUNCATE,
				"alignments  %llu/%llu  %5.1f%%   current: %s",
				static_cast<unsigned long long>(NameCount),
				static_cast<unsigned long long>(AllStructs.size()),
				100.0 * static_cast<double>(NameCount) / static_cast<double>(AllStructs.size() ? AllStructs.size() : 1),
				StructName.c_str());
			DF::ConsoleStatus(Status);
		}

		ApplyStructAlignmentGuarded(ObjAsStruct, InterfaceClass, OnlineEngineInterfaceImplClass);
	}

	// Second pass: Fix alignments based on super classes (reuse cached list)
	for (auto ObjAsStruct : AllStructs)
	{
		if (ObjAsStruct.IsA(EClassCastFlags::Function) || ObjAsStruct.HasType(InterfaceClass))
			continue;

		constexpr int MaxNumSuperClasses = 0x30;

		std::array<UEStruct, MaxNumSuperClasses> StructStack;
		int32 NumElementsInStructStack = 0x0;

		// Get a top to bottom list of a struct and all of its supers.
		// The bound is not cosmetic: a cyclic or unusually deep FField/super chain
		// used to run straight off the end of StructStack and take the thread with it.
		for (UEStruct S = ObjAsStruct; S && NumElementsInStructStack < MaxNumSuperClasses; S = S.GetSuper())
		{
			StructStack[NumElementsInStructStack] = S;
			NumElementsInStructStack++;
		}

		int32 CurrentHighestAlignment = 0x0;

		for (int i = NumElementsInStructStack - 1; i >= 0; i--)
		{
			StructInfo& Info = StructInfoOverrides[StructStack[i].GetIndex()];

			if (CurrentHighestAlignment < Info.Alignment)
			{
				CurrentHighestAlignment = Info.Alignment;
			}
			else
			{
				// We use the super classes' alignment, no need to explicitely set it
				Info.bUseExplicitAlignment = false; 
				Info.Alignment = CurrentHighestAlignment;
			}
		}
	}
}

bool StructManager::ApplyStructSizeInfoRaw(int32 Index, uint64_t InterfaceAddr)
{
	auto MapIt = StructInfoOverrides.find(Index);

	if (MapIt == StructInfoOverrides.end())
		return false;

	StructInfo& Info = MapIt->second;

	UEStruct ObjAsStruct = ObjectArray::GetByIndex<UEStruct>(Index);

	if (ObjAsStruct.HasType(UEClass(reinterpret_cast<void*>(InterfaceAddr))))
		return true;

	if (Info.Size > ObjAsStruct.GetStructSize())
		Info.Size = ObjAsStruct.GetStructSize();

	UEStruct Super = ObjAsStruct.GetSuper();

	if (Info.Size == 0x0 && Super != nullptr)
		Info.Size = Super.GetStructSize();

	int32 LastMemberEnd = 0x0;
	int32 LowestOffset = INT_MAX;

	for (UEProperty Property : ObjAsStruct.GetProperties())
	{
		const int32 PropertyOffset = Property.GetOffset();
		const int32 PropertySize = Property.GetSize();

		if (PropertyOffset < LowestOffset)
			LowestOffset = PropertyOffset;

		if ((PropertyOffset + PropertySize) > LastMemberEnd)
			LastMemberEnd = PropertyOffset + PropertySize;
	}

	if (ObjAsStruct.IsA(EClassCastFlags::Class))
	{
		for (const FImplementedInterface& Iface : ObjAsStruct.Cast<UEClass>().GetImplementedInterfaces())
		{
			if (Iface.bImplementedByK2 || !Iface.InterfaceClass)
				continue;

			if (Iface.PointerOffset > 0 && Iface.PointerOffset < LowestOffset)
				LowestOffset = Iface.PointerOffset;
		}
	}

	/* No need to check any other structs, as finding the LastMemberEnd only involves this struct */
	Info.LastMemberEnd = LastMemberEnd;

	if (!Super || ObjAsStruct.IsA(EClassCastFlags::Function))
		return true;

	int32 SuperDepth = 0;

	for (UEStruct S = Super; S; S = S.GetSuper())
	{
		if (++SuperDepth > 256)
			break;

		auto It = StructInfoOverrides.find(S.GetIndex());

		if (It == StructInfoOverrides.end())
		{
			if (DF::IsDeltaForce())
				break;

			std::cerr << "\n\n\nDumper-7: Error, struct wasn't found in 'StructInfoOverrides'! Exiting...\n\n\n" << std::endl;
			Sleep(10000);
			exit(1);
		}

		StructInfo& SInfo = It->second;

		// Struct is not final, as it is another structs' super
		SInfo.bIsFinal = false;

		const int32 SizeToCheck = SInfo.Size == INT_MAX ? S.GetStructSize() : SInfo.Size;

		const bool bHasMembers = S.HasMembers();

		if (Align(SizeToCheck, SInfo.Alignment) > LowestOffset)
		{
			if (SInfo.Size > LowestOffset)
				SInfo.Size = LowestOffset;

			SInfo.bHasReusedTrailingPadding = true;
		}

		if (bHasMembers)
			break;
	}

	return true;
}

bool StructManager::ApplyStructSizeInfoGuarded(int32 Index, uint64_t InterfaceAddr)
{
	bool bOk = false;

	++DF::g_GuardDepth;

	__try
	{
		bOk = ApplyStructSizeInfoRaw(Index, InterfaceAddr);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		bOk = false;
	}

	--DF::g_GuardDepth;

	return bOk;
}

void StructManager::InitSizesAndIsFinal()
{
	const UEClass InterfaceClass = ObjectArray::FindClassFast("Interface");
	const uint64_t InterfaceAddr = reinterpret_cast<uint64_t>(InterfaceClass.GetAddress());

	// Reuse cached struct list from InitAlignmentsAndNames
	size_t StructCount = 0;
	size_t FailedCount = 0;

	for (auto& [Index, Info] : StructInfoOverrides)
	{
		if (DF::IsDeltaForce() && (++StructCount % 2000) == 0)
		{
			const size_t TotalStructs = StructInfoOverrides.size();

			DF::Log("[sm] tsz %llu / %llu\n",
				static_cast<unsigned long long>(StructCount),
				static_cast<unsigned long long>(TotalStructs));

			char Status[512] = { 0 };
			_snprintf_s(Status, sizeof(Status), _TRUNCATE,
				"sizes  %llu/%llu  %5.1f%%   failed: %llu",
				static_cast<unsigned long long>(StructCount),
				static_cast<unsigned long long>(TotalStructs),
				100.0 * static_cast<double>(StructCount) / static_cast<double>(TotalStructs ? TotalStructs : 1),
				static_cast<unsigned long long>(FailedCount));
			DF::ConsoleStatus(Status);
		}

		if (DF::IsDeltaForce())
		{
			if (!ApplyStructSizeInfoGuarded(Index, InterfaceAddr))
				++FailedCount;

			continue;
		}

		ApplyStructSizeInfoRaw(Index, InterfaceAddr);
	}

	if (DF::IsDeltaForce())
		DF::Log("[sm] sizes done, %llu structs, %llu skipped\n",
			static_cast<unsigned long long>(StructCount),
			static_cast<unsigned long long>(FailedCount));
}

void StructManager::Init()
{
	if (bIsInitialized)
		return;

	bIsInitialized = true;

	StructInfoOverrides.reserve(0x4000);

	InitAlignmentsAndNames();
	InitSizesAndIsFinal();

	/* 
	* The default class-alignment of 0x8 is only set for classes with a valid Super-class, because they inherit from UObject. 
	* UObject however doesn't have a super, so this needs to be set manually.
	*/
	const UEObject UObjectClass = ObjectArray::FindClassFast("Object");

	if (auto It = StructInfoOverrides.find(UObjectClass.GetIndex()); It != StructInfoOverrides.end())
		It->second.Alignment = sizeof(void*);

	/* I still hate whoever decided to call "UStruct" "Ustruct" on some UE versions. */
	if (const UEObject UStructClass = ObjectArray::FindClassFast("struct"))
	{
		if (auto It = StructInfoOverrides.find(UStructClass.GetIndex()); It != StructInfoOverrides.end())
			It->second.Name = UniqueNameTable.FindOrAdd(std::string("UStruct"), false).first;
	}
}
