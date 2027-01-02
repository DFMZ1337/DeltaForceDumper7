
#include "Generators/Generator.h"
#include "Managers/StructManager.h"
#include "Managers/EnumManager.h"
#include "Managers/MemberManager.h"
#include "Managers/PackageManager.h"

#include "HashStringTable.h"
#include "Utils.h"

#include "Platform.h"
#include "Json/json.hpp"

#include "df/DFCompat.h"

#include <fstream>

inline void InitSettings()
{
	if (DF::IsDeltaForce())
	{
		/* The client runs UE4.24.2 and carries none of the newer reflection
		   variants these probes hunt for. Probing the whole object table from a
		   foreign thread is also the single most reliable way to fault the dump,
		   so pin the known-good 4.24 defaults instead of searching. */
		Settings::Internal::bIsWeakObjectPtrWithoutTag = false;
		Settings::Internal::bUseLargeWorldCoordinates = false;
		Settings::Internal::bIsObjPtrInsteadOfFieldPathProperty = false;
		Settings::Internal::bUseUint8ArrayDim = false;

		DF::Log("[set] using Delta Force defaults (UE4.24.2)\n");
		return;
	}

	DF::Log("[set] weak object ptr\n");
	Settings::InitWeakObjectPtrSettings();

	DF::Log("[set] large world coordinates\n");
	Settings::InitLargeWorldCoordinateSettings();

	DF::Log("[set] object ptr property\n");
	Settings::InitObjectPtrPropertySettings();

	DF::Log("[set] array dim size\n");
	Settings::InitArrayDimSizeSettings();

	DF::Log("[set] done\n");
}


void Generator::InitEngineCore()
{
	/* manual override */
	//ObjectArray::Init(/*GObjects*/, /*Layout = Default*/); // FFixedUObjectArray (UEVersion < UE4.21)
	//ObjectArray::Init(/*GObjects*/, /*ChunkSize*/, /*Layout = Default*/); // FChunkedFixedUObjectArray (UEVersion >= UE4.21)

	//FName::Init(/*bForceGNames = false*/);
	//FName::Init(/*AppendString, FName::EOffsetOverrideType::AppendString*/);
	//FName::Init(/*ToString, FName::EOffsetOverrideType::ToString*/);
	//FName::Init(/*GNames, FName::EOffsetOverrideType::GNames, true/false*/);
 
	//Off::InSDK::ProcessEvent::InitPE(/*PEIndex*/);

	/* Back4Blood (requires manual GNames override) */
	//InitObjectArrayDecryption([](void* ObjPtr) -> uint8* { return reinterpret_cast<uint8*>(uint64(ObjPtr) ^ 0x8375); });

	/* Multiversus [Unsupported, weird GObjects-struct] */
	//InitObjectArrayDecryption([](void* ObjPtr) -> uint8* { return reinterpret_cast<uint8*>(uint64(ObjPtr) ^ 0x1B5DEAFD6B4068C); });

	DF::Log("[oe] ObjectArray::Init\n");
	ObjectArray::Init();

	DF::Log("[oe] FName::Init\n");
	CALL_PLATFORM_SPECIFIC_FUNCTION(FName::Init);

	DF::Log("[oe] Off::Init\n");
	Off::Init();

	DF::Log("[oe] PropertySizes::Init\n");
	PropertySizes::Init();

	DF::Log("[oe] InitPE\n");
	CALL_PLATFORM_SPECIFIC_FUNCTION(Off::InSDK::ProcessEvent::InitPE); // Must be at this position, relies on offsets initialized in Off::Init()

	DF::Log("[oe] InitFindFunctionChecked\n");
	Off::InSDK::Find::InitFindFunctionChecked();

	DF::Log("[oe] InitGWorld\n");
	Off::InSDK::World::InitGWorld(); // Must be at this position, relies on offsets initialized in Off::Init()

	DF::Log("[oe] InitTextOffsets\n");
	Off::InSDK::Text::InitTextOffsets(); // Must be at this position, relies on offsets initialized in Off::InitPE()

	DF::Log("[oe] InitSettings\n");
	InitSettings();

	DF::Log("[oe] InitEngineCore done\n");
}

void Generator::InitInternal()
{
	try
	{
		// Initialize PackageManager with all packages, their names, structs, classes enums, functions and dependencies
		DF::Log("[oi] PackageManager::Init\n");
		PackageManager::Init();

		// Initialize StructManager with all structs and their names
		DF::Log("[oi] StructManager::Init\n");
		StructManager::Init();

		// Initialize EnumManager with all enums and their names
		DF::Log("[oi] EnumManager::Init\n");
		EnumManager::Init();

		// Initialized all Member-Name collisions
		DF::Log("[oi] MemberManager::Init\n");
		MemberManager::Init();

		// Post-Initialize PackageManager after StructManager has been initialized. 'PostInit()' handles Cyclic-Dependencies detection
		DF::Log("[oi] PackageManager::PostInit\n");
		PackageManager::PostInit();

		DF::Log("[oi] InitInternal done\n");
	}
	catch (const std::exception& Ex)
	{
		DF::g_PhaseFailed = true;
		DF::Log("[oi] EXCEPTION: %s\n", Ex.what());
	}
	catch (...)
	{
		DF::g_PhaseFailed = true;
		DF::Log("[oi] EXCEPTION: unknown\n");
	}
}

