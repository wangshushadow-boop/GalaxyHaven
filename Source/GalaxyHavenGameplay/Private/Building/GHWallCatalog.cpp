#include "Building/GHWallCatalog.h"
#include "Data/GHCatalogLimits.h"
#include "Data/GHDataTables.h"
#include "Data/GHJourneyRows.h"
#include "Debug/GHDebug.h"
#include "Inventory/GHMaterials.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"

const FGHWallDefinition* FGHWallCatalog::Find(int32 Id) const
{
    return Entries.FindByPredicate([Id](const FGHWallDefinition& Entry) { return Entry.Id == Id; });
}

bool FGHWallCatalog::CaptureValues(const UWorld* World)
{
    if (Entries.IsEmpty()) return false;
    uint32 Hash = MaterialHash;
    for (auto& Entry : Entries)
    {
        if (Entry.bUseStonePrice)
            Entry.Costs[GH::Inventory::Stone] = int32(GH::Debug::Read(World, EGHParam::StoneWallCost));
        Hash = FCrc::MemCrc32(&Entry.Id, sizeof(Entry.Id), Hash);
        Hash = FCrc::StrCrc32(*Entry.Label, Hash);
        Hash = FCrc::MemCrc32(&Entry.Surface, sizeof(Entry.Surface), Hash);
        Hash = FCrc::MemCrc32(Entry.Costs.GetData(), Entry.Costs.Num() * sizeof(int32), Hash);
    }
    const int32 Previous = Version;
    Version = FMath::Max(1, int32(Hash & MAX_int32));
    return Version != Previous;
}

namespace GH::Building
{
    static FString IndexMaterials(const TArray<FGHWallMaterialRow>& Rows, TArray<FWallMaterial>& Out)
    {
        Out.SetNumZeroed(int32(EGHWallSurface::Count));
        for (const auto& Row : Rows)
        {
            const int32 I = int32(Row.Surface);
            const TCHAR* Error = nullptr;
            if (!Out.IsValidIndex(I) || Out[I].MassKg) Error = TEXT("Surface 未知或重复");
            else if (Row.MassKg <= 0 || Row.MassKg > 100000) Error = TEXT("MassKg 需要 1 至 100000");
            else if (Row.CapacityKN <= 0 || Row.CapacityKN > 10000) Error = TEXT("CapacityKN 需要 1 至 10000");
            else if (Row.MaxHP <= 0 || Row.MaxHP > MAX_uint16) Error = TEXT("MaxHP 需要 1 至 65535");
            else if (Row.BlastReduction < 0 || Row.BlastReduction >= WallBlastPower)
                Error = TEXT("BlastReduction 必须非负且小于标准爆破威力");
            if (Error) return FString::Printf(TEXT("WallMaterials SurfaceId=%d 字段 %s"), I, Error);
            Out[I] = { Row.MassKg, Row.CapacityKN, Row.MaxHP, Row.BlastReduction };
        }
        for (int32 I = 0; I < Out.Num(); ++I)
            if (!Out[I].MassKg) return FString::Printf(TEXT("WallMaterials 缺少 SurfaceId=%d"), I);
        return {};
    }

    // 运行时仅首次使用时加载。导入命令和候选目录走独立校验，不会污染本进程的物理规则。
    static const TArray<FWallMaterial>& LocalMaterials()
    {
        static const TArray<FWallMaterial> Profiles = []
        {
            TArray<FGHWallMaterialRow> Rows;
            TArray<FWallMaterial> Indexed;
            FString Error = Data::Read(TEXT("Building/WallMaterials"), Rows);
            if (Error.IsEmpty()) Error = IndexMaterials(Rows, Indexed);
            if (!Error.IsEmpty())
            {
                UE_LOG(LogTemp, Error, TEXT("墙材物理参数加载失败 %s"), *Error);
                Indexed.Reset();
            }
            return Indexed;
        }();
        return Profiles;
    }

    static uint32 MaterialHash(const TArray<FWallMaterial>& Profiles)
    {
        return FCrc::MemCrc32(Profiles.GetData(), Profiles.Num() * sizeof(FWallMaterial));
    }

    bool WallMaterialsMatch(uint32 Expected)
    {
        const auto& Profiles = LocalMaterials();
        return !Profiles.IsEmpty() && MaterialHash(Profiles) == Expected;
    }

    const FWallMaterial& WallMaterial(EGHWallSurface Surface)
    {
        return LocalMaterials()[int32(Surface)];
    }

    static bool PositiveWallNumber(const FString& Text, int32 Maximum, int32& Out)
    {
        int64 Value = 0;
        for (TCHAR Digit : Text)
        {
            if (Digit < '0' || Digit > '9') return false;
            Value = Value * 10 + (Digit - '0');
            if (Value > Maximum) return false;
        }
        Out = int32(Value);
        return Value > 0;
    }

