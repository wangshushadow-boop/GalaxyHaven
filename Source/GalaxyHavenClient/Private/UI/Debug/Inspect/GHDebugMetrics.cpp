#include "UI/Debug/Inspect/SGHDebugInspect.h"
#include "Action/GHActions.h"
#include "Combat/GHImpactRouter.h"
#include "Debug/GHDebugInspect.h"
#include "Components/CapsuleComponent.h"
#include "Components/LineBatchComponent.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Text/STextBlock.h"

class SGHDebugPlot final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SGHDebugPlot) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&, FLinearColor InTint) { Tint = InTint; }
    void Push(double Value, bool bClear)
    {
        if (bClear) Count = 0;
        Values[Next] = float(Value);
        Next = (Next+1)%Capacity;
        Count = FMath::Min(Count+1,Capacity);
        Invalidate(EInvalidateWidgetReason::Paint);
    }
    FVector2D ComputeDesiredSize(float) const override { return FVector2D(100,72); }
    int32 OnPaint(const FPaintArgs&, const FGeometry& Area, const FSlateRect&, FSlateWindowElementList& List,
        int32 LayerId, const FWidgetStyle&, bool) const override
    {
        if (Count<2) return LayerId;
        const auto Size=Area.GetLocalSize();
        float Max=1;
        for (int32 I=0; I<Count; ++I) Max=FMath::Max(Max,Values[(Next+Capacity-1-I)%Capacity]);
        TArray<FVector2f> Points;
        Points.Reserve(Count);
        for (int32 I=Count; I>0; --I)
        {
            const float T=Values[(Next+Capacity-I)%Capacity]/Max;
            Points.Emplace(float(Size.X)*(Capacity-I)/(Capacity-1),4.f+(float(Size.Y)-8.f)*(1.f-T));
        }
        FSlateDrawElement::MakeLines(List,LayerId,Area.ToPaintGeometry(),MoveTemp(Points),ESlateDrawEffect::None,Tint,true,1.7f);
        return LayerId;
    }
private:
    static constexpr int32 Capacity=150;
    float Values[Capacity]{};
    int32 Count=0, Next=0;
    FLinearColor Tint;
};

// 比例轴覆盖整个可接续区间。普攻收招后仍能观察剩余的连段窗口。
class SGHDebugActionPlot final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SGHDebugActionPlot) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&) {}
    void Update(const FGHActionView& View)
    {
        Current=View;
        const auto& Move=Current.Frame;
        const bool bShow=Current.bComboWindow || Move.Motion==EGHMotion::Strike || Move.Motion==EGHMotion::Heavy ||
            Move.Motion==EGHMotion::Guard || Move.Motion==EGHMotion::MultiHit;
        SetVisibility(bShow ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
        Invalidate(EInvalidateWidgetReason::Paint);
    }
    FVector2D ComputeDesiredSize(float) const override { return FVector2D(100,36); }
    int32 OnPaint(const FPaintArgs&,const FGeometry& Area,const FSlateRect&,FSlateWindowElementList& List,
        int32 LayerId,const FWidgetStyle&,bool) const override
    {
        const auto& M=Current.Frame;
        const float Span=float(Current.bComboWindow ? FMath::Max(M.DurationMs,M.ComboCloseMs) : M.DurationMs);
        if (Span<=0) return LayerId;
        const float Width=float(Area.GetLocalSize().X);
        const auto Line=[&](float A,float B,float H,float Y,FLinearColor Colour,float Thickness)
        {
            TArray<FVector2f> Points;
            Points.Emplace(A*Width/Span,H);
            Points.Emplace(B*Width/Span,Y);
            FSlateDrawElement::MakeLines(List,LayerId,Area.ToPaintGeometry(),MoveTemp(Points),
                ESlateDrawEffect::None,Colour,true,Thickness);
        };
        Line(0,M.DurationMs,18,18,FLinearColor(.22f,.28f,.34f),22.f);
        if (Current.bComboWindow) Line(M.ComboOpenMs,M.ComboCloseMs,13,13,FLinearColor(.13f,.86f,.72f),7.f);
        if (M.EvadeFromMs>0) Line(M.EvadeFromMs,M.DurationMs,24,24,FLinearColor(.22f,.6f,1.f),7.f);
        const FLinearColor Contact(1.f,.64f,.18f);
        if (M.EndMs>M.BeginMs) Line(M.BeginMs,M.EndMs,13,13,Contact,7.f);
        if (M.Motion==EGHMotion::MultiHit)
        {
            Line(M.First.X,M.First.Y,13,13,Contact,7.f);
            Line(M.Second.X,M.Second.Y,13,13,Contact,7.f);
        }
        if (M.Motion==EGHMotion::Guard && M.ParryMs>0) Line(0,M.ParryMs,13,13,Contact,7.f);
        Line(float(Current.AgeMs),float(Current.AgeMs),1,35,FLinearColor::White,2.f);
        return LayerId;
    }

private:
    FGHActionView Current;
};

