#include "Journey/GHQuestCatalog.h"
#include "Debug/GHDebug.h"
#include "Inventory/GHMaterials.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include <gametools/loot/draw.hpp>

uint32 FGHLootTable::TotalWeight() const
{
    if (Entries.Num() != Weights.Num()) return 0;
    const auto Result = gametools::loot::total_weight({Weights.GetData(), size_t(Weights.Num())});
    return Result.status == gametools::loot::LootStatus::Success ? Result.total : 0;
}

const FGHLootEntry* FGHLootTable::Draw(uint32 Ticket) const
{
    if (Entries.Num() != Weights.Num()) return nullptr;
    const auto Result = gametools::loot::select_entry({Weights.GetData(), size_t(Weights.Num())}, Ticket);
    return Result.status == gametools::loot::LootStatus::Success ? &Entries[int32(Result.index)] : nullptr;
}

const FGHQuestDefinition* FGHQuestCatalog::Find(int32 Id) const
{
    return Entries.FindByPredicate([Id](const auto& Quest){ return Quest.Id == Id; });
}

const FGHMonsterDefinition* FGHQuestCatalog::FindMonster(int32 Id) const
{
    return Monsters.FindByPredicate([Id](const auto& Monster){ return Monster.Id == Id; });
}

const FGHLootTable* FGHQuestCatalog::FindTable(int32 Id) const
{
    return Tables.FindByPredicate([Id](const auto& Table){ return Table.Id == Id; });
}

namespace GH::Quests::Catalog
{
    using P = EGHParam;
    enum EBinding : uint8 { Target = 1, Reward = 2, Health = 4, Power = 8, Respawn = 16 };

    static bool Integer(const FString& Text, int32& Out, int32 Min = 1, int32 Max = MAX_int32)
    {
        if (Text.IsEmpty()) return false;
        int64 Value = 0;
        for (TCHAR Digit : Text)
        {
            if (Digit < '0' || Digit > '9') return false;
            Value = Value * 10 + Digit - '0';
            if (Value > Max) return false;
        }
        Out = int32(Value);
        return Value >= Min;
    }

    static bool Number(const FString& Text, P Key, EBinding Bit, int32& Value, uint8& Bindings)
    {
        const auto& Def = Debug::Def(Key);
        if (Text.Equals(Def.Key, ESearchCase::CaseSensitive))
        {
            Bindings |= Bit;
            return true;
        }
        return Integer(Text, Value, int32(Def.Min), int32(Def.Max));
    }

    static const TCHAR* ParseQuest(const TArray<FString>& Row, FGHQuestDefinition& Quest)
    {
        if (Row.Num() != 8) return TEXT("Fields");
        if (Row[2] != TEXT("On") && Row[2] != TEXT("Off")) return TEXT("Enabled");
        if (Row[3] != TEXT("Defeat")) return TEXT("Behavior");
        if (Row[4].IsEmpty() || Row[4].Len() > 32) return TEXT("Label");
        Quest.Label = Row[4];
        if (!Integer(Row[5], Quest.MonsterId)) return TEXT("MonsterId");
        if (!Number(Row[6], P::QuestTarget, Target, Quest.Target, Quest.Bindings)) return TEXT("Target");
        if (!Number(Row[7], P::QuestReward, Reward, Quest.Reward, Quest.Bindings)) return TEXT("Reward");
        return nullptr;
    }

    static const TCHAR* ParseMonster(const TArray<FString>& Row, FGHMonsterDefinition& Monster)
    {
        if (Row.Num() != 8) return TEXT("Fields");
        if (Row[2] != TEXT("Training")) return TEXT("Behavior");
        if (Row[3].IsEmpty() || Row[3].Len() > 32) return TEXT("Label");
        Monster.Label = Row[3];
        if (!Number(Row[4], P::TrainHealth, Health, Monster.Health, Monster.Bindings)) return TEXT("Health");
        if (!Number(Row[5], P::CounterPower, Power, Monster.Power, Monster.Bindings)) return TEXT("Power");
        if (!Number(Row[6], P::TrainDown, Respawn, Monster.RespawnMs, Monster.Bindings)) return TEXT("RespawnMs");
        if (!Integer(Row[7], Monster.TableId)) return TEXT("TableId");
        return nullptr;
    }

