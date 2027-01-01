#pragma once

#include "Widgets/SCompoundWidget.h"

class FGHCamera;
enum class EGHBuildAction : uint8;
namespace GH::Pack { struct FBinding; }

namespace GH::Building
{
    class FBuildingView;
    struct FBuildGesture;

    // 建造面板只请求宿主处理取点、工具切换和镜头操作，不接管地表或背包状态。
    class SBuildSurface : public SCompoundWidget
    {
    public:
        virtual bool CanPlace() const = 0;
        virtual FReply SelectAction(EGHBuildAction Action, bool bKeepBagOpen) = 0;
        virtual FReply UseChoice(const Pack::FBinding& Choice) = 0;
        virtual FReply SelectUnavailable(FText Reason) = 0;
        virtual FReply SwitchBlueprintMode(bool bEntering) = 0;

        virtual const FGHCamera& BuildCamera() const = 0;
        virtual const FBuildingView& BuildingView() const = 0;
        virtual bool IsBuildAdjusting(const FKey& Key) const = 0;
        virtual FVector2D AimPoint() const = 0;
        virtual void SampleDrag(FBuildGesture& Gesture, FVector2D Position) const = 0;
        virtual bool PlacementRay(FVector2D Position, FVector& Eye, FVector& Aim, bool bBox) const = 0;
        virtual void UnlockPlacement() = 0;
    };
}