namespace GH::Debug
{
    enum ELayer : int32 { Trail=1, Collision=2, AI=4, Building=8, Snap=16, Reach=32 };
    static constexpr uint32 MonitorBatch=0x4748544c;
}

TSharedRef<SWidget> SGHDebugInspect::Metrics()
{
    using namespace GH::Debug;
    const auto Options=SNew(SHorizontalBox);
    const auto Add=[&](int32 Flag,const TCHAR* Name)
    {
        Options->AddSlot().AutoWidth().Padding(0,4,16,4)
        [
            SNew(SCheckBox).IsChecked_Lambda([this,Flag]{
                return FlagsMask&Flag ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
            }).OnCheckStateChanged_Lambda([this,Flag](ECheckBoxState State){
                ViewFlags(State==ECheckBoxState::Checked ? FlagsMask|Flag : FlagsMask&~Flag);
            })[ SNew(STextBlock).Text(FText::FromString(Name)) ]
        ];
    };
    Add(Trail,TEXT("移动轨迹"));
    Add(Collision,TEXT("碰撞胶囊"));
    Add(Reach,TEXT("互动范围"));
    Add(AI,TEXT("野兽感知与追击"));
    Add(ELayer::Building,TEXT("构件与支撑"));
    Add(Snap,TEXT("选位候选"));
    const auto Graphs=SNew(SHorizontalBox);
    const auto Plot=[&](const TCHAR* Name,FLinearColor Color,TSharedPtr<SGHDebugPlot>& Widget)
    {
        Graphs->AddSlot().FillWidth(1).Padding(5)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(Name)).ColorAndOpacity(Color)]
            + SVerticalBox::Slot().AutoHeight()[SAssignNew(Widget,SGHDebugPlot,Color)]
        ];
    };
    Plot(TEXT("目标速度  cm/s"),FLinearColor(.12f,.91f,.81f),Speed);
    Plot(TEXT("本机帧耗时  ms"),FLinearColor(.85f,.66f,.25f),Frame);
    Plot(TEXT("本机往返  ms"),FLinearColor(.36f,.6f,1.f),Ping);
    return SNew(SScrollBox)
        + SScrollBox::Slot().Padding(0,9)
        [ SNew(STextBlock).Text_Lambda([this]{ return FText::FromString(Summary); }).AutoWrapText(true) ]
        + SScrollBox::Slot()[ Graphs ]
        + SScrollBox::Slot()[ SAssignNew(ActionPlot,SGHDebugActionPlot).Visibility(EVisibility::Collapsed) ]
        + SScrollBox::Slot().Padding(0,8)
        [ SNew(STextBlock).Text(INVTEXT("最近 150 次采样，间隔约 100 ms，曲线按各自峰值缩放")) ]
        + SScrollBox::Slot().Padding(0,5)[ SNew(SScrollBox).Orientation(Orient_Horizontal) + SScrollBox::Slot()[Options] ]
        + SScrollBox::Slot().Padding(0,8)
        [ SNew(STextBlock).Text_Lambda([this]{ return FText::FromString(Details); }).AutoWrapText(true) ]
        + SScrollBox::Slot().Padding(0,8)
        [ SNew(STextBlock).Text_Lambda([this]{ return FText::FromString(Activity); }).AutoWrapText(true) ];
}

