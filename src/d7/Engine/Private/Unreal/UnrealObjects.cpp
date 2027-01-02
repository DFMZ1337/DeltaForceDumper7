#include <format>

#include "Unreal/UnrealObjects.h"
#include "Unreal/ObjectArray.h"
#include "OffsetFinder/Offsets.h"

#include "df/DFCompat.h"

void* UEFFieldClass::GetAddress()
{
	return Class;
}

UEFFieldClass::operator bool() const
{
	return Class != nullptr;
}

EFieldClassID UEFFieldClass::GetId() const
{
	if (!Class)
		return static_cast<EFieldClassID>(0);

	EFieldClassID Id = static_cast<EFieldClassID>(0);
	if (DF::IsDeltaForce() && !DF::Read(reinterpret_cast<uint64_t>(Class) + Off::FFieldClass::Id, &Id, sizeof(Id)))
		return static_cast<EFieldClassID>(0);

	return DF::IsDeltaForce()
		? Id
		: *reinterpret_cast<EFieldClassID*>(Class + Off::FFieldClass::Id);
}

EClassCastFlags UEFFieldClass::GetCastFlags() const
{
	/*
	 * The FField chain on this client contains stale entries whose ClassPrivate
	 * does not point at a real FFieldClass. Following it with a plain
	 * dereference takes the process down mid-dump, so read through the fault
	 * tolerant path exactly like UEClass::GetCastFlags does.
	 */
	if (!Class)
		return EClassCastFlags::None;

	EClassCastFlags Flags = EClassCastFlags::None;
	if (DF::IsDeltaForce() && !DF::Read(reinterpret_cast<uint64_t>(Class) + Off::FFieldClass::CastFlags, &Flags, sizeof(Flags)))
		return EClassCastFlags::None;

	return DF::IsDeltaForce()
		? Flags
		: *reinterpret_cast<EClassCastFlags*>(Class + Off::FFieldClass::CastFlags);
}

EClassFlags UEFFieldClass::GetClassFlags() const
{
	if (!Class)
		return EClassFlags::None;

	EClassFlags Flags = EClassFlags::None;
	if (DF::IsDeltaForce() && !DF::Read(reinterpret_cast<uint64_t>(Class) + Off::FFieldClass::ClassFlags, &Flags, sizeof(Flags)))
		return EClassFlags::None;

	return DF::IsDeltaForce()
		? Flags
		: *reinterpret_cast<EClassFlags*>(Class + Off::FFieldClass::ClassFlags);
}

UEFFieldClass UEFFieldClass::GetSuper() const
{
	if (!Class)
		return UEFFieldClass(nullptr);

	void* Super = nullptr;
	if (DF::IsDeltaForce() && !DF::Read(reinterpret_cast<uint64_t>(Class) + Off::FFieldClass::SuperClass, &Super, sizeof(Super)))
		return UEFFieldClass(nullptr);

	return UEFFieldClass(DF::IsDeltaForce()
		? Super
		: *reinterpret_cast<void**>(Class + Off::FFieldClass::SuperClass));
}

FName UEFFieldClass::GetFName() const
{
	if (!Class)
		return FName(nullptr);

	return FName(Class + Off::FFieldClass::Name); //Not the real FName, but a wrapper which holds the address of a FName
}

bool UEFFieldClass::IsType(EClassCastFlags Flags) const
{
	return (Flags != EClassCastFlags::None ? (GetCastFlags() & Flags) : true);
}

std::string UEFFieldClass::GetName() const
{
	return Class ? GetFName().ToString() : "None";
}

std::string UEFFieldClass::GetValidName() const
{
	return Class ? GetFName().ToValidString() : "None";
}

std::string UEFFieldClass::GetCppName() const
{
	// This is evile dark magic code which shouldn't exist
	return "F" + GetValidName();
}

void* UEFField::GetAddress()
{
	return Field;
}

const void* UEFField::GetAddress() const
{
	return Field;
}

class UEObject UEFField::GetOwnerAsUObject() const
{
	if (IsOwnerUObject())
	{
		if (Settings::Internal::bUseMaskForFieldOwner)
			return (void*)(*reinterpret_cast<uintptr_t*>(Field + Off::FField::Owner) & ~0x1ull);

		return *reinterpret_cast<void**>(Field + Off::FField::Owner);
	}

	return nullptr;
}

class UEFField UEFField::GetOwnerAsFField() const
{
	if (!IsOwnerUObject())
		return *reinterpret_cast<void**>(Field + Off::FField::Owner);

	return nullptr;
}

class UEObject UEFField::GetOwnerUObject() const
{
	UEFField Field = *this;

	while (!Field.IsOwnerUObject() && Field.GetOwnerAsFField())
	{
		Field = Field.GetOwnerAsFField();
	}

	return Field.GetOwnerAsUObject();
}

UEFFieldClass UEFField::GetClass() const
{
	if (!Field)
		return UEFFieldClass(nullptr);

	if (DF::IsDeltaForce())
	{
		uint64_t ClassPtr = 0;
		if (!DF::Read(reinterpret_cast<uint64_t>(Field) + Off::FField::Class, &ClassPtr, sizeof(ClassPtr)))
			return UEFFieldClass(nullptr);

		/* FFieldClass has no vtable, so a plain range and alignment check is all we can do here. */
		if (ClassPtr < 0x10000 || ClassPtr > 0x00007FFFFFFFFFFFULL || (ClassPtr & 0x7) != 0)
			return UEFFieldClass(nullptr);

		return UEFFieldClass(reinterpret_cast<void*>(ClassPtr));
	}

	return UEFFieldClass(*reinterpret_cast<void**>(Field + Off::FField::Class));
}

FName UEFField::GetFName() const
{
	return FName(Field + Off::FField::Name); //Not the real FName, but a wrapper which holds the address of a FName
}

UEFField UEFField::GetNext() const
{
	if (DF::IsDeltaForce())
		return UEFField(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Field) + Off::FField::Next)));

	return UEFField(*reinterpret_cast<void**>(Field + Off::FField::Next));
}

std::vector<std::pair<std::string, std::string>> UEFField::GetMetaData() const
{
	using ValueType = std::conditional_t<sizeof(void*) == 0x8, int64, int32>;

	struct alignas(0x4) Name04Byte { uint8 Pad[0x04]; };
	struct alignas(0x4) Name08Byte { uint8 Pad[0x08]; };
	struct alignas(0x4) Name12Byte { uint8 Pad[0x0C]; };
	struct alignas(0x4) Name16Byte { uint8 Pad[0x10]; };

	static constexpr uintptr_t PointeFlagHasTag = 0x1;
	static constexpr uintptr_t PointerMaskNoTag = ~0x1;


	static auto GetPairsAsStrings = []<typename NameType>(const TMap<NameType, FString> &EnumNameValuePairs)
	{
		std::vector<std::pair<std::string, std::string>> Result;

		for (const auto& [Key, Value] : EnumNameValuePairs)
		{
			Result.emplace_back(FName(&Key).ToString(), Value.ToString());
		}

		return Result;
	};

	if (Off::InSDK::Name::FNameSize > 0x8)
	{
		auto* Map = *reinterpret_cast<TMap<Name16Byte, FString>**>(Field + Off::FField::EditorOnlyMetadata);

		if (!Map)
			return {};

		return GetPairsAsStrings(*Map);
	}

	auto* Map = *reinterpret_cast<TMap<Name08Byte, FString>**>(Field + Off::FField::EditorOnlyMetadata);

	if (!Map)
		return {};

	return GetPairsAsStrings(*Map);
}

