#include "UI/Surface/SGHPlanetView.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Combat/GHImpactRouter.h"
#include "Combat/GHHitProfile.h"
#include "Action/GHActions.h"
#include "Combat/GHBeast.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Camera/GHCameraProjection.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHHomeScene.h"
#include "UI/GHUIDrawing.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "Styling/CoreStyle.h"

namespace
{
    // 将同一帧的剑光、刀痕和远程命中火花合成一批渐变三角形。顶点使用视口局部坐标，适配 DPI。
    struct FImpactLight
    {
        const FGeometry& Geo;
        TArray<FSlateVertex> Vertices;
        TArray<SlateIndex> Indices;

        explicit FImpactLight(const FGeometry& InGeo) : Geo(InGeo) {}

        void Point(FVector2f P, FColor Tint, float Alpha)
        {
            Tint.A = FMath::RoundToInt(255.f*FMath::Clamp(Alpha,0.f,1.f));
            Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(
                Geo.GetAccumulatedRenderTransform(),P,FVector2f(.5f,.5f),Tint));
        }

        // 由内到外依次为透明尾、彩色光晕、白热刃线和外沿，尾端随时间收尖。
        void Edge(FVector2f Base, FVector2f Tip, FVector2f Normal, bool bHeavy, bool bFinisher,
            float Life, float Flash, bool bConnect)
        {
            const float Power = FMath::SmoothStep(.08f,.9f,Life);
            const float Alpha = Flash*Power*(bFinisher || bHeavy ? 1.f : .93f);
            // 光带沿剑身展开，尾端向剑尖收拢。迎着镜头挥剑时仍保留一层可见的光晕。
            const float Width = FMath::Sqrt(Life);
            const FVector2f Span = (Tip-Base)*((bHeavy ? .9f : .8f)*Width);
            const FVector2f Center = Tip-Span*.5f;
            const FVector2f Side = Normal.GetSafeNormal();
            const FVector2f Half = Side*(.5f*FMath::Abs(FVector2f::DotProduct(Side,Span))) +
                Normal*((bHeavy ? 29.f : 22.f)*Width);
            const FColor Tint = bHeavy ? FColor(255,153,45) : FColor(32,188,255);
            const FColor Rim = bHeavy ? FColor(255,233,138) : FColor(129,255,253);
            constexpr int32 Rows = 9;
            const int32 First = Vertices.Num();
            Point(Center-Half,Tint,0);
            Point(Center-Half*.72f,Tint,.32f*Alpha);
            Point(Center-Half*.42f,Tint,.63f*Alpha);
            Point(Center-Half*.15f,Rim,.9f*Alpha);
            Point(Center,FColor::White,Alpha);
            Point(Center+Half*.15f,Rim,.9f*Alpha);
            Point(Center+Half*.42f,Tint,.63f*Alpha);
            Point(Center+Half*.72f,Tint,.32f*Alpha);
            Point(Center+Half,Tint,0);
            if (!bConnect) return;
            for (int32 I=First; I<First+Rows-1; ++I)
                Indices.Append({SlateIndex(I-Rows),SlateIndex(I),SlateIndex(I+1),
                    SlateIndex(I-Rows),SlateIndex(I+1),SlateIndex(I-Rows+1)});
        }

        // 四角渐隐，中心最亮。短宽的用作光晕，细长的用作切痕或飞溅的火花。
        void Glint(FVector2f Center, FVector2f Axis, float Length, float Width, FColor Tint, float Alpha)
        {
            const FVector2f Side(-Axis.Y,Axis.X);
            const int32 I = Vertices.Num();
            Point(Center,Tint,Alpha);
            Point(Center+Axis*Length,Tint,0);
            Point(Center+Side*Width,Tint,0);
            Point(Center-Axis*Length,Tint,0);
            Point(Center-Side*Width,Tint,0);
            for (int32 J=0; J<4; ++J)
                Indices.Append({SlateIndex(I),SlateIndex(I+1+J),SlateIndex(I+1+(J+1)%4)});
        }

