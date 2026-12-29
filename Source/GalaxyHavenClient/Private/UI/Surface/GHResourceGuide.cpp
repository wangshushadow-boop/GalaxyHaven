#include "UI/Surface/SGHPlanetView.h"
#include "Components/CapsuleComponent.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetFrame.h"
#include "Planet/GHPlanetCharacter.h"

namespace
{
    // 从当前位置投影到初始路线，偏离时先回到路上，沿路时向前看几米。
    // 路线包含洞内的高差，只在计算相对镜头的转角时投影到脚下切平面。
    FString RouteHint(TConstArrayView<FVector> Points, FVector Feet, FVector Forward, bool bEnglish)
    {
        constexpr double LookAheadM = 3.;
        FVector Nearest = Points.Last();
        int32 Next = Points.Num();
        double Distance = FVector::Dist(Feet, Nearest);
        double Remaining = 0., Tail = 0.;
        for (int32 I = Points.Num() - 1; I > 0; --I)
        {
            const FVector Point = FMath::ClosestPointOnSegment(Feet, Points[I-1], Points[I]);
            const double Gap = FVector::Dist(Feet, Point);
            if (Gap < Distance)
            {
                Nearest = Point;
                Distance = Gap;
                Next = I;
                Remaining = Tail + FVector::Dist(Point, Points[I]);
            }
            Tail += FVector::Dist(Points[I-1], Points[I]);
        }
        if (Distance + Remaining < 2.) return bEnglish ? TEXT("Arrived") : TEXT("已抵达");

        FVector Target = Nearest;
        for (double Ahead = LookAheadM - Distance; Ahead > 0. && Next < Points.Num(); ++Next)
        {
            const FVector Step = Points[Next] - Target;
            Target += Step.GetClampedToMaxSize(Ahead);
            Ahead -= Step.Size();
        }
        const FVector Right = Feet.GetSafeNormal().Cross(Forward);
        const FVector Delta = Target - Feet;
        const double Angle = FMath::RadiansToDegrees(FMath::Atan2(Delta.Dot(Right), Delta.Dot(Forward)));
        const TCHAR* Turn = Angle < 0. ? (bEnglish ? TEXT("Left") : TEXT("左转")) : (bEnglish ? TEXT("Right") : TEXT("右转"));
        const FString Direction = FMath::Abs(Angle) < 8.
            ? FString(bEnglish ? TEXT("Ahead") : TEXT("前方"))
            : FString::Printf(TEXT("%s %.0f°"), Turn, FMath::Abs(Angle));
        return FString::Printf(TEXT("%s    ≈%.0f m"), *Direction, Distance + Remaining);
    }
}

FText SGHPlanetView::ResourceGuide() const
{
    if (!Camera.OnSurface() || !Walker.IsValid() || !Terrain || Terrain->Routes().IsEmpty() ||
        Modes.PanelOpen() || Modes.Building() || BlueprintControlsInput() || !Preferences->On(GH::Options::EId::Quest))
        return FText::GetEmpty();

    const bool bEnglish = Preferences->English();
    const FVector Feet = GH::Planet::FrameFor(Walker->GetWorld()).ToLocal(Walker->GetActorLocation() -
        Walker->GetActorUpVector() * Walker->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
    FString Guide;
    for (const auto& Route : Terrain->Routes())
    {
        if (!Guide.IsEmpty()) Guide += TEXT("\n");
        const bool bWood = Route.Kind == GH::Planet::EResourceRoute::Wood;
        Guide += bWood ? (bEnglish ? TEXT("Grove    ") : TEXT("河岸林    ")) : (bEnglish ? TEXT("Copper    ") : TEXT("铜矿洞    "));
        Guide += RouteHint(Route.PointsM, Feet, Camera.Forward(), bEnglish);
        if (bWood)
        {
            int32 Trees = 0;
            for (int32 Id : Route.TreeIds) if (!Terrain->TreeRemoved(Id)) ++Trees;
            Guide += bEnglish ? FString::Printf(TEXT("    Trees left %d"), Trees) : FString::Printf(TEXT("    余 %d 棵"), Trees);
        }
    }
    return FText::FromString(Guide);
}