    static const TCHAR* ParseTable(const TArray<FString>& Row, FGHLootTable& Table, const UWorld* World)
    {
        if (Row.Num() != 3) return TEXT("Fields");
        TArray<FString> Parts;
        Row[2].ParseIntoArray(Parts, TEXT(","), false);
        if (Parts.IsEmpty() || Parts.Num() > 32) return TEXT("Entries");
        for (const auto& Part : Parts)
        {
            FString Key, Amount, Weight, Tail;
            if (!Part.Split(TEXT("="), &Key, &Tail) || !Tail.Split(TEXT(":"), &Amount, &Weight))
                return TEXT("Material=Amount:Weight");
            auto& Entry = Table.Entries.AddDefaulted_GetRef();
            Entry.Material = Inventory::MaterialIndex(Key);
            if (Entry.Material < 0 || Entry.Material >= Inventory::ResourceCount) return TEXT("Material");
            const P Limit = Entry.Material == Inventory::Wood ? P::WoodLimit : P::MaterialLimit;
            if (!Integer(Amount, Entry.Amount, 1, Inventory::Resources[Entry.Material].Capacity) ||
                Entry.Amount > Debug::Read(World, Limit)) return TEXT("Amount");
            int32 Value;
            if (!Integer(Weight, Value, 0, int32(Debug::Def(P::LootOne).Max)))
            {
                const auto* Def = Debug::Find(Weight);
                if (!Def || (Def->Id != P::LootOne && Def->Id != P::LootTwo && Def->Id != P::LootThree))
                    return TEXT("Weight");
                Entry.WeightKey = Def->Id;
                Value = int32(Debug::Read(World, Def->Id));
            }
            Table.Weights.Add(uint32(Value));
        }
        return Table.TotalWeight() ? nullptr : TEXT("TotalWeight");
    }

    // 同一张表可以只绑定部分权重。全局三项之和为正时，仍须逐表排除全零候选。
    template<class Read>
    static bool ValidWeights(const TArray<FGHLootTable>& Tables, Read ReadWeight)
    {
        for (const auto& Table : Tables)
        {
            bool bPositive = false;
            for (int32 I = 0; I < Table.Entries.Num(); ++I)
            {
                const P Key = Table.Entries[I].WeightKey;
                if (Key == P::Count ? Table.Weights[I] > 0 : ReadWeight(Key) > 0)
                {
                    bPositive = true;
                    break;
                }
            }
            if (!bPositive) return false;
        }
        return true;
    }

    static int32 VersionOf(uint32 Hash)
    {
        return FMath::Max(1, int32(Hash & MAX_int32));
    }
}

bool FGHQuestCatalog::AllowsWeights(TConstArrayView<double> Values) const
{
    return GH::Quests::Catalog::ValidWeights(Tables, [Values](EGHParam Key)
    {
        return Values.IsValidIndex(uint16(Key)) ? Values[uint16(Key)] : 0.;
    });
}

bool FGHQuestCatalog::CaptureValues(const UWorld* World)
{
    using namespace GH::Quests::Catalog;
    const auto Read = [World](P Key){ return int32(GH::Debug::Read(World, Key)); };
    if (Tables.IsEmpty() || !ValidWeights(Tables, Read)) return false;

    uint32 Hash = 0;
    for (auto& Quest : Entries)
    {
        if (Quest.Bindings & Target) Quest.Target = Read(P::QuestTarget);
        if (Quest.Bindings & Reward) Quest.Reward = Read(P::QuestReward);
        const int32 Fields[] = {Quest.Id, Quest.MonsterId, Quest.Target, Quest.Reward};
        Hash = FCrc::MemCrc32(Fields, sizeof(Fields), Hash);
        Hash = FCrc::StrCrc32(*Quest.Label, Hash);
    }
    for (auto& Monster : Monsters)
    {
        if (Monster.Bindings & Health) Monster.Health = Read(P::TrainHealth);
        if (Monster.Bindings & Power) Monster.Power = Read(P::CounterPower);
        if (Monster.Bindings & Respawn) Monster.RespawnMs = Read(P::TrainDown);
        const int32 Fields[] = {Monster.Id, Monster.Health, Monster.Power, Monster.RespawnMs, Monster.TableId};
        Hash = FCrc::MemCrc32(Fields, sizeof(Fields), Hash);
        Hash = FCrc::StrCrc32(*Monster.Label, Hash);
    }
    for (auto& Table : Tables)
    {
        uint32 TableHash = FCrc::MemCrc32(&Table.Id, sizeof(Table.Id));
        for (int32 I = 0; I < Table.Entries.Num(); ++I)
        {
            const auto& Entry = Table.Entries[I];
            if (Entry.WeightKey != P::Count) Table.Weights[I] = uint32(Read(Entry.WeightKey));
            const int32 Fields[] = {Entry.Material, Entry.Amount, int32(Table.Weights[I])};
            TableHash = FCrc::MemCrc32(Fields, sizeof(Fields), TableHash);
        }
        Table.Version = VersionOf(TableHash);
        Hash = FCrc::MemCrc32(&Table.Version, sizeof(Table.Version), Hash);
    }
    const int32 Previous = Version;
    Version = VersionOf(Hash);
    return Version != Previous;
}

