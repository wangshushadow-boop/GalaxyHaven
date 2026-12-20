#include "Building/GHBuildGeometry.h"
#include "Building/GHBlueprintInternal.h"
#include "Engine/OverlapResult.h"
#include "Building/GHBuildingDebris.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"

namespace GH::Building
{
    namespace
    {
        // 斜视时地面的命中点可能偏到下一格。吸附和原址补建以射线穿过顶面的位置为准。
        FVector TopPoint(const FPiece& Base, const FHitResult& Hit, FVector Ground)
        {
            if (!Hit.bBlockingHit || Ground.Z >= 0.) return Ground;
            const FVector Eye = Base.Floor.InverseTransformPosition(Hit.TraceStart);
            return Eye.Z > 0. ? FMath::Lerp(Eye,Ground,Eye.Z / (Eye.Z - Ground.Z)) : Ground;
        }

        // 命中空地时也沿用相邻地基的局部网格。仅看外圈八格，不跨空格吸附。
        static int32 SnapGround(const TArray<FPiece>& Pieces, const FHitResult& Hit, FTransform& Floor, double MaxSnapDepth)
        {
            using Geometry::Half;
            constexpr double FoundationSide = 2 * Half;
            double Best = DBL_MAX;
            int32 Anchor = 0;
            for (const auto& Part : Pieces)
            {
                if (Part.Kind != EPart::Foundation || !Part.Fixed()) continue;
                const FVector Ground = Part.Floor.InverseTransformPosition(Hit.ImpactPoint);
                if (FMath::Abs(Ground.Z) > MaxSnapDepth) continue;
                const FVector Top = TopPoint(Part,Hit,Ground);
                const double Edge = FMath::Max(FMath::Abs(Top.X),FMath::Abs(Top.Y));
                const FVector Local = Edge >= Half && Edge <= FoundationSide + Half ? Top : Ground;
                if (FMath::Max(FMath::Abs(Local.X), FMath::Abs(Local.Y)) > FoundationSide + Half) continue;
                const auto Step = [](double D)
                {
                    return FMath::Abs(D) < Half ? 0. : FMath::Sign(D) * 2 * Half;
                };
                const FVector Offset(Step(Local.X), Step(Local.Y), 0);
                if (Offset.IsZero()) continue;
                const double Distance = FVector::DistSquared2D(Local, Offset) + FMath::Square(Ground.Z);
                // 补齐拐角时多个基座能给出同一落点。忽略浮点尾差，双方以较小编号决胜。
                if (FMath::IsNearlyEqual(Distance, Best, .01) ? Part.Id >= Anchor : Distance > Best) continue;
                Best = Distance;
                Anchor = Part.Id;
                Floor = FTransform(Part.Floor.GetRotation(), Part.Floor.TransformPosition(Offset));
            }
            return Anchor;
        }

        // 只借用已拆地基的姿态。历史件不提供承重、占位和碰撞，新地基仍分配新编号。
        const FPiece* RemovedBase(const TArray<FPiece>& Pieces, const FHitResult& Hit, double Depth)
        {
            const FPiece* Best = nullptr;
            double Distance = DBL_MAX;
            for (const auto& P : Pieces)
            {
                if (!P.bRemoved || P.Kind != EPart::Foundation) continue;
                const FVector Ground = P.Floor.InverseTransformPosition(Hit.ImpactPoint);
                if (FMath::Abs(Ground.Z) > Depth) continue;
                const FVector Top = TopPoint(P,Hit,Ground);
                const FVector Point = FMath::Max(FMath::Abs(Top.X),FMath::Abs(Top.Y)) <= Geometry::Half ? Top : Ground;
                if (FMath::Max(FMath::Abs(Point.X),FMath::Abs(Point.Y)) > Geometry::Half) continue;
                const double D = Point.SizeSquared();
                if (!Best || D < Distance - .01 || (FMath::IsNearlyEqual(D,Distance,.01) && P.Id > Best->Id))
                {
                    Best = &P;
                    Distance = D;
                }
            }
            return Best;
        }

