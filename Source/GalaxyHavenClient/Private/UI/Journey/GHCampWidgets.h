#pragma once

#include "Journey/GHCampActions.h"
#include "Misc/Attribute.h"

class SWidget;
class SVerticalBox;
class AGHPlanetCharacter;
class UGHInventoryComponent;
class UGHCommerceComponent;
struct FGHOffer;
struct FGHSkillDefinition;
struct FGHQuestDefinition;

namespace GH::Camp
{
    const TCHAR* ResultName(EGHResult Result, EGHAction Command);
    FText Label(EGHAction Command, const UGHJourney& Journal, int32 Id = 0);
    FText ReplyText(const UGHJourney& Journal);
    bool ShowActionFailure(EGHAction Command);
    FString Distance(const AGHPlanetCharacter& Character, const AGHFieldStation& Station);

    FString MonsterName(const UWorld* World, int32 Id);
    TSharedRef<SWidget> Entries(const FVisit& Visit, EGHAction Command, TSharedPtr<FWorkPreview> Preview = {});
    void AddWorkOrders(SVerticalBox& Rows, const FVisit& Visit);
    TSharedRef<SWidget> EntryButton(const FEntryAction& Entry, const FText& Text, TAttribute<FText> Tip,
        TFunction<bool()> Enabled, TFunction<void()> Submit);
    FName PageTag(EGHAction Command, int32 Step);
    FName DefinitionTag(EGHAction Command, int32 Id);
    FName EquipmentTag(int32 Id);
    TSharedRef<SWidget> OfferRow(FEntryAction Choice, const FGHOffer& Entry,
        const TOptional<Inventory::FAmounts>& Held, TSharedPtr<FWorkPreview> Preview);
    TSharedRef<SWidget> CommercePanel(TWeakObjectPtr<UGHCommerceComponent> Trade, const FGHActorIntent& Actor, bool bHome);
    TSharedRef<SWidget> StockBench(const FVisit& Visit, TWeakObjectPtr<UGHInventoryComponent> Bag);
    FText Vitals(const AGHPlanetCharacter& Character, const FGHJournal& Journal, bool bCompact = false);
    FString UnlockHint(const UGHJourney& Journal, int32 RequiredQuest);
    FName SkillTag(EGHAction Command, int32 Id);
    TSharedRef<SWidget> SkillRow(const FVisit& Visit, const FGHSkillDefinition& Skill, int32 Version);
    FName QuestTag(int32 Id);
    FText QuestAction(EGHAction Command, const UGHJourney& Journal, int32 Id);
    FText QuestSummary(TWeakObjectPtr<UGHJourney> Owner);
    FText EncounterHint(TWeakObjectPtr<UGHJourney> Owner);
    TSharedRef<SWidget> QuestRow(const FVisit& Visit, const FGHQuestDefinition& Offer, int32 Version);
}
