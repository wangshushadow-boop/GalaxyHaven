#pragma once

#include "Components/ActorComponent.h"
#include "Abilities/GHSkillCatalog.h"
#include "Journey/GHJourneyCatalog.h"
#include "Journey/GHQuestCatalog.h"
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
    const FGHJourneyCatalog& Journey() const { return JourneyCatalog; }
    const FGHSkillCatalog& Skills() const { return SkillCatalog; }
    const FGHQuestCatalog& Quests() const { return QuestCatalog; }
    int32 ItemVersion() const { return ItemCatalogVersion; }

private:
    friend class FGHWildTacticTest;
    void OnTuned(EGHParam Id, UGHDebugTuning* Store);

    UPROPERTY(Replicated)
    FGHJourneyCatalog JourneyCatalog;
    UPROPERTY(Replicated)
    FGHSkillCatalog SkillCatalog;
    UPROPERTY(Replicated)
    FGHQuestCatalog QuestCatalog;
    // 双端以同一份配置解释物品编号。版本不同不得预测或提交换装。
    UPROPERTY(Replicated)
    int32 ItemCatalogVersion = 0;
};