EActiveTimerReturnType SGHDebugInspect::Sample(double, float)
{
    using namespace GH::Debug;
    if (!Component.IsValid()) { ClearDrawing(); return EActiveTimerReturnType::Stop; }
    if (!ValidTarget())
    {
        Summary=TEXT("当前角色已失效，重新选择后继续采样");
        bHasPose=false;
        Details.Reset();
        ActionPlot->SetVisibility(EVisibility::Collapsed);
        ViewFlags(0);
        return EActiveTimerReturnType::Continue;
    }
    const auto* Controller=CastChecked<APlayerController>(Component->GetOwner());
    auto& Pawn=*Selected.Get();
    auto State=GH::Debug::Sample(*Controller);
    const bool bMine=Controller->GetPawn()==&Pawn;
    if (!bMine)
    {
        State.Speed=Pawn.GetVelocity().Size();
        State.Motion=StaticEnum<EGHMotion>()->GetNameStringByValue(int64(Pawn.Actions().Current(&State.Phase)));
        State.ActionSerial=Pawn.Actions().AuthorityFrame().Serial;
    }
    Speed->Push(State.Speed,!HistoryCount);
    Frame->Push(State.FrameMs,!HistoryCount);
    Ping->Push(State.PingMs,!HistoryCount);
    HistoryCount=FMath::Min(HistoryCount+1,150);
    Summary=FString::Printf(TEXT("目标    %s  %.0f%%      速度 %.1f cm/s"),*State.Motion,State.Phase*100.,State.Speed);
    if (bMine) Summary+=FString::Printf(TEXT("    限速 %.1f    生命 %d    体力 %d"),State.SpeedLimit,State.Health,State.Stamina);
    Summary+=FString::Printf(TEXT("\n本机    %.1f FPS    %.1f ms    RTT %.1f ms    接收 %d B/s    发送 %d B/s    移动 v%d    校正 %d 次    峰值 %.2f cm"),
        State.FrameMs>0 ? 1000./State.FrameMs : 0.,State.FrameMs,State.PingMs,State.InBytesPerSecond,State.OutBytesPerSecond,
        State.MovementRevision,State.Corrections,State.PeakErrorCm);
    if (State.ActionSerial!=Serial || !HistoryCount || Events.IsEmpty())
    {
        Serial=State.ActionSerial;
        Events.Insert(FString::Printf(TEXT("%.2f s   #%d   %s"),State.Time,Serial,*State.Motion),0);
        if (Events.Num()>8) Events.Pop();
        Activity=TEXT("动作时间线\n")+FString::Join(Events,TEXT("\n"));
    }
    const auto* Store=Component->Tuning();
    Details=FString::Printf(TEXT("下次双段命中窗口  [%.0f, %.0f) / [%.0f, %.0f) ms    下次选位  %.1f / %.1f cm"),
        Store->Get(P::FirstStartMs),Store->Get(P::FirstEndMs),Store->Get(P::SecondStartMs),Store->Get(P::SecondEndMs),
        Store->Get(P::SnapEnter),Store->Get(P::SnapExit));
    if (bMine)
    {
        const auto& Counter=Pawn.Actions().LastCounter();
        Details+=FString::Printf(TEXT("\n最近反击   轮次 %d    动作 #%d    扣血 %d"),Counter.Volley,Counter.Serial,Counter.Applied);
    }
    if (bHasPose) DescribePose(*Store);
    else ActionPlot->SetVisibility(EVisibility::Collapsed);
    if (FlagsMask) Draw(Pawn);
    return EActiveTimerReturnType::Continue;
}