        void Chip(FVector2f Center, FVector2f Axis, float Length, float Width, FColor Color, float Alpha)
        {
            const FVector2f Side(-Axis.Y*Width,Axis.X*Width);
            const int32 I = Vertices.Num();
            Point(Center-Axis*Length,Color,Alpha);
            Point(Center+Side,Color,Alpha);
            Point(Center+Axis*Length,Color,Alpha);
            Point(Center-Side,FColor(Color.R/2,Color.G/2,Color.B/2),Alpha);
            Indices.Append({SlateIndex(I),SlateIndex(I+1),SlateIndex(I+2),
                SlateIndex(I),SlateIndex(I+2),SlateIndex(I+3)});
        }

        // 同一四面体沿主轴拉长成木刺。用世界空间顶点投影，镜头转动时保留翻滚姿态。
        void Fragment(const FGHCameraProjection& View, FVector P, const FQuat& Spin,
            float Size, bool bWood, float Alpha)
        {
            const FVector X = Spin.GetAxisX()*(Size*(bWood ? 3.f : 1.2f));
            const FVector Y = Spin.GetAxisY()*(Size*(bWood ? .42f : 1.f));
            const FVector Z = Spin.GetAxisZ()*(Size*(bWood ? .28f : .85f));
            const FVector Corners[] = {P+X,P-X+Y-Z,P-X-Y-Z,P-X*.6+Z};
            FVector2f Screen[4];
            for (int32 I=0; I<4; ++I)
                if (!View.Project(Corners[I],Screen[I])) return;
            static constexpr int32 Faces[][3] = {{0,2,1},{0,3,2},{0,1,3},{1,2,3}};
            for (const auto& Face : Faces)
            {
                const auto [A,B,C] = Face;
                const FVector N = (Corners[B]-Corners[A]).Cross(Corners[C]-Corners[A]);
                if (N.Dot(View.Eye-Corners[A]) <= 0.) continue;
                const float Shade = .72f+.28f*float(N.GetSafeNormal().Dot(View.Up));
                const FColor Tint = bWood ? FColor(uint8(249*Shade),uint8(175*Shade),uint8(94*Shade)) :
                    FColor(uint8(207*Shade),uint8(203*Shade),uint8(191*Shade));
                const int32 First = Vertices.Num();
                for (int32 Index : Face) Point(Screen[Index],Tint,Alpha);
                Indices.Append({SlateIndex(First),SlateIndex(First+1),SlateIndex(First+2)});
            }
        }

        void Impact(FVector2f Center, float Angle, float Size, float T, float Flash, bool bHeavy, int32 Grade)
        {
            const FVector2f Along(FMath::Cos(Angle),FMath::Sin(Angle));
            const FVector2f Across(-Along.Y,Along.X);
            const FColor Glow = bHeavy ? FColor(255,124,36) : FColor(53,214,255);
            const float Fade = (1.f-T)*Flash;
            const float Punch = Flash*FMath::Square(1.f-T);
            const float Span = Size*(bHeavy ? 112.f : 88.f);
            Glint(Center,Along,Span*.62f,Span*.54f,Glow,Punch*.85f);
            Glint(Center,Along,Span*(1.f+T),Size*14.f,Glow,Fade);
            Glint(Center,Along,Span,Size*4.f,FColor::White,Fade);
            Glint(Center,Across,Span*.52f,Size*5.f,FColor::White,Punch);
            const int32 Count = 9+Grade*3+(bHeavy ? 4 : 0);
            for (int32 I=0; I<Count; ++I)
            {
                // 固定相位和速度，连续帧不会重新抽样导致火花抖动。
                const float A = Angle + I*2.39996f;
                const FVector2f D(FMath::Cos(A),FMath::Sin(A));
                const float Speed = .46f+.1f*((I*7)%8);
                const FVector2f P = Center + D*(Span*Speed*(.12f+T*(1.8f-T))) + FVector2f(0,Size*18.f*T*T);
                const float Length = Size*(I%3 ? 16.f : 27.f)*(1.f-.7f*T);
                Glint(P,D,Length,Size*4.f,I%3 ? FColor(255,169,53) : Glow,Fade);
                Glint(P,D,.65f*Length,Size*1.7f,FColor(255,250,192),Fade);
            }
        }
    };
}