        // 允许准星落在地基外一小段裸地上，按局部坐标与边线的距离确定同一层的安装面。
        const FPiece* WallBase(const TArray<FPiece>& Pieces, FVector Point, double Depth)
        {
            const FPiece* Best = nullptr;
            double Distance = DBL_MAX;
            for (const auto& P : Pieces)
            {
                if (P.Kind != EPart::Foundation || !P.Fixed()) continue;
                const FVector Local = P.Floor.InverseTransformPosition(Point);
                const double Edge = FMath::Max(FMath::Abs(Local.X), FMath::Abs(Local.Y)) - Geometry::Half;
                if (FMath::Abs(Edge) > 40. || FMath::Abs(Local.Z) > Depth) continue;
                const double D = FMath::Square(Edge) + FMath::Square(Local.Z);
                if (!Best || D < Distance - .01 || (FMath::IsNearlyEqual(D,Distance,.01) && P.Id < Best->Id))
                {
                    Best = &P;
                    Distance = D;
                }
            }
            return Best;
        }

        // 九点采样与后续挖土复核共用各根模板的接触面。
        bool FitGround(const UWorld& World, FPiece& Piece, bool bSnap, int32 LiftSteps, const FGHBuildTuning& T,
            bool bFixedTop = false, bool bRebuild = false, FText* Hint = nullptr)
        {
            const FVector Up = Piece.Floor.GetUnitAxis(EAxis::Z);
            Piece.bSnappedRoot = bSnap;
            const double MaxDepth = bSnap ? T.SnapDepthCm : T.FreeDepthCm;
            // 新拼接的地基可随局部小隆起抬升，原址和蓝图仍严格保留已确认的高度。
            const double MaxRise = bSnap && !bFixedTop && !bRebuild ? 10. : 0.;
            double Highest = -DBL_MAX, Lowest = DBL_MAX;
            Piece.Contacts = 0;
            for (int32 I = 0; I < 9; ++I)
            {
                const FVector P = Piece.Floor.TransformPosition(Piece.Footing(I));
                FHitResult Hit;
                if (!World.LineTraceSingleByObjectType(Hit, P + Up * T.FreeDepthCm, P - Up * MaxDepth,
                    FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(HomeFooting), true)) ||
                    !Hit.GetComponent() || !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")))
                {
                    if (bRebuild && !Hit.bBlockingHit) continue;
                    if (Hint) *Hint = FText::Format(INVTEXT("支点 {0}/9 未接地，请回填地面"), I+1);
                    return false;
                }
                const double H = (Hit.ImpactPoint - P).Dot(Up);
                if ((bSnap || bFixedTop) && H > MaxRise + .01)
                {
                    if (Hint) *Hint = FText::Format(INVTEXT("支点 {0}/9 高于地基顶面，请先整平"), I+1);
                    return false;
                }
                if (Piece.Kind == EPart::Foundation && Up.Dot(Hit.ImpactNormal) < T.MinGroundDot)
                {
                    if (bRebuild) continue;
                    if (Hint) *Hint = FText::Format(INVTEXT("支点 {0}/9 坡度过大，请先整平"), I+1);
                    return false;
                }
                Piece.Contacts |= 1 << I;
                Highest = FMath::Max(Highest, H);
                Lowest = FMath::Min(Lowest, H);
            }

            const double Rise = bSnap || bFixedTop ? FMath::Clamp(Highest,0.,MaxRise) : Highest + 12 + LiftSteps * T.LiftStepCm;
            if (!Piece.Contacts || Highest > Rise + .01 || Rise - Lowest > MaxDepth) return false;
            Piece.FoundationDepth = FMath::Max(Piece.FoundationDepth, Rise - Lowest + 5);
            Piece.Floor.AddToTranslation(Up * Rise);
            return true;
        }

        FTransform FenceAt(FVector Start, FQuat Direction)
        {
            return FTransform(Direction, Start + Direction.GetAxisX() * Geometry::FenceHalf);
        }

