#pragma once

#include <unordered_map>
#include <memory>

#include "df/DFCompat.h"
#include "ObjectArray.h"
#include "HashStringTable.h"
#include "CollisionManager.h"
#include "PredefinedMembers.h"


template<bool bIsDeferredTemplateCreation = true>
class MemberIterator
{
private:
	using PredefType = std::conditional_t<bIsDeferredTemplateCreation, PredefinedMember, void>;
	using DereferenceType = std::conditional_t<bIsDeferredTemplateCreation, class PropertyWrapper, void>;

private:
	const std::shared_ptr<class StructWrapper> Struct;

	const std::vector<UEProperty>& Members;
	const std::vector<PredefType>* PredefElements;

	int32 CurrentIdx = 0x0;
	int32 CurrentPredefIdx = 0x0;

	bool bIsCurrentlyPredefined = true;

public:
	inline MemberIterator(const std::shared_ptr<class StructWrapper>& Str, const std::vector<UEProperty>& Mbr, const std::vector<PredefType>* const Predefs = nullptr, int32 StartIdx = 0x0, int32 PredefStart = 0x0)
		: Struct(Str), Members(Mbr), PredefElements(Predefs), CurrentIdx(StartIdx), CurrentPredefIdx(PredefStart)
	{
		const int32 NextUnrealOffset = GetUnrealMemberOffset();
		const int32 NextPredefOffset = GetPredefMemberOffset();

		if (NextUnrealOffset < NextPredefOffset) [[likely]]
		{
			bIsCurrentlyPredefined = false;
		}
		else [[unlikely]]
		{
			bIsCurrentlyPredefined = true;
		}
	}

private:
	/* bIsProperty */
	inline bool IsValidUnrealMemberIndex() const { return CurrentIdx < Members.size(); }
	inline bool IsValidPredefMemberIndex() const { return PredefElements ? CurrentPredefIdx < PredefElements->size() : false; }

	int32 GetUnrealMemberOffset() const { return IsValidUnrealMemberIndex() ? Members.at(CurrentIdx).GetOffset() : 0xFFFFFFF; }
	int32 GetPredefMemberOffset() const { return IsValidPredefMemberIndex() ? PredefElements->at(CurrentPredefIdx).Offset : 0xFFFFFFF; }

public:
	DereferenceType operator*() const
	{
		return bIsCurrentlyPredefined ? DereferenceType(Struct, &PredefElements->at(CurrentPredefIdx)) : DereferenceType(Struct, Members.at(CurrentIdx));
	}

	inline MemberIterator& operator++()
	{
		bIsCurrentlyPredefined ? CurrentPredefIdx++ : CurrentIdx++;

		const int32 NextUnrealOffset = GetUnrealMemberOffset();
		const int32 NextPredefOffset = GetPredefMemberOffset();

		bIsCurrentlyPredefined = NextPredefOffset < NextUnrealOffset;
		
		return *this;
	}

public:
	inline bool operator==(const MemberIterator& Other) const { return CurrentIdx == Other.CurrentIdx && CurrentPredefIdx == Other.CurrentPredefIdx; }
	inline bool operator!=(const MemberIterator& Other) const { return CurrentIdx != Other.CurrentIdx || CurrentPredefIdx != Other.CurrentPredefIdx; }

public:
	inline MemberIterator begin() const { return *this; }

	inline MemberIterator end() const { return MemberIterator(Struct, Members, PredefElements, Members.size(), PredefElements ? PredefElements->size() : 0x0); }
};

template<bool bIsDeferredTemplateCreation = true>
class FunctionIterator
{
private:
	using PredefType = std::conditional_t<bIsDeferredTemplateCreation, PredefinedFunction, void>;
	using DereferenceType = std::conditional_t<bIsDeferredTemplateCreation, class FunctionWrapper, void> ;

private:
	const std::shared_ptr<StructWrapper> Struct;

	const std::vector<UEFunction>& Members;
	const std::vector<PredefType>* PredefElements;

	int32 CurrentIdx = 0x0;
	int32 CurrentPredefIdx = 0x0;