template<typename UEType>
UEType UEFField::Cast() const
{
	return UEType(Field);
}

bool UEFField::IsOwnerUObject() const
{
	if (Settings::Internal::bUseMaskForFieldOwner)
	{
		return *reinterpret_cast<uintptr_t*>(Field + Off::FField::Owner) & 0x1;
	}

	return *reinterpret_cast<bool*>(Field + Off::FField::Owner + 0x8);
}

bool UEFField::IsA(EClassCastFlags Flags) const
{
	return (Flags != EClassCastFlags::None ? GetClass().IsType(Flags) : true);
}

std::string UEFField::GetName() const
{
	return Field ? GetFName().ToString() : "None";
}

std::string UEFField::GetValidName() const
{
	return Field ? GetFName().ToValidString() : "None";
}

std::string UEFField::GetCppName() const
{
	static UEClass ActorClass = ObjectArray::FindClassFast("Actor");
	static UEClass InterfaceClass = ObjectArray::FindClassFast("Interface");

	std::string Temp = GetValidName();

	if (IsA(EClassCastFlags::Class))
	{
		if (Cast<UEClass>().HasType(ActorClass))
		{
			return 'A' + Temp;
		}
		else if (Cast<UEClass>().HasType(InterfaceClass))
		{
			return 'I' + Temp;
		}

		return 'U' + Temp;
	}

	return 'F' + Temp;
}

UEFField::operator bool() const
{
	return Field != nullptr && reinterpret_cast<void*>(Field + Off::FField::Class) != nullptr;
}

bool UEFField::operator==(const UEFField& Other) const
{
	return Field == Other.Field;
}

bool UEFField::operator!=(const UEFField& Other) const
{
	return Field != Other.Field;
}

void(*UEObject::PE)(void*, void*, void*) = nullptr;

void* UEObject::GetAddress()
{
	return Object;
}

const void* UEObject::GetAddress() const
{
	return Object;
}

void* UEObject::GetVft() const
{
	return *reinterpret_cast<void**>(Object);
}

EObjectFlags UEObject::GetFlags() const
{
	if (DF::IsDeltaForce())
		return static_cast<EObjectFlags>(0);

	return *reinterpret_cast<EObjectFlags*>(Object + Off::UObject::Flags);
}

int32 UEObject::GetIndex() const
{
	/*
	 * The client does not expose a usable InternalIndex for every object, and
	 * Dumper-7 uses this number as a container index in several managers. The
	 * scan table position is unique, dense and always in range, so hand that
	 * out instead of a stale field.
	 */
	if (DF::IsDeltaForce())
		return DF::IndexOfObject(reinterpret_cast<uint64_t>(Object));

	return *reinterpret_cast<int32*>(Object + Off::UObject::Index);
}

UEClass UEObject::GetClass() const
{
	if (DF::IsDeltaForce())
		return UEClass(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Object) + Off::UObject::Class)));

	return UEClass(*reinterpret_cast<void**>(Object + Off::UObject::Class));
}

FName UEObject::GetFName() const
{
	return FName(Object + Off::UObject::Name); //Not the real FName, but a wrapper which holds the address of a FName
}

UEObject UEObject::GetOuter() const
{
	if (DF::IsDeltaForce())
		return UEObject(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Object) + Off::UObject::Outer)));

	return UEObject(*reinterpret_cast<void**>(Object + Off::UObject::Outer));
}

int32 UEObject::GetPackageIndex() const
{
	return GetOutermost().GetIndex();
}

bool UEObject::HasAnyFlags(EObjectFlags Flags) const
{
	return GetFlags() & Flags;
}

bool UEObject::IsA(EClassCastFlags TypeFlags) const
{
	return (TypeFlags != EClassCastFlags::None ? GetClass().IsType(TypeFlags) : true);
}

bool UEObject::IsA(UEClass Class) const
{
	if (!Class)
		return false;

	for (UEClass Clss = GetClass(); Clss; Clss = Clss.GetSuper().Cast<UEClass>())
	{
		if (Clss == Class)
			return true;
	}

	return false;
}

UEObject UEObject::GetOutermost() const
{
	UEObject Outermost = *this;

	/*
	 * The scouted object table cannot prove the Outer chain is acyclic. Cap the
	 * walk: an endless loop here hangs the dump thread while it keeps allocating
	 * package records, which takes the whole client down.
	 */
	int32 Depth = DF::IsDeltaForce() ? 128 : 0x7FFFFFFF;

	for (UEObject Outer = *this; Outer; Outer = Outer.GetOuter())
	{
		Outermost = Outer;

		if (--Depth <= 0)
			break;
	}

	return Outermost;
}

std::string UEObject::StringifyObjFlags() const
{
	return *this ? StringifyObjectFlags(GetFlags()) : "NoFlags";
}

std::string UEObject::GetName() const
{
	return Object ? GetFName().ToString() : "None";
}

std::string UEObject::GetNameWithPath() const
{
	return Object ? GetFName().ToRawString() : "None";
}

std::string UEObject::GetValidName() const
{
	return Object ? GetFName().ToValidString() : "None";
}

std::string UEObject::GetCppName() const
{
	static UEClass ActorClass = nullptr;
	static UEClass InterfaceClass = nullptr;

	if (ActorClass == nullptr)
		ActorClass = ObjectArray::FindClassFast("Actor");

	if (InterfaceClass == nullptr)
		InterfaceClass = ObjectArray::FindClassFast("Interface");

	std::string Temp = GetValidName();

	if (IsA(EClassCastFlags::Class))
	{
		if (Cast<UEClass>().HasType(ActorClass))
		{
			return 'A' + Temp;
		}
		else if (Cast<UEClass>().HasType(InterfaceClass))
		{
			return 'I' + Temp;
		}

		return 'U' + Temp;
	}

	return 'F' + Temp;
}

std::string UEObject::GetFullName(int32& OutNameLength) const
{
	if (*this)
	{
		std::string Temp;

		for (UEObject Outer = GetOuter(); Outer; Outer = Outer.GetOuter())
		{
			Temp = Outer.GetName() + '.' + Temp;
		}

		std::string Name = GetName();
		OutNameLength = Name.size() + 1;

		Name = GetClass().GetName() + ' ' + Temp + Name;

		return Name;
	}

	return "None";
}

std::string UEObject::GetFullName() const
{
	if (*this)
	{
		std::string Temp;

		for (UEObject Outer = GetOuter(); Outer; Outer = Outer.GetOuter())
		{
			Temp = Outer.GetName() + "." + Temp;
		}

		std::string Name = GetClass().GetName();
		Name += " ";
		Name += Temp;
		Name += GetName();

		return Name;
	}

	return "None";
}

std::string UEObject::GetPathName() const
{
	if (*this)
	{
		std::string Temp;

		for (UEObject Outer = GetOuter(); Outer; Outer = Outer.GetOuter())
		{
			Temp = Outer.GetNameWithPath() + "." + Temp;
		}

		std::string Name = GetClass().GetNameWithPath();
		Name += " ";
		Name += Temp;
		Name += GetNameWithPath();

		return Name;
	}

	return "None";
}


UEObject::operator bool() const
{
	// if an object is 0x10000F000 it passes the nullptr check
	return Object != nullptr && reinterpret_cast<void*>(Object + Off::UObject::Class) != nullptr;
}

UEObject::operator uint8* ()
{
	return Object;
}

bool UEObject::operator==(const UEObject& Other) const
{
	return Object == Other.Object;
}