void SGHDebugInspect::ObservePose(const AActor& Actor,const GH::Animation::FPoseInput& Input,
    const GH::Animation::FPoseTrace& Trace)
{
    if (&Actor!=Selected.Get() || Input.Action.Life!=Life) return;
    // 逐帧只替换最新值，文本和图表按监控页原有频率刷新。
    PoseInput=Input;
    PoseTrace=Trace;
    bHasPose=true;
}

void SGHDebugInspect::DescribePose(const UGHDebugTuning& Store)
{
    using namespace GH::Animation;
    using P=EGHParam;
    const auto& View=PoseInput.Action;
    const auto& M=View.Frame;
    ActionPlot->Update(View);
    static const TCHAR* Bases[]={TEXT("步态"),TEXT("翻滚"),TEXT("滑铲"),TEXT("骑乘"),TEXT("倒地"),TEXT("攀爬")};
    static const TCHAR* Layers[]={TEXT("自由"),TEXT("战斗"),TEXT("工具"),TEXT("短手势"),TEXT("搬运")};
    const auto& Trace=PoseTrace;
    Details+=FString::Printf(TEXT("\n姿态   %s / %s    %s   帧 #%d   实例 #%d   段 %d   %s   权重 %.2f   相位 %.2f   纠偏 %+.1f ms"),
        Bases[int32(Trace.Plan.Base)],Layers[int32(Trace.Plan.Upper)],View.bPredicted ? TEXT("预测") : TEXT("确认"),
        M.Serial,M.Instance,M.Combo,*Trace.Clip.ToString(),Trace.Weight,Trace.Phase,Trace.CorrectionMs);
    if (M.EndMs>M.BeginMs)
        Details+=FString::Printf(TEXT("\n%s   档位 %d   橙色接触 [%d, %d) ms   按压 #%d"),
            M.bSword?TEXT("剑"):TEXT("拳"),M.Tier,M.BeginMs,M.EndMs,M.OriginPress);
    if (Selected.IsValid())
        if (auto* FX=Selected->GetWorld()->GetSubsystem<UGHImpactRouter>()) Details+=TEXT("\n")+FX->Summary();
    if (!Trace.Reason.IsNone()) Details+=FString::Printf(TEXT("   分支 %s"),*Trace.Reason.ToString());
    if (M.Motion==EGHMotion::Strike || M.Motion==EGHMotion::Heavy)
        Details+=Trace.Clip==TEXT("ProceduralCombat") ? TEXT("   出拳幅度生效") : TEXT("   序列不使用程序出拳幅度");
    if (Trace.Clip==TEXT("LongBow") && Selected.IsValid() && Selected->Ranged())
    {
        const auto& Ranged=*Selected->Ranged();
        const TCHAR* Phase=Ranged.DrawingBow() ? TEXT("拉弓") : PoseInput.bUsing ? TEXT("松弦") : TEXT("持弓");
        Details+=FString::Printf(TEXT("\n长弓   %s   请求 #%d   已射 %d   拉弦 %.1f cm   瞄准跟随 %.1f /s"),
            Phase,Ranged.BowRequest(),Ranged.BowShots(),Store.Get(P::BowPull),Store.Get(P::BowAimInterp));
    }
    if (Trace.Plan.Base==EBase::Roll)
        Details+=Trace.Clip==TEXT("Roll") ? TEXT("   序列不使用程序闪避混入") : TEXT("   程序闪避混入生效");
    if (Trace.HandErrorCm>=0)
        Details+=FString::Printf(TEXT("\n副手   IK 权重 %.2f   握点误差 %.2f cm"),Trace.IKWeight,Trace.HandErrorCm);
    if (Trace.Plan.Upper==EUpper::Gesture)
    {
        const auto Id=PoseInput.Gesture==EGHWorkGesture::Operate ? P::AnimOperateMs :
            PoseInput.Gesture==EGHWorkGesture::Place ? P::AnimPlaceMs : P::AnimPickupMs;
        Details+=FString::Printf(TEXT("\n手势 #%d   本次 %.0f ms    下次 %.0f ms"),
            PoseInput.GestureId,PoseInput.GestureDuration*1000.f,Store.Get(Id));
    }
    if (M.Motion==EGHMotion::Strike || M.Motion==EGHMotion::Heavy)
        Details+=FString::Printf(TEXT("\n起拳混合 / 峰值    本次 %.0f ms / %.0f%%    下次 %.0f ms / %.0f%%"),
            Trace.StrikeBlendMs,100.f*Trace.StrikePeak,Store.Get(P::AnimStrikeBlendMs),100.*Store.Get(P::AnimStrikePeak));
    if (M.Motion==EGHMotion::Guard)
        Details+=FString::Printf(TEXT("\n抬臂设置    本次 %.0f ms    下次 %.0f ms    橙色招架 [0, %d) ms"),
            Trace.GuardRaiseMs,Store.Get(P::AnimGuardRaiseMs),M.ParryMs);
    if (M.Motion==EGHMotion::MultiHit)
        Details+=FString::Printf(TEXT("\n橙色命中 [%d, %d) / [%d, %d) ms"),M.First.X,M.First.Y,M.Second.X,M.Second.Y);
    if (ActionPlot->GetVisibility().IsVisible())
    {
        Details+=FString::Printf(TEXT("\n白线当前 %lld ms    灰色动作时长 %d ms"),View.AgeMs,M.DurationMs);
        if (View.bComboWindow)
            Details+=FString::Printf(TEXT("    绿色接段 [%d, %d) ms"),M.ComboOpenMs,M.ComboCloseMs);
        if (M.EvadeFromMs>0) Details+=FString::Printf(TEXT("    蓝色闪避起点 %d ms"),M.EvadeFromMs);
    }
}

