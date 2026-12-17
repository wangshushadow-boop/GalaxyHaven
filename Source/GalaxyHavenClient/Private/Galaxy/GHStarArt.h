#pragma once

#include "Galaxy/GHGalaxyGameState.h"
#include "Engine/Texture2D.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"

namespace GH::StarArt
{
    FLinearColor Tint(const FGHChartPlanet& Planet);
    FVector2f RoutePoint(FVector2f A, FVector2f B, bool bDirect, float T);

    // 持有瞬态纹理，避免 Slate 仍在使用时被回收。
    struct FSprite
    {
        TStrongObjectPtr<UTexture2D> Texture;
        FSlateBrush Brush;

        void SetPixels(int32 Width, const TArray<FColor>& Pixels);
        void MakePlanet(const FGHChartPlanet& Planet);
        void MakeSky(const FGHGalaxyChart& Chart, FSprite& Background);
    };
}
