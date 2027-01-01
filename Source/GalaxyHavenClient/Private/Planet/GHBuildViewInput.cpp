#include "UI/Surface/SGHPlanetView.h"
#include "Debug/GHDebug.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Building/SGHBlueprintPanel.h"

bool SGHPlanetView::UsingBuildView() const
{
    return Camera.OnSurface() && Walker.IsValid() && Walker->Construction() && !Modes.PanelOpen() &&
        (Modes.Building() || (BlueprintActive() && Blueprints->Aiming()));
}

void SGHPlanetView::SampleDrag(GH::Building::FBuildGesture& Gesture, FVector2D Position) const
{
    if (DragViewFrame == MAX_uint64) return;
    // 先消费指针位移。镜头独立运动时不采样，退化视角下的输入也不会留到下一帧。
    const auto Delta = Gesture.Consume(Position,GH::Debug::Read(Player->GetWorld(),EGHParam::BuildPixels),
        Preferences->Get(GH::Options::EId::Scale));
    if (Delta.IsZero()) return;
    const auto Shift = DragView.WorldDelta(Gesture.Frame.End,Delta);
    if (!Shift.IsZero()) Gesture.Frame.Advance(Gesture.Ray,DragView.Eye,Shift);
}

bool SGHPlanetView::PlacementRay(FVector2D Position, FVector& Eye, FVector& Aim, bool bBox) const
{
    // 框选使用屏幕坐标，不接收放置时固定的落点。
    if (bBox) return AimRay(Position,Eye,Aim);
    if (BuildFocus.Pinned())
    {
        Eye = BuildFocus.Target()->Eye;
        Aim = BuildFocus.Target()->Aim;
        return true;
    }
    if (!AimRay(Position,Eye,Aim)) return false;
    if (Modes.Placing() || (BlueprintActive() && Blueprints->Placing())) BuildFocus.Stabilize(Eye,Aim);
    return true;
}

void SGHPlanetView::ResetBuildView()
{
    Construction.LastPoint.Reset();
    EndBuildAdjustment();
    BuildFocus.Reset();
}
