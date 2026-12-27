#include "Building/GHBuildFocus.h"

using namespace GH::Building;

void FBuildFocus::PinCamera(const FGHBuildRequest* End)
{
    if (!Current || Locked()) return;
    if (End)
    {
        Current->Point = End->Hit;
        Current->TargetId = End->TargetId;
    }
    Pin = EPin::Camera;
}

void FBuildFocus::Track(FVector Eye, FVector Aim, const FGHBuildRequest& Hit)
{
    if (Pinned()) return;
    if (Aim.IsNormalized()) Current = FTarget{Eye,Aim,Hit.Hit,Hit.TargetId};
    else Current.Reset();
}

void FBuildFocus::Update(const FGHBuildRequest& Request, EPlacement& Result)
{
    if (!Pinned()) return Track(Request.Eye, Request.Aim, Request);
    // 锁定后若其他玩家拆掉宿主或改动地形，不能沿旧射线把材料装到后面的物体上。
    if (Result == EPlacement::Ready && (!Current || Current->TargetId != Request.TargetId ||
        (!Request.TargetId && !Current->Point.Equals(Request.Hit,1.))))
        Result = EPlacement::Stale;
}
