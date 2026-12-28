#include "Building/GHBuildFocus.h"

using namespace GH::Building;

void FBuildFocus::Stabilize(FVector Eye, FVector& Aim) const
{
    // 只过滤同一视点下的接缝抖动。沿用旧射线让预览和专服仍以同一命中复算。
    if (!Current || !Current->TargetId || !Eye.Equals(Current->Eye,.01)) return;
    constexpr double Tolerance = Module::PitchCm * .1;
    const double Depth = (Current->Point-Eye).Dot(Current->Aim);
    if (Depth > 0. && (Aim-Current->Aim).SizeSquared()*Depth*Depth < Tolerance*Tolerance)
        Aim = Current->Aim;
}

void FBuildFocus::Track(const FTarget& Next)
{
    if (Pinned()) return;
    if (Next.Aim.IsNormalized()) Current = Next;
    else Current.Reset();
}

void FBuildFocus::Update(const FGHBuildRequest& Request, EPlacement& Result)
{
    if (!Pinned()) return Track({Request.Eye,Request.Aim,Request.Hit,Request.TargetId,Request.SnapEnds.X});
    // 锁定后若其他玩家拆掉宿主或改动地形，不能沿旧射线把材料装到后面的物体上。
    if (Result == EPlacement::Ready && (!Current || Current->TargetId != Request.TargetId ||
        Current->SnapEnd != Request.SnapEnds.X || (!Request.TargetId && !Current->Point.Equals(Request.Hit,1.))))
        Result = EPlacement::Stale;
}