bool UEObject::operator!=(const UEObject& Other) const
{
	return Object != Other.Object;
}

void UEObject::ProcessEvent(UEFunction Func, void* Params)
{
	void** VFT = *reinterpret_cast<void***>(GetAddress());

#if defined(_WIN64)
	void(*Prd)(void*, void*, void*) = decltype(Prd)(VFT[Off::InSDK::ProcessEvent::PEIndex]);
#elif defined(_WIN32)
	void(__thiscall* Prd)(void*, void*, void*) = decltype(Prd)(VFT[Off::InSDK::ProcessEvent::PEIndex]);
#endif

	Prd(Object, Func.GetAddress(), Params);
}

UEField UEField::GetNext() const
{
	if (DF::IsDeltaForce())
		return UEField(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Object) + Off::UField::Next)));

	return UEField(*reinterpret_cast<void**>(Object + Off::UField::Next));
}

bool UEField::IsNextValid() const
{
	return (bool)GetNext();
}

std::vector<std::pair<FName, int64>> UEEnum::GetNameValuePairs() const
{
	using ValueType = std::conditional_t<sizeof(void*) == 0x8, int64, int32>;

	struct alignas(0x4) Name04Byte { uint8 Pad[0x04]; };
	struct alignas(0x4) Name08Byte { uint8 Pad[0x08]; };
	struct alignas(0x4) Name12Byte { uint8 Pad[0x0C]; };
	struct alignas(0x4) Name16Byte { uint8 Pad[0x10]; };
	struct alignas(0x4) UInt8As64 { uint8 Bytes[sizeof(void*)]; inline operator int64() const { return Bytes[0]; }; };

	static constexpr uintptr_t PointeFlagHasTag =  0x1;
	static constexpr uintptr_t PointerMaskNoTag = ~0x1;

	/*
	 * For UEVersion >= UE5.6 
	 * 
	 * See: https://github.com/EpicGames/UnrealEngine/blob/ue5-main/Engine/Source/Runtime/CoreUObject/Public/UObject/Class.h#L3411
	*/
	static auto GetNameValuePairsForFNameData = [](const uintptr_t Object, const uint32_t EnumNamesOffset, const uint32_t FNameSize)
	{
		std::vector<std::pair<FName, int64>> Ret;

		if (DF::IsDeltaForce())
		{
			/* UE4.24 stores UEnum::Names as a plain TArray<TPair<FName, int64>>:
			   [0x00] data pointer, [0x08] num, element stride 0x10. There is no
			   pointer tagging here, and the UE5-tagged branch below would have
			   taken the whole client down with exit(1). */
			const uint64_t NamesPtr = DF::SafeObjectPtr(Object + EnumNamesOffset);
			if (!NamesPtr)
				return Ret;

			int32 NumValues = 0;
			if (!DF::Read(Object + EnumNamesOffset + 0x8, &NumValues, sizeof(NumValues)))
				return Ret;

			if (NumValues <= 0 || NumValues > 512)
				return Ret;

			for (int32 i = 0; i < NumValues; i++)
			{
				const uint64_t ElementAddr = NamesPtr + static_cast<uint64_t>(i) * 0x10;

				int64 Value = 0;
				DF::Read(ElementAddr + 0x8, &Value, sizeof(Value));

				Ret.push_back({ FName(reinterpret_cast<const void*>(ElementAddr)), Value });
			}

			return Ret;
		}

		const uintptr_t TaggedNamesPtr = *reinterpret_cast<uintptr_t*>(Object + EnumNamesOffset);
		const bool bIsNamesPtrTagged = (TaggedNamesPtr & PointeFlagHasTag) != 0;
		const uint8* NamesPtr = reinterpret_cast<uint8*>(TaggedNamesPtr & PointerMaskNoTag);

		if (!bIsNamesPtrTagged)
		{
			/* StaticNamesUTF8 is not supported yet. See: https://github.com/EpicGames/UnrealEngine/blob/ue5-main/Engine/Source/Runtime/CoreUObject/Public/UObject/Class.h#L3408*/
			std::cerr << "Dumper-7 [UEEnum::GetNameValuePairs()]: UEnum::Names pointer is tagged! This is not supported yet!" << std::endl;
			Sleep(100'000);
			exit(1);
		}

		const int64* Values = reinterpret_cast<int64*>(*reinterpret_cast<uintptr_t*>(Object + EnumNamesOffset + 0x8) & PointerMaskNoTag);
		const int32 NumValues = *reinterpret_cast<int32*>(Object + EnumNamesOffset + 0x10);

		for (uint32_t i = 0; i < NumValues; i++)
		{
			Ret.push_back({ FName(NamesPtr + (i * FNameSize)), Values[i] });
		}

		return Ret;
	};

	/* Delta Force (UE4.24): UEnum::Names is a plain TArray<TPair<FName,int64>>.
	   The generic TArray helpers further down trust the Num field without any
	   bounds check, so a single wrong-offset hit materialised 4.6 million junk
	   entries and the O(n^2) duplicate scan inside EnumManager never returned. */
	if (DF::IsDeltaForce())
	{
		std::vector<std::pair<FName, int64>> Ret;

		const uint64_t EnumAddr = reinterpret_cast<uint64_t>(Object);

		/* UEnum::Names points at a heap TArray<TPair<FName,int64>>; its first
		   qword is an FName index, not a vtable, so SafeObjectPtr always
		   rejected it and every real enum came out empty. Read the pointer raw
		   and only sanity check that it is a plausible user-space address. */
		uint64_t NamesPtr = 0;

		if (!DF::Read(EnumAddr + Off::UEnum::Names, &NamesPtr, sizeof(NamesPtr)))
			return Ret;

		if (NamesPtr < 0x10000 || NamesPtr > 0x00007FFFFFFFFFFFULL)
			return Ret;

		int32 NumValues = 0;

		if (!DF::Read(EnumAddr + Off::UEnum::Names + 0x8, &NumValues, sizeof(NumValues)))
			return Ret;

		if (NumValues <= 0 || NumValues > 512)
		{
			DF::Log("[en] %s bad num=%d\n", GetName().c_str(), NumValues);
			return Ret;
		}

		Ret.reserve(NumValues);

		for (int32 i = 0; i < NumValues; ++i)
		{
			const uint64_t ElementAddr = NamesPtr + static_cast<uint64_t>(i) * 0x10;

			int64 Value = 0;

			if (!DF::Read(ElementAddr + 0x8, &Value, sizeof(Value)))
				break;

			Ret.emplace_back(FName(reinterpret_cast<const void*>(ElementAddr)), Value);
		}

		return Ret;
	}

	if (Settings::Internal::bIsNewUE5EnumNamesContainer)
	{
		return GetNameValuePairsForFNameData(reinterpret_cast<const uintptr_t>(Object), Off::UEnum::Names - 0x8, Off::InSDK::Name::FNameSize);
	}


	static auto GetNameValuePairsWithIndex = []<typename NameType, typename ValueType>(const TArray<TPair<NameType, ValueType>>&EnumNameValuePairs)
	{
		std::vector<std::pair<FName, int64>> Ret;

		for (int i = 0; i < EnumNameValuePairs.Num(); i++)
		{
			Ret.push_back({ FName(&EnumNameValuePairs[i].First), EnumNameValuePairs[i].Second });
		}

		return Ret;
	};

	static auto GetNameValuePairs = []<typename NameType>(const TArray<NameType>&EnumNameValuePairs)
	{
		std::vector<std::pair<FName, int64>> Ret;

		for (int i = 0; i < EnumNameValuePairs.Num(); i++)
		{
			Ret.push_back({ FName(&EnumNameValuePairs[i]), i });
		}

		return Ret;
	};

	if constexpr (Settings::EngineCore::bCheckEnumNamesInUEnum)
	{
		static auto SetIsNamesOnlyIfDevsTookCrack = [&]<typename NameType>(const TArray<TPair<NameType, UInt8As64>>&EnumNames)
		{
			/* This is a hacky workaround for UEnum::Names which sometimes store the enum-value and sometimes don't. I've seen much of UE, but what drugs did some devs take???? */
			//Settings::Internal::bIsEnumNameOnly = EnumNames[0].Second != 0 || EnumNames[1].Second != 1;
			// TODO (encryqed): Bruder was??? fix das mal iwi das geht nur durch hardcode idk frag fisch 
			Settings::Internal::bIsEnumNameOnly = false;
		};

		if (Settings::Internal::bUseCasePreservingName)
		{
			SetIsNamesOnlyIfDevsTookCrack(*reinterpret_cast<TArray<TPair<Name16Byte, UInt8As64>>*>(Object + Off::UEnum::Names));
		}
		else
		{
			SetIsNamesOnlyIfDevsTookCrack(*reinterpret_cast<TArray<TPair<Name08Byte, UInt8As64>>*>(Object + Off::UEnum::Names));
		}
	}

	if (Settings::Internal::bIsEnumNameOnly)
	{
		if (Settings::Internal::bUseCasePreservingName)
			return GetNameValuePairs(*reinterpret_cast<TArray<Name16Byte>*>(Object + Off::UEnum::Names));

		return GetNameValuePairs(*reinterpret_cast<TArray<Name08Byte>*>(Object + Off::UEnum::Names));
	}
	else
	{
		/* This only applies very very rarely on weird UE4.13 or UE4.14 games where the devs didn't know what they were doing. */
		if (Settings::Internal::bIsSmallEnumValue)
		{
			if (Settings::Internal::bUseCasePreservingName)
				return GetNameValuePairsWithIndex(*reinterpret_cast<TArray<TPair<Name16Byte, UInt8As64>>*>(Object + Off::UEnum::Names));

			return GetNameValuePairsWithIndex(*reinterpret_cast<TArray<TPair<Name08Byte, UInt8As64>>*>(Object + Off::UEnum::Names));
		}

		if (Settings::Internal::bUseCasePreservingName)
			return GetNameValuePairsWithIndex(*reinterpret_cast<TArray<TPair<Name16Byte, int64>>*>(Object + Off::UEnum::Names));

		return GetNameValuePairsWithIndex(*reinterpret_cast<TArray<TPair<Name08Byte, int64>>*>(Object + Off::UEnum::Names));
	}
}

std::string UEEnum::GetSingleName(int32 Index) const
{
	return GetNameValuePairs()[Index].first.ToString();
}

std::string UEEnum::GetEnumPrefixedName() const
{
	std::string Temp = GetValidName();

	return Temp[0] == 'E' ? Temp : 'E' + Temp;
}

std::string UEEnum::GetEnumTypeAsStr() const
{
	return "enum class " + GetEnumPrefixedName();
}


std::pair<uint8_t, bool> UEEnum::GetSizeSignedPair() const
{
	if (!Settings::Internal::bHasUnderlayingTypeInUEnum)
		return { 1, false };

	const EUnderlyingType Type = *reinterpret_cast<EUnderlyingType*>(Object + Off::UEnum::UnderlyingType);

	const bool bIsSigned = Type < EUnderlyingType::uint8;
	const uint8_t Size = 1 << (static_cast<uint8_t>(Type) % 4);

	return { Size, bIsSigned };
}

UEStruct UEStruct::GetSuper() const
{
	if (DF::IsDeltaForce())
	{
		const uint64_t Super = DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Object) + Off::UStruct::SuperStruct);

		/* A self-referencing SuperStruct turns every 'for (S; S; S = S.GetSuper())'
		   walk into an infinite loop instead of a crash, so cut it at the source. */
		if (Super == 0 || Super == reinterpret_cast<uint64_t>(Object))
			return UEStruct(nullptr);

		return UEStruct(reinterpret_cast<void*>(Super));
	}

	return UEStruct(*reinterpret_cast<void**>(Object + Off::UStruct::SuperStruct));
}

