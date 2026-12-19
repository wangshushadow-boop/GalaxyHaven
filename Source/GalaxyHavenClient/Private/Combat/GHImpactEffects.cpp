#include "Combat/GHImpactRouter.h"
#include "Combat/GHHitProfile.h"
#include "Combat/GHBeast.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

void UGHImpactRouter::Blade(AGHPlanetCharacter& Pawn, const FGHActionView& View, float Phase, FVector Base, FVector Tip)
{
    if (View.Frame.Motion!=EGHMotion::Strike && View.Frame.Motion!=EGHMotion::Heavy)
    {
        // 没有候选目标的练剑动作走工具时间线，也只有破风和剑轨。
        auto& Source = Sources.FindOrAdd(&Pawn);
        if (Source.Life!=View.Life)
        {
            Source = {};
            Source.Life = View.Life;
        }
        const double Clock = GetWorld()->GetTimeSeconds();
        if (Phase<Source.PracticePhase || Clock-Source.PracticeAt>.25)
            Sound(EAudio::Slash,Pawn.GetActorLocation(),0,Pawn.IsLocallyControlled());
        Source.PracticePhase = Phase;
        Source.PracticeAt = Clock;
    }
    if (GH::Debug::Enabled()) TraceContact(Pawn,View,Base,Tip);
    const double Duration = .001*Value(EGHParam::TrailMs);
    if (Duration<=0) return;
    const double Now = GetWorld()->GetTimeSeconds();
    if (Blades.Num()>=64) Blades.RemoveAt(0,1,EAllowShrinking::No);
    Blades.Add(FBlade{&Pawn,View.Life,View.Frame.Instance,Now,Duration,Base,Tip});
}

