#pragma once

#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

class UTexture2D;

namespace GH::UI
{
    UTexture2D* MakeTexture(FIntPoint Size, TConstArrayView<FColor> Pixels);

    inline TArray<FVector2f> RingPoints(FVector2f Center, float Radius, int32 Sides)
    {
        TArray<FVector2f> Points;
        Points.Reserve(Sides + 1);
        for (int32 I = 0; I <= Sides; ++I)
        {
            float Sin, Cos;
            FMath::SinCos(&Sin, &Cos, UE_TWO_PI * I / Sides);
            Points.Add(Center + FVector2f(Cos, Sin) * Radius);
        }
        return Points;
    }

    inline void DrawTriangles(FSlateWindowElementList& Out, int32 Layer,
        const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices)
    {
        if (Indices.IsEmpty()) return;
        const auto* White = FCoreStyle::Get().GetBrush("WhiteBrush");
        FSlateDrawElement::MakeCustomVerts(Out, Layer, White->GetRenderingResource(), Vertices, Indices, nullptr, 0, 0);
    }
}
