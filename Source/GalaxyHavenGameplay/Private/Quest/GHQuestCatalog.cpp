#include "Quest/GHQuestCatalog.h"
#include "Combat/GHMonsterCatalog.h"
#include "Data/GHCatalogLimits.h"
#include "Data/GHProgressionRows.h"
#include "Debug/GHDebug.h"
#include "Misc/Crc.h"
#include "Planet/GHPlanetCatalog.h"
#include "Rewards/GHLootTable.h"
#include "Resource/GHHarvest.h"

const FGHQuestDefinition* FGHQuestCatalog::Find(int32 Id) const
{
    return Entries.FindByPredicate([Id](const auto& Quest){ return Quest.Id == Id; });
}

bool GH::Quests::FreightStop(const FString& PlanetId)
{
    const auto* Sites = GetDefault<UGHPlanetCatalog>();
    const auto* Site = Sites->Find(PlanetId);
    return Site && (Site->Role == EGHPlanetRole::Hub ||
        (Site->Role == EGHPlanetRole::Resource && Sites->CanFly(Sites->DefaultId, PlanetId)));
}

namespace GH::Quests::Catalog
{
    using P = EGHParam;
    enum EBinding : uint8 { Target = 1, Reward = 2 };

    static const TCHAR* ParseQuest(const FGHQuestRow& Row, FGHQuestDefinition& Quest, const FGHMonsterCatalog& Monsters)
    {
        if (Row.Enabled != TEXT("On") && Row.Enabled != TEXT("Off")) return TEXT("Enabled");
        if (Row.Behavior.Equals(TEXT("Defeat"), ESearchCase::CaseSensitive)) Quest.Kind = EGHQuestKind::Defeat;
        else if (Row.Behavior.Equals(TEXT("FieldHunt"), ESearchCase::CaseSensitive)) Quest.Kind = EGHQuestKind::FieldHunt;
        else if (Row.Behavior.Equals(TEXT("Gather"), ESearchCase::CaseSensitive)) Quest.Kind = EGHQuestKind::Gather;
        else if (Row.Behavior.Equals(TEXT("Freight"), ESearchCase::CaseSensitive)) Quest.Kind = EGHQuestKind::Freight;
        else if (Row.Behavior.Equals(TEXT("Craft"), ESearchCase::CaseSensitive)) Quest.Kind = EGHQuestKind::Craft;
        else return TEXT("Behavior");
        if (Row.Label.TrimStartAndEnd().IsEmpty() || Row.Label.Len() > 32) return TEXT("Label");
        Quest.Label = Row.Label;
        Quest.MonsterId = Row.MonsterId;
        if (Row.Prerequisite < 0 || Row.Prerequisite == Row.Id) return TEXT("Prerequisite");
        Quest.Prerequisite = Row.Prerequisite;
        if (Quest.Kind == EGHQuestKind::Freight)
        {
            if (Row.Origin.IsEmpty() || Row.Destination.IsEmpty() || Row.Origin == TEXT("-") ||
                Row.Destination == TEXT("-") || Row.Origin == Row.Destination ||
                (Row.Enabled == TEXT("On") && (!FreightStop(Row.Origin) || !FreightStop(Row.Destination))))
                return TEXT("Origin/Destination 需要不同且可达的公共站点");
            Quest.Origin = Row.Origin;
            Quest.Destination = Row.Destination;
        }
        else if (Row.Origin != TEXT("-") || Row.Destination != TEXT("-")) return TEXT("Origin/Destination");
        if (Quest.Kind == EGHQuestKind::Gather || Quest.Kind == EGHQuestKind::Freight || Quest.Kind == EGHQuestKind::Craft)
        {
            if (Quest.MonsterId != 0) return TEXT("MonsterId");
            Quest.Material = Inventory::MaterialIndex(Row.Material);
            if (Quest.Material >= Inventory::MaterialCount() ||
                (Quest.Kind == EGHQuestKind::Gather && !Resource::CanGather(Quest.Material))) return TEXT("Material");
        }
        else
        {
            if (Row.Material != TEXT("-")) return TEXT("Material");
            const auto* Monster = Monsters.Find(Quest.MonsterId);
            if (!Monster || KindForSite(Monster->Site) != Quest.Kind)
                return TEXT("MonsterId 目标不存在或地点与 Behavior 不符");
        }
        if (!Data::ParseBoundInteger(Row.Target, P::QuestTarget, Target, Quest.Target, Quest.Bindings)) return TEXT("Target");
        if (!Data::ParseBoundInteger(Row.Reward, P::QuestReward, Reward, Quest.Reward, Quest.Bindings)) return TEXT("Reward");
        if (Quest.Kind == EGHQuestKind::Freight && Quest.Bindings) return TEXT("运单 Target/Reward 须固定报价");
        return nullptr;
    }