	bool bIsCurrentlyPredefined = true;

public:
	inline FunctionIterator(const std::shared_ptr<StructWrapper>& Str, const std::vector<UEFunction>& Mbr, const std::vector<PredefType>* const Predefs = nullptr, int32 StartIdx = 0x0, int32 PredefStart = 0x0)
		: Struct(Str), Members(Mbr), PredefElements(Predefs), CurrentIdx(StartIdx), CurrentPredefIdx(PredefStart)
	{
		bIsCurrentlyPredefined = bShouldNextMemberBePredefined();
	}

private:
	/* bIsFunction */
	inline bool IsNextPredefFunctionInline() const { return PredefElements ? PredefElements->at(CurrentPredefIdx).bIsBodyInline : false; }
	inline bool IsNextPredefFunctionStatic() const { return PredefElements ? PredefElements->at(CurrentPredefIdx).bIsStatic : false; }
	inline bool IsNextUnrealFunctionInline() const { return HasMoreUnrealMembers() ? Members.at(CurrentIdx).HasFlags(EFunctionFlags::Static) : false; }

	inline bool HasMorePredefMembers() const { return PredefElements ? CurrentPredefIdx < PredefElements->size() : false; }
	inline bool HasMoreUnrealMembers() const { return CurrentIdx < Members.size(); }

private:
	inline bool bShouldNextMemberBePredefined() const
	{
		const bool bHasMorePredefMembers = HasMorePredefMembers();
		const bool bHasMoreUnrealMembers = HasMoreUnrealMembers();

		if (!bHasMorePredefMembers)
			return false;

		if (PredefElements)
		{
			const PredefType& PredefFunc = PredefElements->at(CurrentPredefIdx);

			// Inline-body predefs are always last
			if (PredefFunc.bIsBodyInline && bHasMoreUnrealMembers)
				return false;

			// Non-inline static predefs are always first
			if (PredefFunc.bIsStatic)
				return true;

			// Switch from static predefs to static unreal functions
			if (bHasMoreUnrealMembers && Members.at(CurrentIdx).HasFlags(EFunctionFlags::Static))
				return false;

			return !PredefFunc.bIsBodyInline || !bHasMoreUnrealMembers;
		}

		return !bHasMoreUnrealMembers;
	}

public:
	inline DereferenceType operator*() const
	{
		return bIsCurrentlyPredefined ? DereferenceType(Struct, &PredefElements->at(CurrentPredefIdx)) : DereferenceType(Struct, Members.at(CurrentIdx));
	}

	inline FunctionIterator& operator++()
	{
		bIsCurrentlyPredefined ? CurrentPredefIdx++ : CurrentIdx++;

		bIsCurrentlyPredefined = bShouldNextMemberBePredefined();
		
		return *this;
	}

public:
	inline bool operator==(const FunctionIterator& Other) const { return CurrentIdx == Other.CurrentIdx && CurrentPredefIdx == Other.CurrentPredefIdx; }
	inline bool operator!=(const FunctionIterator& Other) const { return CurrentIdx != Other.CurrentIdx || CurrentPredefIdx != Other.CurrentPredefIdx; }

public:
	inline FunctionIterator begin() const { return *this; }

	inline FunctionIterator end() const { return FunctionIterator(Struct, Members, PredefElements, Members.size(), PredefElements ? PredefElements->size() : 0x0); }
};


class MemberManager
{
private:
	friend class StructWrapper;
	friend class FunctionWrapper;
	friend class MemberManagerTest;
	friend class CollisionManagerTest;

private:
	/* Map to lookup if a struct has predefined members */
	static inline const PredefinedMemberLookupMapType* PredefinedMemberLookup = nullptr;

	/* CollisionManager containing information on colliding member-/function-names */
	static inline CollisionManager MemberNames;

private:
	const std::shared_ptr<StructWrapper> Struct;

	std::vector<UEProperty> Members;
	std::vector<UEFunction> Functions;

	const std::vector<PredefinedMember>* PredefMembers = nullptr;
	const std::vector<PredefinedFunction>* PredefFunctions = nullptr;

private:
	MemberManager(UEStruct Str);
	MemberManager(const PredefinedStruct* Str);

public:
	int32 GetNumFunctions() const;
	int32 GetNumMembers() const;

	int32 GetNumPredefFunctions() const;
	int32 GetNumPredefMembers() const;

	bool HasFunctions() const;
	bool HasMembers() const;

