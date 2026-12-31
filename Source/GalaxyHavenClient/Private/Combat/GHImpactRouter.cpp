#include "Combat/GHImpactRouter.h"
#include "Combat/GHHitProfile.h"
#include "Action/GHActions.h"
#include "Combat/GHCombatTarget.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Settings/GHPlayerSettings.h"
#include "GameFramework/GameStateBase.h"
#include "Planet/GHPlanetCharacter.h"
#include "Combat/GHRangedComponent.h"
#include <utility>

void UGHImpactRouter::Blade(AGHPlanetCharacter& Pawn, const FGHActionView& View, FVector Base, FVector Tip)
{
    const double Now = GetWorld()->GetTimeSeconds();
    if (View.Frame.Motion == EGHMotion::Charge)
    {
        // 一次按压只保留一条随剑身移动的闪光，不把它计入挥砍轨迹和接触检测。
        if (auto* Light = Blades.FindByPredicate([&](const FBlade& B) {
            return B.Pawn.Get()==&Pawn && B.Life==View.Life && B.ChargePress==View.Frame.PressId;
        }))
        {
            Light->Base = Base;
            Light->Tip = Tip;
            return;
        }
        const double Start = Now - .001*(View.HeldMs-View.Frame.Timing.FullMs);
        Blades.Add(FBlade{&Pawn,View.Life,View.Frame.Instance,Start,.001*ChargeFlashMs,Base,Tip,
            false,false,View.Frame.PressId});
        return;
    }
    if (GH::Debug::Enabled()) TraceContact(Pawn,View,Base,Tip);
    const double Duration = .001*Value(EGHParam::TrailMs);
    if (Duration<=0) return;
    if (Blades.Num()>=64) Blades.RemoveAt(0,1,EAllowShrinking::No);
    Blades.Add(FBlade{&Pawn,View.Life,View.Frame.Instance,Now,Duration,Base,Tip,
        View.Frame.Motion==EGHMotion::Heavy,View.Frame.Combo==GH::Melee::SwordSteps});
}

void UGHImpactRouter::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    UGHActions::Impact.AddUObject(this,&UGHImpactRouter::Receive);
    UGHRangedComponent::SurfaceHit.AddUObject(this,&UGHImpactRouter::HitSurface);
}

void UGHImpactRouter::Deinitialize()
{
    UGHActions::Impact.RemoveAll(this);
    UGHRangedComponent::SurfaceHit.RemoveAll(this);
    ClearMarks();
    OnImpactShake.Clear();
    OnTargetReaction.Clear();
    Sources.Reset();
    Cues.Reset();
    Blades.Reset();
    Pending.Reset();
    Voices.Reset();
    Contacts.Reset();
    Samples.Reset();
    Super::Deinitialize();
}

TStatId UGHImpactRouter::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(UGHImpactRouter,STATGROUP_Tickables);
}

bool UGHImpactRouter::IsTickable() const
{
    return !Sources.IsEmpty() || !Pending.IsEmpty() || !Cues.IsEmpty() || !Blades.IsEmpty() ||
        !Voices.IsEmpty() || !Marks.IsEmpty();
}

float UGHImpactRouter::Value(EGHParam Id) const
{
    return float(GH::Debug::Read(GetWorld(),Id));
}

float UGHImpactRouter::ComfortScale() const
{
    return Comfort == 0 ? 1.f : Comfort == 1 ? .3f : 0.f;
}

FText UGHImpactRouter::CycleComfort()
{
    Comfort = (Comfort+1)%3;
    if (Comfort == 1) return INVTEXT("战斗镜震与闪光已减弱");
    if (Comfort == 2) return INVTEXT("战斗镜震与闪光已关闭");
    return INVTEXT("战斗镜震与闪光已恢复");
}

