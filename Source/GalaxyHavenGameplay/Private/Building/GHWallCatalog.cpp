#include "Building/GHWallCatalog.h"
#include "Debug/GHDebug.h"
#include "Inventory/GHMaterials.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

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

    static const TCHAR* ParseWallCosts(const FString& Text, FGHWallDefinition& Entry)
    {
        using namespace GH::Inventory;
        TArray<FString> Parts;
        Text.ParseIntoArray(Parts, TEXT(","), false);
        if (Parts.IsEmpty() || Parts.Num() > ResourceCount) return TEXT("Costs 材料数越界");
        Entry.Costs.Init(0, ResourceCount);
        for (const FString& Part : Parts)
        {
            FString Name, Amount;
            if (!Part.Split(TEXT("="), &Name, &Amount)) return TEXT("Costs 需要材料=数量");
            const int32 Item = MaterialIndex(Name);
            if (Item >= ResourceCount) return TEXT("Costs 未知材料");
            if (Entry.Costs[Item]) return TEXT("Costs 材料重复");
            if (Item == Stone && Amount == TEXT("Building.StoneWallCost"))
            {
                Entry.bUseStonePrice = true;
                Entry.Costs[Stone] = 1;
            }
            else if (!PositiveWallNumber(Amount, Resources[Item].Capacity, Entry.Costs[Item]))
                return TEXT("Costs 需要有效库存范围内的正整数");
        }
        // 蓝图复建按默认整墙报价，不能用额外材料改变这一固定配方。
        if (Entry.Id == DefaultStoneWall && (!Entry.bUseStonePrice || Parts.Num() != 1))
            return TEXT("Costs 默认石墙须与蓝图共用 Stone=Building.StoneWallCost");
        return nullptr;
    }

    FString BuildWallCatalog(TConstArrayView<FString> Rows, FGHWallCatalog& Out, const UWorld* World)
    {
        if (Rows.IsEmpty() || Rows.Num() > 64) return TEXT("GHWallSettings.Entries 需有 1 至 64 条");
        FGHWallCatalog Candidate;
        TSet<int32> Seen;
        for (int32 I = 0; I < Rows.Num(); ++I)
        {
            TArray<FString> Fields;
            Rows[I].ParseIntoArray(Fields, TEXT("|"), false);
            for (auto& Field : Fields) Field.TrimStartAndEndInline();
            const auto Error = [&](const TCHAR* Reason)
            {
                return FString::Printf(TEXT("GHWallSettings.Entries[%d] Id=%s 字段 %s"),
                    I, Fields.IsEmpty() ? TEXT("?") : *Fields[0], Reason);
            };
            FGHWallDefinition Entry;
            if (Fields.Num() != 5) return Error(TEXT("Fields 需要五列"));
            if (!PositiveWallNumber(Fields[0], MAX_int32, Entry.Id)) return Error(TEXT("Id 需要正整数"));
            if (Seen.Contains(Entry.Id)) return Error(TEXT("Id 重复"));
            Seen.Add(Entry.Id);
            if (Fields[1] != TEXT("On") && Fields[1] != TEXT("Off")) return Error(TEXT("Enabled 需要 On 或 Off"));
            if (Fields[2] != TEXT("StoneWall")) return Error(TEXT("Behavior 仅允许 StoneWall"));
            if (Fields[3].IsEmpty() || Fields[3].Len() > 32) return Error(TEXT("Label 长度越界"));
            Entry.Label = Fields[3];
            if (const TCHAR* Reason = ParseWallCosts(Fields[4], Entry)) return Error(Reason);
            if (Fields[1] == TEXT("On")) Candidate.Entries.Add(MoveTemp(Entry));
        }
        if (!Candidate.Find(DefaultStoneWall)) return TEXT("GHWallSettings.Entries 缺少启用的默认石墙 Id=9001");
        Candidate.Entries.Sort([](const FGHWallDefinition& A, const FGHWallDefinition& B) { return A.Id < B.Id; });
        Candidate.CaptureValues(World);
        Out = MoveTemp(Candidate);
        return {};
    }

    FString LoadWallCatalog(FGHWallCatalog& Out, const UWorld* World)
    {
        const auto& Rows = GetDefault<UGHWallSettings>()->Entries;
#if WITH_DEV_AUTOMATION_TESTS
        if (IsRunningDedicatedServer() && FParse::Param(FCommandLine::Get(), TEXT("GHWallVariantTest")))
        {
            TArray<FString> Extra;
            if (!FFileHelper::LoadFileToStringArray(Extra, *(FPaths::ProjectDir() / TEXT("Tests/WallVariant.txt"))))
                return TEXT("GHWallSettings 测试配置 Tests/WallVariant.txt 读取失败");
            TArray<FString> Combined = Rows;
            Combined.Append(Extra);
            return BuildWallCatalog(Combined, Out, World);
        }
#endif
        return BuildWallCatalog(Rows, Out, World);
    }
}
