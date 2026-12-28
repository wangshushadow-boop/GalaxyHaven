#include "Journey/GHQuestCatalog.h"
#include "Data/GHCatalogInteger.h"
#include "Data/GHCatalogLimits.h"
#include "Debug/GHDebug.h"
#include "Inventory/GHMaterials.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Data/GHProgressionRows.h"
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

    static bool Number(const FString& Text, P Key, EBinding Bit, int32& Value, uint8& Bindings)
    {
        const auto& Def = Debug::Def(Key);
        if (Text.Equals(Def.Key, ESearchCase::CaseSensitive))
        {
            Bindings |= Bit;
            return true;
        }
        return Data::ParseInteger(Text, int32(Def.Min), int32(Def.Max), Value);
    }

    static const TCHAR* ParseQuest(const FGHQuestRow& Row, FGHQuestDefinition& Quest)
    {
        if (Row.Enabled != TEXT("On") && Row.Enabled != TEXT("Off")) return TEXT("Enabled");
        if (Row.Behavior.Equals(TEXT("Defeat"), ESearchCase::CaseSensitive)) Quest.Kind = EGHQuestKind::Defeat;
        else if (Row.Behavior.Equals(TEXT("FieldHunt"), ESearchCase::CaseSensitive)) Quest.Kind = EGHQuestKind::FieldHunt;
        else return TEXT("Behavior");
        if (Row.Label.TrimStartAndEnd().IsEmpty() || Row.Label.Len() > 32) return TEXT("Label");
        Quest.Label = Row.Label;
        Quest.MonsterId = Row.MonsterId;
        if (!Number(Row.Target, P::QuestTarget, Target, Quest.Target, Quest.Bindings)) return TEXT("Target");
        if (!Number(Row.Reward, P::QuestReward, Reward, Quest.Reward, Quest.Bindings)) return TEXT("Reward");
        return nullptr;
    }

    struct FMonsterKeys
    {
        P Health, Power, Respawn;
    };

    // 导入时接受的业务键和运行时重读的业务键必须相同，换策略不改变绑定。
    static FMonsterKeys MonsterKeys(EGHMonsterSite Site)
    {
        if (Site == EGHMonsterSite::Field) return {P::WildHealth, P::WildPower, P::WildDown};
        return {P::TrainHealth, P::CounterPower, P::TrainDown};
    }

    static const TCHAR* ParseMonster(const FGHMonsterRow& Row, FGHMonsterDefinition& Monster)
    {
        if (Row.Site.Equals(TEXT("Camp"), ESearchCase::CaseSensitive))
        {
            Monster.Site = EGHMonsterSite::Camp;
            if (!Row.Brain.Equals(TEXT("Counter"), ESearchCase::CaseSensitive)) return TEXT("Brain (Camp)");
            Monster.Brain = EGHMonsterBrain::Counter;
        }
        else if (Row.Site.Equals(TEXT("Field"), ESearchCase::CaseSensitive))
        {
            Monster.Site = EGHMonsterSite::Field;
            if (Row.Brain.Equals(TEXT("Hunter"), ESearchCase::CaseSensitive))
                Monster.Brain = EGHMonsterBrain::Hunter;
            else if (Row.Brain.Equals(TEXT("CautiousHunter"), ESearchCase::CaseSensitive))
                Monster.Brain = EGHMonsterBrain::CautiousHunter;
            else return TEXT("Brain (Field)");
        }
        else return TEXT("Site");
        if (Row.Label.TrimStartAndEnd().IsEmpty() || Row.Label.Len() > 32) return TEXT("Label");
        const auto ValidWeight = [Site = Monster.Site](int32 Weight)
        {
            return Site == EGHMonsterSite::Field ? Weight >= 1 && Weight <= 100 : Weight == 0;
        };
        if (!ValidWeight(Row.OpenWeight)) return TEXT("OpenWeight");
        if (!ValidWeight(Row.GroveWeight)) return TEXT("GroveWeight");
        if (!ValidWeight(Row.BankWeight)) return TEXT("BankWeight");
        if (!ValidWeight(Row.HighlandWeight)) return TEXT("HighlandWeight");
        Monster.Label = Row.Label;
        Monster.TableId = Row.TableId;
        Monster.OpenWeight = Row.OpenWeight;
        Monster.GroveWeight = Row.GroveWeight;
        Monster.BankWeight = Row.BankWeight;
        Monster.HighlandWeight = Row.HighlandWeight;
        const auto Keys = MonsterKeys(Monster.Site);
        if (!Number(Row.Health, Keys.Health, Health, Monster.Health, Monster.Bindings)) return TEXT("Health");
        if (!Number(Row.Power, Keys.Power, Power, Monster.Power, Monster.Bindings)) return TEXT("Power");
        if (!Number(Row.RespawnMs, Keys.Respawn, Respawn, Monster.RespawnMs, Monster.Bindings)) return TEXT("RespawnMs");
        return nullptr;
    }

    static const TCHAR* ParseEntry(const FGHLootEntryRow& Row, FGHLootTable& Table, const UWorld* World)
    {
        auto& Entry = Table.Entries.AddDefaulted_GetRef();
        Entry.Material = Inventory::MaterialIndex(Row.Material);
        if (Entry.Material < 0 || Entry.Material >= Inventory::ResourceCount) return TEXT("Material");
        const P Limit = Entry.Material == Inventory::Wood ? P::WoodLimit : P::MaterialLimit;
        if (Row.Amount <= 0 || Row.Amount > Inventory::Resources[Entry.Material].Capacity ||
            Row.Amount > Debug::Read(World, Limit)) return TEXT("Amount");
        Entry.Amount = Row.Amount;
        int32 Value;
        if (!Data::ParseInteger(Row.Weight, 0, int32(Debug::Def(P::LootOne).Max), Value))
        {
            const auto* Def = Debug::Find(Row.Weight);
            if (!Def || (Def->Id != P::LootOne && Def->Id != P::LootTwo && Def->Id != P::LootThree))
                return TEXT("Weight");
            Entry.WeightKey = Def->Id;
            Value = int32(Debug::Read(World, Def->Id));
        }
        Table.Weights.Add(uint32(Value));
        return nullptr;
    }

    static FString Error(const TCHAR* Table, int32 Id, const TCHAR* Field)
    {
        return FString::Printf(TEXT("World/%s.csv Id=%d 字段 %s 无效"), Table, Id, Field);
    }

    static FString EntryError(const FGHLootEntryRow& Row, const TCHAR* Field)
    {
        return FString::Printf(TEXT("World/LootEntries.csv TableId=%d SortOrder=%d 字段 %s 无效"),
            Row.TableId, Row.SortOrder, Field);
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
    if (FieldRules)
    {
        const double Limits[] = {FieldRules->CreditSeconds, FieldRules->CreditRangeCm};
        Hash = FCrc::MemCrc32(Limits, sizeof(Limits), Hash);
    }
    for (auto& Quest : Entries)
    {
        if (Quest.Bindings & Target) Quest.Target = Read(P::QuestTarget);
        if (Quest.Bindings & Reward) Quest.Reward = Read(P::QuestReward);
        const int32 Fields[] = {Quest.Id, int32(Quest.Kind), Quest.MonsterId, Quest.Target, Quest.Reward};
        Hash = FCrc::MemCrc32(Fields, sizeof(Fields), Hash);
        Hash = FCrc::StrCrc32(*Quest.Label, Hash);
    }
    for (auto& Monster : Monsters)
    {
        const auto Keys = MonsterKeys(Monster.Site);
        if (Monster.Bindings & Health) Monster.Health = Read(Keys.Health);
        if (Monster.Bindings & Power) Monster.Power = Read(Keys.Power);
        if (Monster.Bindings & Respawn) Monster.RespawnMs = Read(Keys.Respawn);
        const int32 Fields[] = {Monster.Id, int32(Monster.Site), int32(Monster.Brain), Monster.Health,
            Monster.Power, Monster.RespawnMs, Monster.TableId, Monster.OpenWeight, Monster.GroveWeight,
            Monster.BankWeight, Monster.HighlandWeight};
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
    FString BuildCatalog(const FQuestRows& Rows, FGHQuestCatalog& Out, const UWorld* World)
    {
        if (auto Error = Data::CheckRows(TEXT("World/Monsters"), Rows.Monsters.Num()); !Error.IsEmpty()) return Error;
        if (auto Error = Data::CheckRows(TEXT("World/LootTables"), Rows.Tables.Num(), Data::LootTables); !Error.IsEmpty())
            return Error;
        FGHQuestCatalog Candidate;
        TSet<int32> Seen;
        TSet<int32> Disabled;
        for (const auto& Row : Rows.Quests)
        {
            if (Row.Id <= 0) return Catalog::Error(TEXT("Quests"), Row.Id, TEXT("Id"));
            if (Seen.Contains(Row.Id)) return Catalog::Error(TEXT("Quests"), Row.Id, TEXT("Id 重复"));
            Seen.Add(Row.Id);
            auto& Quest = Candidate.Entries.AddDefaulted_GetRef();
            Quest.Id = Row.Id;
            if (const TCHAR* Reason = Catalog::ParseQuest(Row, Quest)) return Catalog::Error(TEXT("Quests"), Row.Id, Reason);
            if (Row.Enabled == TEXT("Off")) Disabled.Add(Row.Id);
        }
        for (const auto& Row : Rows.Monsters)
        {
            if (Row.Id <= 0) return Catalog::Error(TEXT("Monsters"), Row.Id, TEXT("Id"));
            if (Seen.Contains(Row.Id)) return Catalog::Error(TEXT("Monsters"), Row.Id, TEXT("Id 重复"));
            Seen.Add(Row.Id);
            auto& Monster = Candidate.Monsters.AddDefaulted_GetRef();
            Monster.Id = Row.Id;
            if (const TCHAR* Reason = Catalog::ParseMonster(Row, Monster)) return Catalog::Error(TEXT("Monsters"), Row.Id, Reason);
        }

        // 抽样票号依赖明细顺序。只按同表内的唯一正序号分配，不能依赖 DataTable 的遍历顺序。
        TMap<int32, TArray<const FGHLootEntryRow*>> Grouped;
        for (const auto& Row : Rows.Tables)
        {
            if (Row.Id <= 0) return Catalog::Error(TEXT("LootTables"), Row.Id, TEXT("Id"));
            if (Seen.Contains(Row.Id)) return Catalog::Error(TEXT("LootTables"), Row.Id, TEXT("Id 重复"));
            Seen.Add(Row.Id);
            Grouped.Add(Row.Id);
        }
        for (const auto& Row : Rows.Entries)
        {
            auto* Group = Grouped.Find(Row.TableId);
            if (!Group) return Catalog::EntryError(Row, TEXT("TableId"));
            if (Group->Num() >= Data::LootEntriesPerTable)
                return Data::CheckRows(*FString::Printf(TEXT("World/LootEntries TableId=%d"), Row.TableId),
                    Group->Num() + 1, Data::LootEntriesPerTable);
            Group->Add(&Row);
        }
        for (auto& Group : Grouped)
        {
            auto& Table = Candidate.Tables.AddDefaulted_GetRef();
            Table.Id = Group.Key;
            if (Group.Value.IsEmpty()) return Catalog::Error(TEXT("LootTables"), Table.Id, TEXT("Entries"));
            Group.Value.Sort([](const FGHLootEntryRow& A, const FGHLootEntryRow& B){ return A.SortOrder < B.SortOrder; });
            int32 Last = 0;
            for (const auto* Entry : Group.Value)
            {
                if (Entry->SortOrder <= Last) return Catalog::EntryError(*Entry, TEXT("SortOrder"));
                Last = Entry->SortOrder;
                if (const TCHAR* Reason = Catalog::ParseEntry(*Entry, Table, World))
                    return Catalog::EntryError(*Entry, Reason);
            }
            if (!Table.TotalWeight()) return Catalog::Error(TEXT("LootTables"), Table.Id, TEXT("TotalWeight"));
        }

        // 停用的行也要校验，整批通过后才替换旧目录。
        for (const auto& Quest : Candidate.Entries)
        {
            const auto* Target = Candidate.FindMonster(Quest.MonsterId);
            if (!Target || KindForSite(Target->Site) != Quest.Kind)
                return Catalog::Error(TEXT("Quests"), Quest.Id, TEXT("MonsterId 目标不存在或地点与 Behavior 不符"));
            if (Quest.Kind == EGHQuestKind::FieldHunt && !Disabled.Contains(Quest.Id))
            {
                const auto& Rules = Rows.FieldRules;
                if (!Rules || !FMath::IsFinite(Rules->CreditSeconds) || Rules->CreditSeconds <= 0. ||
                    !FMath::IsFinite(Rules->CreditRangeCm) || Rules->CreditRangeCm <= 0.)
                    return Catalog::Error(TEXT("Quests"), Quest.Id, TEXT("FieldHunt 缺少有效的贡献时限和结算距离"));
                Candidate.FieldRules = Rules;
            }
        }
        for (const auto& Monster : Candidate.Monsters)
            if (!Candidate.FindTable(Monster.TableId)) return Catalog::Error(TEXT("Monsters"), Monster.Id, TEXT("TableId"));
        if (!Candidate.Find(DefaultQuest)) return TEXT("World/Quests.csv 缺少默认委托 Id=5001");
        const auto* DefaultBeast = Candidate.FindMonster(DefaultMonster);
        if (!DefaultBeast || DefaultBeast->Site != EGHMonsterSite::Camp)
            return TEXT("World/Monsters.csv 缺少默认训练兽 Id=6001");
        Candidate.Entries.RemoveAll([&Disabled](const auto& Quest){ return Disabled.Contains(Quest.Id); });
        if (auto Error = Data::CheckRows(TEXT("World/Quests 启用总数"), Candidate.Entries.Num()); !Error.IsEmpty()) return Error;
        const auto ById = [](const auto& A, const auto& B){ return A.Id < B.Id; };
        Candidate.Entries.Sort(ById);
        Candidate.Monsters.Sort(ById);
        for (const auto& Monster : Candidate.Monsters)
            if (Monster.Site == EGHMonsterSite::Field) Candidate.WildMonsterIds.Add(Monster.Id);
        if (Candidate.WildMonsterIds.IsEmpty()) return TEXT("World/Monsters.csv 需至少一条 Site=Field 的野兽定义");
        Candidate.Tables.Sort(ById);
        Candidate.CaptureValues(World);
        Out = MoveTemp(Candidate);
        return {};
    }

    FString LoadCatalog(FGHQuestCatalog& Out, const UWorld* World)
    {
        using EFixture = FQuestRows::EFixture;
        EFixture Fixture = EFixture::None;
#if WITH_DEV_AUTOMATION_TESTS
        if (IsRunningDedicatedServer())
        {
            if (FParse::Param(FCommandLine::Get(), TEXT("GHQuestVariantTest"))) Fixture = EFixture::QuestVariant;
            if (FParse::Param(FCommandLine::Get(), TEXT("GHFieldHunt")))
            {
                if (Fixture != EFixture::None) return TEXT("委托测试配置 GHQuestVariantTest 和 GHFieldHunt 不能同时启用");
                Fixture = EFixture::FieldHunt;
            }
        }
#endif
        FQuestRows Rows;
        if (auto Error = Rows.Read(Fixture); !Error.IsEmpty()) return Error;
        return BuildCatalog(Rows, Out, World);
    }
}
