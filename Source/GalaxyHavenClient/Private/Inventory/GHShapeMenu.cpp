#include "Inventory/SGHFieldPack.h"
#include "Building/GHBuildText.h"
#include "Inventory/SGHHotbar.h"
#include "Galaxy/GHChartStyle.h"
#include "Planet/SGHPlanetView.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Pack
{
    using namespace GH::ChartStyle;

    TSharedRef<SWidget> SFieldPack::ShapeButton(EEntry Item, int32 Index)
    {
        // 不抢走格子中心的拖动、拆堆和双击操作。
        return SNew(SBox).WidthOverride(43).HeightOverride(15)
        [
            SNew(SButton).ButtonStyle(Button()).IsFocusable(false).Tag(FName(*FString::Printf(TEXT("Shape%d"),Index)))
            .ContentPadding(FMargin(2,0)).ButtonColorAndOpacity(Panel).ForegroundColor(Cyan)
            .ToolTipText_Lambda([this,Item]
            {
                const auto Help = Building::BuildText::Label(TEXT("点击选择形状，再拖到场景或快捷格"),
                    TEXT("Choose a shape, then drag the material into the world or the hotbar"));
                if (!View->Hotbar) return Help;
                const auto Choice = View->Hotbar->Selection(Item);
                return Choice.Spec.Shape == EGHShape::None ? Help :
                    FText::Format(INVTEXT("{0}  ·  {1}\n{2}"),Choice.Name(),ModulePrice(Choice.Spec,1,&Layout()),Help);
            })
            .OnClicked_Lambda([this,Item,Index]
            {
                if (!View->Hotbar || !DragValid() || bChest || DismissSplit() || !Tiles[Index]) return FReply::Handled();
                const auto& Geo = Tiles[Index]->GetCachedGeometry();
                MenuAnchor = Geo.LocalToAbsolute(FVector2D(Geo.GetLocalSize().X,0.));
                SelectSlot(Index,Item);
                MenuItem = Item;
                MenuAmount = 1;
                ShowPopup(ShapeMenu(Item),MenuAnchor,true);
                return FReply::Handled();
            })
            [
                SNew(SScaleBox).StretchDirection(EStretchDirection::DownOnly)
                [
                    SNew(STextBlock).ColorAndOpacity(Cyan).Font(FCoreStyle::GetDefaultFontStyle("Bold",9))
                    .Text_Lambda([this,Item]
                    {
                        if (!View->Hotbar) return FText::GetEmpty();
                        const auto Spec = View->Hotbar->Selection(Item).Spec;
                        const auto* Def = Building::Module::Find(Spec.Shape);
                        if (Def && Spec.Material >= 8)
                            return FText::Format(INVTEXT("{0}{1}"), Building::BuildText::Material(Spec.Material), Building::BuildText::Shape(*Def));
                        return Def ? FText::Format(Spec.Finish ? INVTEXT("{0}*") : INVTEXT("{0}"), Building::BuildText::Shape(*Def))
                            : GH::Building::BuildText::Label(TEXT("形状"),TEXT("Shape"));
                    })
                ]
            ]
        ];
    }

    TSharedRef<SWidget> SFieldPack::ShapeMenu(EEntry Item)
    {
        using S = EGHShape;
        using namespace Building;
        const auto Current = View->Hotbar->Selection(Item);
        const auto List = SNew(SVerticalBox);
        auto Add = [this,Item,List,Current](FText Title, std::initializer_list<S> Shapes)
        {
            auto Grid = SNew(SUniformGridPanel).SlotPadding(FMargin(2));
            int32 I = 0;
            for (const S Shape : Shapes)
            {
                const auto* Def = Module::Find(Shape);
                if ((!Def && Shape != S::None) || (!Def && MaterialForEntry(Item) > 4)) continue;
                FGHPartSpec Spec;
                if (Def)
                {
                    Spec.Shape = Shape;
                    Spec.Material = Current.Spec.Material ? Current.Spec.Material : MaterialForEntry(Item);
                    Spec.Finish = Current.Spec.Finish;
                }
                const auto LabelText = Def ? Building::BuildText::Shape(*Def) : GH::Building::BuildText::Label(TEXT("单格积木"),TEXT("Block"));
                const FText Hint = Def ? FText::Format(INVTEXT("{0} × {1} × {2} cm   ·   {3}"),
                    Def->Size.X,Def->Size.Y,Def->Size.Z,ModulePrice(Spec,1,&Layout())) : GH::Building::BuildText::Label(TEXT("每格消耗 1 份"),TEXT("1 unit per block"));
                const bool bCurrent = Current.Spec.Shape == Shape;
                Grid->AddSlot(I%3,I/3)
                [
                    SNew(SButton).Tag(FName(*FString::Printf(TEXT("PartShape%d"),int32(Shape))))
                    .IsFocusable(false).ButtonStyle(Button()).ContentPadding(FMargin(6,5))
                    .ButtonColorAndOpacity(bCurrent ? Cyan : Ink).ToolTipText(Hint)
                    .OnClicked_Lambda([this,Item,Spec]
                    {
                        if (ValidMenu() && View->Hotbar->Choose(Item,Spec))
                            Message = FText::Format(GH::Building::BuildText::Label(TEXT("拖出 {0} 放置或绑定"),TEXT("Drag {0} into the world or hotbar")), View->Hotbar->Selection(Item).Name());
                        return ClosePopup();
                    })
                    [
                        SNew(STextBlock).ColorAndOpacity(bCurrent ? Ink : Light)
                        .Font(FCoreStyle::GetDefaultFontStyle("Bold",10)).Text(LabelText)
                    ]
                ];
                ++I;
            }
            if (!I) return;
            List->AddSlot().AutoHeight().Padding(3,6,0,2)
                [SNew(STextBlock).ColorAndOpacity(Gold).Font(FCoreStyle::GetDefaultFontStyle("Bold",10)).Text(Title)];
            List->AddSlot().AutoHeight()[Grid];
        };
        const auto Material = Current.Spec.Material ? Current.Spec.Material : MaterialForEntry(Item);
        List->AddSlot().AutoHeight().Padding(2,0,2,3)
        [
            SNew(STextBlock).ColorAndOpacity(Cyan).Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
            .Text(FText::Format(INVTEXT("{0}  ·  {1}"),BuildText::Material(Material),Current.Spec.Shape == S::None ?
                BuildText::Label(TEXT("单格积木"),TEXT("Block")) : ModulePrice(Current.Spec,1,&Layout())))
        ];
        if (Item == EEntry::Stone || Item == EEntry::Metal)
        {
            const uint8 Composite = Item == EEntry::Stone ? 8 : 9;
            const uint8 NextMaterial = Current.Spec.Material == Composite ? MaterialForEntry(Item) : Composite;
            List->AddSlot().AutoHeight().Padding(2,4)
            [
                SNew(SButton).Tag("Composite").ButtonStyle(Button()).TextStyle(Action()).IsFocusable(false)
                .Text(FText::Format(GH::Building::BuildText::Label(TEXT("切换为 {0}"),TEXT("Switch to {0}")),BuildText::Material(NextMaterial)))
                .ButtonColorAndOpacity(Panel).ForegroundColor(Cyan)
                .OnClicked_Lambda([this,Item,Current,NextMaterial]
                {
                    auto Spec = Current.Spec;
                    if (Spec.Shape == EGHShape::None) Spec.Shape = EGHShape::Tile1;
                    Spec.Material = NextMaterial;
                    if (ValidMenu() && View->Hotbar->Choose(Item,Spec))
                        ShowPopup(ShapeMenu(Item),MenuAnchor,true);
                    return FReply::Handled();
                })
            ];
        }
        Add(GH::Building::BuildText::Label(TEXT("板与积木"),TEXT("Plates and blocks")), {S::None,S::Cube,S::Tile1,S::Tile2,S::HalfPlate,S::Plate4,S::Triangle});
        Add(GH::Building::BuildText::Label(TEXT("墙与开口"),TEXT("Walls and openings")), {S::ShortWall,S::Wall2,S::Wall4,S::Parapet,S::Window,S::Rail});
        Add(GH::Building::BuildText::Label(TEXT("杆与支撑"),TEXT("Bars and supports")), {S::Rod1,S::Rod2,S::Rod4,S::Bar1,S::Bar2,S::Bar4,S::Brace});
        Add(GH::Building::BuildText::Label(TEXT("台阶与坡面"),TEXT("Steps and ramps")), {S::Step,S::Landing,S::Ramp,S::Ridge});
        Add(GH::Building::BuildText::Label(TEXT("弧面"),TEXT("Curves")), {S::ArcWall,S::ArcPlate,S::Cone,S::OuterWall,S::OuterPlate,S::OuterCone});
        if (Current.Spec.Shape != S::None)
            List->AddSlot().AutoHeight().Padding(2,8)
            [
                SNew(SButton).Tag("ChangeFinish").ButtonStyle(Button()).TextStyle(Action()).IsFocusable(false)
                .Text(Current.Spec.Finish ? GH::Building::BuildText::Label(TEXT("切换为原色"),TEXT("Natural finish")) : GH::Building::BuildText::Label(TEXT("切换为饰面"),TEXT("Polished finish")))
                .ButtonColorAndOpacity(Panel).ForegroundColor(Cyan)
                .OnClicked_Lambda([this,Item,Current]
                {
                    auto Spec = Current.Spec;
                    Spec.Finish ^= 1;
                    if (ValidMenu()) View->Hotbar->Choose(Item, Spec);
                    return ClosePopup();
                })
            ];
        return SNew(SBorder).BorderImage(Frame()).Padding(10)
        [
            SNew(SBox).WidthOverride(350).MaxDesiredHeight(490)
            [
                SNew(SScrollBox)
                + SScrollBox::Slot()[List]
            ]
        ];
    }
}
