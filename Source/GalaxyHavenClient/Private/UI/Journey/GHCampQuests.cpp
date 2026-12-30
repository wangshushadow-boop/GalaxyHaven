#include "UI/Journey/GHCampWidgets.h"
#include "UI/GHUIStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Combat/GHTrainingBeast.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Quest/GHQuestCatalog.h"
#include "Journey/GHJourneyPlans.h"

namespace GH::Camp
{
    using namespace UIStyle;
    using A = EGHAction;

    FString MonsterName(const UWorld* World, int32 Id)
    {
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto* Monster = Game ? Game->Catalogs().Monsters().Find(Id) : nullptr;
        return Monster ? Monster->Label : TEXT("目标");
    }

    static FString QuestTarget(const UWorld* World, const FGHQuestTerms& Quest)
    {
        if (Quest.Kind == EGHQuestKind::Gather)
            return FString(TEXT("采集")) + Inventory::MaterialName(Quest.Material);
        if (Quest.Kind == EGHQuestKind::Craft)
            return FString(TEXT("加工领取")) + Inventory::MaterialName(Quest.Material);
        const auto Name = MonsterName(World, Quest.MonsterId);
        return Quest.Kind == EGHQuestKind::FieldHunt ? TEXT("野外 · ") + Name : Name;
    }

    FName QuestTag(int32 Id)
    {
        return Id == Quests::DefaultQuest ? FName(TEXT("CampAccept")) : FName(*FString::Printf(TEXT("CampAccept%d"), Id));
    }

    FText QuestAction(A Command, const UGHJourney& Journal, int32 Id)
    {
        const auto* World = Journal.GetWorld();
        const auto& Log = Journal.State().Quest;
        if (Command == A::Hunt)
        {
            if (!Log.CanSummon()) return INVTEXT("前往野外");
            const auto* Hunt = Log.CampHunt(Id);
            return FText::FromString(TEXT("召唤") + MonsterName(World, Hunt ? Hunt->MonsterId : Monsters::DefaultMonster));
        }
        if (Command == A::TurnIn)
            return FText::FromString((Log.Get(Id).ReturnDue() ? TEXT("退货  ") : TEXT("交单  ")) + Log.Get(Id).Label);
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto* Quest = Game ? Game->Catalogs().Quests().Find(Id) : nullptr;
        return Quest ? FText::FromString(TEXT("接取") + Quest->Label) : INVTEXT("委托目录已更新");
    }

    FText QuestSummary(TWeakObjectPtr<UGHJourney> Owner)
    {
        if (!Owner.IsValid()) return FText::GetEmpty();
        int32 Active = 0, Ready = 0;
        for (const auto& Quest : Owner->State().Quest.Entries)
        {
            Active += Quest.Stage == EGHQuest::Active;
            Ready += Quest.Stage == EGHQuest::Ready;
        }
        return FText::Format(INVTEXT("进行中 {0}    待交单 {1}    ·    点击委托接取或交单"), Active, Ready);
    }

    FText EncounterHint(TWeakObjectPtr<UGHJourney> Owner)
    {
        if (!Owner.IsValid()) return FText::GetEmpty();
        const auto& State = Owner->State();
        const auto* Camp = State.Camp.Get();
        const auto* Beast = IsValid(Camp) ? Camp->Beast.Get() : nullptr;
        if (IsValid(Beast))
            return FText::Format(INVTEXT("{0}  {1} / {2}    ·    {3} 米内无遮挡可攻击"),
                FText::FromString(MonsterName(Beast->GetWorld(), Beast->MonsterId())), Beast->Health(),
                Beast->HealthLimit(), Debug::Read(Beast->GetWorld(), EGHParam::TrainingRangeCm)/100.);
        for (const auto& Quest : State.Quest.Entries)
            if (Quest.RemainingGather()) return INVTEXT("只计接单后亲自采集的数量，交单保留材料");
        return INVTEXT("同场接单并参战，每人各计一次");
    }

