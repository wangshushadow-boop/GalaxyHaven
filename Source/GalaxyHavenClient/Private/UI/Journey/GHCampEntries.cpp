#include "UI/Journey/GHCampWidgets.h"
#include "Abilities/GHSkillCatalog.h"
#include "Data/GHOfferCatalog.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/GHInventoryComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Quest/GHQuestCatalog.h"
#include "UI/GHUIStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/GHCampTest.h"
#endif

namespace GH::Camp
{
    using namespace UIStyle;
    using A = EGHAction;

    TSharedRef<SWidget> EntryButton(const FEntryAction& Entry, const FText& Text, TAttribute<FText> Tip,
        TFunction<bool()> Enabled, TFunction<void()> Submit)
    {
        const A Op = Entry.Command;
        const bool bQuest = Op == A::Accept || Op == A::TurnIn || Op == A::Hunt;
        const bool bTrade = Op == A::Trade, bCraft = Op == A::CraftRecipe;
        const bool bAccent = !bTrade && !bQuest;
        const float Width = bTrade ? 152.f : bCraft ? 248.f : 326.f;
        return SNew(SButton).Tag(bQuest ? QuestTag(Entry.Id) : DefinitionTag(Op, Entry.Id))
            .IsFocusable(false).HAlign(HAlign_Center).TextStyle(Action()).ButtonStyle(Button())
            .ContentPadding(FMargin(4, bQuest || bCraft ? 4 : 5))
            .ButtonColorAndOpacity(bAccent ? Cyan : Ink).ForegroundColor(bAccent ? Ink : Light)
            .ToolTipText(Tip).IsEnabled_Lambda(MoveTemp(Enabled))
            .OnClicked_Lambda([Submit = MoveTemp(Submit)]{ Submit(); return FReply::Handled(); })
            [SNew(STextBlock).TextStyle(Action()).Text(Text).Justification(ETextJustify::Center).WrapTextAt(Width)];
    }

    static FName PageTag(A Command, int32 Step)
    {
        return FName(*FString::Printf(TEXT("CampPage_%d_%d"), int32(Command), Step));
    }

    // 只在当前页数据变化时重建。用料页按库存版本刷新，保留玩家的滚动位置。
    class SCampEntries final : public SCompoundWidget
    {
    public:
        SLATE_BEGIN_ARGS(SCampEntries) {}
            SLATE_ARGUMENT(TSharedPtr<FWorkPreview>, WorkPreview)
        SLATE_END_ARGS()

        void Construct(const FArguments& Args, TWeakObjectPtr<UGHJourney> InJournal, A InCommand)
        {
            Journal = InJournal;
            Command = InCommand;
            WorkPreview = Args._WorkPreview;
            if (Journal.IsValid() && (Command == A::CraftRecipe || Command == A::StartRecipe ||
                Command == A::BuildMill || Command == A::Accept))
                Bag = Journal->GetOwner()->FindComponentByClass<UGHInventoryComponent>();
            Refresh();
        }

        virtual void Tick(const FGeometry&, double, float) override { Refresh(); }

    private:
        TWeakObjectPtr<UGHJourney> Journal;
        A Command = A::Trade;
        int32 Version = INDEX_NONE;
        int64 Quote = 0;
        struct FVersions
        {
            int32 Journal, Inventory, Layout, Recipes;
            bool operator==(const FVersions&) const = default;
        } Versions{};
        TWeakObjectPtr<UGHInventoryComponent> Bag;
        TSharedPtr<FWorkPreview> WorkPreview;
        TWeakPtr<SScrollBox> Scroll;
        static constexpr int32 PageSize = 16;
        int32 Page = 0;

        FReply Turn(int32 Step)
        {
            Page += Step;
            Version = INDEX_NONE;
            return FReply::Handled();
        }

