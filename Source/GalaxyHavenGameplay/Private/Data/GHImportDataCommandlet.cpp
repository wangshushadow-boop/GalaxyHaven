#include "Data/GHImportDataCommandlet.h"

#if WITH_EDITOR
#include "Data/GHDataTables.h"
#include "Data/GHBusinessDefaults.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace GH::Data
{
    static FString ReadSources(FCandidates& Tables)
    {
        FRegistry Registry;
        RegisterBusiness(Registry);
        RegisterItems(Registry);
        RegisterJourney(Registry);
        RegisterProgression(Registry);
        const FString Root = FPaths::ProjectDir() / TEXT("GameData/");
        TArray<FString> Files;
        IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*.csv"), true, false);
        for (FString File : Files)
        {
            FPaths::MakePathRelativeTo(File, *Root);
            if (!Registry.Types.Contains(FPaths::ChangeExtension(File, TEXT(""))))
                return TEXT("发现未注册的业务表 ") + File;
        }
        for (const auto& Entry : Registry.Types)
        {
            const FString File = Root / Entry.Key + TEXT(".csv");
            TStrongObjectPtr<UDataTable> Table(NewObject<UDataTable>());
            if (FString Error = ImportCSV(File, Entry.Value, *Table); !Error.IsEmpty()) return Error;
            // 掉落权重与明细只参与专服抽样，客户端收到公开结果。
            Table->bStripFromClientBuilds = Entry.Key == TEXT("World/LootEntries") || Entry.Key == TEXT("World/LootTables");
            Tables.Add(Entry.Key, MoveTemp(Table));
        }
        return ValidateCandidates(Tables);
    }

    static bool Matches(const UDataTable& Table, const UDataTable& Source)
    {
        if (Table.GetRowStruct() != Source.GetRowStruct() ||
            Table.bStripFromClientBuilds != Source.bStripFromClientBuilds ||
            Table.GetRowNames() != Source.GetRowNames()) return false;
        for (const auto& Row : Source.GetRowMap())
        {
            const uint8* Saved = Table.FindRowUnchecked(Row.Key);
            if (!Saved || !Source.GetRowStruct()->CompareScriptStruct(Saved, Row.Value, 0)) return false;
        }
        return true;
    }

    static FString UpdateAsset(const FString& Path, const UDataTable& Source, bool CheckOnly, int32& Changed)
    {
        const FString PackagePath = PackageName(Path);
        const FString File = FPackageName::LongPackageNameToFilename(PackagePath, FPackageName::GetAssetPackageExtension());
        UDataTable* Asset = nullptr;
        if (IFileManager::Get().FileExists(*File))
        {
            Asset = LoadObject<UDataTable>(nullptr, *(PackagePath + TEXT(".") + FPaths::GetCleanFilename(Path)));
            if (!Asset) return TEXT("无法读取已有资产 ") + File;
            if (Matches(*Asset, Source)) return {};
        }
        if (CheckOnly) return TEXT("资产缺失或与 CSV 不一致，请执行 workspace.py data 更新 ") + Path;
        if (!Asset)
        {
            UPackage* Package = CreatePackage(*PackagePath);
            Asset = NewObject<UDataTable>(Package, *FPaths::GetCleanFilename(Path), RF_Public | RF_Standalone);
        }
        Asset->bStripFromClientBuilds = Source.bStripFromClientBuilds;
        const auto Errors = Asset->CreateTableFromOtherTable(&Source);
        if (Errors.Num()) return Path + TEXT(" ") + FString::Join(Errors, TEXT(" / "));
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
        FSavePackageArgs Args;
        Args.TopLevelFlags = RF_Public | RF_Standalone;
        if (!UPackage::SavePackage(Asset->GetOutermost(), Asset, *File, Args))
            return TEXT("保存数据表失败 ") + File;
        ++Changed;
        UE_LOG(LogTemp, Display, TEXT("DataTable saved %s rows=%d"), *Path, Source.GetRowMap().Num());
        return {};
    }
}
#endif

int32 UGHImportDataCommandlet::Main(const FString& Params)
{
#if WITH_EDITOR
    using namespace GH::Data;
    const bool CheckOnly = FParse::Param(*Params, TEXT("CheckOnly"));
    FCandidates Tables;
    if (FString Error = ReadSources(Tables); !Error.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("CSV 校验失败，未写入任何资产。%s"), *Error);
        return 1;
    }
    int32 Changed = 0, Rows = 0;
    for (const auto& Entry : Tables)
    {
        Rows += Entry.Value->GetRowMap().Num();
        if (FString Error = UpdateAsset(Entry.Key, *Entry.Value, CheckOnly, Changed); !Error.IsEmpty())
        {
            UE_LOG(LogTemp, Error, TEXT("%s"), *Error);
            return 1;
        }
    }
    UE_LOG(LogTemp, Display, TEXT("DataTables OK tables=%d rows=%d saved=%d check=%d"),
        Tables.Num(), Rows, Changed, CheckOnly);
    return 0;
#else
    return 1;
#endif
}