UEField UEStruct::GetChild() const
{
	if (DF::IsDeltaForce())
		return UEField(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Object) + Off::UStruct::Children)));

	return UEField(*reinterpret_cast<void**>(Object + Off::UStruct::Children));
}

UEFField UEStruct::GetChildProperties() const
{
	if (DF::IsDeltaForce())
		return UEFField(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Object) + Off::UStruct::ChildProperties)));

	return UEFField(*reinterpret_cast<void**>(Object + Off::UStruct::ChildProperties));
}

int16 UEStruct::GetMinAlignment() const
{
	return *reinterpret_cast<int16*>(Object + Off::UStruct::MinAlignment);
}

int32 UEStruct::GetStructSize() const
{
	return *reinterpret_cast<int32*>(Object + Off::UStruct::Size);
}

bool UEStruct::HasType(UEStruct Type) const
{
	if (Type == nullptr)
		return false;

	/* Unbounded on purpose in UE, but on this client a broken super chain
	   silently walks forever. Cap it well past any real inheritance depth. */
	constexpr int32 MaxDepth = 0x30;
	UEStruct S = *this;

	for (int32 Depth = 0; S && Depth < MaxDepth; ++Depth)
	{
		if (S == Type)
			return true;

		S = S.GetSuper();
	}

	return false;
}

std::vector<UEProperty> UEStruct::GetProperties() const
{
	std::vector<UEProperty> Properties;

	if (Settings::Internal::bUseFProperty)
	{
		int32 Guard = 0;
		for (UEFField Field = GetChildProperties(); Field; Field = Field.GetNext())
		{
			if (++Guard > 0x800)
				break;

			if (Field.IsA(EClassCastFlags::Property))
				Properties.push_back(Field.Cast<UEProperty>());
		}

		return Properties;
	}
	int32 Guard = 0;
	for (UEField Field = GetChild(); Field; Field = Field.GetNext())
	{
		/* A self-referencing or cycling Next chain hangs the whole dump. */
		if (++Guard > 0x800)
			break;

		if (Field.IsA(EClassCastFlags::Property))
			Properties.push_back(Field.Cast<UEProperty>());
	}

	return Properties;
}

std::vector<UEFunction> UEStruct::GetFunctions() const
{
	std::vector<UEFunction> Functions;

	int32 Guard = 0;
	for (UEField Field = GetChild(); Field; Field = Field.GetNext())
	{
		if (++Guard > 0x10000)
			break;

		if (Field.IsA(EClassCastFlags::Function))
			Functions.push_back(Field.Cast<UEFunction>());
	}

	return Functions;
}

UEProperty UEStruct::FindMember(const std::string& MemberName, EClassCastFlags TypeFlags) const
{
	if (!Object)
		return nullptr;

	if (Settings::Internal::bUseFProperty)
	{
		for (UEFField Field = GetChildProperties(); Field; Field = Field.GetNext())
		{
			if (Field.IsA(TypeFlags) && Field.GetName() == MemberName)
			{
				return Field.Cast<UEProperty>();
			}
		}
	}

	for (UEField Field = GetChild(); Field; Field = Field.GetNext())
	{
		if (Field.IsA(TypeFlags) && Field.GetName() == MemberName)
		{
			return Field.Cast<UEProperty>();
		}
	}

	return nullptr;
}