bool Generator::SetupDumperFolder()
{
	try
	{
		/* The dumper ships as an injected DLL, so the SDK has to land next to it
		   instead of in the absolute path the standalone cmdlet used. One folder
		   per DLL is enough: MainFolder becomes <dll dir>\DeltaForceSDK. */
		if (DF::IsDeltaForce())
		{
			DumperFolder = fs::path(DF::DllDir());
			fs::create_directories(DumperFolder);
			return true;
		}

		std::string FolderName = (Settings::Generator::GameVersion + '-' + Settings::Generator::GameName);
		FileNameHelper::MakeValidFileName(FolderName);

		DumperFolder = fs::path(Settings::Generator::SDKGenerationPath) / FolderName;
		if (fs::exists(DumperFolder))
		{
			fs::path OldFolder = DumperFolder;

			if (Settings::Generator::bCreateUniqueBackups)
			{
				std::time_t Now = std::time(nullptr);
				OldFolder += ("_" + std::to_string(Now));
			}
			else
			{
				OldFolder += "_OLD";
			}

			std::cerr << "Folder already exists. Backing up to: " << OldFolder.generic_string() << "\n";

			fs::remove_all(OldFolder);
			fs::rename(DumperFolder, OldFolder);
		}

		fs::create_directories(DumperFolder);
	}
	catch (const std::filesystem::filesystem_error& fe)
	{
		std::cerr << "Could not create required folders! Info: \n";
		std::cerr << fe.what() << std::endl;
		return false;
	}

	return true;
}

bool Generator::SetupFolders(std::string& FolderName, fs::path& OutFolder)
{
	fs::path Dummy;
	std::string EmptyName = "";
	return SetupFolders(FolderName, OutFolder, EmptyName, Dummy);
}

bool Generator::SetupFolders(std::string& FolderName, fs::path& OutFolder, std::string& SubfolderName, fs::path& OutSubFolder)
{
	FileNameHelper::MakeValidFileName(FolderName);
	FileNameHelper::MakeValidFileName(SubfolderName);

	try
	{
		OutFolder = DumperFolder / FolderName;
		OutSubFolder = OutFolder / SubfolderName;

		/*
		 * DF: do NOT back up / delete the previous SDK folder.  Wiping ~1800
		 * generated files takes tens of seconds under the client's file
		 * monitoring (and was killing the game mid-generation); every file is
		 * rewritten in place by the generators anyway, so just reuse it.
		 */
		if (fs::exists(OutFolder) && !DF::IsDeltaForce())
		{
			fs::path Old = OutFolder.generic_string() + "_OLD";

			fs::remove_all(Old);

			try
			{
				fs::rename(OutFolder, Old);
			}
			catch (const std::filesystem::filesystem_error&)
			{
				/* DF keeps stale handles on the previous dump; just reuse the folder. */
				try
				{
					fs::remove_all(OutFolder);
				}
				catch (const std::filesystem::filesystem_error&)
				{
				}
			}
		}

		fs::create_directories(OutFolder);

		if (!SubfolderName.empty())
			fs::create_directories(OutSubFolder);
	}
	catch (const std::filesystem::filesystem_error& fe)
	{
		std::cerr << "Could not create required folders! Info: \n";
		std::cerr << fe.what() << std::endl;
		return false;
	}

	return true;
}


void DumpEditorOnlyMetadata(const fs::path& DumperFolder)
{
	if (Off::FField::EditorOnlyMetadata == -1)
		return;

	nlohmann::json MetadataJson;
	MetadataJson["GameName"] = Settings::Generator::GameName;
	MetadataJson["GameVersion"] = Settings::Generator::GameVersion;

	for (UEObject Obj : ObjectArray())
	{
		if (!Obj.IsA(EClassCastFlags::Struct))
			continue;

		UEStruct Struct = Obj.Cast<UEStruct>();

		std::vector<UEProperty> ChildProperties = Struct.GetProperties();
		if (ChildProperties.empty()) // Avoids allocating string for GetCppName() and prevents json from auto-creating empty objects for property-less structs
			continue;

		auto& StructMembers = MetadataJson[Struct.GetCppName()];
		for (UEProperty Prop : ChildProperties)
		{
			auto& Entries = StructMembers[Prop.GetValidName()];

			for (const auto& [Key, Value] : Prop.Cast<UEFField>().GetMetaData())
			{
				if (Key.empty() && Value.empty())
					continue;

				Entries[Key] = Value;
			}
		}
	}

	std::ofstream MetadataFile(DumperFolder / "Metadata.json");
	MetadataFile << MetadataJson.dump(4);
}
