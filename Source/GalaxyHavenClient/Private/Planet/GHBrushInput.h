#pragma once

#include "Interaction/GHSite.h"
#include "Planet/GHTerrainToolComponent.h"

class AGHPlanetCharacter;

namespace GH::Planet
{
    struct FBrushTarget : FGHTerrainRequest
    {
        FVector2D Pointer;
        FTerrainBrush Brush;
        bool bTerrain;
        uint8 Material;
        FDrillStroke Cut{};
        bool bIdleCut = false;
    };

    class FBrushInput
    {
    public:
        const FTerrainBrush& Settings(ETool Tool) const { return Brushes[uint8(Tool)]; }
        void Adjust(ETool Tool, int32 Step)
        {
            auto& Brush = Brushes[uint8(Tool)];
            Brush.HalfMeters = uint8(FMath::Clamp<int32>(Brush.HalfMeters + Step, FTerrainBrush::MinSteps, Brush.MaxSteps()));
        }
        const TOptional<FBrushTarget>& Target() const { return BrushHit; }
        bool Ready() const { return bCanBrush && BrushHit.IsSet(); }
        bool Held() const { return bDrillHeld; }
        bool Due() const { return bDrillHeld && FPlatformTime::Seconds() >= NextDrill; }
        void Press();
        void Release() { bDrillHeld = false; }
        void Clear() { BrushHit.Reset(); bCanBrush = false; }
        void Preview(AGHPlanetCharacter& Pawn, FVector Eye, FVector Aim, FVector2D Position,
            ETool Tool, FText& BrushHint);
        bool CanSubmit(const AGHPlanetCharacter& Pawn) const;
        void Submitted(const UWorld& World);
        FVector LastClick = FVector::ZeroVector;
        double ClickUntil = 0.;

    private:
        FTerrainBrush Brushes[2] = {ETool::Dig, ETool::Fill};
        GH::Interaction::ESiteResult Trace(const AGHPlanetCharacter& Pawn, FVector& Eye, FVector Aim,
            const FTerrainBrush& Settings, const FHomeTerrain& Terrain, FHitResult& Hit) const;
        TOptional<FBrushTarget> BrushHit;
        bool bCanBrush = false;
        bool bDrillHeld = false;
        uint32 DrillPress = 0;
        FDrillStroke SubmittedCut{};
        double NextDrill = 0.;
    };
}