FString UGHImpactRouter::Summary() const
{
    auto Text = FString::Printf(TEXT("命中 %d（自己 %d） 挥空 %d 收到 %d 去重 %d 过期 %d 换代 %d\n"
        "末次 #%lld 实扣 %d 延迟 %lldms  镜震 %d 声音 %d 受击 %d 特效 %d 飘字 %d"),
        Counts.Hits,Counts.LocalHits,Counts.Misses,Counts.Received,Counts.Duplicates,Counts.Expired,Counts.Stale,
        LastSeq,LastDamage,LastAge,Counts.Shakes,Counts.Sounds,Counts.Reactions,Counts.Bursts,Counts.Numbers);
    if (const auto* S = SelectedSample())
    {
        Text += FString::Printf(TEXT("\n回看 #%lld  生命 %d / 目标 %d  按压 %d / 动作 %d  参数版 %d  %s %s  实扣 %d"
            "\n服务器 %lld ms  到达 +%lld ms  距离 %.1f cm  高差 %.1f cm  偏角 %.1f°"),
            S->Sequence,S->Life,S->Encounter,S->Press,S->Instance,S->Revision,
            *StaticEnum<EGHImpactOutcome>()->GetNameStringByValue(int64(S->Outcome)),
            *StaticEnum<EGHMissReason>()->GetNameStringByValue(int64(S->Reason)),S->Applied,
            S->Server,S->Age,S->Distance,S->Height,S->Angle);
        if (S->Radius>0.)
        {
            int32 Best = 0;
            const float Closest = ClosestGap(*S,Best);
            if (Closest<MAX_flt)
                Text += FString::Printf(TEXT("\n客户端采样最近点相对接触起点 %+d ms，距代理球面 %+.1f cm"),Best,Closest);
        }
    }
    return Text;
}

float UGHImpactRouter::ClosestGap(const FSample& Sample, int32& Offset) const
{
    float Closest = MAX_flt;
    for (const auto& C : Contacts)
    {
        if (!Sample.Matches(C)) continue;
        const auto Near = FMath::ClosestPointOnSegment(Sample.Center,C.Start,C.End);
        const float Gap = float(FVector::Distance(Near,Sample.Center))-Sample.Radius;
        if (Gap<Closest)
        {
            Closest = Gap;
            Offset = C.OffsetMs;
        }
    }
    return Closest;
}

const UGHImpactRouter::FSample* UGHImpactRouter::SelectedSample() const
{
    if (Samples.IsEmpty()) return nullptr;
    const int32 Index = int32(Value(EGHParam::InspectShot));
    return Index>=1 && Index<=Samples.Num() ? &Samples.Last(Index-1) : nullptr;
}

void UGHImpactRouter::Record(AGHPlanetCharacter& Pawn, const FGHImpactEvent& E)
{
    if (Samples.Num()==32) Samples.RemoveAt(0,1,EAllowShrinking::No);
    auto& S = Samples.Add_GetRef(FSample{
        .Pawn = &Pawn, .Other = E.Other.Get(), .Life = E.Life, .Encounter = E.Encounter,
        .Press = E.OriginPress, .Instance = E.Instance, .Revision = E.RuleRevision, .Applied = E.Applied,
        .Sequence = E.EventSeq, .Server = E.ServerMs, .Age = LastAge,
        .Distance = E.DistanceCm, .Angle = E.AngleDeg, .Height = E.HeightCm,
        .Point = E.Point, .Outcome = E.Outcome, .Reason = E.Reason
    });
    if (!S.Other.IsValid() || E.Source!=EGHImpactSource::Melee || E.Outcome==EGHImpactOutcome::Cancelled) return;
    // 贴身剑击的接触点会截到原点，代理球仍按完整半径绘制。
    S.Radius = float(E.MeleeSector.Z);
    const double Distance = FVector2D(S.Distance,S.Height).Size();
    S.Center = S.Point-E.Normal*(E.bSword ? FMath::Min(Distance,E.MeleeSector.Z) : E.MeleeSector.Z);
    S.Origin = S.Center+E.Normal*Distance;
    S.Up = Pawn.GetActorUpVector();
    const auto& Frame = Pawn.Actions().AuthorityFrame();
    if (Frame.Instance!=E.Instance || Frame.StrikeUp.IsNearlyZero() || Frame.StrikeDirection.IsNearlyZero()) return;
    S.Forward = Frame.StrikeForward(S.Up);
    S.Reach = float(E.MeleeSector.X);
    S.HalfAngle = float(E.MeleeSector.Y);
}

void UGHImpactRouter::TraceContact(AGHPlanetCharacter& Pawn, const FGHActionView& View, FVector Start, FVector End)
{
    if (!View.Frame.OriginPress || View.Frame.BeginMs<=0) return;
    if (Contacts.Num()==256) Contacts.RemoveAt(0,1,EAllowShrinking::No);
    Contacts.Add(FContact{&Pawn,View.Life,View.Frame.OriginPress,int32(View.AgeMs)-View.Frame.BeginMs,Start,End});
}

