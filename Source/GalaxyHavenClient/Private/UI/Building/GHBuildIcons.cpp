#include "UI/Building/GHBuildIcons.h"
#include "Building/GHBlueprintTypes.h"
#include "Inventory/GHStock.h"
#include "UI/Inventory/SGHItemArt.h"
#include "Engine/Texture2D.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"

namespace GH::Building::BuildIcons
{
    namespace
    {
        // 斜上方正交投影，第三个分量越大越靠近相机。
        FVector Project(FVector P)
        {
            const double Front = .6*P.X - .8*P.Y;
            return {.8*P.X + .6*P.Y, .5*Front - .8660254*P.Z, .8660254*Front + .5*P.Z};
        }

        struct FThumbnail
        {
            FIntPoint Size;
            TArray<FColor> Pixels;
            TArray<float> Depth;

            // 每个可见面是平行四边形。逐像素判断遮挡，长梁穿过框架时也能正确显示前后关系。
            void Face(FVector Origin, FVector U, FVector V, FLinearColor Tint)
            {
                const double Det = U.X*V.Y - V.X*U.Y;
                if (FMath::Abs(Det) < 1.e-6) return;
                const int32 X0 = FMath::Max(0,FMath::FloorToInt(Origin.X + FMath::Min(0.,U.X) + FMath::Min(0.,V.X)));
                const int32 Y0 = FMath::Max(0,FMath::FloorToInt(Origin.Y + FMath::Min(0.,U.Y) + FMath::Min(0.,V.Y)));
                const int32 X1 = FMath::Min(Size.X,FMath::CeilToInt(Origin.X + FMath::Max(0.,U.X) + FMath::Max(0.,V.X)));
                const int32 Y1 = FMath::Min(Size.Y,FMath::CeilToInt(Origin.Y + FMath::Max(0.,U.Y) + FMath::Max(0.,V.Y)));
                const double RimU = FMath::Min(.12,V.Size2D()/FMath::Abs(Det));
                const double RimV = FMath::Min(.12,U.Size2D()/FMath::Abs(Det));
                const FColor Fill = Tint.ToFColorSRGB();
                const FColor Edge = (Tint*.42f).CopyWithNewOpacity(1.f).ToFColorSRGB();
                for (int32 Y = Y0; Y < Y1; ++Y)
                    for (int32 X = X0; X < X1; ++X)
                    {
                        const double DX = X+.5-Origin.X, DY = Y+.5-Origin.Y;
                        const double A = (DX*V.Y-DY*V.X)/Det;
                        const double B = (DY*U.X-DX*U.Y)/Det;
                        if (A < 0 || A > 1 || B < 0 || B > 1) continue;
                        const int32 I = Y*Size.X+X;
                        const float Z = float(Origin.Z + U.Z*A + V.Z*B);
                        if (Z <= Depth[I]) continue;
                        Depth[I] = Z;
                        Pixels[I] = A < RimU || B < RimV ? Edge : Fill;
                    }
            }

            template<class F>
            void Render(FVector2f Display, F Visit)
            {
                Size = FIntPoint(FMath::Clamp(FMath::CeilToInt(Display.X*2),8,256),
                    FMath::Clamp(FMath::CeilToInt(Display.Y*2),8,256));
                Pixels.SetNumZeroed(Size.X*Size.Y);
                Depth.Init(-MAX_flt,Pixels.Num());
                FBox Bounds(ForceInit);
                double Scale = 0.;
                FVector Offset = FVector::ZeroVector;
                const auto Box = [&](const FTransform& Pose, FVector Half, FColor Color, bool bPainted)
                {
                    const FVector Center = Project(Pose.GetLocation());
                    const FVector Axis[] = {Pose.GetUnitAxis(EAxis::X),Pose.GetUnitAxis(EAxis::Y),Pose.GetUnitAxis(EAxis::Z)};
                    FVector Ext[3];
                    for (int32 I = 0; I < 3; ++I)
                        Ext[I] = Project(Axis[I])*Half[I];
                    if (Scale == 0.)
                    {
                        const FVector Radius = Ext[0].GetAbs()+Ext[1].GetAbs()+Ext[2].GetAbs();
                        Bounds += Center-Radius;
                        Bounds += Center+Radius;
                        return;
                    }
                    const auto Base = FLinearColor::FromSRGBColor(Color).Desaturate(bPainted ? .6f : 0.f);
                    for (int32 I = 0; I < 3; ++I)
                    {
                        const double Sign = Ext[I].Z >= 0. ? 1. : -1.;
                        const FVector N = Axis[I]*Sign, U = Ext[(I+1)%3], V = Ext[(I+2)%3];
                        const float Light = FMath::Max(.22f,float(.78 + 1.12*N.Z - .34*N.X - .23*N.Y));
                        Face(Offset+(Center+Sign*Ext[I]-U-V)*Scale, U*(2.*Scale), V*(2.*Scale),
                            (Base*Light).CopyWithNewOpacity(1.f));
                    }
                };
                // 两次遍历共用方材位姿，工作内存只取决于图标分辨率。
                Visit(Box);
                if (!Bounds.IsValid) return;
                const FVector Span = Bounds.GetSize();
                Scale = FMath::Min((Size.X-4.)/FMath::Max(1.,Span.X),(Size.Y-4.)/FMath::Max(1.,Span.Y));
                Offset = FVector(Size.X*.5,Size.Y*.5,0.) - Bounds.GetCenter()*Scale;
                Visit(Box);
            }
        };

