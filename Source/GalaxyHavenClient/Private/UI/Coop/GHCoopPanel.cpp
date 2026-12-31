#include "UI/Coop/GHCoopPanel.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Players/GHPlayerSession.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Coop
{
    using namespace UIStyle;

    void FPanel::Line(const FString& Text, FLinearColor Color)
    {
        const auto Caption = MakeCaption(FText::FromString(Text), 13, Color, false);
        Caption->SetAutoWrapText(true);
        Body->AddSlot().AutoHeight().Padding(0, 4)[Caption];
    }

    void FPanel::Countdown(const FString& Label, int64 EndTime)
    {
        if (!EndTime) return;
        if (!NextRefresh || EndTime < NextRefresh) NextRefresh = EndTime;
        Body->AddSlot().AutoHeight().Padding(0, 4)
        [
            SNew(STextBlock).ColorAndOpacity(Gold).Font(FCoreStyle::GetDefaultFontStyle("Bold", 14))
            .Text_Lambda([Weak = Owner, Label, EndTime]
            {
                const int64 Left = Weak.IsValid() ? EndTime - Weak->Now() : 0;
                return Left > 0 ? FText::FromString(FString::Printf(TEXT("%s    %02lld:%02lld"), *Label, Left / 60, Left % 60)) :
                    INVTEXT("正在确认结算…");
            })
        ];
    }

    class SCoopPanel final : public SCompoundWidget
    {
    public:
        SLATE_BEGIN_ARGS(SCoopPanel) {}
        SLATE_END_ARGS()

        void Construct(const FArguments&, TWeakObjectPtr<UGHCoopComponent> InOwner)
        {
            Owner = InOwner;
            Inventory = Owner->GetOwner()->FindComponentByClass<UGHInventoryComponent>();
            Session = Owner->GetOwner()->FindComponentByClass<UGHPlayerSession>();
            const auto Tab = [InOwner](EGHCoopTopic Topic, const TCHAR* Label)
            {
                return ActionButton(FName(*FString::Printf(TEXT("CoopTab%d"), int32(Topic))), FText::FromString(Label),
                    [InOwner, Topic]
                    {
                        if (InOwner.IsValid()) InOwner->Request(Topic);
                        return FReply::Handled();
                    }, Cyan);
            };
            ChildSlot
            [
                SNew(SBorder).BorderImage(Frame()).Padding(16, 12)
                .IsEnabled_Lambda([InOwner]{ return InOwner.IsValid() && !InOwner->bWaiting; })
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().Padding(3)[Tab(EGHCoopTopic::Expedition, TEXT("双人救援"))]
                        + SHorizontalBox::Slot().Padding(3)[Tab(EGHCoopTopic::Guild, TEXT("公会与联盟"))]
                        + SHorizontalBox::Slot().Padding(3)[Tab(EGHCoopTopic::Frontier, TEXT("F1 边境争夺"))]
                        + SHorizontalBox::Slot().AutoWidth().Padding(3)[ActionButton("CoopRefresh", INVTEXT("刷新"), [InOwner]
                        {
                            if (InOwner.IsValid()) InOwner->Request(InOwner->Current);
                            return FReply::Handled();
                        })]
                    ]
                    + SVerticalBox::Slot()
                    [
                        SAssignNew(Scroll, SScrollBox)
                        + SScrollBox::Slot()[SAssignNew(Body, SVerticalBox)]
                    ]
                ]
            ];
        }

        virtual void Tick(const FGeometry&, double, float) override
        {
            if (!Owner.IsValid() || !Inventory.IsValid() || !Session.IsValid() || Owner->bWaiting) return;
            if (Owner->bStale || (NextRefresh && Serial == Owner->Serial && Owner->Now() >= NextRefresh))
            {
                NextRefresh = 0;
                return Owner->Request(Owner->Current);
            }
            const auto& Bag = Inventory->GetSnapshot();
            const auto& Log = Session->State();
            if (Serial == Owner->Serial && BagRevision == Bag.Revision && Journal == Log.Revision) return;
            const auto* Game = Owner->GetWorld()->GetGameState<AGHGalaxyGameState>();
            if (!Game) return;
            if (Topic != Owner->Current) Scroll->ScrollToStart();
            Topic = Owner->Current;
            Serial = Owner->Serial;
            BagRevision = Bag.Revision;
            Journal = Log.Revision;
            NextRefresh = 0;
            Body->ClearChildren();
            if (Owner->Me.IsEmpty()) return;
            FContext C;
            C.Me = Owner->Me;
            C.Peer = Owner->Peer;
            C.Planet = Game->GetChart().Generation.PlanetId;
            C.bHub = Game->Planet().Role() == EGHPlanetRole::Hub;
            C.bResource = Game->Planet().Role() == EGHPlanetRole::Resource;
            C.bShip = Log.Ship.bOwned;
            FPanel P{C, Bag, Body.ToSharedRef(), Owner, NextRefresh};
            const auto& S = Owner->View;
            switch (Topic)
            {
            case EGHCoopTopic::Expedition: ExpeditionPanel(P, S.Expedition); break;
            case EGHCoopTopic::Guild: GuildPanel(P, S.Guild); break;
            case EGHCoopTopic::Frontier: FrontierPanel(P, S.Frontier); break;
            }
        }

    private:
        TWeakObjectPtr<UGHCoopComponent> Owner;
        TWeakObjectPtr<UGHInventoryComponent> Inventory;
        TWeakObjectPtr<UGHPlayerSession> Session;
        TSharedPtr<SVerticalBox> Body;
        TSharedPtr<SScrollBox> Scroll;
        EGHCoopTopic Topic = EGHCoopTopic::Expedition;
        uint32 Serial = 0;
        int32 BagRevision = 0, Journal = 0;
        int64 NextRefresh = 0;
    };

    TSharedRef<SWidget> CoopPanel(TWeakObjectPtr<UGHCoopComponent> Owner)
    {
        if (!Owner.IsValid()) return SNullWidget::NullWidget;
        return SNew(SCoopPanel, Owner);
    }
}