namespace GH::Quests
{
    FString BuildCatalog(TConstArrayView<FString> Rows, FGHQuestCatalog& Out, const UWorld* World)
    {
        if (Rows.IsEmpty() || Rows.Num() > 192) return TEXT("GHQuestSettings.Entries 需有 1 至 192 条");
        FGHQuestCatalog Candidate;
        TMap<int32, int32> Source;
        TSet<int32> Disabled;
        const auto Error = [](int32 I, const FString& Id, const TCHAR* Field)
        {
            return FString::Printf(TEXT("GHQuestSettings.Entries[%d] Id=%s 字段 %s 无效"), I, *Id, Field);
        };
        for (int32 I = 0; I < Rows.Num(); ++I)
        {
            TArray<FString> Row;
            Rows[I].ParseIntoArray(Row, TEXT("|"), false);
            for (auto& Field : Row) Field.TrimStartAndEndInline();
            int32 Id;
            if (Row.Num() < 2 || !Catalog::Integer(Row[1], Id))
                return Error(I, Row.IsValidIndex(1) ? Row[1] : FString(TEXT("?")), TEXT("Id"));
            if (Source.Contains(Id)) return Error(I, Row[1], TEXT("Id 重复"));
            Source.Add(Id, I);
            if (Row[0] == TEXT("Quest"))
            {
                if (Candidate.Entries.Num() >= 64) return Error(I, Row[1], TEXT("委托超过 64 条"));
                auto& Quest = Candidate.Entries.AddDefaulted_GetRef();
                Quest.Id = Id;
                if (const TCHAR* Reason = Catalog::ParseQuest(Row, Quest)) return Error(I, Row[1], Reason);
                if (Row[2] == TEXT("Off")) Disabled.Add(Id);
            }
            else if (Row[0] == TEXT("Monster"))
            {
                if (Candidate.Monsters.Num() >= 64) return Error(I, Row[1], TEXT("怪物超过 64 条"));
                auto& Monster = Candidate.Monsters.AddDefaulted_GetRef();
                Monster.Id = Id;
                if (const TCHAR* Reason = Catalog::ParseMonster(Row, Monster)) return Error(I, Row[1], Reason);
            }
            else if (Row[0] == TEXT("Loot"))
            {
                auto& Table = Candidate.Tables.AddDefaulted_GetRef();
                Table.Id = Id;
                if (const TCHAR* Reason = Catalog::ParseTable(Row, Table, World)) return Error(I, Row[1], Reason);
            }
            else return Error(I, Row[1], TEXT("Type"));
        }

        // 支持前向引用。停用的行也要校验，整批通过后才替换旧目录。
        for (const auto& Quest : Candidate.Entries)
            if (!Candidate.FindMonster(Quest.MonsterId))
                return Error(Source[Quest.Id], FString::FromInt(Quest.Id), TEXT("MonsterId"));
        for (const auto& Monster : Candidate.Monsters)
            if (!Candidate.FindTable(Monster.TableId))
                return Error(Source[Monster.Id], FString::FromInt(Monster.Id), TEXT("TableId"));
        if (!Candidate.Find(DefaultQuest)) return TEXT("GHQuestSettings.Entries 缺少默认委托 Id=5001");
        if (!Candidate.FindMonster(DefaultMonster)) return TEXT("GHQuestSettings.Entries 缺少默认训练兽 Id=6001");
        Candidate.Entries.RemoveAll([&Disabled](const auto& Quest){ return Disabled.Contains(Quest.Id); });
        const auto ById = [](const auto& A, const auto& B){ return A.Id < B.Id; };
        Candidate.Entries.Sort(ById);
        Candidate.Monsters.Sort(ById);
        Candidate.Tables.Sort(ById);
        Candidate.CaptureValues(World);
        Out = MoveTemp(Candidate);
        return {};
    }

    FString LoadCatalog(FGHQuestCatalog& Out, const UWorld* World)
    {
        const auto& Rows = GetDefault<UGHQuestSettings>()->Entries;
#if WITH_DEV_AUTOMATION_TESTS
        if (IsRunningDedicatedServer() && FParse::Param(FCommandLine::Get(), TEXT("GHQuestVariantTest")))
        {
            TArray<FString> Extra;
            if (!FFileHelper::LoadFileToStringArray(Extra, *(FPaths::ProjectDir() / TEXT("Tests/QuestVariant.txt"))))
                return TEXT("GHQuestSettings 测试配置 Tests/QuestVariant.txt 读取失败");
            TArray<FString> Combined = Rows;
            Combined.Append(Extra);
            return BuildCatalog(Combined, Out, World);
        }
#endif
        return BuildCatalog(Rows, Out, World);
    }
}
