#pragma once

#include "Widgets/SCompoundWidget.h"

class FGHCamera;
enum class EGHBuildAction : uint8;
namespace GH::Pack { struct FBinding; }

namespace GH::Building
{
    // 建造面板只请求宿主处理取点、工具切换和镜头操作，不接管地表或背包状态。
    class SBuildSurface : public SCompoundWidget
    {
    public:
        virtual bool CanBuild() const = 0;
        virtual FReply SelectAction(EGHBuildAction Action, bool bKeepBagOpen) = 0;
        virtual FReply UseChoice(const Pack::FBinding& Choice) = 0;
        virtual FReply SelectUnavailable(FText Reason) = 0;
        virtual FReply SwitchBlueprintMode(bool bRestoreLook) = 0;

        virtual const FGHCamera& BuildCamera() const = 0;
        virtual bool IsMouseLook() const = 0;
        virtual bool IsBuildRotating() const = 0;
        virtual bool IsBuildLocked() const = 0;
        virtual bool IsBuildFlying() const = 0;
        virtual FVector2D AimPoint() const = 0;
        virtual bool PlacementRay(FVector2D Position, FVector& Eye, FVector& Aim, bool bDrag) const = 0;
        virtual void ResetBuildView(bool bKeepCamera = false) = 0;
        virtual void UnlockPlacement() = 0;
    };
}