        // 末端只给下一段提供方向与起点，每一段仍单独探地和承重。
        void ContinueFence(const FPiece& Host, FVector Hit, int32 Turns, FPiece& Out)
        {
            const int32 Sign = Host.Floor.InverseTransformPosition(Hit).X >= 0 ? 1 : -1;
            const auto Start = Host.Floor.TransformPosition(FVector(Sign * Geometry::FenceHalf,0.,0.));
            const int32 Angle = Sign > 0 ? Turns : Turns + 12;
            Out.Floor = FenceAt(Start, Host.Floor.GetRotation() * FQuat(FVector::UpVector,Angle * UE_PI / 12));
            Out.GuideId = Host.Id;
        }

        double DecorRadius(int32 Rotation)
        {
            const double Angle = Rotation * UE_PI / 12;
            return Geometry::DecorHalf * (FMath::Abs(FMath::Cos(Angle)) + FMath::Abs(FMath::Sin(Angle)));
        }

        // 同一承载面的摆件中心、边线和墙内侧均可给出对齐线。单次只取一条，按编号消除等距歧义。
        void AlignDecor(const UWorld& World, const TArray<FPiece>& Pieces, FVector& Local, int32 GuideId,
            FPiece& Out, const FGHBuildTuning& T)
        {
            if (T.SnapEnterCm <= 0) return;
            const double Radius = DecorRadius(Out.Rotation);
            double Best = DBL_MAX;
            int32 Axis = 0;
            double Value = 0;
            for (const auto& P : Pieces)
            {
                if (!P.Fixed() || P.FloorId != Out.FloorId || P.Level != Out.Level || P.HostId != Out.HostId ||
                    (P.Kind != EPart::Decor && P.Kind != EPart::Wall)) continue;
                const bool bHeld = GuideId == P.Id;
                const auto Offer = [&](int32 A, double V)
                {
                    const double Delta = FMath::Abs(Local[A] - V);
                    if (Delta > (bHeld ? T.SnapExitCm : T.SnapEnterCm)) return;
                    const double Score = bHeld ? Delta - T.SnapExitCm : Delta;
                    if (FMath::IsNearlyEqual(Score, Best, .001) ? P.Id >= Out.GuideId : Score > Best) return;
                    if (P.Kind == EPart::Decor)
                    {
                        const FVector Start = Out.Floor.TransformPosition(Local + FVector(0,0,Geometry::DecorHalf));
                        FHitResult Obstruction;
                        if (World.LineTraceSingleByObjectType(Obstruction,Start,P.Pose().GetLocation(),
                            FCollisionObjectQueryParams(ECC_WorldDynamic)))
                        {
                            const auto* Box = Cast<UGHBuildingBox>(Obstruction.GetComponent());
                            if (!Box || !P.Owns(Box)) return;
                        }
                    }
                    Best = Score;
                    Axis = A;
                    Value = V;
                    Out.GuideId = P.Id;
                };
                if (P.Kind == EPart::Decor)
                {
                    const double Span = Radius + DecorRadius(P.Rotation);
                    for (int32 A = 0; A < 2; ++A)
                    {
                        const double V = A == 0 ? P.Offset.X : P.Offset.Y;
                        Offer(A,V);
                        Offer(A,V - Span);
                        Offer(A,V + Span);
                    }
                }
                else if (P.Cells.IsEmpty())
                {
                    const int32 A = P.Slot % 2;
                    if (FMath::Abs(Local[1-A]) <= P.Extent().Y)
                        Offer(A,(P.Slot < 2 ? 1. : -1.) * (Geometry::WallSeat - Wall::Thickness/2 - Radius));
                }
            }
            if (Out.GuideId)
            {
                Out.GuideAxis = Axis;
                Local[Axis] = Value;
            }
        }

        bool FenceSeam(const FPiece& A, const FPiece& B)
        {
            using Geometry::FenceHalf;
            const FVector X = A.Floor.GetUnitAxis(EAxis::X), Y = B.Floor.GetUnitAxis(EAxis::X);
            const FVector Up = A.Floor.GetUnitAxis(EAxis::Z);
            if (Up.Dot(B.Floor.GetUnitAxis(EAxis::Z)) < .99999) return false;
            for (int32 I : {-1,1})
            for (int32 J : {-1,1})
            {
                // 共端且夹角至少 60 度时，交叠只会出现在各自末端一段墙厚内。
                if (I * J * X.Dot(Y) > .50001) continue;
                const FVector Delta = A.Floor.GetLocation() + X * (I*FenceHalf) -
                    B.Floor.GetLocation() - Y * (J*FenceHalf);
                if (FVector::VectorPlaneProject(Delta,Up).SizeSquared() < .01) return true;
            }
            return false;
        }

