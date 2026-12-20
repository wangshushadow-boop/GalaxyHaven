#pragma once

#include "Inventory/GHFieldPack.h"
#include "Inventory/GHHandSlots.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"
#include "Styling/CoreStyle.h"

namespace GH::Pack
{
    // 背包和详情共用同一组矢量图，在 64 格画布上按面着色。
    class SItemArt : public SLeafWidget
    {
    public:
        SLATE_BEGIN_ARGS(SItemArt) {}
        SLATE_END_ARGS()
        void Construct(const FArguments&, TAttribute<EEntry> InEntry, float InSize)
        {
            Entry = InEntry;
            Size = InSize;
            SetVisibility(EVisibility::HitTestInvisible);
        }

        virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(Size, Size); }
        virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geo, const FSlateRect&, FSlateWindowElementList& Out,
            int32 Layer, const FWidgetStyle& Style, bool) const override
        {
            const EEntry Item = Entry.Get();
            const float Scale = Size / 64.f;
            const float Opacity = Style.GetColorAndOpacityTint().A;
            TArray<FSlateVertex> Verts;
            TArray<SlateIndex> Indices;
            const auto Face = [&](FColor C, std::initializer_list<FVector2f> P)
            {
                C.A = FMath::RoundToInt(C.A * Opacity);
                const int32 First = Verts.Num();
                for (const auto Point : P)
                    Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(
                        Geo.GetAccumulatedRenderTransform(), Point * Scale, FVector2f(.5f,.5f), C));
                for (int32 I = First + 2; I < Verts.Num(); ++I)
                {
                    Indices.Add(First);
                    Indices.Add(I-1);
                    Indices.Add(I);
                }
            };
            const auto Stroke = [&](FColor C, TArray<FVector2f> P, float Width = 3.f)
            {
                for (auto& V : P) V *= Scale;
                FSlateDrawElement::MakeLines(Out,Layer+1,Geo.ToPaintGeometry(),MoveTemp(P),
                    ESlateDrawEffect::None,FLinearColor(C).CopyWithNewOpacity(Opacity),true,Width * Scale);
            };
            const FColor Snow(223,248,255), Aqua(93,227,217), Blue(72,142,173), Dark(29,69,97);
            const FColor Warm(255,195,94), Red(251,118,94);
            const auto Slab = [&](float X, float Y, float R, float H)
            {
                const float D = R * .44f;
                Face(Blue,{{X-R,Y},{X,Y+D},{X,Y+D+H},{X-R,Y+H}});
                Face(Dark,{{X,Y+D},{X+R,Y},{X+R,Y+H},{X,Y+D+H}});
                Face(Snow,{{X-R,Y},{X,Y-D},{X+R,Y},{X,Y+D}});
                Stroke(Aqua,{{X-R,Y+H},{X,Y+D+H},{X+R,Y+H}},2);
            };
            switch (HandItem(Item) == EGHHeldItem::Sword ? EEntry::Sword : Item)
            {
            case EEntry::Chest:
                Face(FColor(150,82,45),{{5,19},{58,19},{58,53},{5,53}});
                Face(FColor(213,139,69),{{5,19},{11,12},{52,12},{58,19},{58,30},{5,30}});
                for (float X : {14.f,49.f}) Stroke(Dark,{{X,14},{X,53}},6);
                Stroke(Dark,{{5,31},{58,31}},3);
                Stroke(Warm,{{32,26},{32,38}},9);
                break;
            case EEntry::Wood:
                for (FVector2f V : {FVector2f(14,42),FVector2f(32,49),FVector2f(23,31)})
                {
                    const float X=V.X, Y=V.Y;
                    Face(FColor(158,82,45),{{X-8,Y-6},{X+14,Y-21},{X+27,Y-13},{X+26,Y-6},{X+7,Y+7}});
                    Face(FColor(222,148,72),{{X-8,Y-6},{X+12,Y-21},{X+21,Y-21},{X+5,Y-4}});
                    Face(FColor(255,210,133),{{X-9,Y-4},{X-4,Y-9},{X+6,Y-7},{X+9,Y+2},{X+4,Y+9},{X-5,Y+8},{X-9,Y+2}});
                    Stroke(FColor(159,89,48),{{X-4,Y},{X-1,Y-4},{X+4,Y-2},{X+3,Y+4},{X-3,Y+4},{X-4,Y}},2);
                }
                break;
            case EEntry::Soil:
                Face(FColor(125,77,56),{{7,30},{34,22},{56,30},{54,45},{31,58},{8,46}});
                Face(FColor(180,107,62),{{7,30},{31,40},{31,58},{8,46}});
                Face(FColor(157,187,82),{{4,24},{32,10},{60,23},{31,39}});
                Face(FColor(100,142,76),{{4,24},{31,39},{31,44},{5,31}});
                Face(FColor(68,112,71),{{31,39},{60,23},{58,31},{31,44}});
                Stroke(FColor(220,241,141),{{20,24},{27,27},{37,22}},3);
                break;
            case EEntry::Stone:
            case EEntry::Iron:
            case EEntry::Copper:
            {
                const bool bCopper = Item == EEntry::Copper;
                const FColor Hi = bCopper ? FColor(255,186,109) : Item == EEntry::Iron ? Snow : FColor(199,207,211);
                const FColor Mid = bCopper ? FColor(194,98,52) : Item == EEntry::Iron ? FColor(97,151,193) : FColor(134,148,159);
                const FColor Lo = bCopper ? FColor(111,53,44) : FColor(74,88,111);
                Face(Lo,{{4,40},{15,19},{42,13},{60,39},{43,53},{20,55}});
                Face(Mid,{{4,40},{15,19},{27,28},{20,55}});
                Face(Hi,{{15,19},{33,9},{45,15},{37,26},{27,28}});
                Face(Mid,{{37,26},{45,15},{59,37},{42,42}});
                if (Item != EEntry::Stone)
                {
                    Face(Hi,{{23,45},{27,28},{33,23},{37,34},{32,43}});
                    Face(Hi,{{39,38},{46,26},{51,34},{47,39}});
                    Stroke(Snow,{{13,22},{20,27},{14,35}},2);
                }
                break;
            }
            case EEntry::Plank:
                for (float Y : {34.f,25.f,16.f})
                {
                    Face(FColor(132,73,43),{{5,Y+17},{44,Y-2},{59,Y+4},{59,Y+10},{21,Y+28},{5,Y+23}});
                    Face(Warm,{{5,Y+17},{44,Y-2},{59,Y+4},{21,Y+22}});
                    Stroke(FColor(190,112,61),{{18,Y+17},{42,Y+5}},2);
                }
                break;
            case EEntry::Metal:
                Face(Blue,{{5,38},{13,23},{48,10},{57,17},{61,30},{21,52}});
                Face(Snow,{{13,23},{48,10},{57,17},{23,34}});
                Face(Dark,{{23,34},{57,17},{61,30},{21,52}});
                Stroke(Aqua,{{23,34},{57,17}},3);
                break;
            case EEntry::Brick:
                Face(FColor(130,56,41),{{6,28},{25,38},{25,54},{6,44}});
                Face(FColor(206,91,53),{{25,38},{58,20},{58,36},{25,54}});
                Face(FColor(247,145,102),{{6,28},{39,10},{58,20},{25,38}});
                Stroke(FColor(154,69,49),{{24,25},{35,19}},4);
                break;
            case EEntry::SurveyPack:
                Face(Warm,{{4,28},{60,28},{60,48},{4,48}});
                Face(Blue,{{13,17},{22,8},{42,8},{51,17},{51,55},{13,55}});
                Face(Dark,{{17,33},{47,33},{47,51},{17,51}});
                Stroke(Aqua,{{13,23},{32,28},{51,23}},4);
                Stroke(Warm,{{26,42},{38,42}},3);
                Stroke(Warm,{{32,36},{32,48}},3);
                break;
            case EEntry::Foundation:
                Slab(32,26,28,17);
                Stroke(Blue,{{18,20},{46,32}},2);
                Stroke(Blue,{{18,32},{46,20}},2);
                break;
            case EEntry::Wall:
                Face(Blue,{{9,17},{17,21},{17,58},{9,53}});
                Face(Snow,{{17,21},{55,7},{55,43},{17,58}});
                Face(Aqua,{{9,17},{46,4},{55,7},{17,21}});
                Stroke(Blue,{{28,18},{28,53}});
                Stroke(Blue,{{43,12},{43,47}});
                break;
            case EEntry::Post:
                Slab(32,44,16,6);
                Slab(32,17,11,29);
                Slab(32,12,16,6);
                break;
            case EEntry::Beam:
                Face(Blue,{{5,32},{17,37},{17,55},{5,49}});
                Face(Snow,{{5,32},{47,10},{59,16},{17,37}});
                Face(Dark,{{17,37},{59,16},{59,33},{17,55}});
                Stroke(Aqua,{{17,45},{59,24}},4);
                break;
            case EEntry::Deck:
            case EEntry::StairDeck:
                Slab(32,29,29,8);
                if (Item == EEntry::StairDeck)
                {
                    Face(Dark,{{15,29},{32,21},{49,29},{32,37}});
                    Stroke(Warm,{{15,29},{32,21},{49,29}},3);
                }
                else
                {
                    Stroke(Blue,{{13,25},{42,37}},2);
                    Stroke(Blue,{{23,21},{52,33}},2);
                }
                break;
            case EEntry::Stairs:
                for (int32 I = 3; I >= 0; --I)
                {
                    const float X = 6 + 11.f*I, Y = 43 - 10.f*I;
                    Face(Blue,{{X,Y},{X+12,Y},{X+12,55},{X,55}});
                    Face(Snow,{{X,Y},{X+7,Y-5},{X+19,Y-5},{X+12,Y}});
                    Stroke(Warm,{{X,Y},{X+12,Y}},2);
                }
                break;
            case EEntry::Fence:
                Face(Dark,{{6,18},{58,18},{58,51},{6,51}});
                for (float X : {9.f,24.f,40.f,55.f}) Stroke(Blue,{{X,16},{X,53}},7);
                Stroke(Warm,{{5,15},{59,15}},5);
                Stroke(Snow,{{8,26},{56,26}},4);
                break;
            case EEntry::Decor:
                Slab(32,43,22,7);
                Slab(32,26,18,16);
                Stroke(Aqua,{{19,36},{26,39}},4);
                Stroke(Warm,{{22,18},{32,22},{42,18}},4);
                break;
            case EEntry::Roof:
                Slab(32,35,27,6);
                Face(Blue,{{5,35},{26,10},{33,47}});
                Face(Aqua,{{26,10},{59,35},{33,47}});
                Stroke(Snow,{{5,35},{26,10},{59,35}},3);
                break;
            case EEntry::Block:
                Slab(32,21,24,24);
                break;
            case EEntry::Grid:
                for (int K = 10; K <= 55; K += 15)
                {
                    Stroke(Aqua,{{10,float(K)},{55,float(K)}});
                    Stroke(Snow,{{float(K),10},{float(K),55}});
                }
                break;
            case EEntry::Cut:
                Stroke(Warm,{{13,55},{13,25},{18,15},{27,10},{37,10},{46,15},{51,25},{51,55}},6);
                Stroke(Snow,{{5,55},{22,55}}); Stroke(Snow,{{42,55},{59,55}});
                break;
            case EEntry::Patch:
                Stroke(Aqua,{{12,10},{52,10},{52,54},{12,54},{12,10}},4);
                Stroke(Snow,{{32,20},{32,44}},6); Stroke(Snow,{{20,32},{44,32}},6);
                break;
            case EEntry::Blast:
                Stroke(Red,{{8,19},{23,23},{30,5},{39,23},{56,17},{48,34},{58,48},{39,46},{31,60},
                    {22,46},{6,49},{15,33},{8,19}},4);
                Stroke(Warm,{{23,33},{41,33}},5);
                break;
            case EEntry::Dismantle:
                Stroke(Warm,{{14,54},{40,19}},8);
                Stroke(Red,{{23,9},{53,31}},13);
                break;
            case EEntry::Winch:
                Stroke(Snow,{{9,15},{55,15},{55,29},{9,29},{9,15}},4);
                Stroke(Aqua,{{32,29},{32,39},{40,42},{42,49},{37,55},{28,55},{23,48}},5);
                for (int K = 16; K <= 49; K += 8) Stroke(Blue,{{float(K),12},{float(K),32}},3);
                break;
            case EEntry::Dig:
                Stroke(Dark,{{11,55},{42,15}},10);
                Stroke(Dark,{{9,11},{25,8},{41,15},{51,26},{56,44}},9);
                Stroke(Warm,{{11,55},{42,15}},7);
                Stroke(Snow,{{9,11},{25,8},{41,15},{51,26},{56,44}},6);
                break;
            case EEntry::Fill:
                Stroke(Warm,{{19,44},{45,17}},5);
                Stroke(Aqua,{{43,21},{39,12},{47,5},{56,14},{49,22},{43,21}},4);
                Face(Snow,{{9,36},{18,29},{35,46},{27,54},{7,57}});
                Face(Blue,{{7,57},{25,38},{35,46},{27,54}});
                break;
            case EEntry::Tunnel:
                Face(Aqua,{{9,15},{35,15},{39,23},{34,35},{9,35}});
                Face(Blue,{{9,27},{37,27},{34,35},{9,35}});
                Face(Snow,{{38,18},{60,25},{38,32}});
                Stroke(Dark,{{45,19},{42,32}},3);
                Stroke(Warm,{{20,36},{16,52},{29,52}},7);
                break;
            case EEntry::Sword:
                Stroke(Warm,{{9,55},{24,40}},6);
                Face(Item == EEntry::Sword ? Snow : Aqua,{{18,38},{47,9},{58,6},{55,17},{26,46}});
                Face(Blue,{{22,42},{58,6},{55,17},{26,46}});
                Stroke(Warm,{{12,31},{32,51}},5);
                Stroke(Aqua,{{20,41},{24,45}},5);
                break;
            case EEntry::Bow:
                Stroke(Snow,{{8,14},{20,45},{50,56}},2);
                Stroke(Warm,{{8,14},{26,13},{39,21},{49,36},{50,56}},5);
                Stroke(Aqua,{{13,51},{52,12}},3);
                Face(Snow,{{43,12},{56,8},{52,21}});
                break;
            case EEntry::Rifle:
                Stroke(Aqua,{{7,30},{59,30}},4);
                Face(Snow,{{12,23},{43,23},{39,35},{14,35}});
                Stroke(Blue,{{17,34},{13,45}},6);
                Stroke(Snow,{{30,34},{32,44}},8);
                Stroke(Snow,{{16,17},{35,17}},6);
                Stroke(Aqua,{{40,37},{52,37}},3);
                break;
            case EEntry::Pistol:
            case EEntry::LongPistol:
            {
                const float Tip = Item==EEntry::LongPistol ? 59.f : 48.f;
                Face(Snow,{{10,14},{Tip,14},{Tip,27},{10,27}});
                Stroke(Blue,{{20,27},{14,51}},12);
                Stroke(Item==EEntry::LongPistol ? FColor(232,81,54) : Aqua,{{12,22},{Tip-2,22}},5);
                Stroke(Snow,{{24,34},{34,34},{35,27}},3);
                if (Item==EEntry::LongPistol) Stroke(Warm,{{39,31},{55,31}},6);
                break;
            }
            case EEntry::Gun:
                Face(Snow,{{7,18},{46,18},{46,32},{7,32}});
                Face(Blue,{{5,29},{37,29},{36,38},{5,38}});
                Face(Warm,{{45,21},{58,21},{58,30},{45,30}});
                Stroke(Snow,{{19,36},{14,55}},10);
                Stroke(Aqua,{{10,12},{26,12}},5);
                break;
            default: break;
            case EEntry::Empty:
                Stroke(Snow,{{13,27},{13,37},{21,49},{25,56},{43,56},{47,49},{52,38},{52,20}},5);
                Stroke(Snow,{{13,27},{24,36},{24,14}},5);
                Stroke(Snow,{{33,29},{33,8}},5);
                Stroke(Snow,{{43,29},{43,11}},5);
                Stroke(Aqua,{{26,45},{42,45}},4);
                break;
            }
            if (!Verts.IsEmpty())
            {
                const auto& White = *FCoreStyle::Get().GetBrush("WhiteBrush");
                const auto Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(White,FVector2f(Size,Size),1.f);
                FSlateDrawElement::MakeCustomVerts(Out,Layer,Handle,Verts,Indices,nullptr,0,0);
            }
            return Layer+1;
        }

    private:
        TAttribute<EEntry> Entry;
        float Size = 0;
    };
}