bool UEStruct::HasMembers() const
{
	if (!Object)
		return false;

	if (Settings::Internal::bUseFProperty)
	{
		for (UEFField Field = GetChildProperties(); Field; Field = Field.GetNext())
		{
			if (Field.IsA(EClassCastFlags::Property))
				return true;
		}
	}
	else
	{
		for (UEField F = GetChild(); F; F = F.GetNext())
		{
			if (F.IsA(EClassCastFlags::Property))
				return true;
		}
	}

	return false;
}

EClassCastFlags UEClass::GetCastFlags() const
{
	/*
	 * Delta Force's object scan cannot prove that every class pointer really
	 * points at a UClass, so read through the fault tolerant path. A plain
	 * dereference here takes the process down on the first bogus object.
	 */
	EClassCastFlags Flags = EClassCastFlags::None;
	if (DF::IsDeltaForce() && !DF::Read(reinterpret_cast<uint64_t>(Object) + Off::UClass::CastFlags, &Flags, sizeof(Flags)))
		return EClassCastFlags::None;

	return DF::IsDeltaForce()
		? Flags
		: *reinterpret_cast<EClassCastFlags*>(Object + Off::UClass::CastFlags);
}

std::string UEClass::StringifyCastFlags() const
{
	return StringifyClassCastFlags(GetCastFlags());
}

bool UEClass::IsType(EClassCastFlags TypeFlag) const
{
	return (TypeFlag != EClassCastFlags::None ? (GetCastFlags() & TypeFlag) : true);
}

UEObject UEClass::GetDefaultObject() const
{
	void* ObjectPtr = nullptr;
	if (DF::IsDeltaForce() && !DF::Read(reinterpret_cast<uint64_t>(Object) + Off::UClass::ClassDefaultObject, &ObjectPtr, sizeof(ObjectPtr)))
		return UEObject(nullptr);

	return UEObject(DF::IsDeltaForce()
		? ObjectPtr
		: *reinterpret_cast<void**>(Object + Off::UClass::ClassDefaultObject));
}

TArray<FImplementedInterface> UEClass::GetImplementedInterfaces() const
{
	TArray<FImplementedInterface> Interfaces{};

	if (DF::IsDeltaForce())
	{
		/*
		 * A -1 offset means "this layout was never found in the client". Reading
		 * anyway pulls 24 bytes of garbage out of Object - 1 and hands the caller a
		 * TArray with a bogus Data pointer and a random Num, which is exactly how a
		 * range-for over interfaces turns into an access violation.
		 */
		if (Off::UClass::ImplementedInterfaces < 0)
			return Interfaces;

		DF::Read(reinterpret_cast<uint64_t>(Object) + Off::UClass::ImplementedInterfaces, &Interfaces, sizeof(Interfaces));
		return Interfaces;
	}

	return *reinterpret_cast<TArray<FImplementedInterface>*>(Object + Off::UClass::ImplementedInterfaces);
}

UEFunction UEClass::GetFunction(const std::string& ClassName, const std::string& FuncName) const
{
	for (UEStruct Struct = *this; Struct; Struct = Struct.GetSuper())
	{
		if (Struct.GetName() != ClassName)
			continue;

		for (UEField Field = Struct.GetChild(); Field; Field = Field.GetNext())
		{
			if (Field.IsA(EClassCastFlags::Function) && Field.GetName() == FuncName)
			{
				return Field.Cast<UEFunction>();
			}
		}

	}

	return nullptr;
}

EFunctionFlags UEFunction::GetFunctionFlags() const
{
	return *reinterpret_cast<EFunctionFlags*>(Object + Off::UFunction::FunctionFlags);
}

bool UEFunction::HasFlags(EFunctionFlags FuncFlags) const
{
	return GetFunctionFlags() & FuncFlags;
}

void* UEFunction::GetExecFunction() const
{
	return *reinterpret_cast<void**>(Object + Off::UFunction::ExecFunction);
}

UEProperty UEFunction::GetReturnProperty() const
{
	for (auto Prop : GetProperties())
	{
		if (Prop.HasPropertyFlags(EPropertyFlags::ReturnParm))
			return Prop;
	}

	return nullptr;
}


std::string UEFunction::StringifyFlags(const char* Seperator)  const
{
	return StringifyFunctionFlags(GetFunctionFlags(), Seperator);
}

std::string UEFunction::GetParamStructName() const
{
	return GetOuter().GetCppName() + "_" + GetValidName() + "_Params";
}

void* UEProperty::GetAddress()
{
	return Base;
}

const void* UEProperty::GetAddress() const
{
	return Base;
}

std::pair<UEClass, UEFFieldClass> UEProperty::GetClass() const
{
	if (Settings::Internal::bUseFProperty)
		return { UEClass(0), UEFField(Base).GetClass() };

	return { UEObject(Base).GetClass(), UEFFieldClass(0) };
}

EClassCastFlags UEProperty::GetCastFlags() const
{
	auto [Class, FieldClass] = GetClass();

	return Class ? Class.GetCastFlags() : FieldClass.GetCastFlags();
}

UEProperty::operator bool() const
{
	return Base != nullptr && ((Base + Off::UObject::Class) != nullptr || (Base + Off::FField::Class) != nullptr);
}


bool UEProperty::IsA(EClassCastFlags TypeFlags) const
{
	if (GetClass().first)
		return GetClass().first.IsType(TypeFlags);

	return GetClass().second.IsType(TypeFlags);
}

FName UEProperty::GetFName() const
{
	if (Settings::Internal::bUseFProperty)
	{
		return FName(Base + Off::FField::Name); //Not the real FName, but a wrapper which holds the address of a FName
	}

	return FName(Base + Off::UObject::Name); //Not the real FName, but a wrapper which holds the address of a FName
}

int32 UEProperty::GetArrayDim() const
{
	/* Delta Force stores ArrayDim as a single byte and packs other flags right
	   after it: reading 4 bytes pulled in neighbour bits, which is where
	   "UberGraphFrame[0x6F0001]" came from. */
	if (DF::IsDeltaForce())
	{
		uint8 Value = 0;
		DF::Read(reinterpret_cast<uint64_t>(Base) + Off::Property::ArrayDim, &Value, sizeof(Value));
		return Value;
	}

	if (Settings::Internal::bUseUint8ArrayDim)
	{
		if (DF::IsDeltaForce())
		{
			uint8 Value = 0;
			DF::Read(reinterpret_cast<uint64_t>(Base) + Off::Property::ArrayDim, &Value, sizeof(Value));
			return Value;
		}

		return *reinterpret_cast<uint8*>(Base + Off::Property::ArrayDim);
	}

	if (DF::IsDeltaForce())
	{
		int32 Value = 0;
		DF::Read(reinterpret_cast<uint64_t>(Base) + Off::Property::ArrayDim, &Value, sizeof(Value));
		return Value;
	}

	return *reinterpret_cast<int32*>(Base + Off::Property::ArrayDim);
}

