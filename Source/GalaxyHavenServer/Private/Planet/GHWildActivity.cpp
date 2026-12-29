#include "Planet/GHWildlife.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHWildBeast.h"

void UGHWildlife::Sleep(FWalker& Walker)
{
    auto* Beast = Walker.Beast.Get();
    if (!Beast) return;
    if (Walker.Permit)
    {
        Pack.Release(*Walker.Permit);
        Walker.Permit.Reset();
    }
    if (Walker.MonsterId)
    {
        auto& Rest = Walker.Rest.Emplace();
        Rest.Pose = GH::AI::FSpawnPose{Beast->GetActorLocation(), Beast->GetActorForwardVector()};
        Rest.Health = Beast->Health();
        Rest.LifeHealth = Beast->HealthLimit();
        Rest.Generation = Beast->Encounter();
        Rest.Phase = Beast->Phase();
        // 空服关闭时旧玩家、预警、路径和追击目标全部失效，生命与倒地时钟仍属同一槽位。
        if (Rest.Phase != EGHWildPhase::Roam && Rest.Phase != EGHWildPhase::Down)
            Rest.Phase = EGHWildPhase::Return;
        Rest.PhaseStart = Beast->PhaseStart;
        Rest.PhaseDuration = Beast->PhaseDuration;
        Rest.HealAfter = Beast->HealAfter;
        Walker.ResetPursuit();
        if (bTrace) UE_LOG(LogTemp, Display, TEXT("Wild sleep id=%d generation=%d hp=%d"),
            Beast->GetNumber(), Rest.Generation, Rest.Health);
    }
    Beast->WindupEnded.Unbind();
    Beast->DirectHit.Unbind();
    Beast->Defeated.Unbind();
    Walker.Beast.Reset();
    Beast->Destroy();
}

bool UGHWildlife::UpdateActivity(int32 Index, double Now)
{
    auto& Walker = Herd[Index];
    if (const auto* Beast = Walker.Beast.Get())
    {
        // 玩家离开活跃圈后留到预取圈外再休眠。仍有交互或正在下落的个体继续保留接触区。
        if (Scene->HasObserver(Beast->GetActorLocation(), true) || Scene->HasObserver(Walker.Home, true)) return true;
        if (Beast->Health() > 0 && (Beast->Target() || Beast->bResolvingBite || Beast->StaggerEnd() ||
            Beast->NextPoisonTime() || Walker.Permit || Walker.FallSpeed > 0. ||
            Beast->Phase() == EGHWildPhase::Windup || Beast->Phase() == EGHWildPhase::Recover)) return true;
        Sleep(Walker);
        return false;
    }

    if (Walker.SiteId == INDEX_NONE || Now < Walker.RetryAt || (!Scene->HasObserver(Walker.Home, false) &&
        (!Walker.Rest || !Walker.Rest->Pose || !Scene->HasObserver(Walker.Rest->Pose->CenterCm, false)))) return false;

    TOptional<GH::AI::FSpawnPose> Pose;
    const bool bRestoring = Walker.Rest.IsSet();
    if (Walker.Rest)
    {
        const auto RestStatus = InspectRest(*Walker.Rest);
        if (RestStatus == EHomeStatus::Pending || RestStatus == EHomeStatus::Invalid) return false;
        if (RestStatus == EHomeStatus::Valid) Pose = Walker.Rest->Pose;
    }
    EHomeStatus Status = EHomeStatus::Valid;
    const bool bRelocating = bRestoring && !Pose;
    if (!Pose)
    {
        Pose = FindHome(Walker, Index, Walker.Rest ? Walker.Rest->Generation : 1, Status);
        if (!Pose)
        {
            RetryHome(Walker, Status);
            return false;
        }
    }
    if (!CommitBirth(Index, Walker.MonsterId, *Pose))
    {
        if (IsCurrent(Scene.Get())) Walker.RetryAt = Now + 1.;
        return false;
    }
    if (bRelocating) Walker.FallSpeed = 0.;
    if (Status == EHomeStatus::Rebind) Walker.Home = Pose->CenterCm;
    if (bTrace) UE_LOG(LogTemp, Display, TEXT("Wildlife %s id=%d monster=%d generation=%d site=%d xyz=%.1f,%.1f,%.1f hp=%d"),
        bRestoring ? TEXT("wake") : TEXT("birth"), Index + 1, Walker.MonsterId, Walker.Beast->Encounter(),
        Walker.SiteId, Pose->CenterCm.X, Pose->CenterCm.Y, Pose->CenterCm.Z, Walker.Beast->Health());
    return true;
}