        class SBuildImage final : public SImage
        {
        public:
            SLATE_BEGIN_ARGS(SBuildImage) {}
            SLATE_END_ARGS()
            void Construct(const FArguments&, FVector2f Display, UTexture2D* Image)
            {
                Texture.Reset(Image);
                IconBrush.SetResourceObject(Image);
                IconBrush.ImageSize = Display;
                IconBrush.DrawAs = ESlateBrushDrawType::Image;
                SImage::Construct(SImage::FArguments().Image(&IconBrush));
                SetVisibility(EVisibility::HitTestInvisible);
            }

        private:
            TStrongObjectPtr<UTexture2D> Texture;
            FSlateBrush IconBrush;
        };

        TSharedRef<SWidget> MakeImage(FVector2f Display, const FThumbnail& Icon, TSharedPtr<SWidget>* Hover = nullptr)
        {
            auto* Texture = UTexture2D::CreateTransient(Icon.Size.X,Icon.Size.Y,PF_B8G8R8A8,NAME_None,
                TConstArrayView64<uint8>(reinterpret_cast<const uint8*>(Icon.Pixels.GetData()),Icon.Pixels.Num()*sizeof(FColor)));
            Texture->NeverStream = true;
            Texture->UpdateResource();
            if (Hover)
            {
                const float Scale = FMath::Min(86.f/Display.X,76.f/Display.Y);
                *Hover = SNew(SBox).WidthOverride(86).HeightOverride(76).HAlign(HAlign_Center).VAlign(VAlign_Center)
                    [SNew(SBuildImage,Display*Scale,Texture)];
            }
            return SNew(SBuildImage,Display,Texture);
        }
    }

    TSharedRef<SWidget> Design(const FBlueprintDesign& Blueprint, float Width, float Height, TSharedPtr<SWidget>* Hover)
    {
        static const FColor Palette[] = {
            FColor(185,111,59),FColor(157,161,169),FColor(97,122,146),FColor(190,104,70),FColor(209,168,112),
            FColor(138,157,169),FColor(164,78,57),FColor(128,216,232),FColor(122,139,190)};
        static_assert(UE_ARRAY_COUNT(Palette) == Stock::MaterialCount);
        const FVector2f Display(Width,Height);
        FThumbnail Icon;
        Icon.Render(Display,[&](auto Box)
        {
            for (const FPiece& Part : Blueprint.Parts)
                if (Stock::ValidMaterial(Part.Spec.Material))
                    Box(Part.Pose(),Part.Extent(),Palette[Part.Spec.Material-1],Part.Spec.Finish != 0);
        });
        return MakeImage(Display,Icon,Hover);
    }

    TSharedRef<SWidget> Material(int32 Index, float Size)
    {
        using Pack::EEntry;
        static constexpr EEntry Items[] = { EEntry::Wood,EEntry::Stone,EEntry::Iron,EEntry::Copper,
            EEntry::Plank,EEntry::Metal,EEntry::Brick };
        if (Index >= 1 && Index <= int32(UE_ARRAY_COUNT(Items)))
            return SNew(Pack::SItemArt,TAttribute<EEntry>(Items[Index-1]),Size);

        // 背包中没有独立的玻璃和合金原料图标。
        const FVector2f Display(Size,Size);
        FThumbnail Icon;
        Icon.Render(Display,[Index](auto Box)
        {
            if (Index == 8)
                for (int32 I = 0; I < 3; ++I)
                    Box(FTransform(FVector(I*8,0,0)),FVector(2,14,13),FColor(125,221,245),false);
            else
            {
                for (int32 I = 0; I < 2; ++I)
                    Box(FTransform(FVector(0,0,I*11)),FVector(9,17,5),FColor(134,146,212),false);
                Box(FTransform(FVector(0,0,16)),FVector(3,12,.5),FColor(69,229,245),false);
            }
        });
        return MakeImage(Display,Icon);
    }
}