int32 UEProperty::GetSize() const
{
	if (DF::IsDeltaForce())
	{
		/* The ElementSize field at 0x3C returns 1 on this client (a TArray came back
		   as one byte). Container properties are always 0x10 in UE's ABI, so pin
		   those; everything else keeps the raw value and is padded by the generator. */
		const uint64_t SizeFlags = static_cast<uint64_t>(GetCastFlags());

		if ((SizeFlags & static_cast<uint64_t>(EClassCastFlags::ArrayProperty)) != 0 ||
			(SizeFlags & static_cast<uint64_t>(EClassCastFlags::SetProperty)) != 0 ||
			(SizeFlags & static_cast<uint64_t>(EClassCastFlags::MapProperty)) != 0)
			return 0x10;

		int32 Value = 0;
		DF::Read(reinterpret_cast<uint64_t>(Base) + Off::Property::ElementSize, &Value, sizeof(Value));
		return Value;
	}

	return *reinterpret_cast<int32*>(Base + Off::Property::ElementSize);
}

int32 UEProperty::GetOffset() const
{
	if (DF::IsDeltaForce())
	{
		int32 Value = 0;
		DF::Read(reinterpret_cast<uint64_t>(Base) + Off::Property::Offset_Internal, &Value, sizeof(Value));
		return Value;
	}

	return *reinterpret_cast<int32*>(Base + Off::Property::Offset_Internal);
}

EPropertyFlags UEProperty::GetPropertyFlags() const
{
	return *reinterpret_cast<EPropertyFlags*>(Base + Off::Property::PropertyFlags);
}

bool UEProperty::HasPropertyFlags(EPropertyFlags PropertyFlag) const
{
	return GetPropertyFlags() & PropertyFlag;
}

bool UEProperty::IsType(EClassCastFlags PossibleTypes) const
{
	return (static_cast<uint64>(GetCastFlags()) & static_cast<uint64>(PossibleTypes)) != 0;
}

std::string UEProperty::GetName() const
{
	return Base ? GetFName().ToString() : "None";
}

std::string UEProperty::GetValidName() const
{
	return Base ? GetFName().ToValidString() : "None";
}

int32 UEProperty::GetAlignment() const
{
	const std::pair<UEClass, UEFFieldClass> ClassPair = GetClass();
	EClassCastFlags TypeFlags = (ClassPair.first ? ClassPair.first.GetCastFlags() : ClassPair.second.GetCastFlags());

	if (TypeFlags & EClassCastFlags::ByteProperty)
	{
		return alignof(uint8); // 0x1
	}
	else if (TypeFlags & EClassCastFlags::UInt16Property)
	{
		return alignof(uint16); // 0x2
	}
	else if (TypeFlags & EClassCastFlags::UInt32Property)
	{
		return alignof(uint32); // 0x4
	}
	else if (TypeFlags & EClassCastFlags::UInt64Property)
	{
		return sizeof(void*); // 0x4 on 32bit or 0x8 on 64bit
	}
	else if (TypeFlags & EClassCastFlags::Int8Property)
	{
		return alignof(int8); // 0x1
	}
	else if (TypeFlags & EClassCastFlags::Int16Property)
	{
		return alignof(int16); // 0x2
	}
	else if (TypeFlags & EClassCastFlags::IntProperty)
	{
		return alignof(int32); // 0x4
	}
	else if (TypeFlags & EClassCastFlags::Int64Property)
	{
		return sizeof(void*); // 0x4 on 32bit or 0x8 on 64bit
	}
	else if (TypeFlags & EClassCastFlags::FloatProperty)
	{
		return alignof(float); // 0x4
	}
	else if (TypeFlags & EClassCastFlags::DoubleProperty)
	{
		return sizeof(void*); // 0x4 on 32bit or 0x8 on 64bit
	}
	else if (TypeFlags & EClassCastFlags::ClassProperty)
	{
		return alignof(void*); // 0x4 / 0x8
	}
	else if (TypeFlags & EClassCastFlags::NameProperty)
	{
		return alignof(int32); // FName is a bunch of int32s
	}
	else if (TypeFlags & EClassCastFlags::StrProperty)
	{
		return alignof(FString); // 0x8
	}
	else if (TypeFlags & EClassCastFlags::TextProperty)
	{
		return alignof(FString); // alignof member FString
	}
	else if (TypeFlags & EClassCastFlags::BoolProperty)
	{
		return alignof(bool); // 0x1
	}
	else if (TypeFlags & EClassCastFlags::StructProperty)
	{
		return Cast<UEStructProperty>().GetUnderlayingStruct().GetMinAlignment();
	}
	else if (TypeFlags & EClassCastFlags::ArrayProperty)
	{
		return alignof(TArray<int>); // 0x8
	}
	else if (TypeFlags & EClassCastFlags::DelegateProperty)
	{
		return alignof(int32); // 0x4
	}
	else if (TypeFlags & EClassCastFlags::WeakObjectProperty)
	{
		return alignof(int32); // TWeakObjectPtr is a bunch of int32s
	}
	else if (TypeFlags & EClassCastFlags::LazyObjectProperty)
	{
		return alignof(int32); // TLazyObjectPtr is a bunch of int32s
	}
	else if (TypeFlags & EClassCastFlags::SoftClassProperty)
	{
		return alignof(FString); // alignof member FString
	}
	else if (TypeFlags & EClassCastFlags::SoftObjectProperty)
	{
		return alignof(FString); // alignof member FString
	}
	else if (TypeFlags & EClassCastFlags::ObjectProperty)
	{
		return alignof(void*); // 0x4 / 0x8
	}
	else if (TypeFlags & EClassCastFlags::MapProperty)
	{
		return alignof(TArray<int>); // 0x8, TMap contains a TArray
	}
	else if (TypeFlags & EClassCastFlags::SetProperty)
	{
		return alignof(TArray<int>); // 0x8, TSet contains a TArray
	}
	else if (TypeFlags & EClassCastFlags::EnumProperty)
	{
		UEProperty P = Cast<UEEnumProperty>().GetUnderlayingProperty();

		return P ? P.GetAlignment() : 0x1;
	}
	else if (TypeFlags & EClassCastFlags::InterfaceProperty)
	{
		return alignof(void*); // 0x4 / 0x8
	}
	else if (TypeFlags & EClassCastFlags::FieldPathProperty)
	{
		return alignof(TArray<int>); // alignof member TArray<FName> and ptr;
	}
	else if (TypeFlags & EClassCastFlags::MulticastSparseDelegateProperty)
	{
		return 0x1; // size in PropertyFixup (alignment isn't greater than size)
	}
	else if (TypeFlags & EClassCastFlags::MulticastInlineDelegateProperty)
	{
		return alignof(TArray<int>);  // alignof member TArray<FName>
	}
	else if (TypeFlags & EClassCastFlags::OptionalProperty)
	{
		UEProperty ValueProperty = Cast<UEOptionalProperty>().GetValueProperty();

		/* If this check is true it means, that there is no bool in this TOptional to check if the value is set */
		if (ValueProperty.GetSize() == GetSize()) [[unlikely]]
			return ValueProperty.GetAlignment();

		return  GetSize() - ValueProperty.GetSize();
	}
	else if (TypeFlags & EClassCastFlags::Utf8StrProperty)
	{
		return alignof(FUtf8String); // 0x8, same as StrProperty
	}
	else if (TypeFlags & EClassCastFlags::AnsiStrProperty)
	{
		return alignof(FAnsiString); // 0x8, same as StrProperty
	}
	else if (TypeFlags & EClassCastFlags::VCellProperty)
	{
		return sizeof(void*); // pointer-sized
	}


	if (Settings::Internal::bUseFProperty)
	{
		static std::unordered_map<void*, int32> UnknownProperties;

		static auto TryFindPropertyRefInOptionalToGetAlignment = [](std::unordered_map<void*, int32>& OutProperties, void* PropertyClass) -> int32
		{
			/* Search for a TOptionalProperty that contains an instance of this property */
			for (UEObject Obj : ObjectArray())
			{
				if (!Obj.IsA(EClassCastFlags::Struct))
					continue;

				for (UEProperty Prop : Obj.Cast<UEStruct>().GetProperties())
				{
					if (!Prop.IsA(EClassCastFlags::OptionalProperty) || Prop.IsA(EClassCastFlags::ObjectPropertyBase))
						continue;

					UEOptionalProperty Optional = Prop.Cast<UEOptionalProperty>();

					/* Safe to use first member, as we're guaranteed to use FProperty */
					if (Optional.GetValueProperty().GetClass().second.GetAddress() == PropertyClass)
						return OutProperties.insert({ PropertyClass, Optional.GetAlignment() }).first->second;
				}
			}

			return OutProperties.insert({ PropertyClass, 0x1 }).first->second;
		};

		auto It = UnknownProperties.find(GetClass().second.GetAddress());

		/* Safe to use first member, as we're guaranteed to use FProperty */
		if (It == UnknownProperties.end())
			return TryFindPropertyRefInOptionalToGetAlignment(UnknownProperties, GetClass().second.GetAddress());

		return It->second;
	}

	return 0x1;
}