void SGHPlanetView::DrawImpacts(const FGHCameraProjection& Projection, const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const
{
    TRACE_CPUPROFILER_EVENT_SCOPE(GHUI_DrawImpacts);
    auto& Observer = *Walker.Get();
    auto* World = Observer.GetWorld();
    const auto* Router = World->GetSubsystem<UGHImpactRouter>();
    if (!Router) return;
    GH::Hit::FSample Sample(TEXT("Draw"));
    const auto [Marks, Cues, Blades, Contacts, Debug] = Modes.Building() ?
        UGHImpactRouter::FVisuals{} : Router->Visuals();
    const double Now = World->GetTimeSeconds();
    constexpr float ChipLife = .38f;
    constexpr float BlastLife = 1.65f;
    const auto* State = World->GetGameState<AGHGalaxyGameState>();
    const auto Blasts = State ? State->RecentBlasts() : TConstArrayView<AGHGalaxyGameState::FBlastCue>{};
    if (!Debug && Cues.IsEmpty() && Blades.IsEmpty() && (Marks.IsEmpty() || Now-Marks.Last().At>=ChipLife) &&
        (Blasts.IsEmpty() || Now-Blasts.Last().Time>=BlastLife)) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(GHUI_ActiveImpacts);
    const FVector Eye = Projection.Eye;
    const float Range = float(GH::Debug::Read(World, EGHParam::DrawRangeCm));
    const float Flash = float(GH::Debug::Read(World, EGHParam::FlashScale)) * Router->ComfortScale();
    const auto Visible = [&](const FVector& Point, AActor* Target)
    {
        if (Projection.Depth(Point)<=0 || FVector::DistSquared(Eye,Point)>FMath::Square(Range)) return false;
        FCollisionQueryParams Test(SCENE_QUERY_STAT(HitEffect),true,&Observer);
        Test.AddIgnoredActor(Target);
        return !World->LineTraceTestByChannel(Eye,Point,ECC_Visibility,Test);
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
            if (Projection.Project(A,P0) && Projection.Project(B,P1)) Line(P0,P1,Color,1.8f);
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
            const UGHImpactRouter::FContact* Prev = nullptr;
            for (const auto& C : Contacts)
            {
                if (!S.Matches(C)) continue;
                if (Prev) Segment(Prev->End,C.End,FLinearColor(.3f,.75f,1.f));
                if (C.Start!=C.End) Segment(C.Start,C.End,FLinearColor(.25f,.45f,.85f));
                Prev = &C;
            }
        }
        FVector2f P;
        if (!Debug->Point.IsNearlyZero() && Projection.Project(Debug->Point,P))
        {
            Line(P-FVector2f(7,0),P+FVector2f(7,0),FLinearColor::Red,2.f);
            Line(P-FVector2f(0,7),P+FVector2f(0,7),FLinearColor::Red,2.f);
        }
    }

    FImpactLight Light(Geo);
    // 一次爆破只同步一个事件。按固定种子重建世界空间弹道，不给碎屑创建刚体或网络实体。
    for (const auto& Blast : Blasts)
    {
        const float Age = float(Now-Blast.Time);
        FVector2f Center;
        if (Age < 0.f || Age >= BlastLife || !Visible(Blast.Center,&Observer) ||
            !Projection.Project(Blast.Center,Center)) continue;
        const FVector Up = (Blast.Center-GH::Planet::HomeCenter).GetSafeNormal();
        const float Scale = FMath::Min(3.f,float(Projection.PixelsPerDepth(Geo.GetLocalSize().X)/Projection.Depth(Blast.Center)));
        const float Size = FMath::Clamp(Blast.Radius,5.f,150.f);
        const float Fade = 1.f-Age/BlastLife;
        FRandomStream Scatter(int32(GetTypeHash(Blast.Center)));
        const int32 Count = 12+int32(Size*.32f);
        for (int32 I=0; I<Count/4; ++I)
        {
            const FVector Drift = Scatter.VRand()*(Size*2.)+Up*45.;
            const FColor Dust = Scatter.FRand() < Blast.Wood ? FColor(205,158,105) : FColor(188,185,179);
            const float Haze = Scale*Size*Scatter.FRandRange(.45f,.9f)*(.4f+Age);
            FVector2f P;
            if (Projection.Project(Blast.Position(Drift,Up*55.,Age,3.),P))
                Light.Glint(P,{1,0},Haze,Haze*.86f,Dust,.24f*Fade*Fade);
        }
        if (Age < .14f)
            Light.Glint(Center,{1,0},Scale*Size,Scale*Size*.6f,FColor(255,201,116),Flash*(1.f-Age/.14f));
        if (Age >= 1.1f) continue;
        for (int32 I=0; I<Count; ++I)
        {
            const bool bWood = Scatter.FRand() < Blast.Wood;
            const FVector Direction = Scatter.VRand();
            const FVector Speed = Direction*Scatter.FRandRange(150.f,420.f+Size*2.f)+Up*240.;
            const FVector Axis = Scatter.VRand();
            const float Angle = Scatter.FRandRange(10.f,28.f)*(Age+.2f);
            const float Width = Scatter.FRandRange(.7f,1.6f)*FMath::Min(4.f,Size*.12f);
            const float Life = Scatter.FRandRange(.48f,1.1f);
            // 取完随机数再裁剪，避免其它碎片随可见性和寿命跳变。
            if (Age >= Life) continue;
            const FVector P = Blast.Position(Speed,-Up*980.,Age,bWood ? 1.5 : .45);
            if (Projection.Depth(P) <= Width*4.f) continue;
            Light.Fragment(Projection,P,FQuat(Axis,Angle),Width,bWood,FMath::Min(1.f,(Life-Age)*4.f));
        }
    }
    // 每把剑单独接带。远端跳帧、切招、卸装或传送期间不能跨帧拉出长线。
    if (Flash>0)
    {
        struct FEdge { FVector2f Base, Tip; float Life, Scale; };
        struct FStrip
        {
            const UGHImpactRouter::FBlade* Last = nullptr;
            TArray<FEdge,TInlineAllocator<24>> Points;
        };
        TArray<FStrip,TInlineAllocator<2>> Strips;
        const auto DrawStrip = [&](const FStrip& Strip)
        {
            const auto& P = Strip.Points;
            if (P.Num()<2) return;
            // 相邻弧段共享截面。用前后两点求切线，弯道外侧不会出现三角缺口。
            for (int32 I=0; I<P.Num(); ++I)
            {
                const auto& Prev = P[FMath::Max(0,I-1)];
                const auto& Next = P[FMath::Min(I+1,P.Num()-1)];
                const FVector2f Path = (Next.Tip-Prev.Tip).GetSafeNormal();
                const FVector2f Normal = FVector2f(-Path.Y,Path.X)*P[I].Scale;
                const FVector2f Tip = I>0 && I+1<P.Num() ?
                    P[I].Tip*.75f+(Prev.Tip+Next.Tip)*.125f : P[I].Tip;
                Light.Edge(P[I].Base,Tip,Normal,Strip.Last->bHeavy,Strip.Last->bFinisher,
                    P[I].Life*FMath::Min(1.f,I*.65f),Flash,I>0);
            }
        };
        for (const auto& B : Blades)
        {
            if (!B.Pawn.IsValid() || Now-B.At>=B.Duration || B.Life!=B.Pawn->Actions().Life()) continue;
            if (B.ChargePress)
            {
                FVector2f A,Z;
                if (!Visible((B.Base+B.Tip)*.5,B.Pawn.Get()) || !Projection.Project(B.Base,A) || !Projection.Project(B.Tip,Z)) continue;
                const float T = FMath::Clamp(float((Now-B.At)/B.Duration),0.f,1.f);
                const float Alpha = Flash*FMath::Sin(UE_PI*T);
                const FVector2f Axis = (Z-A).GetSafeNormal();
                const float Scale = FMath::Clamp((Z-A).Size()/115.f,.25f,1.6f);
                Light.Glint((A+Z)*.5f,Axis,(Z-A).Size()*.62f,13.f*Scale,FColor(255,169,50),Alpha);
                Light.Glint((A+Z)*.5f,Axis,(Z-A).Size()*.55f,4.f*Scale,FColor::White,Alpha);
                Light.Glint(A+(Z-A)*(.2f+.75f*T),FVector2f(-Axis.Y,Axis.X),20.f*Scale,3.f*Scale,FColor::White,Alpha);
                continue;
            }
            auto* Strip = Strips.FindByPredicate([&](const FStrip& S){return S.Last->Pawn==B.Pawn;});
            if (!Strip)
            {
                Strips.AddDefaulted_GetRef().Last = &B;
                continue;
            }
            const auto& A = *Strip->Last;
            if (B.At<=A.At) continue;
            // 剑尖短暂触地时按刃身判断可见性。发生遮挡、切招或跳变后只留最新的连续轨迹。
            if (B.Instance!=A.Instance || B.At-A.At>.075 ||
                FVector::DistSquared(A.Base,B.Base)>FMath::Square(175.) ||
                !Visible(FMath::Lerp(B.Base,B.Tip,.72),B.Pawn.Get()))
            {
                Strip->Points.Reset();
                Strip->Last = &B;
                continue;
            }
            Strip->Last = &B;
            // 限制握点跳变，允许高速转腕。沿旋转弧补点，避免低帧率把弧光拉成直线。
            const FVector Blade = A.Tip-A.Base;
            const FQuat Turn = FQuat::FindBetweenVectors(Blade,B.Tip-B.Base);
            const int32 Steps = FMath::Clamp(FMath::CeilToInt(Turn.GetAngle()/.24),1,8);
            for (int32 I=Strip->Points.IsEmpty() ? 0 : 1; I<=Steps; ++I)
            {
                const double U = double(I)/Steps;
                const FVector Base = FMath::Lerp(A.Base,B.Base,U);
                const FVector Tip = Base+FQuat::Slerp(FQuat::Identity,Turn,U).RotateVector(Blade);
                FVector2f P0,P1;
                if (!Projection.Project(Base,P0) || !Projection.Project(Tip,P1))
                {
                    Strip->Points.Reset();
                    break;
                }
                const float Life = 1.f-float((Now-FMath::Lerp(A.At,B.At,U))/B.Duration);
                const float Scale = FMath::Clamp(540.f/float(FVector::Distance(Tip,Eye)),.15f,1.5f);
                Strip->Points.Add(FEdge{P0,P1,Life,Scale});
            }
        }
        for (const auto& Strip : Strips) DrawStrip(Strip);
    }

    // 弹孔留在世界中，短时飞屑与命中闪光共用一批顶点。飞散方向取表面法线，重力指向星心。
    for (int32 Index=Marks.Num()-1; Index>=0; --Index)
    {
        const auto& Mark = Marks[Index];
        const float Age = float(Now-Mark.At);
        if (Age>=ChipLife) break;
        const bool Metal = Mark.Surface==EGHShotSurface::Metal, Wood = Mark.Surface==EGHShotSurface::Wood;
        const bool Soil = Mark.Surface==EGHShotSurface::Soil;
        const float Life = Metal ? .23f : ChipLife;
        if (Age<0.f || Age>=Life) continue;
        const FVector Origin = Mark.Point+Mark.Normal*1.5;
        FVector2f Center;
        if (!Visible(Origin,&Observer) || !Projection.Project(Origin,Center)) continue;
        const float Scale = FMath::Clamp(720.f/float(FMath::Max(1.,FVector::Distance(Origin,Eye))),.35f,1.7f);
        const float T = Age/Life;
        const float Fade = 1.f-T;
        const FVector Up = (Origin-GH::Planet::HomeCenter).GetSafeNormal();
        FVector U,V;
        Mark.Normal.FindBestAxisVectors(U,V);
        const FColor Tint = Metal ? FColor(255,173,54) : Wood ? FColor(214,154,85) :
            Soil ? FColor(171,131,84) : FColor(174,166,145);
        if (Metal)
            Light.Glint(Center,{1,0},Scale*26.f,Scale*17.f,FColor(255,223,153),Flash*Fade*Fade);
        else if (!Wood)
        {
            const float Radius = Scale*(9.f+26.f*T);
            for (int32 I=0; I<4; ++I)
            {
                FVector2f Dust;
                const FVector Drift = Mark.Normal*(4.+15.*T) + Up*(T*21.) +
                    (U*FMath::Cos(1.6*I)+V*FMath::Sin(1.6*I))*(T*18.);
                if (Projection.Project(Origin+Drift,Dust))
                    Light.Glint(Dust,{1,0},Radius,Radius*.87f,Tint,(Soil ? .48f : .3f)*Fade);
            }
        }
        FRandomStream Scatter(int32(GetTypeHash(Mark.Point)));
        for (int32 I=0; I<(Metal ? 10 : 7); ++I)
        {
            const double A = I*2.4+Scatter.FRandRange(-.32f,.32f);
            const FVector Along = U*FMath::Cos(A)+V*FMath::Sin(A);
            const FVector Velocity = (Along*Scatter.FRandRange(65.f,180.f) +
                Mark.Normal*Scatter.FRandRange(65.f,165.f))*(Metal ? 1.85 : 1.);
            const FVector Offset = Velocity*Age-Up*(490.*Age*Age);
            if (Offset.Dot(Mark.Normal)<0.) continue;
            FVector2f Chip, Tail;
            if (!Projection.Project(Origin+Offset,Chip) ||
                !Projection.Project(Origin+Offset-(Velocity-Up*(980.*Age))*.02,Tail)) continue;
            const FVector2f Axis = (Chip-Tail).GetSafeNormal();
            if (Metal)
            {
                const float Length = Scale*(6.f+I%3*4.f)*Fade;
                Light.Glint(Chip,Axis,Length,3.1f*Scale,Tint,Flash*Fade);
                Light.Glint(Chip,Axis,Length*.72f,1.25f*Scale,FColor::White,Flash*Fade);
            }
            else Light.Chip(Chip,Axis,Scale*(Wood ? 6.f : 2.8f),Scale*(Wood ? 1.25f : 2.f),Tint,Fade);
        }
    }

    const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    for (const auto& Cue : Cues)
    {
        if (!Cue.Pawn.IsValid() || !Cue.Beast.IsValid() || Cue.Pawn->Actions().Life()!=Cue.Life ||
            Cue.Beast->Encounter()!=Cue.Encounter) continue;
        auto* Target = Cue.bIncoming ? static_cast<AActor*>(Cue.Pawn.Get()) : static_cast<AActor*>(Cue.Beast.Get());
        const FVector Point = Target->GetActorTransform().TransformPosition(Cue.LocalPoint);
        FVector2f Center;
        if (!Visible(Point,Target) || !Projection.Project(Point,Center)) continue;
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
            if (!Projection.Project(Point+25.*Cue.Normal,Axis)) Axis = Center;
            const float Angle = FMath::Atan2(Axis.Y-Center.Y,Axis.X-Center.X);
            if (Cue.bSword && !Cue.bGuard)
            {
                FVector2f End;
                const float Cut = Projection.Project(Point+50.*Cue.Slash,End) && (End-Center).SizeSquared()>1.f ?
                    FMath::Atan2(End.Y-Center.Y,End.X-Center.X) : Angle;
                Light.Impact(Center,Cut,Size,T,Flash,Cue.bHeavy,Cue.Grade);
            }
            else if (Cue.Source == EGHImpactSource::Firearm || Cue.Source == EGHImpactSource::Arrow)
            {
                // 弹着点是白芯蓝光，箭头带出短促的暖色碎屑。按回执固定每束方向，避免逐帧闪烁。
                const bool bBullet = Cue.Source == EGHImpactSource::Firearm;
                const FColor Glow = bBullet ? FColor(62,218,255) : FColor(255,165,54);
                const float Span = Size * (Cue.Grade==2 ? 50.f : 36.f);
                const float Travel = 1.f-FMath::Square(1.f-T);
                Light.Glint(Center,{1,0},Span,Span*.8f,Glow,Fade*(1.f-T));
                Light.Glint(Center,{0,1},Span*.52f,Span*.24f,FColor::White,Fade*(1.f-T));
                const int32 Count = (bBullet ? 9 : 6) + 2*Cue.Grade;
                for (int32 I=0; I<Count; ++I)
                {
                    const float A = Cue.Lane*.6f + I*2.4f;
                    const FVector2f Axis2D(FMath::Cos(A),FMath::Sin(A));
                    const float Length = Span*(.6f+.23f*(I%4));
                    const FVector2f Spark = Center + Axis2D*(Length*Travel) + FVector2f(0,T*T*Span*.35f);
                    Light.Glint(Spark,Axis2D,Length*(1.f-T)*.55f,Size*4.f,Glow,Fade);
                    Light.Glint(Spark,Axis2D,Length*(1.f-T)*.35f,Size*1.8f,FColor::White,Fade);
                }
            }
            else
            {
                const int32 Sides = Cue.bGuard ? 6 : 20;
                FSlateDrawElement::MakeLines(Out,Layer,Geo.ToPaintGeometry(),GH::UI::RingPoints(Center, Radius, Sides),ESlateDrawEffect::None,
                    Color.CopyWithNewOpacity(.85f*Fade),true,2.f);
                const int32 Rays = 5+2*Cue.Grade;
                for (int32 I=0; I<Rays; ++I)
                {
                    const float A = Angle+UE_TWO_PI*I/Rays;
                    const FVector2f D(FMath::Cos(A),FMath::Sin(A));
                    const float Span = (I%2 ? 20.f : 33.f)*Size;
                    Line(Center+D*Radius,Center+D*(Radius+Span*(1.f-T)),Color.CopyWithNewOpacity(Fade),1.5f+Size);
                }
            }
        }
        if (Age>=Cue.Number || Cue.Label.IsEmpty()) continue;
        const float T = Age/Cue.Number;
        const float Alpha = 1.f-FMath::SmoothStep(.55f,1.f,T);
        FVector2f Pos;
        if (!Projection.Project(Point+Target->GetActorUpVector()*(Cue.Rise*(1.f-FMath::Square(1.f-T))),Pos)) continue;
        const auto Font = FCoreStyle::GetDefaultFontStyle("Bold",13+2*Cue.Grade+(Cue.bDowned ? 3 : 0));
        const FVector2f TextSize(Measure->Measure(Cue.Label, Font));
        Pos += FVector2f(Cue.Lane * 34.f - TextSize.X * .5f, -42.f);
        const auto Label = [&](int32 Z, FVector2f Offset, FLinearColor Tint)
        {
            FSlateDrawElement::MakeText(Out,Z,Geo.ToPaintGeometry(TextSize,
                FSlateLayoutTransform(Pos+Offset)),Cue.Label,Font,ESlateDrawEffect::None,Tint.CopyWithNewOpacity(Alpha));
        };
        Label(Layer+1,FVector2f(1,2),FLinearColor::Black);
        Label(Layer+2,FVector2f::ZeroVector,Color);
    }
    GH::UI::DrawTriangles(Out, Layer, Light.Vertices, Light.Indices);
}
