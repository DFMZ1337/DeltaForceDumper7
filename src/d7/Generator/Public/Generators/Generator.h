#pragma once

#include <filesystem>

#include "df/DFCompat.h"

#include "Unreal/ObjectArray.h"
#include "Managers/DependencyManager.h"
#include "Managers/MemberManager.h"
#include "HashStringTable.h"


namespace fs = std::filesystem;

void DumpEditorOnlyMetadata(const fs::path& DumperFolder);

template<typename GeneratorType>
concept GeneratorImplementation = requires(GeneratorType t)
{
    /* Require static variables of type */
    GeneratorType::PredefinedMembers;
    requires(std::same_as<decltype(GeneratorType::PredefinedMembers), PredefinedMemberLookupMapType>);

    GeneratorType::MainFolderName;
    requires(std::same_as<decltype(GeneratorType::MainFolderName), std::string>);
    GeneratorType::SubfolderName;
    requires(std::same_as<decltype(GeneratorType::SubfolderName), std::string>);

    GeneratorType::MainFolder;
    requires(std::same_as<decltype(GeneratorType::MainFolder), fs::path>);
    GeneratorType::Subfolder;
    requires(std::same_as<decltype(GeneratorType::Subfolder), fs::path>);
    
    /* Require static functions */
    GeneratorType::Generate();

    GeneratorType::InitPredefinedMembers();
    GeneratorType::InitPredefinedFunctions();
};

class Generator
{
private:
    friend class GeneratorTest;

private:
    static inline fs::path DumperFolder;
    static inline bool bDumpedGObjects = false;
	static inline bool bDumepdEditorOnlyMetadata = false;

public:
    static void InitEngineCore();
    static void InitInternal();

private:
    static bool SetupDumperFolder();

    static bool SetupFolders(std::string& FolderName, fs::path& OutFolder);
    static bool SetupFolders(std::string& FolderName, fs::path& OutFolder, std::string& SubfolderName, fs::path& OutSubFolder);

public:
    template<GeneratorImplementation GeneratorType>
    static void Generate() 
    { 
        if (DumperFolder.empty())
        {
            if (!SetupDumperFolder())
            {
                DF::Log("[gen] SetupDumperFolder failed\n");
                return;
            }

            DF::Log("[gen] dumper folder = %s\n", DumperFolder.string().c_str());

            if (!bDumpedGObjects)
            {
                bDumpedGObjects = true;

                /* The object dumps are debug artefacts that walk every single
                   object; they are not an input of the SDK and they are the
                   slowest, most fault-prone step on this client. */
                if (!DF::IsDeltaForce())
                {
                    ObjectArray::DumpObjects(DumperFolder);

                    if (Settings::Internal::bUseFProperty)
                        ObjectArray::DumpObjectsWithProperties(DumperFolder);
                }
                else
                {
                    DF::Log("[gen] object dumps skipped\n");
                }
            }

            if (!bDumepdEditorOnlyMetadata)
            {
                bDumepdEditorOnlyMetadata = true;

                if (!DF::IsDeltaForce())
                    DumpEditorOnlyMetadata(DumperFolder);
                else
                    DF::Log("[gen] editor metadata skipped\n");
            }
        }

        if (!SetupFolders(GeneratorType::MainFolderName, GeneratorType::MainFolder, GeneratorType::SubfolderName, GeneratorType::Subfolder))
        {
            DF::Log("[gen] SetupFolders failed for %s\n", GeneratorType::MainFolderName.c_str());
            return;
        }

        DF::Log("[gen] folders ready: %s / %s\n", GeneratorType::MainFolder.string().c_str(), GeneratorType::Subfolder.string().c_str());

        GeneratorType::InitPredefinedMembers();
        GeneratorType::InitPredefinedFunctions();

        DF::Log("[gen] predefined members done\n");

        MemberManager::SetPredefinedMemberLookupPtr(&GeneratorType::PredefinedMembers);

        if (DF::IsDeltaForce())
        {
            Settings::CppGenerator::GetImageBaseFuncBody = DF::GetImageBaseBody();
            DF::Log("[gen] image base body installed\n");
        }

        GeneratorType::Generate();
    };
};