std::string UEProperty::GetCppType() const
{
	EClassCastFlags TypeFlags = (GetClass().first ? GetClass().first.GetCastFlags() : GetClass().second.GetCastFlags());

	if (TypeFlags & EClassCastFlags::ByteProperty)
	{
		return Cast<UEByteProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::UInt16Property)
	{
		return "uint16";
	}
	else if (TypeFlags & EClassCastFlags::UInt32Property)
	{
		return "uint32";
	}
	else if (TypeFlags & EClassCastFlags::UInt64Property)
	{
		return "uint64";
	}
	else if (TypeFlags & EClassCastFlags::Int8Property)
	{
		return "int8";
	}
	else if (TypeFlags & EClassCastFlags::Int16Property)
	{
		return "int16";
	}
	else if (TypeFlags & EClassCastFlags::IntProperty)
	{
		return "int32";
	}
	else if (TypeFlags & EClassCastFlags::Int64Property)
	{
		return "int64";
	}
	else if (TypeFlags & EClassCastFlags::FloatProperty)
	{
		return "float";
	}
	else if (TypeFlags & EClassCastFlags::DoubleProperty)
	{
		return "double";
	}
	else if (TypeFlags & EClassCastFlags::ClassProperty)
	{
		return Cast<UEClassProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::NameProperty)
	{
		return "class FName";
	}
	else if (TypeFlags & EClassCastFlags::StrProperty)
	{
		return "class FString";
	}
	else if (TypeFlags & EClassCastFlags::Utf8StrProperty)
	{
		return "FUtf8String";
	}
	else if (TypeFlags & EClassCastFlags::AnsiStrProperty)
	{
		return "FAnsiString";
	}
	else if (TypeFlags & EClassCastFlags::TextProperty)
	{
		return "class FText";
	}
	else if (TypeFlags & EClassCastFlags::BoolProperty)
	{
		return Cast<UEBoolProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::StructProperty)
	{
		return Cast<UEStructProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::ArrayProperty)
	{
		return Cast<UEArrayProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::WeakObjectProperty)
	{
		return Cast<UEWeakObjectProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::LazyObjectProperty)
	{
		return Cast<UELazyObjectProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::SoftClassProperty)
	{
		return Cast<UESoftClassProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::SoftObjectProperty)
	{
		return Cast<UESoftObjectProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::ObjectProperty)
	{
		return Cast<UEObjectProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::MapProperty)
	{
		return Cast<UEMapProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::SetProperty)
	{
		return Cast<UESetProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::EnumProperty)
	{
		return Cast<UEEnumProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::InterfaceProperty)
	{
		return Cast<UEInterfaceProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::FieldPathProperty)
	{
		if (Settings::Internal::bIsObjPtrInsteadOfFieldPathProperty)
			return Cast<UEObjectProperty>().GetCppType();

		return Cast<UEFieldPathProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::DelegateProperty)
	{
		return Cast<UEDelegateProperty>().GetCppType();
	}
	else if (TypeFlags & EClassCastFlags::OptionalProperty)
	{
		return Cast<UEOptionalProperty>().GetCppType();
	}
	else
	{
		return (GetClass().first ? GetClass().first.GetCppName() : GetClass().second.GetCppName()) + "_";;
	}
}

std::string UEProperty::GetPropClassName() const
{
	return GetClass().first ? GetClass().first.GetName() : GetClass().second.GetName();
}

std::string UEProperty::StringifyFlags() const
{
	return StringifyPropertyFlags(GetPropertyFlags());
}

UEEnum UEByteProperty::GetEnum() const
{
	if (DF::IsDeltaForce())
	{
		return UEEnum(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Base) + Off::ByteProperty::Enum)));
	}

	return UEEnum(*reinterpret_cast<void**>(Base + Off::ByteProperty::Enum));
}

std::string UEByteProperty::GetCppType() const
{
	if (UEEnum Enum = GetEnum())
	{
		return Enum.GetEnumTypeAsStr();
	}

	return "uint8";
}

uint8 UEBoolProperty::GetFieldMask() const
{
	return reinterpret_cast<Off::BoolProperty::UBoolPropertyBase*>(Base + Off::BoolProperty::Base)->FieldMask;
}

uint8 UEBoolProperty::GetByteOffset() const
{
	return reinterpret_cast<Off::BoolProperty::UBoolPropertyBase*>(Base + Off::BoolProperty::Base)->ByteOffset;
}

uint8 UEBoolProperty::GetBitIndex() const
{
	const uint8 FieldMask = GetFieldMask();

	const uint8_t InitialBitOffset = GetByteOffset() * 0x8; // Example: Offset 3 ==> This bitfield is in the 4th bit ==> 3 lower bytes have 3 * 8 = 24 bits

	if (FieldMask != 0xFF)
	{
		if (FieldMask == 0x01) { return InitialBitOffset + 0; }
		if (FieldMask == 0x02) { return InitialBitOffset + 1; }
		if (FieldMask == 0x04) { return InitialBitOffset + 2; }
		if (FieldMask == 0x08) { return InitialBitOffset + 3; }
		if (FieldMask == 0x10) { return InitialBitOffset + 4; }
		if (FieldMask == 0x20) { return InitialBitOffset + 5; }
		if (FieldMask == 0x40) { return InitialBitOffset + 6; }
		if (FieldMask == 0x80) { return InitialBitOffset + 7; }
	}

	return 0xFF;
}

bool UEBoolProperty::IsNativeBool() const
{
	return reinterpret_cast<Off::BoolProperty::UBoolPropertyBase*>(Base + Off::BoolProperty::Base)->FieldMask == 0xFF;
}

std::string UEBoolProperty::GetCppType() const
{
	return IsNativeBool() ? "bool" : "uint8";
}

UEClass UEObjectProperty::GetPropertyClass() const
{
	if (DF::IsDeltaForce())
	{
		return UEClass(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Base) + Off::ObjectProperty::PropertyClass)));
	}

	return UEClass(*reinterpret_cast<void**>(Base + Off::ObjectProperty::PropertyClass));
}

std::string UEObjectProperty::GetCppType() const
{
	return std::format("class {}*", GetPropertyClass() ? GetPropertyClass().GetCppName() : "UObject");
}