	MemberIterator<true> IterateMembers() const;
	FunctionIterator<true> IterateFunctions() const;

public:
	static inline void SetPredefinedMemberLookupPtr(const PredefinedMemberLookupMapType* Lookup)
	{
		PredefinedMemberLookup = Lookup;
	}

	/* Add special names like "Class", "Flags, "Parms", etc. to avoid collisions on them */
	static void InitReservedNames();

	/* Allows replacing names of members/functions in structs. Eg. ASomeActor::snake_case -> ASomeActor::CamelCase. */
	static void InitNameReplacements();

	static inline void Init()
	{
		static bool bInitialized = false;

		if (bInitialized)
			return;

		/* NOTE: the latch is set at the very end of this function, not here. A run
		   that dies mid-way leaves it false so the pass can be retried. */

		/* Adds special names first, to avoid name-collisions with predefined members */
		InitReservedNames();

		/* Adds name replacements for FRotator and FBox members so their variations don't break predefined members. */
		if (!DF::IsDeltaForce())
		{
			InitNameReplacements();
		}
		else
		{
			DF::Log("[mminit] name replacements skipped\n");
		}

		/*
		 * The table has to be built even though member names themselves are read
		 * straight off the UProperty now (see PropertyWrapper::GetName): the package
		 * post-init pass walks it, and leaving it completely empty made that pass read
		 * a garbage pointer.  Each struct is guarded individually so the few that fault
		 * inside the engine's reflection helpers are skipped instead of aborting the
		 * walk, and the outer try covers the object-array walk itself.
		 */
		/* Delta Force: this walk faults inside the client's reflection helpers and the
		   fault escapes every catch(...) we can place (it lands in an inlined frame
		   MSVC gives no SEH frame), which then terminates the dumper thread and takes
		   the game down. Member names no longer depend on this table - they are read
		   straight off the UProperty - so it is skipped and only the tables that do
		   not need it are left unbuilt. */
		if (DF::IsDeltaForce())
		{
			DF::Log("[mminit] member name table skipped on this client\n");
			bInitialized = true;
			return;
		}

		size_t BuiltCount = 0;
		size_t SkippedCount = 0;

		/*
		 * Two layers of guarding. The inner one skips a single bad struct; the outer
		 * one exists because the object-array walk itself (UEObject::IsA on a
		 * half-initialised object) can fault, and an escape here would reach the
		 * vectored handler, which terminates the dumper thread while it may hold the
		 * process heap lock - that is what had been taking the game down with us.
		 */
		try
		{
			for (auto Obj : ObjectArray())
			{
				try
				{
					if (!Obj.IsA(EClassCastFlags::Struct))
						continue;

					AddStructToNameContainer(Obj.Cast<UEStruct>());
					++BuiltCount;
				}
				catch (...)
				{
					++SkippedCount;
				}
			}
		}
		catch (...)
		{
			DF::Log("[mminit] object walk aborted after %llu structs\n",
				static_cast<unsigned long long>(BuiltCount));
		}

		DF::Log("[mminit] name container built: %llu structs, %llu skipped\n",
			static_cast<unsigned long long>(BuiltCount),
			static_cast<unsigned long long>(SkippedCount));

		/* Only latch once the table is actually complete, so a run that died
		   halfway can be retried by re-injecting instead of silently producing
		   nameless members. */
		bInitialized = true;
	}

	static inline void AddStructToNameContainer(UEStruct Struct)
	{
		MemberNames.AddStructToNameContainer(
			Struct,
			(!Struct.IsA(EClassCastFlags::Class) && !Struct.IsA(EClassCastFlags::Function)),
			Struct.IsA(EClassCastFlags::Function)
		);
	}

	template<typename UEType>
	static inline NameInfo GetNameCollisionInfo(UEStruct Struct, UEType Member)
	{
		static_assert(std::is_same_v<UEType, UEProperty> || std::is_same_v<UEType, UEFunction>, "Type arguement in 'GetNameCollisionInfo' is of invalid type!");

		assert(Struct && "'GetNameCollisionInfo()' called with 'Struct' == nullptr");
		assert(Member && "'GetNameCollisionInfo()' called with 'Member' == nullptr");
		
		return MemberNames.GetNameCollisionInfoUnchecked(Struct, Member);
	}

	static inline std::string StringifyName(UEStruct Struct, NameInfo Name)
	{
		return MemberNames.StringifyName(Struct, Name);
	}
};
