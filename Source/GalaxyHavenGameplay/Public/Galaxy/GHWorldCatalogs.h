#pragma once

#include "Components/ActorComponent.h"
#include "Abilities/GHSkillCatalog.h"
#include "Data/GHOfferCatalog.h"
#include "Combat/GHMonsterCatalog.h"
#include "Quest/GHQuestCatalog.h"
#include "Rewards/GHLootTable.h"
#include "GHWorldCatalogs.generated.h"

class UGHDebugTuning;

// 专服发布本世界的公共目录。各目录按自身版本复制，不包含玩家的个人进度。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHWorldCatalogs : public UActorComponent
{
    GENERATED_BODY()

public:
    UGHWorldCatalogs();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    void Publish();
    const FGHOffers& Offers() const { return OfferCatalogs; }
    const FGHSkillCatalog& Skills() const { return SkillCatalog; }
    const FGHQuestCatalog& Quests() const { return QuestCatalog; }
    const FGHMonsterCatalog& Monsters() const { return MonsterCatalog; }
    const FGHLootCatalog& Loot() const { return LootCatalog; }
    int32 ItemVersion() const { return ItemCatalogVersion; }

private:
    friend class FGHWildTacticTest;
    void OnTuned(EGHParam Id, UGHDebugTuning* Store);

    UPROPERTY(Replicated)
    FGHOffers OfferCatalogs;
    UPROPERTY(Replicated)
    FGHSkillCatalog SkillCatalog;
    UPROPERTY(Replicated)
    FGHQuestCatalog QuestCatalog;
    UPROPERTY(Replicated)
    FGHMonsterCatalog MonsterCatalog;
    // 抽样权重只驻留专服，不随怪物或委托目录复制。
    FGHLootCatalog LootCatalog;
    // 双端以同一份配置解释物品编号。版本不同不得预测或提交换装。
    UPROPERTY(Replicated)
    int32 ItemCatalogVersion = 0;
};