        bool ClearSpace(const UWorld& World, const TArray<FPiece>& Pieces, const FPiece& Out, const FGHBuildTuning& T, FText* Hint = nullptr)
        {
            FCollisionObjectQueryParams Objects;
            Objects.AddObjectTypesToQuery(ECC_Pawn);
            Objects.AddObjectTypesToQuery(ECC_PhysicsBody);
            Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
            if (!IsRoot(Out.Kind)) Objects.AddObjectTypesToQuery(ECC_WorldStatic);
            const auto Pose = Out.Pose();
            TArray<FOverlapResult> Matches;
            for (const auto& Shape : Out.CollisionBoxes())
            {
                // 使用每个实心子盒自己的方向和中心。查询出的墙片与积木也是场景中的真实合并盒。
                Matches.Reset();
                World.OverlapMultiByObjectType(Matches, Pose.TransformPosition(Shape.Center), Pose.GetRotation(),
                    Objects, FCollisionShape::MakeBox(Shape.Extent - FVector(T.ContactSkinCm)));
                for (const auto& Match : Matches)
                {
                    const auto* Box = Cast<UGHBuildingBox>(Match.GetComponent());
                    if (Box && Pieces.IsValidIndex(Box->PieceIndex))
                    {
                        const auto& Other = Pieces[Box->PieceIndex];
                        if (Other.Fixed() && Other.Owns(Box) && Geometry::AllowsSeam(Out,Other,T.DecorInsetCm)) continue;
                        if (Hint) *Hint = FText::Format(INVTEXT("与构件 #{0} 重叠"), Other.Id);
                    }
                    else if (Hint)
                    {
                        if (Cast<AGHBuildingDebris>(Match.GetActor())) *Hint = INVTEXT("残件占用，请用拆除工具清理或用绞盘拖走");
                        else if (Cast<APawn>(Match.GetActor())) *Hint = INVTEXT("角色占用，请离开建造范围");
                        else *Hint = INVTEXT("有物体占用，请先移开");
                    }
                    return false;
                }
            }
            return true;
        }
    }

    EPlacement Blueprint::CheckSpace(const UWorld& World, const TArray<FPiece>& Pieces, FPiece& Part,
        const FGHBuildTuning& Settings, bool bSnap)
    {
        // 多根套用基准高度，重建沿用该地基首次确认的顶面。只更新实际深度，禁止再次抬高。
        if (Part.Kind == EPart::Foundation)
        {
            Part.FoundationDepth = FPiece{}.FoundationDepth;
            if (!FitGround(World, Part, bSnap, 0, Settings, true)) return EPlacement::Uneven;
        }
        return ClearSpace(World, Pieces, Part, Settings) ? EPlacement::Ready : EPlacement::Occupied;
    }

    bool Geometry::AllowsSeam(const FPiece& A, const FPiece& B, double InsetCm)
    {
        // 只放行两块地基之间的局部交叠。同一落点换方向或调高仍不能叠造。
        if (A.Kind == EPart::Foundation && B.Kind == EPart::Foundation)
        {
            const FVector Delta = B.Floor.GetLocation() - A.Floor.GetLocation();
            return FVector::VectorPlaneProject(Delta,A.Floor.GetUnitAxis(EAxis::Z)).SizeSquared() > 1. &&
                FVector::VectorPlaneProject(Delta,B.Floor.GetUnitAxis(EAxis::Z)).SizeSquared() > 1.;
        }
        if (A.Kind == EPart::Fence && B.Kind == EPart::Fence) return FenceSeam(A,B);
        if (A.FloorId != B.FloorId || A.Level != B.Level || A.HostId != B.HostId) return false;
        if (A.Kind == EPart::Decor || B.Kind == EPart::Decor)
        {
            const auto& Item = A.Kind == EPart::Decor ? A : B;
            const auto& OtherPart = A.Kind == EPart::Decor ? B : A;
            if (OtherPart.Kind != EPart::Wall) return false;
            const double Distance = FMath::Abs(OtherPart.Pose().InverseTransformPosition(Item.Pose().GetLocation()).X);
            return Distance + InsetCm + UE_KINDA_SMALL_NUMBER >= Wall::Thickness/2 + DecorRadius(Item.Rotation);
        }
        if (A.Kind == EPart::Wall && B.Kind == EPart::Wall)
            return (A.Slot + B.Slot) % 2 != 0;
        const auto& Post = A.Kind == EPart::Post ? A : B;
        const auto& OtherPart = A.Kind == EPart::Post ? B : A;
        if (Post.Kind != EPart::Post) return false;
        if (Post.Slot >= 4) return OtherPart.Kind == EPart::Beam && Post.Slot == OtherPart.Slot + 4;
        // 墙面只允许端部进入相邻角柱的接缝，不能横穿中柱。
        return (OtherPart.Kind == EPart::Wall || OtherPart.Kind == EPart::Beam) &&
            (OtherPart.Slot == Post.Slot || OtherPart.Slot == (Post.Slot+1)%4);
    }