// 两个 64 位滑动掩码。允许 128 条内的乱序，窗口之外的旧包不重放。
bool UGHImpactRouter::FSource::Accept(int64 SequenceId)
{
    if (SequenceId <= 0) return false;
    if (SequenceId > Last)
    {
        const int64 Gap = SequenceId-Last;
        if (Gap >= 128) Mask[0] = Mask[1] = 0;
        else if (Gap >= 64)
        {
            Mask[1] = Mask[0] << (Gap-64);
            Mask[0] = 0;
        }
        else
        {
            Mask[1] = (Mask[1] << Gap) | (Mask[0] >> (64-Gap));
            Mask[0] <<= Gap;
        }
        Last = SequenceId;
    }
    const int64 Delta = Last-SequenceId;
    if (Delta >= 128) return false;
    auto& Word = Mask[Delta/64];
    const uint64 Bit = uint64(1) << (Delta%64);
    if (Word & Bit) return false;
    Word |= Bit;
    return true;
}

// 等待目标复制期间也可能换控。公开事件不能变成本人的镜震或飘字。
static bool CurrentImpact(const AGHPlanetCharacter& Pawn, const FGHActionEpoch& Epoch)
{
    return Epoch.Control ? Epoch.Matches(Pawn) : !Pawn.IsLocallyControlled() && Pawn.Actions().Life() == Epoch.Life;
}

bool UGHImpactRouter::FCue::IsCurrent() const
{
    return Pawn.IsValid() && Other.IsValid() && CurrentImpact(*Pawn, Epoch) &&
        GH::Combat::Generation(Other.Get()) == Encounter;
}

UGHImpactRouter::FAimHints UGHImpactRouter::TakeAimHints(AGHPlanetCharacter& Pawn)
{
    // 离开地表视角期间可能换控或复活。只消费该角色当前控制期的个人提示。
    auto* Source = Sources.Find(&Pawn);
    if (!Source) return {};
    const auto Hints = std::exchange(Source->Hints, {});
    return Source->Epoch.Matches(Pawn) ? Hints : FAimHints{};
}

void UGHImpactRouter::Receive(AGHPlanetCharacter& Pawn, const FGHImpactEvent& Event)
{
    if (Pawn.GetWorld()!=GetWorld() || GetWorld()->GetNetMode()!=NM_Client) return;
    ++Counts.Received;
    const auto* Other = Event.Other.Get();
    if (Pawn.Actions().Life() < Event.Life || (IsValid(Other) && GH::Combat::Generation(Other) < Event.Encounter))
    {
        // 角色与目标的属性可能晚于事件。等同一 Actor 的复制代次，禁止按距离猜另一个目标。
        if (Pending.Num() == 32)
        {
            Pending.RemoveAt(0,1,EAllowShrinking::No);
            ++Counts.Expired;
        }
        auto& Wait = Pending.AddDefaulted_GetRef();
        Wait.Pawn = &Pawn;
        Wait.Other = Event.Other.Get();
        Wait.Event = Event;
        Wait.Event.Other = nullptr;
        Wait.Until = GetWorld()->GetTimeSeconds()+Value(EGHParam::ExpireMs)*.001;
        return;
    }
    if (!CurrentImpact(Pawn, Event))
    {
        ++Counts.Stale;
        return;
    }
    auto& Source = Sources.FindOrAdd(&Pawn);
    if (Source.Epoch != Event)
    {
        Source = {};
        Source.Epoch = Event;
    }
    if (!Source.Accept(Event.EventSeq))
    {
        ++Counts.Duplicates;
        return;
    }
    Present(Pawn,Event,Source);
}

void UGHImpactRouter::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
    const double Now = GetWorld()->GetTimeSeconds();
    if (!Marks.IsEmpty()) UpdateMarks(Now);
    for (int32 I = Pending.Num()-1; I>=0; --I)
    {
        auto& Wait = Pending[I];
        if (!Wait.Pawn.IsValid() || !Wait.Other.IsValid() || Now >= Wait.Until) ++Counts.Expired;
        else
        {
            if (Wait.Pawn->Actions().Life()<Wait.Event.Life || GH::Combat::Generation(Wait.Other.Get())<Wait.Event.Encounter) continue;
            Wait.Event.Other = Wait.Other.Get();
            --Counts.Received;
            Receive(*Wait.Pawn,Wait.Event);
        }
        Pending.RemoveAtSwap(I,1,EAllowShrinking::No);
    }
    for (auto It=Sources.CreateIterator(); It; ++It)
        if (!It.Key().IsValid() || !CurrentImpact(*It.Key(), It.Value().Epoch)) It.RemoveCurrent();
    Cues.RemoveAllSwap([Now](const FCue& Cue)
    {
        return Now-Cue.Start >= FMath::Max(Cue.Number,Cue.Burst) || !Cue.IsCurrent();
    },EAllowShrinking::No);
    Blades.RemoveAll([Now](const FBlade& B)
    {
        if (Now-B.At>=B.Duration || !B.Pawn.IsValid() || B.Pawn->Actions().Life()!=B.Life ||
            B.Pawn->HeldItem()!=EGHHeldItem::Sword || B.Pawn->GetTraversal()!=EGHTraversal::None) return true;
        const auto& Frame = B.Pawn->Actions().View().Frame;
        return B.ChargePress ? Frame.PressId!=B.ChargePress || Frame.Motion!=EGHMotion::Charge :
            Frame.Instance!=B.Instance;
    });
    if (!Voices.IsEmpty()) UpdateVoices();
}