    FString BuildWallCatalog(const FWallRows& Rows, FGHWallCatalog& Out, const UWorld* World)
    {
        using namespace GH::Inventory;
        if (Rows.Walls.IsEmpty()) return TEXT("Walls 不能为空");
        FGHWallCatalog Candidate;
        TArray<FWallMaterial> Profiles;
        if (auto Error = IndexMaterials(Rows.Materials, Profiles); !Error.IsEmpty()) return Error;
        Candidate.MaterialHash = MaterialHash(Profiles);
        TMap<int32, int32> Index;
        TSet<int32> Disabled;
        for (const auto& Row : Rows.Walls)
        {
            const TCHAR* Error = nullptr;
            if (Row.Id <= 0 || Index.Contains(Row.Id)) Error = TEXT("Id 非正或重复");
            else if (Row.Enabled != TEXT("On") && Row.Enabled != TEXT("Off")) Error = TEXT("Enabled 需要 On 或 Off");
            else if (Row.Behavior != TEXT("StoneWall")) Error = TEXT("Behavior 仅允许 StoneWall");
            else if (!ValidSurface(Row.Surface, true)) Error = TEXT("Surface 未知的墙面材质");
            else if (Row.Label.TrimStartAndEnd().IsEmpty() || Row.Label.Len() > 32) Error = TEXT("Label 长度越界");
            if (Error) return FString::Printf(TEXT("Walls Id=%d 字段 %s"), Row.Id, Error);

            Index.Add(Row.Id, Candidate.Entries.Num());
            if (Row.Enabled == TEXT("Off")) Disabled.Add(Row.Id);
            auto& Entry = Candidate.Entries.AddDefaulted_GetRef();
            Entry.Id = Row.Id;
            Entry.Label = Row.Label;
            Entry.Surface = Row.Surface;
            Entry.Costs.Init(0, ResourceCount);
        }
        for (const auto& Cost : Rows.Costs)
        {
            const auto Error = [&](const TCHAR* Reason)
            {
                return FString::Printf(TEXT("WallCosts OwnerId=%d Material=%s 字段 %s"),
                    Cost.OwnerId, *Cost.Material, Reason);
            };
            const int32* At = Index.Find(Cost.OwnerId);
            if (!At) return Error(TEXT("OwnerId 未定义"));
            auto& Entry = Candidate.Entries[*At];
            const int32 Item = MaterialIndex(Cost.Material);
            if (Item >= ResourceCount) return Error(TEXT("Material 未知"));
            if (Entry.Costs[Item]) return Error(TEXT("Material 重复"));
            if (Item == Stone && Cost.Quantity == TEXT("Building.StoneWallCost"))
            {
                Entry.bUseStonePrice = true;
                Entry.Costs[Stone] = 1;
            }
            else if (!PositiveWallNumber(Cost.Quantity, Resources[Item].Capacity, Entry.Costs[Item]))
                return Error(TEXT("Quantity 需要有效库存范围内的正整数"));
            // 蓝图按默认整墙报价复建，禁止两处材料配方不一致。
            if (Entry.Id == DefaultStoneWall && (Item != Stone || !Entry.bUseStonePrice))
                return Error(TEXT("Quantity 默认石墙须与蓝图共用 Stone=Building.StoneWallCost"));
        }
        for (const auto& Entry : Candidate.Entries)
            if (!Entry.Costs.ContainsByPredicate([](int32 Amount) { return Amount > 0; }))
                return FString::Printf(TEXT("WallCosts OwnerId=%d 缺少材料"), Entry.Id);
        Candidate.Entries.RemoveAll([&Disabled](const auto& Entry){ return Disabled.Contains(Entry.Id); });
        if (auto Error = Data::CheckRows(TEXT("Walls 启用总数"), Candidate.Entries.Num()); !Error.IsEmpty()) return Error;
        if (!Candidate.Find(DefaultStoneWall)) return TEXT("Walls 缺少启用的默认石墙 Id=9001");
        Candidate.Entries.Sort([](const FGHWallDefinition& A, const FGHWallDefinition& B) { return A.Id < B.Id; });
        Candidate.CaptureValues(World);
        Out = MoveTemp(Candidate);
        return {};
    }

    FString FWallRows::Read()
    {
        if (auto Error = Data::Read(TEXT("Building/WallMaterials"), Materials); !Error.IsEmpty()) return Error;
        bool bVariant = false;
#if WITH_DEV_AUTOMATION_TESTS
        bVariant = IsRunningDedicatedServer() && FParse::Param(FCommandLine::Get(), TEXT("GHWallVariantTest"));
#endif
        if (auto Error = Data::Read(TEXT("Building/Walls"), Walls, bVariant ? TEXT("WallVariant/Walls") : nullptr);
            !Error.IsEmpty()) return Error;
        return Data::Read(TEXT("Building/WallCosts"), Costs, bVariant ? TEXT("WallVariant/WallCosts") : nullptr);
    }

    FString LoadWallCatalog(FGHWallCatalog& Out, const UWorld* World)
    {
        FWallRows Rows;
        if (auto Error = Rows.Read(); !Error.IsEmpty()) return Error;
        return BuildWallCatalog(Rows, Out, World);
    }
}