void UGHImpactRouter::Draw(APlayerController& Player, const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const
{
    GH::Hit::FSample Sample(TEXT("Draw"));
    const auto* Debug = SelectedSample();
    if (!Debug && Cues.IsEmpty() && Blades.IsEmpty()) return;
    int32 W, H;
    Player.GetViewportSize(W,H);
    if (W<=0 || H<=0) return;
    const double Now = GetWorld()->GetTimeSeconds();
    FVector Eye;
    FRotator View;
    Player.GetPlayerViewPoint(Eye,View);
    const FVector Front = View.Vector();
    const float Range = Value(EGHParam::DrawRangeCm);
    const float Flash = Value(EGHParam::FlashScale)*ComfortScale();
    const auto Visible = [&](const FVector& Point, AActor* Target)
    {
        if ((Point-Eye).Dot(Front)<=0 || FVector::DistSquared(Eye,Point)>FMath::Square(Range)) return false;
        FCollisionQueryParams Test(SCENE_QUERY_STAT(HitEffect),true,Player.GetPawn());
        Test.AddIgnoredActor(Target);
        return !GetWorld()->LineTraceTestByChannel(Eye,Point,ECC_Visibility,Test);
    };
    const auto Project = [&](const FVector& Point, FVector2f& Pos)
    {
        FVector2D Pixel;
        if (!Player.ProjectWorldLocationToScreen(Point,Pixel)) return false;
        Pos = FVector2f(Pixel.X*Geo.GetLocalSize().X/W,Pixel.Y*Geo.GetLocalSize().Y/H);
        return true;
    };
    const auto Line = [&](FVector2f A, FVector2f B, FLinearColor Color, float Thickness)
    {
        FSlateDrawElement::MakeLines(Out,Layer,Geo.ToPaintGeometry(),TArray<FVector2f>{A,B},
            ESlateDrawEffect::None,Color,true,Thickness);
    };

    if (Debug && Debug->Pawn.IsValid() && Debug->Beast.IsValid() &&
        Debug->Pawn->Actions().Life()==Debug->Life && Debug->Beast->Encounter()==Debug->Encounter)
    {
        const auto Segment = [&](FVector A, FVector B, FLinearColor Color)
        {
            FVector2f P0,P1;
            if (Project(A,P0) && Project(B,P1)) Line(P0,P1,Color,1.8f);
        };
        if (Debug->Radius>0)
        {
            const auto& S = *Debug;
            Segment(S.Origin,S.Center,FLinearColor::Gray);
            for (int32 I=0; I<24; ++I)
            {
                const FVector A = S.Center+Debug->Up.Cross(S.Forward.IsNearlyZero() ?
                    Debug->Pawn->GetActorForwardVector() : S.Forward).RotateAngleAxis(I*15.,S.Up)*S.Radius;
                Segment(A,S.Center+(A-S.Center).RotateAngleAxis(15.,S.Up),FLinearColor::Yellow);
            }
            if (S.Reach>0)
            {
                const FLinearColor Tint(.2f,1.f,.7f);
                FVector Previous = S.Origin;
                for (int32 I=0; I<=24; ++I)
                {
                    const auto P = S.Origin+S.Forward.RotateAngleAxis(S.HalfAngle*(I/12.-1.),S.Up)*S.Reach;
                    Segment(Previous,P,Tint);
                    Previous = P;
                }
                Segment(Previous,S.Origin,Tint);
            }
            const FContact* Prev = nullptr;
            for (const auto& C : Contacts)
            {
                if (!Matches(S,C)) continue;
                if (Prev) Segment(Prev->End,C.End,FLinearColor(.3f,.75f,1.f));
                if (C.Start!=C.End) Segment(C.Start,C.End,FLinearColor(.25f,.45f,.85f));
                Prev = &C;
            }
        }
        FVector2f P;
        if (!Debug->Point.IsNearlyZero() && Project(Debug->Point,P))
        {
            Line(P-FVector2f(7,0),P+FVector2f(7,0),FLinearColor::Red,2.f);
            Line(P-FVector2f(0,7),P+FVector2f(0,7),FLinearColor::Red,2.f);
        }
    }

    // 每把剑单独接带。远端跳帧、切招、卸装或传送期间不能跨帧拉出长线。
    if (Flash>0 && Value(EGHParam::TrailMs)>0)
    {
        TArray<const FBlade*,TInlineAllocator<4>> Previous;
        for (const auto& B : Blades)
        {
            if (!B.Pawn.IsValid() || Now-B.At>=B.Duration || B.Life!=B.Pawn->Actions().Life()) continue;
            const int32 Slot = Previous.IndexOfByPredicate([&](const FBlade* Old){return Old->Pawn==B.Pawn;});
            if (Slot==INDEX_NONE)
            {
                Previous.Add(&B);
                continue;
            }
            const auto& A = *Previous[Slot];
            Previous[Slot] = &B;
            if (B.Instance!=A.Instance || B.At-A.At>.07 || B.At<=A.At ||
                FVector::DistSquared(A.Tip,B.Tip)>FMath::Square(160.) || !Visible(B.Tip,B.Pawn.Get())) continue;
            FVector2f A0,A1,B0,B1;
            if (!Project(A.Base,A0) || !Project(A.Tip,A1) || !Project(B.Base,B0) || !Project(B.Tip,B1)) continue;
            const float T = float((Now-B.At)/B.Duration);
            const float Bright = Flash*FMath::Square(1.f-T);
            Line(A1,B1,FLinearColor(.75f,.97f,1.f,.86f*Bright),2.f);
            Line(FMath::Lerp(A0,A1,.88f),FMath::Lerp(B0,B1,.88f),FLinearColor(.2f,.83f,1.f,.32f*Bright),5.f);
            Line(FMath::Lerp(A0,A1,.68f),FMath::Lerp(B0,B1,.68f),FLinearColor(.15f,.5f,1.f,.15f*Bright),7.f);
        }
    }

    for (const auto& Cue : Cues)
    {
        if (!Cue.Pawn.IsValid() || !Cue.Beast.IsValid() || Cue.Pawn->Actions().Life()!=Cue.Life ||
            Cue.Beast->Encounter()!=Cue.Encounter) continue;
        auto* Target = Cue.bIncoming ? static_cast<AActor*>(Cue.Pawn.Get()) : static_cast<AActor*>(Cue.Beast.Get());
        const FVector Point = Target->GetActorTransform().TransformPosition(Cue.LocalPoint);
        FVector2f Center;
        if (!Visible(Point,Target) || !Project(Point,Center)) continue;
        const float Age = FMath::Max(0.f,float(Now-Cue.Start));
        const FLinearColor Color = Cue.bGuard ? FLinearColor(.32f,.85f,1.f) :
            Cue.bIncoming ? FLinearColor(1.f,.26f,.17f) : Cue.bDowned ? FLinearColor(1.f,.68f,.12f) :
            Cue.bSword ? FLinearColor(.82f,1.f,1.f) : FLinearColor(1.f,.86f,.52f);
        if (Age<Cue.Burst && Flash>0 && Cue.Size>0)
        {
            const float T = Age/Cue.Burst;
            const float Fade = (1.f-T)*Flash;
            const float Size = Cue.Size * FMath::Clamp(700.f/float(FVector::Distance(Point,Eye)),.45f,1.4f);
            const float Radius = Size*(6.f+20.f*T);
            FVector2f Axis;
            if (!Project(Point+25.*Cue.Normal,Axis)) Axis = Center;
            const float Angle = FMath::Atan2(Axis.Y-Center.Y,Axis.X-Center.X);
            const bool bRadial = !Cue.bSword || Cue.bGuard;
            const int32 Sides = Cue.bGuard ? 6 : 20;
            if (bRadial)
            {
                TArray<FVector2f> Ring;
                Ring.Reserve(Sides+1);
                for (int32 I=0; I<=Sides; ++I)
                {
                    const float A = UE_TWO_PI*I/Sides;
                    Ring.Add(Center+FVector2f(FMath::Cos(A),FMath::Sin(A))*Radius);
                }
                FSlateDrawElement::MakeLines(Out,Layer,Geo.ToPaintGeometry(),MoveTemp(Ring),ESlateDrawEffect::None,
                    Color.CopyWithNewOpacity(.85f*Fade),true,2.f);
            }
            const int32 Rays = 5+2*Cue.Grade;
            for (int32 I=0; I<Rays; ++I)
            {
                const float A = Angle+(bRadial ? UE_TWO_PI*I/Rays : 1.9f*(float(I)/(Rays-1)-.5f));
                const FVector2f D(FMath::Cos(A),FMath::Sin(A));
                const float Span = (I%2 ? 20.f : 33.f)*Size;
                Line(Center+D*Radius,Center+D*(Radius+Span*(1.f-T)),Color.CopyWithNewOpacity(Fade),1.5f+Size);
            }
        }
        if (Age>=Cue.Number || Cue.Label.IsEmpty()) continue;
        const float T = Age/Cue.Number;
        const float Alpha = 1.f-FMath::SmoothStep(.55f,1.f,T);
        FVector2f Pos;
        if (!Project(Point+Target->GetActorUpVector()*(Cue.Rise*(1.f-FMath::Square(1.f-T))),Pos)) continue;
        Pos += FVector2f(Cue.Lane*34.f-6.f*Cue.Label.Len(),-42.f);
        const auto Font = FCoreStyle::GetDefaultFontStyle("Bold",13+2*Cue.Grade+(Cue.bDowned ? 3 : 0));
        const auto Label = [&](int32 Z, FVector2f Offset, FLinearColor Tint)
        {
            FSlateDrawElement::MakeText(Out,Z,Geo.ToPaintGeometry(FVector2f(160,40),
                FSlateLayoutTransform(Pos+Offset)),Cue.Label,Font,ESlateDrawEffect::None,Tint.CopyWithNewOpacity(Alpha));
        };
        Label(Layer+1,FVector2f(1,2),FLinearColor::Black);
        Label(Layer+2,FVector2f::ZeroVector,Color);
    }
}
