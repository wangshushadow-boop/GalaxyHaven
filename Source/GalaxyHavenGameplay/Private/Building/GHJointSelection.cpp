#include "Building/GHBuildPreview.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHBuildSockets.h"
#include "Building/GHPartShape.h"

namespace GH::Building
{
    EPlacement SelectJoint(TConstArrayView<FPiece> Parts, const FPiece& Upper, int32 Index,
        int32& LowerId, FVector* Marker)
    {
        LowerId = 0;
        if (Index < 0 || !Upper.Fixed()) return EPlacement::Invalid;
        if (Upper.GroundModule()) return EPlacement::NeedPost;
        if (Index >= (Upper.Kind == EPart::Module ? Upper.SupportCount() : 2)) return EPlacement::Invalid;
        const bool bBridge = Upper.Kind == EPart::Deck && Upper.LinkId > 0;
        const bool bPost = Upper.Kind == EPart::Post;
        if (!bPost && !bBridge && Upper.Kind != EPart::Module) return EPlacement::NeedPost;

        // 桥的近柱由柱座确定，远柱和普通模块的接点以稳定编号指定，断后不顺移。
        const int32 Target = bPost ? (Upper.HostId ? Upper.HostId : Upper.FloorId) :
            Upper.SupportAt(Index);
        const auto* Lower = Parts.FindByPredicate([&](const FPiece& P)
        {
            if (!P.Fixed()) return false;
            if (bBridge && !Index) return P.FloorId == Upper.FloorId && Sockets::BridgeSeat(P,Upper);
            return P.Id == Target;
        });
        if (!Lower) return EPlacement::Stale;
        LowerId = Lower->Id;
        if (bPost)
        {
            auto Trial = Upper;
            return StrikePostJoint(Trial,*Lower,uint8(Index));
        }
        if (bBridge)
        {
            if (!Sockets::BridgeSeat(*Lower,Upper)) return EPlacement::Stale;
            if (Marker) *Marker = Lower->Pose().TransformPosition(FVector(0,0,Geometry::PostHeight/2));
        }
        else
        {
            FVector Local;
            int32 Direction;
            if (!Module::Contact(*Lower,Upper,Local,Direction)) return EPlacement::Stale;
            if (Marker) *Marker = Upper.Floor.TransformPosition(Local);
        }
        return Lower->Supports(Upper) ? EPlacement::Ready : EPlacement::BrokenJoint;
    }
}