    static FString Error(int32 Id, const TCHAR* Field)
    {
        return FString::Printf(TEXT("World/Quests.csv Id=%d 字段 %s 无效"), Id, Field);
    }
}

bool FGHQuestCatalog::CaptureValues(const UWorld* World)
{
    using namespace GH::Quests::Catalog;
    const auto Read = [World](P Key){ return int32(GH::Debug::Read(World, Key)); };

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
        const int32 Fields[] = {Quest.Id, int32(Quest.Kind), Quest.MonsterId, int32(Quest.Material), Quest.Target,
            Quest.Reward, Quest.Prerequisite, Quest.Origin.Len(), Quest.Destination.Len()};
        Hash = FCrc::MemCrc32(Fields, sizeof(Fields), Hash);
        Hash = FCrc::StrCrc32(*Quest.Label, Hash);
        Hash = FCrc::StrCrc32(*Quest.Origin, Hash);
        Hash = FCrc::StrCrc32(*Quest.Destination, Hash);
    }
    const int32 Previous = Version;
    Version = FMath::Max(1, int32(Hash & MAX_int32));
    return Version != Previous;
}

namespace GH::Quests
{
    FString BuildCatalog(const FQuestRows& Rows, FGHQuestCatalog& Out, const FGHMonsterCatalog& Monsters,
        const FGHLootCatalog& Loot, const UWorld* World)
    {
        FGHQuestCatalog Candidate;
        TSet<int32> Seen;
        for (const auto& Row : Rows.Quests)
        {
            if (Row.Id <= 0) return Catalog::Error(Row.Id, TEXT("Id"));
            // 三类业务编号共用命名空间，停用行也参与去重和目标校验。
            if (Seen.Contains(Row.Id) || Monsters.Find(Row.Id) || Loot.Find(Row.Id))
                return Catalog::Error(Row.Id, TEXT("Id 重复"));
            Seen.Add(Row.Id);
            FGHQuestDefinition Quest;
            Quest.Id = Row.Id;
            if (const TCHAR* Reason = Catalog::ParseQuest(Row, Quest, Monsters)) return Catalog::Error(Row.Id, Reason);
            if (Row.Enabled == TEXT("Off")) continue;
            if (Quest.Kind == EGHQuestKind::FieldHunt)
            {
                const auto& Rules = Rows.FieldRules;
                if (!Rules || !FMath::IsFinite(Rules->CreditSeconds) || Rules->CreditSeconds <= 0. ||
                    !FMath::IsFinite(Rules->CreditRangeCm) || Rules->CreditRangeCm <= 0.)
                    return Catalog::Error(Row.Id, TEXT("FieldHunt 缺少有效的贡献时限和结算距离"));
                Candidate.FieldRules = Rules;
            }
            Candidate.Entries.Add(MoveTemp(Quest));
        }
        if (!Seen.Contains(DefaultQuest)) return TEXT("World/Quests.csv 缺少默认委托 Id=5001");
        if (auto Error = Data::CheckRows(TEXT("World/Quests 启用总数"), Candidate.Entries.Num()); !Error.IsEmpty()) return Error;
        Candidate.Entries.Sort([](const auto& A, const auto& B){ return A.Id < B.Id; });
        // 允许前向引用和任意行序。只发布前置可达的任务链。
        for (const auto& Quest : Candidate.Entries)
        {
            const auto* Step = &Quest;
            for (int32 Depth = 0; Step->Prerequisite; ++Depth)
            {
                Step = Candidate.Find(Step->Prerequisite);
                if (!Step || Depth >= Candidate.Entries.Num())
                    return Catalog::Error(Quest.Id, TEXT("Prerequisite 缺失、停用或循环"));
            }
        }
        Candidate.CaptureValues(World);
        Out = MoveTemp(Candidate);
        return {};
    }

    FString LoadCatalog(FGHQuestCatalog& Out, const FGHMonsterCatalog& Monsters,
        const FGHLootCatalog& Loot, const UWorld* World)
    {
        Data::EWorldFixture Fixture;
        if (auto Error = Data::SelectWorldFixture(Fixture); !Error.IsEmpty()) return Error;
        FQuestRows Rows;
        if (auto Error = Rows.Read(Fixture); !Error.IsEmpty()) return Error;
        return BuildCatalog(Rows, Out, Monsters, Loot, World);
    }
}