UEClass UEClassProperty::GetMetaClass() const
{
	if (DF::IsDeltaForce())
	{
		return UEClass(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Base) + Off::ClassProperty::MetaClass)));
	}

	return UEClass(*reinterpret_cast<void**>(Base + Off::ClassProperty::MetaClass));
}

std::string UEClassProperty::GetCppType() const
{
	return HasPropertyFlags(EPropertyFlags::UObjectWrapper) ? std::format("TSubclassOf<class {}>", GetMetaClass().GetCppName()) : "class UClass*";
}

std::string UEWeakObjectProperty::GetCppType() const
{
	return std::format("TWeakObjectPtr<class {}>", GetPropertyClass() ? GetPropertyClass().GetCppName() : "UObject");
}

std::string UELazyObjectProperty::GetCppType() const
{
	return std::format("TLazyObjectPtr<class {}>", GetPropertyClass() ? GetPropertyClass().GetCppName() : "UObject");
}

std::string UESoftObjectProperty::GetCppType() const
{
	return std::format("TSoftObjectPtr<class {}>", GetPropertyClass() ? GetPropertyClass().GetCppName() : "UObject");
}

std::string UESoftClassProperty::GetCppType() const
{
	return std::format("TSoftClassPtr<class {}>", GetMetaClass() ? GetMetaClass().GetCppName() : GetPropertyClass().GetCppName());
}

std::string UEInterfaceProperty::GetCppType() const
{
	return std::format("TScriptInterface<class {}>", GetPropertyClass().GetCppName());
}

UEStruct UEStructProperty::GetUnderlayingStruct() const
{
	if (DF::IsDeltaForce())
	{
		return UEStruct(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Base) + Off::StructProperty::Struct)));
	}

	return UEStruct(*reinterpret_cast<void**>(Base + Off::StructProperty::Struct));
}

std::string UEStructProperty::GetCppType() const
{
	return std::format("struct {}", GetUnderlayingStruct().GetCppName());
}

UEProperty UEArrayProperty::GetInnerProperty() const
{
	if (DF::IsDeltaForce())
	{
		return UEProperty(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Base) + Off::ArrayProperty::Inner)));
	}

	return UEProperty(*reinterpret_cast<void**>(Base + Off::ArrayProperty::Inner));
}

std::string UEArrayProperty::GetCppType() const
{
	return std::format("TArray<{}>", GetInnerProperty().GetCppType());
}

UEFunction UEDelegateProperty::GetSignatureFunction() const
{
	if (DF::IsDeltaForce())
	{
		return UEFunction(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Base) + Off::DelegateProperty::SignatureFunction)));
	}

	return UEFunction(*reinterpret_cast<void**>(Base + Off::DelegateProperty::SignatureFunction));
}

std::string UEDelegateProperty::GetCppType() const
{
	return "TDeleage<GetCppTypeIsNotImplementedForDelegates>";
}

UEFunction UEMulticastInlineDelegateProperty::GetSignatureFunction() const
{
	// Uses "Off::DelegateProperty::SignatureFunction" on purpose
	if (DF::IsDeltaForce())
	{
		return UEFunction(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Base) + Off::DelegateProperty::SignatureFunction)));
	}

	return UEFunction(*reinterpret_cast<void**>(Base + Off::DelegateProperty::SignatureFunction));
}

std::string UEMulticastInlineDelegateProperty::GetCppType() const
{
	return "TMulticastInlineDelegate<GetCppTypeIsNotImplementedForDelegates>";
}

UEProperty UEMapProperty::GetKeyProperty() const
{
	if (DF::IsDeltaForce())
	{
		Off::MapProperty::UMapPropertyBase BaseProps{};
		DF::Read(reinterpret_cast<uint64_t>(Base) + Off::MapProperty::Base, &BaseProps, sizeof(BaseProps));
		return UEProperty(static_cast<void*>(BaseProps.KeyProperty));
	}

	return UEProperty(reinterpret_cast<Off::MapProperty::UMapPropertyBase*>(Base + Off::MapProperty::Base)->KeyProperty);
}

UEProperty UEMapProperty::GetValueProperty() const
{
	if (DF::IsDeltaForce())
	{
		Off::MapProperty::UMapPropertyBase BaseProps{};
		DF::Read(reinterpret_cast<uint64_t>(Base) + Off::MapProperty::Base, &BaseProps, sizeof(BaseProps));
		return UEProperty(static_cast<void*>(BaseProps.ValueProperty));
	}

	return UEProperty(reinterpret_cast<Off::MapProperty::UMapPropertyBase*>(Base + Off::MapProperty::Base)->ValueProperty);
}

std::string UEMapProperty::GetCppType() const
{
	return std::format("TMap<{}, {}>", GetKeyProperty().GetCppType(), GetValueProperty().GetCppType());
}

UEProperty UESetProperty::GetElementProperty() const
{
	if (DF::IsDeltaForce())
	{
		return UEProperty(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Base) + Off::SetProperty::ElementProp)));
	}

	return UEProperty(*reinterpret_cast<void**>(Base + Off::SetProperty::ElementProp));
}

std::string UESetProperty::GetCppType() const
{
	return std::format("TSet<{}>", GetElementProperty().GetCppType());
}

UEProperty UEEnumProperty::GetUnderlayingProperty() const
{
	if (DF::IsDeltaForce())
	{
		Off::EnumProperty::UEnumPropertyBase BaseProps{};
		DF::Read(reinterpret_cast<uint64_t>(Base) + Off::EnumProperty::Base, &BaseProps, sizeof(BaseProps));
		return UEProperty(static_cast<void*>(BaseProps.UnderlayingProperty));
	}

	return UEProperty(reinterpret_cast<Off::EnumProperty::UEnumPropertyBase*>(Base + Off::EnumProperty::Base)->UnderlayingProperty);
}

UEEnum UEEnumProperty::GetEnum() const
{
	if (DF::IsDeltaForce())
	{
		Off::EnumProperty::UEnumPropertyBase BaseProps{};
		DF::Read(reinterpret_cast<uint64_t>(Base) + Off::EnumProperty::Base, &BaseProps, sizeof(BaseProps));
		return UEEnum(static_cast<void*>(BaseProps.Enum));
	}

	return UEEnum(reinterpret_cast<Off::EnumProperty::UEnumPropertyBase*>(Base + Off::EnumProperty::Base)->Enum);
}

std::string UEEnumProperty::GetCppType() const
{
	if (GetEnum())
		return GetEnum().GetEnumTypeAsStr();

	return GetUnderlayingProperty().GetCppType();
}

UEFFieldClass UEFieldPathProperty::GetFieldClass() const
{
	if (DF::IsDeltaForce())
	{
		return UEFFieldClass(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Base) + Off::FieldPathProperty::FieldClass)));
	}

	return UEFFieldClass(*reinterpret_cast<void**>(Base + Off::FieldPathProperty::FieldClass));
}

std::string UEFieldPathProperty::GetCppType() const
{
	return std::format("TFieldPath<struct {}>", GetFieldClass().GetCppName());
}

UEProperty UEOptionalProperty::GetValueProperty() const
{
	if (DF::IsDeltaForce())
	{
		return UEProperty(reinterpret_cast<void*>(DF::SafeObjectPtr(reinterpret_cast<uint64_t>(Base) + Off::OptionalProperty::ValueProperty)));
	}

	return UEProperty(*reinterpret_cast<void**>(Base + Off::OptionalProperty::ValueProperty));
}

std::string UEOptionalProperty::GetCppType() const
{
	return std::format("TOptional<{}>", GetValueProperty().GetCppType());
}
