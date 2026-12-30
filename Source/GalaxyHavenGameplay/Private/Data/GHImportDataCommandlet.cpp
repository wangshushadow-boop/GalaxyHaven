#include "Data/GHImportDataCommandlet.h"

#if WITH_EDITOR
#include "AI/GHBuildWildTreeCommandlet.h"
#include "Data/GHDataTables.h"
#include "Data/GHBusinessDefaults.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Planet/GHPlanetCatalog.h"
#include "Engine/World.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "UObject/SavePackage.h"

namespace GH::Data
{
    // 每个监听世界需要独立的关卡包名，客户端才能通过 UE 的正常地图握手加载它。
    // 这里只生成空地图，地表、设施和建筑仍由该世界的星球实例安装。
    static bool PreparePlanetMaps(bool bCheck)
    {
        const auto* Catalog = GetDefault<UGHPlanetCatalog>();
        for (const auto& Definition : Catalog->Planets)
        {
            if (!Catalog->Find(Definition.Id)) return false;
            const FString Name = UGHPlanetCatalog::WorldPackage(Definition.Id);
            const FString File = FPackageName::LongPackageNameToFilename(Name, FPackageName::GetMapPackageExtension());
            if (IFileManager::Get().FileExists(*File)) continue;
            if (bCheck)
            {
                UE_LOG(LogTemp, Error, TEXT("缺少星球地图 %s，请执行 workspace.py data"), *Name);
                return false;
            }
            UPackage* Package = CreatePackage(*Name);
            Package->SetPackageFlags(PKG_ContainsMap);
            UWorld* World = UWorld::CreateWorld(EWorldType::Inactive, false, FName(*FPackageName::GetShortName(Name)),
                Package, false);
            if (!World) return false;
            World->SetFlags(RF_Public | RF_Standalone);
            IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
            FSavePackageArgs Args;
            Args.TopLevelFlags = RF_Public | RF_Standalone;
            const bool bSaved = UPackage::SavePackage(Package, World, *File, Args);
            World->DestroyWorld(false);
            if (!bSaved) return false;
        }
        return true;
    }

    static FString ReadSources(FCandidates& Tables)
    {
        FRegistry Registry;
        RegisterBusiness(Registry);
        RegisterItems(Registry);
        RegisterOffers(Registry);
        RegisterProgression(Registry);
        RegisterPlanets(Registry);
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
            // 怪物策略和掉落权重只在专服使用，客户端从复制目录读取公开属性。
            Table->bStripFromClientBuilds = Entry.Key == TEXT("World/Monsters") ||
                Entry.Key == TEXT("World/LootEntries") || Entry.Key == TEXT("World/LootTables");
            Tables.Add(Entry.Key, MoveTemp(Table));
        }
        return ValidateCandidates(Tables);
    }

    static FString Difference(const UDataTable& Table, const UDataTable& Source)
    {
        if (Table.GetRowStruct() != Source.GetRowStruct() ||
            Table.bStripFromClientBuilds != Source.bStripFromClientBuilds) return TEXT("表结构或客户端裁剪设置");
        for (const auto& Row : Source.GetRowMap())
        {
            const uint8* Saved = Table.FindRowUnchecked(Row.Key);
            if (!Saved) return TEXT("缺少行 ") + Row.Key.ToString();
            for (TFieldIterator<FProperty> Field(Source.GetRowStruct()); Field; ++Field)
                if (!Field->Identical_InContainer(Saved, Row.Value))
                    return Row.Key.ToString() + TEXT(".") + Field->GetName();
        }
        for (const auto& Row : Table.GetRowMap())
            if (!Source.FindRowUnchecked(Row.Key)) return TEXT("多余行 ") + Row.Key.ToString();
        if (Table.GetRowNames() != Source.GetRowNames()) return TEXT("行顺序不一致");
        return {};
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
            const auto Diff = Difference(*Asset, Source);
            if (Diff.IsEmpty()) return {};
            if (CheckOnly) return Path + TEXT(" 资产与源表不一致 ") + Diff;
        }
        if (CheckOnly) return TEXT("资产缺失，请执行 workspace.py data 更新 ") + Path;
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
    // 谨慎策略夹具与正式服共用同一个烘焙目录。检查时一次列出树和各表的全部差异。
    const auto Update = CheckOnly ? GH::AI::EWildTreeUpdate::CheckOnly : GH::AI::EWildTreeUpdate::CreateMissing;
    bool bValid = GH::AI::PrepareWildTree(Update);
    if (!bValid && !CheckOnly) return 1;
    int32 Changed = 0, Rows = 0;
    for (const auto& Entry : Tables)
    {
        Rows += Entry.Value->GetRowMap().Num();
        if (FString Error = UpdateAsset(Entry.Key, *Entry.Value, CheckOnly, Changed); !Error.IsEmpty())
        {
            UE_LOG(LogTemp, Error, TEXT("%s"), *Error);
            if (!CheckOnly) return 1;
            bValid = false;
        }
    }
    if (!PreparePlanetMaps(CheckOnly) || !bValid) return 1;
    UE_LOG(LogTemp, Display, TEXT("DataTables OK tables=%d rows=%d saved=%d check=%d"),
        Tables.Num(), Rows, Changed, CheckOnly);
    return 0;
#else
    return 1;
#endif
}