void SGHDebugInspect::Placement(const UWorld& World, int32 GuideId, const FVector& Position)
{
    if ((FlagsMask&GH::Debug::Snap) && Component.IsValid() && Component->GetWorld()==&World)
    {
        Candidate=Position;
        Guide=GuideId;
        PreviewTime=FPlatformTime::Seconds();
    }
}

void SGHDebugInspect::ViewFlags(int32 Flags)
{
    FlagsMask=Flags;
    if (!(Flags&GH::Debug::Trail)) Positions.Reset();
    if (!(Flags&GH::Debug::AI)) BeastTrails.Reset();
    if (!(Flags&GH::Debug::Snap)) PreviewTime=-1;
    ClearDrawing();
}

void SGHDebugInspect::ClearDrawing()
{
    if (Lines.IsValid()) Lines->ClearBatch(GH::Debug::MonitorBatch);
    Lines.Reset();
}

void SGHDebugInspect::Draw(AGHPlanetCharacter& Pawn)
{
    using namespace GH::Debug;
    ClearDrawing();
    auto* World=Pawn.GetWorld();
    Lines=World->GetLineBatcher(UWorld::ELineBatcherType::WorldPersistent);
    if (!Lines.IsValid()) return;
    const FVector Here=Pawn.GetActorLocation();
    const auto* Store=Component->Tuning();
    auto Line=[this](const FVector& A,const FVector& B,FLinearColor Color){
        Lines->DrawLine(A,B,Color,0,2,.25f,MonitorBatch);
    };
    auto Sphere=[this](const FVector& Center,double R,FLinearColor Color){
        Lines->DrawSphere(Center,float(R),12,Color,.25f,0,1,MonitorBatch);
    };
    const FLinearColor Teal(.04f,1,.7f), Amber(1,.6f,.06f);
    if (FlagsMask&Trail)
    {
        Positions.Add(Here);
        if (Positions.Num()>80) Positions.RemoveAt(0);
        for (int32 I=1; I<Positions.Num(); ++I) Line(Positions[I-1],Positions[I],Teal);
    }
    if (FlagsMask&Collision)
    {
        const auto* Capsule=Pawn.GetCapsuleComponent();
        Lines->DrawCapsule(Here,Capsule->GetScaledCapsuleHalfHeight(),Capsule->GetScaledCapsuleRadius(),
            Capsule->GetComponentQuat(),Teal,.25f,0,1,MonitorBatch);
    }
    if (FlagsMask&Reach) Sphere(Here,Store->Get(P::TrainingRangeCm),Amber);
    if (FlagsMask&AI)
    {
        int32 Received=0, Alive=0, Visible=0;
        double NearestSq=TNumericLimits<double>::Max();
        const double Time=FPlatformTime::Seconds();
        for (auto* Beast : TActorRange<AGHWildBeast>(World))
        {
            const auto Position=Beast->GetActorLocation();
            const double DistanceSq=FVector::DistSquared(Here,Position);
            ++Received;
            if (Beast->Health()>0)
            {
                ++Alive;
                NearestSq=FMath::Min(NearestSq,DistanceSq);
            }
            if (Visible>=12 || DistanceSq>FMath::Square(3500.)) continue;
            ++Visible;
            // 灰蓝线只表示本机看到的历史轨迹，红线表示当前追击目标。
            // 同一槽位补建时编号和代次都可能复用，轨迹按实体区分。
            auto& Path=BeastTrails.FindOrAdd(FObjectKey(Beast));
            if (Path.Encounter!=Beast->Encounter() || Time-Path.LastSample>.5) Path.Positions.Reset();
            Path.Encounter=Beast->Encounter();
            Path.LastSample=Time;
            Path.Positions.Add(Position);
            if (Path.Positions.Num()>32) Path.Positions.RemoveAt(0);
            for (int32 I=1; I<Path.Positions.Num(); ++I)
                Line(Path.Positions[I-1],Path.Positions[I],FLinearColor(.4f,.65f,1.f));
            Sphere(Position,Store->Get(P::WildDetection),Amber);
            if (const auto* Target=Beast->Target()) Line(Position,Target->GetActorLocation(),FLinearColor::Red);
        }
        for (auto It=BeastTrails.CreateIterator(); It; ++It)
            if (It.Value().LastSample!=Time) It.RemoveCurrent();
        Details+=FString::Printf(TEXT("\n野兽    本机已接收 %d 只，存活 %d 只"),Received,Alive);
        if (Alive) Details+=FString::Printf(TEXT("，最近活兽直线距离 %.1f m"),FMath::Sqrt(NearestSq)*.01);
        Details+=TEXT("\n蓝色为已观察轨迹，橙色为下次感知范围，红色为当前追击方向。");
    }
    const bool bSnap=(FlagsMask&Snap) && FPlatformTime::Seconds()-PreviewTime<.25;
    if (!bSnap && !(FlagsMask&ELayer::Building)) return;
    const auto* State=World->GetGameState<AGHGalaxyGameState>();
    if (!State) return;
    if (bSnap)
    {
        Sphere(Candidate,Store->Get(P::SnapEnter),Teal);
        Sphere(Candidate,Store->Get(P::SnapExit),Amber);
        Details+=FString::Printf(TEXT("\n本机选位辅助构件  #%d"),Guide);
    }
    TArray<const GH::Building::FPiece*,TInlineAllocator<48>> Nearby;
    for (const auto& Piece : State->Planet().Structures().Pieces())
    {
        if (!Piece.Fixed()) continue;
        if (bSnap && Piece.Id==Guide) Line(Candidate,Piece.Pose().GetLocation(),Teal);
        if (!(FlagsMask&ELayer::Building) || Nearby.Num()>=48) continue;
        const auto Pose=Piece.Pose();
        if (FVector::DistSquared(Pose.GetLocation(),Here)>FMath::Square(1600.)) continue;
        Nearby.Add(&Piece);
        Lines->DrawBox(Pose.GetLocation(),Piece.Extent(),Pose.GetRotation(),Teal,.25f,0,1,MonitorBatch);
        if (Nearby.Num()<=8) Details+=FString::Printf(TEXT("   #%d"),Piece.Id);
    }
    for (const auto* Lower : Nearby)
        for (const auto* Upper : Nearby)
            if (Lower!=Upper && Lower->Supports(*Upper)) Line(Lower->Pose().GetLocation(),Upper->Pose().GetLocation(),Amber);
}