void UGHImpactRouter::Present(AGHPlanetCharacter& Pawn, const FGHImpactEvent& E, FSource& Source)
{
    GH::Hit::FSample Sample(TEXT("Present"));
    using P = EGHParam;
    using O = EGHImpactOutcome;
    const auto* Game = GetWorld()->GetGameState();
    const double Now = GetWorld()->GetTimeSeconds();
    LastAge = FMath::Max<int64>(0,FMath::FloorToInt64(1000.*(Game ? Game->GetServerWorldTimeSeconds() : Now))-E.ServerMs);
    LastSeq = E.EventSeq;
    LastDamage = E.Applied;
    if (GH::Debug::Enabled()) Record(Pawn,E);
    if (LastAge >= Value(P::ExpireMs))
    {
        ++Counts.Expired;
        return;
    }
    const bool bLocal = Pawn.IsLocallyControlled();
    if (E.Outcome==O::Cancelled || E.Outcome==O::Evaded) return;
    auto* Other = E.Other.Get();
    if (E.Encounter<=0 || !IsValid(Other) || Other->GetWorld()!=GetWorld() || GH::Combat::Generation(Other)!=E.Encounter)
    {
        ++Counts.Stale;
        return;
    }
    if (E.Outcome==O::Miss)
    {
        ++Counts.Misses;
        if (bLocal && E.Reason==EGHMissReason::Range) Source.Hints.bTooFar = true;
        return;
    }
    const bool bIncoming = E.Source==EGHImpactSource::Counter;
    const bool bRangedHit = E.Source==EGHImpactSource::Arrow || E.Source==EGHImpactSource::Firearm;
    const bool bGuard = E.Outcome==O::Blocked || E.Outcome==O::Parried || E.Outcome==O::GuardBroken;
    if (!bGuard && E.Applied<=0 && E.Absorbed<=0) return;
    const int32 Grade = E.Outcome==O::GuardBroken || E.Tier>=2 ? 2 :
        bIncoming || bRangedHit || E.Combo==GH::Melee::LightSteps(E.bSword) || E.Tier==1 ? 1 : 0;
    const bool bFresh = LastAge <= Value(P::FreshMs);
    const float Stop = bFresh ? Value(Grade==2 ? P::StrongStopMs : Grade==1 ? P::MidStopMs : P::WeakStopMs) : 0.f;
    const float Hold = Stop*.001f*Value(P::VictimStopScale);
    // 远程回执稍晚到达时保留命中闪光与受击起势，不补播过期镜震。
    const bool bShowContact = bFresh || (bRangedHit && LastAge <= 250);
    const float Late = bShowContact ? 0.f : LastAge*.001f;
    const float React = Value(P::AnimReactMs)*.001f * (bRangedHit ? 1.35f+.2f*E.Tier : 1.f);
    const float Strength = bRangedHit ? .84f+.08f*E.Tier : .55f+.225f*Grade;
    if (!bIncoming)
    {
        ++Counts.Hits;
        if (bLocal)
        {
            ++Counts.LocalHits;
            if (E.Source==EGHImpactSource::Arrow) Source.Hints.bArrow = true;
            if (E.Source==EGHImpactSource::Firearm) Source.Hints.bFirearm = true;
        }
        if (Stop>0 && !bRangedHit && E.EventSeq>Source.Sequence)
        {
            Source.Press = E.OriginPress;
            Source.Instance = E.Instance;
            Source.Sequence = E.EventSeq;
            // 从实际命中时刻计时，回执在路上和等待网格更新的时间不再重复顿帧。
            Source.StopUntil = Now + (Stop-float(LastAge))*.001;
        }
        if (!E.bDowned && Late<React)
        {
            OnTargetReaction.Broadcast(*Other, FGHTargetReaction{E.Normal,Strength,Hold,React,Late,Grade==2,bRangedHit});
            ++Counts.Reactions;
        }
    }
    else if (!E.bDowned && Late<React)
    {
        // 反击接触点是服务器命中时的角色局部坐标。网络延迟期间角色转身也不改变来袭方向。
        const FVector Local = E.LocalPoint.IsNearlyZero() ? Pawn.GetActorQuat().UnrotateVector(E.Normal) : FVector(E.LocalPoint);
        Source.ReactionClip = NAME_None;
        if (E.Applied > 0 && (E.Outcome == O::Hit || E.Outcome == O::GuardBroken))
        {
            Source.ReactionClip = FMath::Abs(Local.X) >= FMath::Abs(Local.Y)
                ? (Local.X >= 0 ? TEXT("HitFront") : TEXT("HitBack"))
                : (Local.Y >= 0 ? TEXT("HitRight") : TEXT("HitLeft"));
        }
        const float Scale = E.Outcome==O::Parried ? -.5f : E.Outcome==O::Blocked ? .5f :
            E.Outcome==O::GuardBroken ? 1.5f : 1.f;
        Source.Reaction = FVector2f(Local.X,Local.Y).GetSafeNormal()*Scale;
        if (Source.Reaction.IsNearlyZero()) Source.Reaction.X = Scale;
        Source.ReactionAt = Now-Late;
        // 方向片长 0.8 秒，沿用回弹时长参数对播放速度的调节。
        Source.Duration = Source.ReactionClip.IsNone() ? React : React * (.8f/.24f);
        Source.Hold = Hold;
        ++Counts.Reactions;
    }

    AActor* Target = bIncoming ? static_cast<AActor*>(&Pawn) : Other;
    const FVector Point = Target->GetActorTransform().TransformPosition(E.LocalPoint);
    // 本机箭声随准星提示一起消费。
    if (!bLocal || E.Source!=EGHImpactSource::Arrow)
        Sound(bGuard ? (E.Outcome==O::GuardBroken ? EAudio::Break : EAudio::Block) :
            bRangedHit ? EAudio::Ranged : E.bSword ? EAudio::Slice : EAudio::Punch,Point,Grade,bLocal);
    if (bLocal && bFresh && OnImpactShake.IsBound())
    {
        FGHImpactShake Shake;
        Shake.Degrees = Value(Grade==2 ? P::StrongShakeDeg : Grade==1 ? P::MidShakeDeg : P::WeakShakeDeg);
        Shake.Duration = Value(Grade==2 ? P::StrongShakeMs : Grade==1 ? P::MidShakeMs : P::WeakShakeMs)*.001;
        Shake.Side = FMath::Clamp(FVector::DotProduct(Pawn.GetActorRightVector(),E.Normal) +
            (E.Combo==2 ? -.5 : .5),-1.,1.);
        OnImpactShake.Broadcast(Pawn, Shake);
        if (Shake.bPlayed)
        {
            ++Counts.Shakes;
            if (!bIncoming) ++Counts.AttackShakes;
        }
    }

    const float Burst = bShowContact ? Value(P::BurstMs)*.001f : 0.f;
    const auto* Options = UGHPlayerSettings::For(GetWorld());
    const float Number = bLocal && (!Options || Options->On(GH::Options::EId::Damage)) && (E.Applied>0 || bGuard) ? Value(P::NumberMs)*.001f : 0.f;
    if (Burst<=0 && Number<=Late) return;
    if (Cues.Num()>=32)
    {
        int32 Index = Cues.IndexOfByPredicate([](const FCue& Item){ return Item.Number<=0; });
        Cues.RemoveAt(Index<0 ? 0 : Index,1,EAllowShrinking::No);
    }
    auto& Cue = Cues.AddDefaulted_GetRef();
    Cue.Pawn = &Pawn;
    Cue.Other = Other;
    Cue.Epoch = E;
    Cue.Encounter = E.Encounter;
    Cue.Lane = int32(E.EventSeq%3)-1;
    Cue.Grade = Grade;
    Cue.Normal = E.Normal;
    Cue.Source = E.Source;
    Cue.LocalPoint = E.LocalPoint;
    Cue.bIncoming = bIncoming;
    Cue.bSword = E.bSword;
    if (E.bSword)
    {
        Cue.bHeavy = E.Tier > 0;
        // 命中沿本刀最近一次有效的剑尖运动方向切开。远端尚未采到剑轨时按出招方向补足。
        const FVector Across = Pawn.GetActorRightVector() * (E.Combo%2 ? -1. : 1.);
        Cue.Slash = (Across - Pawn.GetActorUpVector() * (Cue.bHeavy ? 1.5 : .45)).GetSafeNormal();
        const FBlade* Next = nullptr;
        for (int32 I=Blades.Num()-1; I>=0; --I)
        {
            const auto& B = Blades[I];
            if (B.ChargePress || B.Pawn.Get()!=&Pawn || B.Life!=E.Life || B.Instance!=E.Instance) continue;
            if (Next && FVector::DistSquared(Next->Tip,B.Tip)>16.)
            {
                Cue.Slash = (Next->Tip-B.Tip).GetSafeNormal();
                break;
            }
            Next = &B;
        }
    }
    Cue.bGuard = bGuard;
    Cue.bDowned = E.bDowned;
    Cue.Start = Now-Late;
    Cue.Burst = Burst;
    if (E.bSword) Cue.Burst *= Cue.bHeavy ? 1.8f : 1.5f;
    if (bRangedHit) Cue.Burst *= Grade == 2 ? 1.8f : 1.4f;
    Cue.Number = Number;
    Cue.Size = Strength*Value(P::EffectScale);
    Cue.Rise = Value(P::NumberRiseCm);
    if (Burst>0 && Cue.Size>0) ++Counts.Bursts;
    if (Number>Late)
    {
        if (bGuard) Cue.Label = E.Outcome==O::Blocked ? TEXT("格挡 ") : E.Outcome==O::Parried ? TEXT("招架") : TEXT("破防 ");
        if (E.Applied>0) Cue.Label += FString::FromInt(E.Applied);
        ++Counts.Numbers;
    }
}