        void Display(const TSharedRef<SWidget>& List, int32 Count)
        {
            if (Count <= PageSize)
            {
                ChildSlot[List];
                return;
            }
            const int32 Pages = FMath::DivideAndRoundUp(Count, PageSize);
            const auto TurnButton = [this,Pages](int32 Step)
            {
                return SNew(SButton).Tag(PageTag(Command, Step)).Text(Step < 0 ? INVTEXT("上一页") : INVTEXT("下一页"))
                    .ButtonStyle(Button()).TextStyle(Action()).IsFocusable(false)
                    .IsEnabled(Page + Step >= 0 && Page + Step < Pages).OnClicked(this,&SCampEntries::Turn,Step);
            };
            ChildSlot
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot()[List]
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth()[TurnButton(-1)]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8,0)
                    [SNew(STextBlock).TextStyle(Action()).ColorAndOpacity(Light)
                        .Text(FText::Format(INVTEXT("{0} / {1}"),Page+1,Pages))]
                    + SHorizontalBox::Slot().AutoWidth()[TurnButton(1)]
                ]
            ];
        }

        void Refresh()
        {
            const auto* World = Journal.IsValid() ? Journal->GetWorld() : nullptr;
            const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            const bool bSkills = Command == A::Learn;
            const bool bQuests = Command == A::Accept;
            const int32 Current = CatalogVersion(Command, Game);
            const int64 CurrentQuote = bSkills || bQuests ? 0 : Offers::QuoteVersion(Command, World);
            const auto* Stock = Bag.IsValid() ? &Bag->GetSnapshot() : nullptr;
            const bool bUsesProgress = bQuests || Command == A::CraftRecipe || Command == A::StartRecipe;
            const FVersions Revisions{bUsesProgress && Journal.IsValid() ? Journal->State().Revision : 0,
                Stock ? Stock->Revision : 0, bQuests && Stock ? Stock->Layout.Version : 0,
                bQuests && Game ? Game->Catalogs().Offers().Recipes.Version : 0};
            if (Current == Version && CurrentQuote == Quote && Versions == Revisions) return;
            const auto Previous = Scroll.Pin();
            const float Offset = Previous && Current == Version ? Previous->GetScrollOffset() : 0.f;
            Versions = Revisions;
            TRACE_CPUPROFILER_EVENT_SCOPE(GHUI_CampList);
            Version = Current;
            Quote = CurrentQuote;
            if (!Version)
            {
                ChildSlot[SNew(STextBlock).ColorAndOpacity(Muted).Text(INVTEXT("等待营地目录"))];
                return;
            }
            auto List = SNew(SScrollBox);
            Scroll = List;
            if (Offset > 0.f) List->SetScrollOffset(Offset);
            const auto First = [this](int32 Count)
            {
                Page = FMath::Clamp(Page, 0, FMath::Max(0, Count - 1) / PageSize);
                return Page * PageSize;
            };
            const auto SingleColumn = [&](const auto& Entries, auto BuildRow, FMargin Padding, FText Empty)
            {
                const int32 Begin = First(Entries.Num());
                for (int32 I = Begin; I < FMath::Min(Begin + PageSize, Entries.Num()); ++I)
                    List->AddSlot().Padding(Padding)[BuildRow(Journal, Entries[I], Version)];
                if (Entries.IsEmpty())
                    List->AddSlot()[SNew(STextBlock).ColorAndOpacity(Muted).Text(Empty)];
                Display(List, Entries.Num());
            };
            if (bQuests)
            {
                const auto& Catalog = Game->Catalogs().Quests();
                auto Quests = Catalog.Entries;
                // 下架不能使已接委托丢失交单入口，展示仍以接单快照为准。
                for (const auto& Quest : Journal->State().Quest.Entries)
                    if (!Catalog.Find(Quest.Id) && !Quest.Settled())
                        Quests.AddDefaulted_GetRef().Id = Quest.Id;
                const auto Guide = Quests.IndexOfByPredicate([](const auto& Q){ return Q.Id == GH::Quests::FirstVoyage; });
                if (Guide > 0) Quests.Swap(0, Guide);
                return SingleColumn(Quests, QuestRow, FMargin(3, 1), INVTEXT("暂无可接委托"));
            }
            if (bSkills)
                return SingleColumn(Game->Catalogs().Skills().Entries, SkillRow, FMargin(0), INVTEXT("暂无可用技能"));
            TArray<const FGHOffer*> Entries;
            for (const auto& Entry : Game->Catalogs().Offers().For(Command).Entries)
            {
                if (Command == A::StartRecipe && Entry.FacilityId && !Planet::CanBuild(*World)) continue;
                if (Command == A::Trade ? Entry.IsTrade() :
                    Offers::MatchesAction(Command, Entry, Game->GetChart().Generation.PlanetId)) Entries.Add(&Entry);
            }
            const auto Held = Stock ? Stock->Layout.Materials() : TOptional<Inventory::FAmounts>{};
            const int32 Begin = First(Entries.Num());
            TSharedPtr<SHorizontalBox> Row;
            const bool Trade = Command == A::Trade;
            for (int32 I = Begin; I < FMath::Min(Begin + PageSize, Entries.Num()); ++I)
            {
                const auto& Entry = *Entries[I];
                if (!Trade || I % 2 == 0)
                {
                    Row = SNew(SHorizontalBox);
                    List->AddSlot()[Row.ToSharedRef()];
                }
                const FEntryAction Choice{Journal, Command, Entry.Id, Version, Quote};
                Row->AddSlot().Padding(3, 2)[OfferRow(Choice, Entry, Held, WorkPreview)];
            }
            if (Entries.IsEmpty())
            {
                ChildSlot[SNew(STextBlock).ColorAndOpacity(Muted).Text(INVTEXT("暂无可用条目"))];
                return;
            }
            const float Height = Trade ? (Planet::CanBuild(*World) ? 106.f : 196.f) : 78.f;
            Display(SNew(SBox).MaxDesiredHeight(Height)[List], Entries.Num());
        }
    };

    TSharedRef<SWidget> Entries(TWeakObjectPtr<UGHJourney> Journal, A Command, TSharedPtr<FWorkPreview> Preview)
    {
        return SNew(SCampEntries, Journal, Command).WorkPreview(Preview);
    }