    TSharedRef<SWidget> QuestRow(TWeakObjectPtr<UGHJourney> Owner, const FGHQuestDefinition& Offer, int32 Version)
    {
        const auto& Log = Owner->State().Quest;
        const auto& Quest = Log.Get(Offer.Id);
        const auto Stage = Quest.Stage;
        const bool bAccept = Stage == EGHQuest::Available;
        const auto Command = bAccept ? A::Accept : Stage == EGHQuest::Ready ? A::TurnIn : A::Hunt;
        const FEntryAction Entry{Owner, Command, Offer.Id, Version};
        const auto Role = Planet::Role(*Owner->GetWorld());
        const bool bLocal = Journey::StationAllows(Role, Command, Offer.Id);
        const FGHQuestTerms& Terms = bAccept ? static_cast<const FGHQuestTerms&>(Offer) : Quest;
        FString Title;
        if (Quest.Settled())
            Title = Terms.Label + (Stage == EGHQuest::Returned ? TEXT("   ·   已退货") : TEXT("   ·   已领赏"));
        else if (Terms.Kind == EGHQuestKind::Freight)
        {
            Title = FString::Printf(TEXT("%s → %s   ·   %s ×%d"), *Terms.Origin, *Terms.Destination,
                Inventory::MaterialName(Terms.Material), Terms.Target);
            if (Quest.ReturnDue())
                Title += TEXT("\n目的地已关闭 · 在中央主星退货，不发星币");
            else
                Title += FString::Printf(TEXT("\n%s   ·   总价 %d 星币"),
                    bAccept ? TEXT("起点装货并扣除材料") : TEXT("已装货，终点交单"), Terms.Reward);
        }
        else
        {
            const auto Target = QuestTarget(Owner->GetWorld(), Terms);
            Title = bAccept ? FString::Printf(TEXT("接取%s   ·   %s ×%d   +%d 星币"), *Terms.Label, *Target, Terms.Target, Terms.Reward) :
                FString::Printf(TEXT("%s%s   ·   %s %d/%d   +%d 星币"),
                    Stage == EGHQuest::Ready ? TEXT("交单 ") : Quest.CampHunt() && bLocal ? TEXT("召唤 ") : TEXT(""),
                    *Terms.Label, *Target, Quest.Progress, Terms.Target, Terms.Reward);
            if (Terms.Id == Quests::FirstVoyage)
                Title += TEXT("\n推荐 A1 初林野外用钻机伐木 · 回 C 接交");
            else if (Terms.Kind == EGHQuestKind::Defeat)
                Title += TEXT("\n资源星训练场召唤 · 服务站交单");
        }
        if (bAccept && !Log.Unlocks(Offer.Prerequisite))
        {
            const auto* Game = Owner->GetWorld()->GetGameState<AGHGalaxyGameState>();
            if (const auto* Previous = Game ? Game->Catalogs().Quests().Find(Offer.Prerequisite) : nullptr)
                Title += TEXT("\n需先完成「") + Previous->Label + TEXT("」");
        }
        const auto Caption = FText::FromString(Title);
        // 列表追踪目录、任务和背包版本。每行只在刷新和真正点击时试算接单，避免逐帧复制任务日志。
        const auto Result = bAccept && bLocal ? Entry.CheckAcceptance() : EGHResult::Success;
        const auto Tip = Result == EGHResult::Success ? Caption :
            FText::Format(INVTEXT("{0}\n{1}"), Caption, FText::FromString(ResultName(Result, A::Accept)));
        const auto Enabled = [Entry, Stage, Result]
        {
            if (Result != EGHResult::Success || !CanCommand(Entry.Journal, Entry.Command, nullptr, Entry.Id)) return false;
            const auto& Current = Entry.Journal->State().Quest.Get(Entry.Id);
            return Current.Stage == Stage && (Stage == EGHQuest::Available || Stage == EGHQuest::Ready || Current.CampHunt());
        };
        return SNew(SButton).Tag(QuestTag(Offer.Id)).IsFocusable(false).HAlign(HAlign_Center)
            .TextStyle(Action()).ButtonStyle(Button()).ContentPadding(FMargin(4, 4))
            .ButtonColorAndOpacity(Ink).ForegroundColor(Light).IsEnabled_Lambda(Enabled)
            .ToolTipText(Tip).OnClicked_Lambda([Enabled, Entry]
            {
                if (Entry.Command == A::Accept) Entry.Submit();
                else if (Enabled()) Entry.Journal->SendDefinition(Entry.Command, Entry.Id);
                return FReply::Handled();
            })
            [
                SNew(STextBlock).TextStyle(Action()).Text(Caption).Justification(ETextJustify::Center).WrapTextAt(326.f)
            ];
    }
}
