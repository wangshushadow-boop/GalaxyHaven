#include "Galaxy/GHWorldCatalogs.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Inventory/GHItemCatalog.h"
#include "Net/UnrealNetwork.h"

UGHWorldCatalogs::UGHWorldCatalogs()
{
    SetIsReplicatedByDefault(true);
}

void UGHWorldCatalogs::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UGHWorldCatalogs, OfferCatalogs);
    DOREPLIFETIME(UGHWorldCatalogs, SkillCatalog);
    DOREPLIFETIME(UGHWorldCatalogs, QuestCatalog);
    DOREPLIFETIME(UGHWorldCatalogs, MonsterCatalog);
    DOREPLIFETIME(UGHWorldCatalogs, ItemCatalogVersion);
}

void UGHWorldCatalogs::Publish()
{
    if (!GetOwner()->HasAuthority()) return;
    ItemCatalogVersion = GH::Pack::ItemCatalogVersion();
    UE_LOG(LogTemp, Display, TEXT("Item catalog version=%d"), ItemCatalogVersion);
    // 新世界启动时装载一次。目录不可用时保留星球、移动与战斗。
    // 只沿引用方向加载，委托错误不会使已验证的怪物和掉落失效。
    FString WorldError = GH::Rewards::LoadCatalog(LootCatalog, GetWorld());
    if (WorldError.IsEmpty()) WorldError = GH::Monsters::LoadCatalog(MonsterCatalog, LootCatalog, GetWorld());
    if (WorldError.IsEmpty()) WorldError = GH::Quests::LoadCatalog(QuestCatalog, MonsterCatalog, LootCatalog, GetWorld());
    if (!WorldError.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("世界目录加载失败 %s"), *WorldError);
    }
    else
    {
        UE_LOG(LogTemp, Display, TEXT("Quest catalog version=%d quests=%d monsters=%d tables=%d monsterVersion=%d lootVersion=%d"),
            QuestCatalog.Version, QuestCatalog.Entries.Num(), MonsterCatalog.Entries.Num(), LootCatalog.Tables.Num(),
            MonsterCatalog.Version, LootCatalog.Version);
    }
    const FString SkillError = GH::Skills::LoadCatalog(SkillCatalog, GetWorld());
    if (!SkillError.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("技能目录加载失败 %s"), *SkillError);
    }
    else
    {
        UE_LOG(LogTemp, Display, TEXT("Skill catalog version=%d entries=%d"), SkillCatalog.Version, SkillCatalog.Entries.Num());
    }
    const FString CatalogError = GH::Offers::LoadCatalog(OfferCatalogs);
    if (!CatalogError.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("营地目录加载失败 %s"), *CatalogError);
    }
    OfferCatalogs.CaptureValues(GetWorld());
    UE_LOG(LogTemp, Display, TEXT("Offers shops=%d/%d recipes=%d/%d facilities=%d/%d"),
        OfferCatalogs.Shops.Version, OfferCatalogs.Shops.Entries.Num(),
        OfferCatalogs.Recipes.Version, OfferCatalogs.Recipes.Entries.Num(),
        OfferCatalogs.Facilities.Version, OfferCatalogs.Facilities.Entries.Num());

    if (auto* Store = GetWorld()->GetSubsystem<UGHDebugTuning>(); Store && !Store->Changed.IsBoundToObject(this))
        Store->Changed.AddUObject(this, &ThisClass::OnTuned, Store);
}

void UGHWorldCatalogs::OnTuned(EGHParam Id, UGHDebugTuning* Store)
{
    // 一次提交可能同时变更多个领域，分别刷新目录后再通知复制。
    using P = EGHParam;
    bool bChanged = false;
    if (QuestCatalog.Version && (Id == P::QuestTarget || Id == P::QuestReward))
        bChanged |= QuestCatalog.CaptureValues(GetWorld());
    if (MonsterCatalog.Version && (Id == P::TrainHealth || Id == P::CounterPower || Id == P::TrainDown ||
        Id == P::WildHealth || Id == P::WildPower || Id == P::WildDown))
        bChanged |= MonsterCatalog.CaptureValues(GetWorld());
    if (LootCatalog.Version && (Id == P::LootOne || Id == P::LootTwo || Id == P::LootThree))
        LootCatalog.CaptureValues(GetWorld());

    if (SkillCatalog.Version && (Id == P::LearnPrice || Id == P::DashCost ||
        Id == P::DashCooldownMs || Id == P::DashDurationMs || Id == P::DashSpeed))
        bChanged |= SkillCatalog.CaptureValues(GetWorld());

    const auto Refresh = [&](FGHOfferCatalog& Catalog, P Domain)
    {
        if (!Catalog.Version || Catalog.Revision == Store->Revision(Domain)) return;
        Catalog.CaptureValues(GetWorld(), Domain);
        bChanged = true;
    };
    Refresh(OfferCatalogs.Shops, P::BuyMetalPrice);
    Refresh(OfferCatalogs.Recipes, P::OrderWood);
    Refresh(OfferCatalogs.Facilities, P::MillWood);
    if (bChanged) GetOwner()->ForceNetUpdate();
}