#if WITH_DEV_AUTOMATION_TESTS
    static TSharedPtr<SButton> FindButton(const TSharedRef<SWidget>& Root, FName Tag)
    {
        if (Root->GetTag() == Tag && Root->GetType() == TEXT("SButton"))
            return StaticCastSharedRef<SButton>(Root);
        auto* Children = Root->GetChildren();
        for (int32 I = 0; I < Children->Num(); ++I)
            if (auto Button = FindButton(Children->GetChildAt(I), Tag)) return Button;
        return nullptr;
    }

    static bool ClickButton(const TSharedRef<SWidget>& Root, FName Tag)
    {
        auto Button = FindButton(Root, Tag);
        if (!Button) return false;
        // 自动化可以在同帧打开面板并点击，先求值绑定的可用状态。
        Button->UpdateAllAttributes();
        if (!Button->IsEnabled()) return false;
        Button->SimulateClick();
        return true;
    }

    bool ClickDefinition(const TSharedRef<SWidget>& Root, A Command, int32 Id)
    {
        return ClickButton(Root, DefinitionTag(Command, Id));
    }

    bool ClickEquipment(const TSharedRef<SWidget>& Root, int32 Id)
    {
        return ClickButton(Root, EquipmentTag(Id));
    }

    bool NextTradePage(const TSharedRef<SWidget>& Root)
    {
        return ClickButton(Root, PageTag(A::Trade,1));
    }

    bool ClickSkill(const TSharedRef<SWidget>& Root, A Op, int32 Id)
    {
        return ClickButton(Root, SkillTag(Op, Id));
    }

    bool HasSkillButton(const TSharedRef<SWidget>& Root, A Op, int32 Id)
    {
        return FindButton(Root, SkillTag(Op, Id)).IsValid();
    }

    bool ClickQuest(const TSharedRef<SWidget>& Root, int32 Id)
    {
        return ClickButton(Root, QuestTag(Id));
    }
#endif
}