    EPlacement Plan(const UWorld& World, FVector Center, const TArray<FPiece>& Pieces,
        const FHitResult& Hit, EPart Kind, int32 Turns, bool bFreeGround, int32 LiftSteps,
        FPiece& Out, int32& TargetId, int32 Rotation, int32 PreferredSlot, int32 GuideId, FText* Hint)
    {
        using namespace Geometry;
        const auto& T = Tuning(World);
        TargetId = 0;
        Out = FPiece{};
        if (Kind > EPart::Decor || Kind == EPart::Block || Turns < 0 || Turns >= 24 ||
            Rotation < 0 || Rotation >= 24 || GuideId < 0 || LiftSteps < 0 || LiftSteps > T.MaxLiftSteps ||
            (Kind != EPart::Foundation && LiftSteps) ||
            (!IsRoot(Kind) && Kind != EPart::Decor && Kind != EPart::Wall && bFreeGround) ||
            ((IsRoot(Kind) || Kind == EPart::Decor || Kind == EPart::Stairs) && Rotation))
            return EPlacement::Invalid;
        Out.Kind = Kind;
        Out.Rotation = uint8(Kind == EPart::Decor ? Turns : Rotation);
        FVector Local = FVector::ZeroVector;
        bool bRebuild = false;
        const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
        if (Box)
        {
            if (!Pieces.IsValidIndex(Box->PieceIndex)) return EPlacement::Miss;
            const auto& Host = Pieces[Box->PieceIndex];
            if (!Host.Fixed() || !Host.Owns(Box)) return EPlacement::Miss;
            TargetId = Host.Id;
            Out.Floor = Host.Floor;
            Out.FloorId = Host.FloorId;
            Local = Out.Floor.InverseTransformPosition(Hit.ImpactPoint);
            if (Kind == EPart::Fence)
            {
                if (Host.Kind != EPart::Fence || bFreeGround) return EPlacement::Blocked;
                ContinueFence(Host,Hit.ImpactPoint,Turns,Out);
            }
            else if (Host.Kind == EPart::Fence) return EPlacement::NeedFloor;
            else if (Kind == EPart::Foundation)
            {
                if (bFreeGround)
                {
                    // 从现有板面点选局部覆盖，仍按独立地基探地，不能把旧板当承重点。
                    if (Host.Kind != EPart::Foundation) return EPlacement::Blocked;
                    TargetId = Out.FloorId = 0;
                }
                else
                {
                    // 贴边接一格，同时贴近两条边时直接对齐斜对面的缺角。
                    const bool bCorner = Host.Kind == EPart::Foundation &&
                        FMath::Min(FMath::Abs(Local.X),FMath::Abs(Local.Y)) >= Half - T.SnapEnterCm;
                    const FVector Offset = bCorner ? FVector(FMath::Sign(Local.X),FMath::Sign(Local.Y),0) * (2 * Half) :
                        Turn(FVector(2 * Half,0,0), NearestEdge(Local));
                    Out.Floor.AddToTranslation(Out.Floor.TransformVector(Offset));
                }
            }
            else if (Kind == EPart::Stairs)
            {
                if (Host.Kind != EPart::StairDeck) return EPlacement::NeedSupport;
                Out.HostId = Host.Id;
                Out.Rotation = Host.Rotation;
            }
            else
            {
                if (Host.Kind == EPart::Stairs) return EPlacement::NeedFloor;
                Out.Level = IsDeck(Host.Kind) ? 1 : Host.Level;
                Out.HostId = IsDeck(Host.Kind) ? Host.Id : Host.HostId;
                if (IsDeck(Kind) && Out.Level) return EPlacement::Occupied;
                if (Kind == EPart::Decor)
                {
                    if (Host.Kind != EPart::Foundation && !IsDeck(Host.Kind)) return EPlacement::NeedFloor;
                    if (!bFreeGround) AlignDecor(World,Pieces,Local,GuideId,Out,T);
                    Out.Offset = FIntPoint(FMath::RoundToInt(Local.X),FMath::RoundToInt(Local.Y));
                }
            }
        }
        else
        {
            if (!Hit.GetComponent() || !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) return EPlacement::Miss;
            if (Kind == EPart::Wall && !bFreeGround)
            {
                const auto* Base = WallBase(Pieces, Hit.ImpactPoint, T.SnapDepthCm);
                if (!Base) return EPlacement::NeedFloor;
                TargetId = Out.FloorId = Base->Id;
                Out.Floor = Base->Floor;
                Local = Base->Floor.InverseTransformPosition(Hit.ImpactPoint);
            }
            else if (!IsRoot(Kind)) return EPlacement::NeedFloor;
            else if (!bFreeGround && Kind == EPart::Foundation)
            {
                if (const auto* Old = RemovedBase(Pieces, Hit, T.SnapDepthCm))
                {
                    TargetId = Old->Id;
                    Out.Floor = Old->Floor;
                    bRebuild = true;
                }
                else TargetId = SnapGround(Pieces, Hit, Out.Floor, T.SnapDepthCm);
            }
        }
        if (!TargetId)
        {
            const FVector Up = (Hit.ImpactPoint - Center).GetSafeNormal();
            if (Up.IsNearlyZero() || (!Box && Up.Dot(Hit.ImpactNormal) < T.MinGroundDot)) return EPlacement::Uneven;
            const auto North = FRotationMatrix::MakeFromZX(Up,
                FMath::Abs(Up.Z) < .99 ? FVector::UpVector : FVector::ForwardVector).ToQuat();
            const FQuat Direction = FQuat(Up, Turns * UE_PI / 12) * North;
            Out.Floor = Kind == EPart::Fence ? FenceAt(Hit.ImpactPoint, Direction) :
                FTransform(Direction, Hit.ImpactPoint);
        }

        const bool bSnap = Kind == EPart::Foundation && TargetId != 0;
        // 从邻块边缘拼回同一格也属于补建。
        if (bSnap && !bRebuild)
            bRebuild = Pieces.ContainsByPredicate([&](const FPiece& P)
                { return P.bRemoved && P.Kind == EPart::Foundation && P.Floor.Equals(Out.Floor,.1); });
        // 原址允许局部缺土，实际支点须通过与存量地基相同的合力及承载检查。
        if (IsRoot(Kind) && !FitGround(World, Out, bSnap, LiftSteps, T, false, bRebuild, Hint))
            return EPlacement::Uneven;
        const auto Structure = PlanStructure(Pieces, Local, Turns, Out, PreferredSlot, LoadRules(World));
        if (Structure != EPlacement::Ready)
        {
            if (Hint && Kind == EPart::Foundation && Structure == EPlacement::Occupied)
                *Hint = INVTEXT("这里已有地基，请将中心移开");
            if (Hint && bRebuild && (Structure == EPlacement::Overload || Structure == EPlacement::NeedSupport))
                *Hint = INVTEXT("原址支撑不足，请回填地基下方");
            return Structure;
        }
        if (!ClearSpace(World, Pieces, Out, T, Hint)) return EPlacement::Occupied;
        if (Hint && bRebuild) *Hint = INVTEXT("已对齐原址  ·  左键补建地基  ·  松开 Alt 自由放置");
        return EPlacement::Ready;
    }
}
