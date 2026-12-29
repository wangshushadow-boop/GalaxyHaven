#include "UI/Inventory/SGHHotbar.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UI/Building/GHBuildIcons.h"
#include "UI/Building/GHBuildText.h"
#include "Widgets/Layout/SScaleBox.h"
#include "UI/Inventory/SGHFieldPack.h"
#include "Building/GHBlueprintLibrary.h"
#include "UI/GHUIStyle.h"
#include "UI/GHUILayout.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Pack
{
    using namespace GH::UIStyle;

    void SHotbar::Construct(const FArguments& Args, TSharedRef<FHotbar> InModel, TSharedRef<SFieldPack> Backpack)
    {
        Bindings = InModel;
        Bindings->Select({});
        Bindings->ClearTarget();
        ReloadDesigns();
        Pack = Backpack;
        const auto Row = SNew(SHorizontalBox);
        for (int32 I = 0; I < FHotbar::Count; ++I)
        {
            const int32 Key = (I + 1) % FHotbar::Count;
            Row->AddSlot().AutoWidth().Padding(2,0)
            [
                SNew(SBox).WidthOverride(76).HeightOverride(80)
                [
                    SAssignNew(Cells[I],SBorder).Padding(3).Tag(FName(*FString::Printf(TEXT("Hotbar%d"),Key)))
                    .BorderImage(this,&SHotbar::Background,I)
                    .Cursor(EMouseCursor::Hand)
                    .ToolTipText_Lambda([this,I] { return Bindings->Describe(I); })
                    .OnMouseButtonDown_Lambda([Use=Args._OnUse,I](const FGeometry&,const FPointerEvent& Mouse) {
                        return Mouse.GetEffectingButton() == EKeys::LeftMouseButton && Use.IsBound() ?
                            Use.Execute(I) : FReply::Handled();
                    })
                    [
                        SNew(SOverlay)
                        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(0,9,0,0)
                        [SAssignNew(Icons[I],SBox)]
                        + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top)
                        [
                            SNew(SBorder).BorderImage(Frame()).Padding(5,0)
                            [
                                SNew(SScaleBox).StretchDirection(EStretchDirection::DownOnly)
                                [
                                    SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
                                    .ColorAndOpacity(Light).Text(Backpack, &SFieldPack::HotbarLabel, I)
                                ]
                            ]
                        ]
                        + SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Bottom)
                        [
                            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",18))
                            .Text(INVTEXT("×")).ColorAndOpacity(Alert)
                            .Visibility_Lambda([this,I] {
                                return Bindings->TargetIndex() == I && !Bindings->CanDropHere() ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
                            })
                        ]
                    ]
                ]
            ];
        }
        ChildSlot[SNew(SBorder).BorderImage(Frame()).Padding(3,5)
            .OnMouseButtonDown_Lambda([](const FGeometry&,const FPointerEvent&) { return FReply::Handled(); })[Row]];
    }

    TSharedRef<SWidget> SHotbar::ToggleButton()
    {
        const auto Bar = Bindings;
        const auto ButtonWidget = SNew(SButton).Tag("HotbarToggle").ButtonStyle(Button())
            .IsFocusable(false).Cursor(EMouseCursor::Hand).ButtonColorAndOpacity(Panel)
            .ContentPadding(0).HAlign(HAlign_Center).VAlign(VAlign_Center)
            .ToolTipText_Lambda([Bar] {
                return Bar->IsHidden() ? Building::BuildText::Label(TEXT("显示快捷栏"),TEXT("Show hotbar")) :
                    Building::BuildText::Label(TEXT("隐藏快捷栏"),TEXT("Hide hotbar"));
            })
            .OnClicked_Lambda([Bar] { Bar->ToggleVisibility(); return FReply::Handled(); })
            [
                SNew(SImage).ColorAndOpacity(Cyan).DesiredSizeOverride(FVector2D(24,24))
                .RenderTransformPivot(FVector2D(.5,.5)).RenderTransform(FSlateRenderTransform(FScale2f(3,1)))
                .Image_Lambda([Bar] { return FCoreStyle::Get().GetBrush(Bar->IsHidden() ? "Icons.ChevronDown" : "Icons.ChevronUp"); })
            ];
        Toggle = ButtonWidget;
        return SNew(SBox).WidthOverride(120).HeightOverride(24)[ButtonWidget];
    }

    bool SHotbar::Contains(FVector2D Point) const
    {
        return UI::VisibleAt(AsShared(),Point) || UI::VisibleAt(Toggle.Pin(),Point);
    }

    const FSlateBrush* SHotbar::Background(int32 Index) const
    {
        static const FSlateRoundedBoxBrush Normal(FLinearColor(FColor(9,35,50,240)),6.f,Muted.CopyWithNewOpacity(.55f),1.f);
        static const FSlateRoundedBoxBrush Active(FLinearColor(FColor(247,171,36)),6.f,Gold,2.f);
        static const FSlateRoundedBoxBrush Hovered(FLinearColor(FColor(12,71,82)),6.f,Cyan,3.f);
        static const FSlateRoundedBoxBrush Invalid(Panel,6.f,Alert,2.f);
        if (Bindings->TargetIndex() == Index) return Bindings->CanDropHere() ? &Hovered : &Invalid;
        const auto& Selected = Bindings->Selected();
        if (Selected == Bindings->Get(Index) && State(Selected) == EBindingState::Ready)
            return &Active;
        return Cells[Index] && Cells[Index]->IsHovered() ? &Hovered : &Normal;
    }

    void SHotbar::ReloadDesigns()
    {
        const auto Entries = Building::FBlueprintLibrary().List();
        Bindings->ReloadDesigns(Entries);
    }

    EBindingState SHotbar::State(const FBinding& Choice) const
    {
        return Bindings->State(Choice, Pack->Layout());
    }

    bool SHotbar::BindChoice(const FBinding& Choice)
    {
        return Bindings->BindTarget(Choice, Pack->Layout());
    }

    void SHotbar::Refresh(EEntry Active, FGHPartSpec Spec)
    {
        if (!Bindings->Selected().IsAssembly()) Bindings->Select(FBinding{Active,Spec});
        const auto& Layout = Pack->Layout();
        Bindings->Initialize(Layout);
        const bool bNowEnglish = Building::BuildText::English();
        const int32 Snapshot = LayoutVersion(Layout);
        if (Version == Snapshot && bEnglish == bNowEnglish && CachedRevision == Bindings->Revision()) return;
        TRACE_CPUPROFILER_EVENT_SCOPE(GHUI_Hotbar);
        bEnglish = bNowEnglish;
        CachedRevision = Bindings->Revision();
        Version = Snapshot;
        for (int32 I = 0; I < FHotbar::Count; ++I)
        {
            const auto Choice = Bindings->Get(I);
            if (Choice.IsAssembly())
            {
                const bool bValid = State(Choice) == EBindingState::Ready;
                Icons[I]->SetContent(
                    SNew(SBox).WidthOverride(63).HeightOverride(44)
                    [
                        SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",10))
                        .ColorAndOpacity(bValid ? Cyan : Muted).Text(bValid ? Bindings->Describe(I) : INVTEXT("已失效"))
                        .AutoWrapText(true).Justification(ETextJustify::Center)
                        .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                    ]);
                Icons[I]->SetRenderOpacity(bValid ? 1.f : .5f);
            }
            else if (Choice.Item == EEntry::Empty) Icons[I]->SetContent(SNullWidget::NullWidget);
            else
            {
                if (Choice.IsStock())
                {
                    Icons[I]->SetContent(
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[Building::BuildIcons::Material(Choice.Spec.Material,32)]
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SBox).WidthOverride(63).HeightOverride(19)
                            [
                                SNew(SScaleBox).StretchDirection(EStretchDirection::DownOnly)
                                [
                                    SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",10))
                                    .ColorAndOpacity(Light)
                                    .Text(Choice.Name())
                                ]
                            ]
                        ]);
                }
                else Icons[I]->SetContent(Pack->Art(Choice.Item,51));
                Icons[I]->SetRenderOpacity(State(Choice) == EBindingState::Ready ? 1.f : .32f);
            }
        }
    }

    bool SHotbar::PointAt(FVector2D Point, const FBinding& Choice)
    {
        if (!Contains(Point))
        {
            Bindings->ClearTarget();
            return false;
        }
        int32 Target = INDEX_NONE;
        for (int32 I = 0; I < FHotbar::Count; ++I)
        {
            // 按钮与格间空隙只拦截松手，隐藏的旧格位不能接收绑定。
            if (!UI::VisibleAt(Cells[I],Point,this)) continue;
            Target = I;
            break;
        }
        const bool bSource = Choice.IsStock() || Choice.IsAssembly() || Pack->CanBind(Choice.Item);
        Bindings->PointAt(Target, bSource ? Choice : FBinding{}, Pack->Layout());
        return true;
    }
}