FGHImpactPose UGHImpactRouter::Pose(AGHPlanetCharacter& Pawn, const FGHActionView& View, bool bStrike)
{
    FGHImpactPose PoseData;
    auto* Source = Sources.Find(&Pawn);
    const FGHActionEpoch Epoch(Pawn.IsLocallyControlled() ? Pawn.ControlId() : 0, View.Life);
    if (bStrike && View.Frame.Instance>0)
    {
        if (!Source || Source->Epoch != Epoch)
        {
            Source = &Sources.FindOrAdd(&Pawn);
            *Source = {};
            Source->Epoch = Epoch;
        }
        const auto& Frame = View.Frame;
        const int32 Key = Frame.OriginPress ? Frame.OriginPress : -Frame.Instance;
        if (Source->Swing!=Key && View.AgeMs>=Frame.BeginMs/3 && View.AgeMs<FMath::Max(Frame.EndMs,Frame.DurationMs/2))
        {
            Source->Swing = Key;
            Sound(Frame.bSword ? EAudio::Slash : EAudio::Swing,Pawn.GetActorLocation(),
                Frame.Tier>=2 ? 2 : Frame.Combo==GH::Melee::LightSteps(Frame.bSword) || Frame.Tier==1 ? 1 : 0,Pawn.IsLocallyControlled());
        }
    }
    if (!Source || Source->Epoch != Epoch) return PoseData;
    const double Now = GetWorld()->GetTimeSeconds();
    if (bStrike && Source->Sequence && Now<Source->StopUntil &&
        (!Source->Press || Source->Press==View.Frame.OriginPress) &&
        (Source->Instance==View.Frame.Instance || (View.bPredicted && Source->Press)))
    {
        PoseData.Sequence = Source->Sequence;
        PoseData.StopMs = float((Source->StopUntil-Now)*1000.);
    }
    const float Elapsed = Now-Source->ReactionAt;
    if (Source->Duration>0 && Elapsed<Source->Duration+Source->Hold)
    {
        const float T = FMath::Max(0.f,Elapsed-Source->Hold)/Source->Duration;
        const float Weight = (1.f-T*T)*Value(EGHParam::AnimReactWeight);
        PoseData.Back = Source->Reaction.X*Weight;
        PoseData.Side = Source->Reaction.Y*Weight;
        PoseData.ReactionClip = Source->ReactionClip;
        PoseData.ReactionPhase = T;
        PoseData.ReactionWeight = FMath::Min(1.f,Weight/.35f);
    }
    return PoseData;
}
