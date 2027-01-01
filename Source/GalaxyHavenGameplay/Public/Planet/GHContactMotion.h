#pragma once

#include "CoreMinimal.h"

class AActor;
class UPrimitiveComponent;

namespace GH::Planet
{
    struct FRigidVelocity
    {
        FVector Center, Linear, Angular;
        static FRigidVelocity Capture(const UPrimitiveComponent& Body);
        FVector At(FVector Point) const { return Linear + Angular.Cross(Point - Center); }
    };

    // 临时停止模拟时仍保留碰撞与动量。分裂和关闭场景也从这里读取速度。
    struct FContactMotion
    {
        TOptional<FRigidVelocity> Held;
        bool bWasMoving = false;
        FRigidVelocity Read(const UPrimitiveComponent& Body) const
        {
            return Held ? *Held : FRigidVelocity::Capture(Body);
        }
        UPrimitiveComponent* PrepareStep(AActor& Owner, double Seconds);
    };
    void ApplyGravity(UPrimitiveComponent& Body);
    // 地形尚未就绪时忽略物理复制。岩块和残件都走这一步，再交给引擎同步。
    inline bool AcceptReplicatedMotion(AActor& Actor, FContactMotion& Motion, bool bReady)
    {
        if (!bReady) return false;
        if (Motion.Held && Actor.GetReplicatedMovement().bRepPhysics) return false;
        Motion.Held.Reset();
        Actor.SyncReplicatedPhysicsSimulation();
        return true;
    }
}
