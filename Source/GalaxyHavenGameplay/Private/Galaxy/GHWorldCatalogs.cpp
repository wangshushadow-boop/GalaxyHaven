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
    DOREPLIFETIME(UGHWorldCatalogs, JourneyCatalog);
    DOREPLIFETIME(UGHWorldCatalogs, SkillCatalog);
    DOREPLIFETIME(UGHWorldCatalogs, QuestCatalog);
    DOREPLIFETIME(UGHWorldCatalogs, ItemCatalogVersion);
}

void UGHWorldCatalogs::Publish()
{
    if (!GetOwner()->HasAuthority()) return;
    ItemCatalogVersion = GH::Pack::ItemCatalogVersion();
    UE_LOG(LogTemp, Display, TEXT("Item catalog version=%d"), ItemCatalogVersion);
    // 新世界启动时装载一次。目录不可用时保留星球、移动与战斗。
    const FString QuestError = GH::Quests::LoadCatalog(QuestCatalog, GetWorld());
    if (!QuestError.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("委托目录加载失败 %s"), *QuestError);
    }
    else
    {
        UE_LOG(LogTemp, Display, TEXT("Quest catalog version=%d quests=%d monsters=%d tables=%d"),
            QuestCatalog.Version, QuestCatalog.Entries.Num(), QuestCatalog.Monsters.Num(), QuestCatalog.Tables.Num());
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
    const FString CatalogError = GH::Journey::LoadCatalog(JourneyCatalog);
    if (!CatalogError.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("营地目录加载失败 %s"), *CatalogError);
    }
    else
    {
        JourneyCatalog.CaptureValues(GetWorld());
        UE_LOG(LogTemp, Display, TEXT("Journey catalog version=%d entries=%d"), JourneyCatalog.Version, JourneyCatalog.Entries.Num());
    }

    if (auto* Store = GetWorld()->GetSubsystem<UGHDebugTuning>(); Store && !Store->Changed.IsBoundToObject(this))
        Store->Changed.AddUObject(this, &ThisClass::OnTuned, Store);
}

void UGHWorldCatalogs::OnTuned(EGHParam Id, UGHDebugTuning* Store)
{
    // 一次提交可能同时变更多个领域，分别刷新目录后再通知复制。
    using P = EGHParam;
    bool bChanged = false;
    if (QuestCatalog.Version && (Id == P::QuestTarget || Id == P::QuestReward ||
        Id == P::TrainHealth || Id == P::CounterPower || Id == P::TrainDown ||
        Id == P::WildHealth || Id == P::WildPower || Id == P::WildDown ||
        Id == P::LootOne || Id == P::LootTwo || Id == P::LootThree))
        bChanged |= QuestCatalog.CaptureValues(GetWorld());

    if (SkillCatalog.Version && (Id == P::LearnPrice || Id == P::DashCost ||
        Id == P::DashCooldownMs || Id == P::DashDurationMs || Id == P::DashSpeed))
        bChanged |= SkillCatalog.CaptureValues(GetWorld());

    if (JourneyCatalog.Version && (JourneyCatalog.TradeRevision != Store->Revision(P::BuyMetalPrice) ||
        JourneyCatalog.RecipeRevision != Store->Revision(P::OrderWood)))
    {
        JourneyCatalog.CaptureValues(GetWorld());
        bChanged = true;
    }
    if (bChanged) GetOwner()->ForceNetUpdate();
}
