#include "Combat/GHMonsterCatalog.h"
#include "Data/GHCatalogLimits.h"
#include "Data/GHProgressionRows.h"
#include "Debug/GHDebug.h"
#include "Misc/Crc.h"
#include "Planet/GHPlanetCatalog.h"
#include "Rewards/GHLootTable.h"

const FGHMonsterDefinition* FGHMonsterCatalog::Find(int32 Id) const
{
    return Entries.FindByPredicate([Id](const auto& Monster){ return Monster.Id == Id; });
}

TArray<int32> FGHMonsterCatalog::ResolveWildMonsterIds(const TArray<int32>& Allowed) const
{
    // Entries 已按唯一正编号升序发布。逐行命中数不符，说明配置有重复、未知或营地编号。
    TArray<int32> Result;
    for (const auto& Monster : Entries)
        if (Monster.Site == EGHMonsterSite::Field && (Allowed.IsEmpty() || Allowed.Contains(Monster.Id)))
            Result.Add(Monster.Id);
    if (!Allowed.IsEmpty() && Result.Num() != Allowed.Num()) return {};
    return Result;
}

namespace GH::Monsters::Catalog
{
    using P = EGHParam;
    enum EBinding : uint8 { Health = 1, Power = 2, Respawn = 4 };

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
        if (!Data::ParseBoundInteger(Row.Health, Keys.Health, Health, Monster.Health, Monster.Bindings)) return TEXT("Health");
        if (!Data::ParseBoundInteger(Row.Power, Keys.Power, Power, Monster.Power, Monster.Bindings)) return TEXT("Power");
        if (!Data::ParseBoundInteger(Row.RespawnMs, Keys.Respawn, Respawn, Monster.RespawnMs, Monster.Bindings)) return TEXT("RespawnMs");
        return nullptr;
    }

    static FString Error(int32 Id, const TCHAR* Field)
    {
        return FString::Printf(TEXT("World/Monsters.csv Id=%d 字段 %s 无效"), Id, Field);
    }
}

bool FGHMonsterCatalog::CaptureValues(const UWorld* World)
{
    using namespace GH::Monsters::Catalog;
    if (Entries.IsEmpty()) return false;
    const auto Read = [World](P Key){ return int32(GH::Debug::Read(World, Key)); };
    uint32 Hash = 0;
    for (auto& Monster : Entries)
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
    Hash = FCrc::MemCrc32(WildMonsterIds.GetData(), WildMonsterIds.Num() * sizeof(int32), Hash);
    const int32 Previous = Version;
    Version = FMath::Max(1, int32(Hash & MAX_int32));
    return Version != Previous;
}

namespace GH::Monsters
{
    FString BuildCatalog(TConstArrayView<FGHMonsterRow> Rows, FGHMonsterCatalog& Out,
        const FGHLootCatalog& Loot, const UWorld* World, const FString& PlanetId)
    {
        if (auto Error = Data::CheckRows(TEXT("World/Monsters"), Rows.Num()); !Error.IsEmpty()) return Error;
        FGHMonsterCatalog Candidate;
        for (const auto& Row : Rows)
        {
            if (Row.Id <= 0) return Catalog::Error(Row.Id, TEXT("Id"));
            if (Candidate.Find(Row.Id) || Loot.Find(Row.Id)) return Catalog::Error(Row.Id, TEXT("Id 重复"));
            auto& Monster = Candidate.Entries.AddDefaulted_GetRef();
            Monster.Id = Row.Id;
            if (const TCHAR* Reason = Catalog::ParseMonster(Row, Monster)) return Catalog::Error(Row.Id, Reason);
            if (!Loot.Find(Monster.TableId)) return Catalog::Error(Row.Id, TEXT("TableId"));
        }
        const auto* DefaultBeast = Candidate.Find(DefaultMonster);
        if (!DefaultBeast || DefaultBeast->Site != EGHMonsterSite::Camp)
            return TEXT("World/Monsters.csv 缺少默认训练兽 Id=6001");
        Candidate.Entries.Sort([](const auto& A, const auto& B){ return A.Id < B.Id; });
        Candidate.WildMonsterIds = Candidate.ResolveWildMonsterIds();
        if (Candidate.WildMonsterIds.IsEmpty()) return TEXT("World/Monsters.csv 需至少一条 Site=Field 的野兽定义");
        // 导入和开服均校验所有登记星球。只保留本世界使用的群落，不删减共享怪物表。
        bool bFound = PlanetId.IsEmpty();
        for (const auto& Planet : GetDefault<UGHPlanetCatalog>()->Planets)
        {
            const bool bCurrent = Planet.Id.Equals(PlanetId, ESearchCase::CaseSensitive);
            bFound |= bCurrent;
            if (Planet.WildMonsterIds.IsEmpty()) continue;
            auto Species = Candidate.ResolveWildMonsterIds(Planet.WildMonsterIds);
            if (Species.IsEmpty()) return TEXT("DefaultGame.ini Planets Id=") + Planet.Id +
                TEXT(" 字段 WildMonsterIds 重复或未引用 World/Monsters.csv 的野外物种");
            if (bCurrent) Candidate.WildMonsterIds = MoveTemp(Species);
        }
        if (!bFound) return TEXT("未登记野怪群落所属星球 ") + PlanetId;
        Candidate.CaptureValues(World);
        Out = MoveTemp(Candidate);
        return {};
    }

    FString LoadCatalog(FGHMonsterCatalog& Out, const FGHLootCatalog& Loot, const UWorld* World, const FString& PlanetId)
    {
        Data::EWorldFixture Fixture;
        if (auto Error = Data::SelectWorldFixture(Fixture); !Error.IsEmpty()) return Error;
        TArray<FGHMonsterRow> Rows;
        if (auto Error = ReadRows(Rows, Fixture); !Error.IsEmpty()) return Error;
        return BuildCatalog(Rows, Out, Loot, World, PlanetId);
    }
}
