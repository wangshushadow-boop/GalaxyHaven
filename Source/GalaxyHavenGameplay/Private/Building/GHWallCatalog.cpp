#include "Building/GHWallCatalog.h"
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
    uint32 Hash = 0;
    for (auto& Entry : Entries)
    {
        if (Entry.bUseStonePrice)
            Entry.Costs[GH::Inventory::Stone] = int32(GH::Debug::Read(World, EGHParam::StoneWallCost));
        Hash = FCrc::MemCrc32(&Entry.Id, sizeof(Entry.Id), Hash);
        Hash = FCrc::StrCrc32(*Entry.Label, Hash);
        Hash = FCrc::MemCrc32(Entry.Costs.GetData(), Entry.Costs.Num() * sizeof(int32), Hash);
    }
    const int32 Previous = Version;
    Version = FMath::Max(1, int32(Hash & MAX_int32));
    return Version != Previous;
}

namespace GH::Building
{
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
        if (Rows.Walls.IsEmpty() || Rows.Walls.Num() > 64) return TEXT("Walls 需有 1 至 64 条");
        FGHWallCatalog Candidate;
        TMap<int32, int32> Index;
        TSet<int32> Disabled;
        for (const auto& Row : Rows.Walls)
        {
            const TCHAR* Error = nullptr;
            if (Row.Id <= 0 || Index.Contains(Row.Id)) Error = TEXT("Id 非正或重复");
            else if (Row.Enabled != TEXT("On") && Row.Enabled != TEXT("Off")) Error = TEXT("Enabled 需要 On 或 Off");
            else if (Row.Behavior != TEXT("StoneWall")) Error = TEXT("Behavior 仅允许 StoneWall");
            else if (Row.Label.TrimStartAndEnd().IsEmpty() || Row.Label.Len() > 32) Error = TEXT("Label 长度越界");
            if (Error) return FString::Printf(TEXT("Walls Id=%d 字段 %s"), Row.Id, Error);

            Index.Add(Row.Id, Candidate.Entries.Num());
            if (Row.Enabled == TEXT("Off")) Disabled.Add(Row.Id);
            auto& Entry = Candidate.Entries.AddDefaulted_GetRef();
            Entry.Id = Row.Id;
            Entry.Label = Row.Label;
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
        if (!Candidate.Find(DefaultStoneWall)) return TEXT("Walls 缺少启用的默认石墙 Id=9001");
        Candidate.Entries.Sort([](const FGHWallDefinition& A, const FGHWallDefinition& B) { return A.Id < B.Id; });
        Candidate.CaptureValues(World);
        Out = MoveTemp(Candidate);
        return {};
    }

    FString FWallRows::Read()
    {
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
