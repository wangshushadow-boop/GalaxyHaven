#include "UI/Journey/GHCampWidgets.h"
#include "Data/GHOfferCatalog.h"
#include "Production/GHProductionPlans.h"
#include "Economy/GHTradePlans.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "UI/GHUIStyle.h"
#include "UI/Inventory/GHFieldPack.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Camp
{
    using namespace UIStyle;
    using A = EGHAction;

    static FText DefinitionText(const FGHOffer& Entry, const UGHJourney& Journal, const TOptional<Inventory::FAmounts>& Held)
    {
        const auto* World = Journal.GetWorld();
        if (Entry.IsTrade())
        {
            const auto Offer = GH::Economy::Price(&Entry, World);
            if (!Offer) return INVTEXT("商品报价暂不可用");
            // 主行按实际结算材料和方向展示，自定义名称不能代替报价。
            const auto* Item = GH::Inventory::MaterialName(Offer->Item);
            const FString Trade = FString::Printf(TEXT("%s%s"), Offer->Quantity > 0 ? TEXT("买入") : TEXT("出售"), Item);
            FString Text = FString::Printf(TEXT("%s ×%d   %s%lld 星币"),
                *Trade, FMath::Abs(Offer->Quantity), Offer->Coins > 0 ? TEXT("+") : TEXT(""), Offer->Coins);
            if (!Entry.PlanetId.IsEmpty())
                Text += TEXT("\n") + Entry.PlanetId + (Offer->Quantity < 0 ? TEXT(" 限定收购") : TEXT(" 限定供应"));
            if (Entry.Label != Trade && Entry.Label != Item) Text += TEXT("\n") + Entry.Label;
            return FText::FromString(Text);
        }
        FString Inputs;
        for (const auto& Cost : Entry.Inputs)
        {
            if (!Inputs.IsEmpty()) Inputs += TEXT(" + ");
            const int32 Required = Cost.Quantity.Get(World);
            Inputs += FString::Printf(TEXT("%s ×%d"), Inventory::MaterialName(Cost.Item), Required);
            if (Held && Cost.Item < Inventory::MaterialCount())
            {
                const int32 Have = (*Held)[Cost.Item];
                Inputs += FString::Printf(TEXT("（有%d"), Have);
                if (Have < Required) Inputs += FString::Printf(TEXT("，缺%d"), Required - Have);
                Inputs += TEXT("）");
            }
        }
        if (Entry.Kind == EGHOfferKind::Facility)
            return FText::FromString(TEXT("建造") + Entry.Label + TEXT("   ·   ") + Inputs);
        if (Entry.Kind == EGHOfferKind::Work)
        {
            const auto* Required = Entry.FacilityId ? Offers::ResolveDefinition(A::BuildMill, Entry.FacilityId, World) : nullptr;
            const FString Title = Required ? Entry.Label + TEXT("   ·   需") + Required->Label + TEXT("\n") : Entry.Label + TEXT("   ");
            return FText::FromString(FString::Printf(TEXT("%s%s → %d %s   %g 秒"),
                *Title, *Inputs, Entry.Quantity.Get(World), Inventory::MaterialName(Entry.Material()),
                Production::WorkDurationMs(Entry.DurationMs.Get(World), Journal.State().Quest) / 1000.));
        }
        const auto* Product = Entry.EquipmentProduct();
        if (!Product) return INVTEXT("装备目录已更新");
        FString Title = TEXT("制作") + Product->Label;
        if (Product->ExtraSlots > 0)
            Title += FString::Printf(TEXT("   ·   扩容 +%d 格"), Product->ExtraSlots);
        const FString Locked = UnlockHint(Journal, Entry.RequiredQuest);
        return FText::FromString(Title + TEXT("\n") + (Locked.IsEmpty() ? Inputs : Locked));
    }

    FName DefinitionTag(A Command, int32 Id)
    {
        return FName(*FString::Printf(TEXT("CampDefinition_%d_%d"), int32(Command), Id));
    }

    FName EquipmentTag(int32 Id)
    {
        return FName(*FString::Printf(TEXT("CampEquipment%d"), Id));
    }

    static TSharedRef<SWidget> CraftRow(const FEntryAction& Choice, const FGHOffer& Entry, const FText& Text)
    {
        const auto* Product = Entry.EquipmentProduct();
        if (!Product) return SNew(STextBlock).ColorAndOpacity(Muted).Text(Text);
        const TWeakObjectPtr<UGHInventoryComponent> Bag =
            Choice.Journal->GetOwner()->FindComponentByClass<UGHInventoryComponent>();
        // 配方行不缓存格号。整理、换装或复制更新后始终按该产物定位，优先选中已穿戴的实例。
        const auto Source = [Bag, Item = Product->Entry]
        {
            return Bag.IsValid() ? Bag->GetSnapshot().Layout.EquipmentSource(Item) : INDEX_NONE;
        };
        const auto Ready = [Choice, Bag]
        {
            if (!Bag.IsValid() || !Choice.Enabled()) return false;
            const auto& Snapshot = Bag->GetSnapshot();
            const auto& Last = Choice.Journal->Last();
            return Snapshot.Revision > 0 && Snapshot.Layout.Version > 0 &&
                Snapshot.Layout.Version >= Last.Layout && Snapshot.Revision >= Last.Inventory;
        };
        const auto CanMake = [Ready, Source, Choice, Required = Entry.RequiredQuest]
        {
            return Ready() && Source() == INDEX_NONE && Choice.Journal->State().Quest.Unlocks(Required);
        };
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot()
            [
                SNew(SButton).Tag(DefinitionTag(Choice.Command, Entry.Id)).IsFocusable(false).HAlign(HAlign_Center)
                .ButtonStyle(Button()).ContentPadding(FMargin(4, 4)).ButtonColorAndOpacity(Cyan).ForegroundColor(Ink)
                .ToolTipText(Text).IsEnabled_Lambda(CanMake)
                .OnClicked_Lambda([CanMake, Choice]
                {
                    if (CanMake()) Choice.Submit();
                    return FReply::Handled();
                })
                [
                    SNew(STextBlock).TextStyle(Action()).Text(Text).Justification(ETextJustify::Center).WrapTextAt(248.f)
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
            [
                SNew(SButton).Tag(EquipmentTag(Entry.Id)).IsFocusable(false).HAlign(HAlign_Center)
                .ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(10, 4))
                .ButtonColorAndOpacity(Ink).ForegroundColor(Light)
                .Text_Lambda([Source]{ return Pack::IsWearSlot(Source()) ? INVTEXT("卸下") : INVTEXT("穿戴"); })
                .IsEnabled_Lambda([Ready, Source]{ return Ready() && Source() != INDEX_NONE; })
                .OnClicked_Lambda([Ready, Source, Journal = Choice.Journal]
                {
                    const int32 From = Source();
                    if (From != INDEX_NONE && Ready()) Journal->SendEquipment(From);
                    return FReply::Handled();
                })
            ];
    }

    TSharedRef<SWidget> OfferRow(FEntryAction Choice, const FGHOffer& Entry,
        const TOptional<Inventory::FAmounts>& Held, TSharedPtr<FWorkPreview> Preview)
    {
        const auto Text = DefinitionText(Entry, *Choice.Journal.Get(), Held);
        if (Choice.Command == A::CraftRecipe) return CraftRow(Choice, Entry, Text);
        const bool Trade = Choice.Command == A::Trade;
        // 异星商品只展示每批收支和办理地点，客户端与专服仍各自复核交易资格。
        if (Trade && !Entry.PlanetId.IsEmpty() &&
            !Offers::ResolveDefinition(Choice.Command, Entry.Id, Choice.Journal->GetWorld()))
            return SNew(SBox).Tag(DefinitionTag(Choice.Command, Entry.Id)).Padding(FMargin(4, 5))
                .HAlign(HAlign_Center).VAlign(VAlign_Center)
                [SNew(STextBlock).TextStyle(Action()).Text(Text).ColorAndOpacity(Muted)
                    .Justification(ETextJustify::Center).WrapTextAt(152.f)];
        return SNew(SButton).Tag(DefinitionTag(Choice.Command, Entry.Id)).IsFocusable(false).HAlign(HAlign_Center)
            .TextStyle(Action()).ButtonStyle(Button()).ContentPadding(FMargin(4, 5))
            .ButtonColorAndOpacity(Trade ? Ink : Cyan).ForegroundColor(Trade ? Light : Ink)
            .ToolTipText_Lambda([Choice, Preview, Text]
            {
                if (!Preview || !Choice.Journal.IsValid()) return Text;
                const auto Status = Preview->Check(*Choice.Journal.Get(), Choice.Command, Choice.Id);
                if (Status == EGHResult::Success || Status == EGHResult::Invalid) return Text;
                return FText::Format(INVTEXT("{0}\n{1}"), Text, Interaction::Failure(Interaction::EVerb::StartWork, Status));
            })
            .IsEnabled_Lambda([Choice, Preview]{ return Choice.Enabled(Preview.Get()); })
            .OnClicked_Lambda([Choice, Preview]{ Choice.Submit(Preview.Get()); return FReply::Handled(); })
            [
                SNew(STextBlock).TextStyle(Action()).Text(Text).Justification(ETextJustify::Center)
                .WrapTextAt(Trade ? 152.f : 326.f)
            ];
    }
}
