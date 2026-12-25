#include "Building/GHPartShape.h"
#include "Building/GHModulePlacement.h"

namespace GH::Building::Module
{
    TConstArrayView<FShapeDefinition> Catalog()
    {
        static const FShapeDefinition List[] = {
            {EGHShape::Tile1, INVTEXT("小板 1 m"), {100,100,20}},
            {EGHShape::Tile2, INVTEXT("方板 2 m"), {200,200,20}},
            {EGHShape::HalfPlate, INVTEXT("半板"), {400,200,20}},
            {EGHShape::Plate4, INVTEXT("方板 4 m"), {400,400,20}},
            {EGHShape::ShortWall, INVTEXT("短墙 1 m"), {100,20,260}},
            {EGHShape::Wall2, INVTEXT("墙 2 m"), {200,20,260}},
            {EGHShape::Wall4, INVTEXT("墙 4 m"), {400,20,260}},
            {EGHShape::Parapet, INVTEXT("半高墙"), {200,20,130}},
            {EGHShape::Rod1, INVTEXT("竖杆 1 m"), {20,20,100}},
            {EGHShape::Rod2, INVTEXT("竖杆 2 m"), {20,20,200}},
            {EGHShape::Rod4, INVTEXT("竖杆 4 m"), {20,20,400}},
            {EGHShape::Bar1, INVTEXT("横杆 1 m"), {100,20,20}},
            {EGHShape::Bar2, INVTEXT("横杆 2 m"), {200,20,20}},
            {EGHShape::Bar4, INVTEXT("横杆 4 m"), {400,20,20}},
            {EGHShape::Brace, INVTEXT("斜撑 3 × 2 m"), {300,20,200}},
            {EGHShape::Triangle, INVTEXT("三角板"), {200,200,20}},
            {EGHShape::Ramp, INVTEXT("坡板"), {200,200,100}},
            {EGHShape::Step, INVTEXT("单级踏步"), {40,100,20}},
            {EGHShape::Landing, INVTEXT("转角平台"), {100,100,20}},
            {EGHShape::ArcWall, INVTEXT("弧墙 R2"), {200,200,260}},
            {EGHShape::ArcPlate, INVTEXT("扇形板 R2"), {200,200,20}},
            {EGHShape::Cone, INVTEXT("锥顶 R2"), {200,200,100}},
            {EGHShape::OuterWall, INVTEXT("弧墙 R4"), {400,400,260}},
            {EGHShape::OuterPlate, INVTEXT("扇形板 R4"), {400,400,20}},
            {EGHShape::OuterCone, INVTEXT("锥顶 R4"), {400,400,200}},
            {EGHShape::Window, INVTEXT("窗框"), {200,20,160}},
            {EGHShape::Rail, INVTEXT("护栏"), {200,20,100}},
            {EGHShape::Ridge, INVTEXT("屋脊"), {200,40,20}},
            {EGHShape::Cube, INVTEXT("方块 20 cm"), {20,20,20}}
        };
        return MakeArrayView(List);
    }

    const FShapeDefinition* Find(EGHShape Shape)
    {
        for (const auto& Def : Catalog()) if (Def.Shape == Shape) return &Def;
        return nullptr;
    }

    FVector Extent(const FPiece& Part)
    {
        const auto* Def = Find(Part.Spec.Shape);
        return Def ? FVector(Def->Size) * .5 : FVector::ZeroVector;
    }

    FTransform Pose(const FPiece& Part)
    {
        return {Part.Floor.GetRotation() * FQuat(FVector::UpVector, Part.Rotation * UE_PI / 12.),
            Part.Floor.TransformPosition(FVector(Part.LocalCm))};
    }

    // 体积、选位、渲染、钻切和服务器碰撞均读取同一批无重叠实体。
    TArray<Wall::FBoxPart> Boxes(const FPiece& Part)
    {
        const auto Shape = Part.Spec.Shape;
        const auto Half = Extent(Part);
        TArray<Wall::FBoxPart> Out;
        const auto Box = [&](double X, double Y, double Z, double W, double D, double H)
        {
            if (W <= 0 || D <= 0 || H <= 0) return;
            const FVector E = FVector(W,D,H)*.5;
            Out.Add(Wall::FBoxPart{FVector(X,Y,Z) + E - Half, E});
        };
        const int32 Size = FMath::RoundToInt(Half.X*2);
        switch (Shape)
        {
        case EGHShape::Triangle:
            // 每排用相同的中点边界，转 180° 的第二块与第一块逐排互补。
            for (int32 I = 0; I < Size; I += 10) Box(0,I,0,Size-I-5,10,20);
            break;
        case EGHShape::Ramp:
        case EGHShape::Brace:
        {
            const int32 Steps = Shape == EGHShape::Brace ? 10 : 5;
            for (int32 I = 0; I < Steps; ++I)
                Box(I*Size/Steps,0,FMath::Max(0,20*I-10),Size/Steps,Half.Y*2,I ? 30 : 20);
            break;
        }
        case EGHShape::Window:
        case EGHShape::Rail:
        {
            const int32 Height = int32(Half.Z)*2;
            Box(0,0,0,20,20,Height);
            Box(Size-20,0,0,20,20,Height);
            Box(20,0,Height-20,Size-40,20,20);
            if (Shape == EGHShape::Window) Box(20,0,0,Size-40,20,20);
            break;
        }
        case EGHShape::ArcWall:
        case EGHShape::OuterWall:
        case EGHShape::ArcPlate:
        case EGHShape::OuterPlate:
        case EGHShape::Cone:
        case EGHShape::OuterCone:
        {
            const bool bWall = Shape == EGHShape::ArcWall || Shape == EGHShape::OuterWall;
            const bool bCone = Shape == EGHShape::Cone || Shape == EGHShape::OuterCone;
            // 四分之一圆。整格中心与半径的平方比较，旋转或反射不累积误差。
            const int32 Pitch = 10;
            const auto Boundary = [](int32 Radius, int32 Y)
            {
                const int32 Square = Radius*Radius-Y*Y;
                return Square > 0 ? FMath::RoundToInt(FMath::Sqrt(double(Square))/Pitch)*Pitch : 0;
            };
            if (bCone)
            {
                // 外檐沿用弧墙的 10 cm 轮廓。内环按 20 cm 模数取样，相邻两圈共用同一条边界。
                const auto Inner = [&](int32 Radius, int32 Y)
                {
                    const int32 Row = Y / (2*Pitch);
                    return 2 * Boundary(Radius/2,Row*Pitch+Pitch/2);
                };
                for (int32 R = Size; R > 0; R -= 40)
                {
                    const int32 Depth = R == Size ? Pitch : 2*Pitch;
                    // 每圈抬高 20 cm，向上多留 4 cm 形成有面积的侧接面，顶圈保持标称高度。
                    const int32 Height = R == 40 ? 20 : 24;
                    int32 LastA = INDEX_NONE, LastB = INDEX_NONE;
                    for (int32 Y = 0; Y < R; Y += Depth)
                    {
                        const int32 A = Inner(R-40,Y);
                        const int32 B = R == Size ? Boundary(R,Y+Pitch/2) : Inner(R,Y);
                        // 只合并同一圈两端都齐平的连续条，给后续钻切留出余料盒预算。
                        if (A == LastA && B == LastB)
                        {
                            Out.Last().Center.Y += Depth*.5;
                            Out.Last().Extent.Y += Depth*.5;
                        }
                        else Box(A,Y,(Size-R)/2,B-A,Depth,Height);
                        LastA = A;
                        LastB = B;
                    }
                }
                break;
            }
            for (int32 Y = 0; Y < Size; Y += Pitch)
            {
                const int32 X1 = Boundary(Size,Y+Pitch/2);
                const int32 X0 = bWall ? Boundary(Size-20,Y+Pitch/2) : 0;
                Box(X0,Y,0,X1-X0,Pitch,Half.Z*2);
            }
            break;
        }
        default: Box(0,0,0,Half.X*2,Half.Y*2,Half.Z*2); break;
        }
        return Out;
    }

    bool Contact(const FPiece& Lower, const FPiece& Upper, FVector& Local, int32& Direction)
    {
        return Upper.ReferencesSupport(Lower.Id) && ContactFace(Lower,Upper,Local,Direction);
    }

    bool ContactFace(const FPiece& Lower, const FPiece& Upper, FVector& Local, int32& Direction)
    {
        if (Upper.Kind != EPart::Module ||
            ((Lower.Kind == EPart::Post || Lower.Kind == EPart::Beam) && Lower.Drill.Edited() && !Lower.Drill.Connected()) ||
            Lower.Kind == EPart::Stairs || Lower.Kind == EPart::Decor || Lower.Kind == EPart::Block ||
            Lower.Kind == EPart::Fence) return false;
        const auto BasePose = Lower.Pose().GetRelativeTransform(Upper.Floor);
        const auto Relative = Upper.Pose().GetRelativeTransform(Lower.Pose());
        // 只有与新件网格正交的实体能提供安装面，斜置盒的包围体不能充当支座。
        for (auto Axis : {EAxis::X, EAxis::Y, EAxis::Z})
            if (BasePose.GetUnitAxis(Axis).GetAbs().GetMax() < 1.-1.e-8) return false;
        const auto Solid = Lower.CollisionBoxes();
        for (const auto& B : Upper.CollisionBoxes())
        {
            auto Area = FBox::BuildAABB(B.Center,B.Extent).TransformBy(Relative);
            for (const auto& Base : Solid)
            {
                const auto D = (Base.Center-Area.GetCenter()).GetAbs() - Base.Extent - Area.GetExtent();
                if (FMath::Abs(D.GetMax()) > .1 || int32(D.X < -.1)+int32(D.Y < -.1)+int32(D.Z < -.1) != 2)
                    continue;
                const auto Min = Area.Min.ComponentMax(Base.Center-Base.Extent);
                const auto Max = Area.Max.ComponentMin(Base.Center+Base.Extent);
                const int32 Axis = D.X >= -.1 ? 0 : (D.Y >= -.1 ? 1 : 2);
                FVector N = FVector::ZeroVector;
                N[Axis] = FMath::Sign(Area.GetCenter()[Axis]-Base.Center[Axis]);
                const auto Normal = BasePose.TransformVectorNoScale(N);
                const int32 Side = FMath::Abs(Normal.X) > .5 ? 0 : (FMath::Abs(Normal.Y) > .5 ? 1 : 2);
                Local = BasePose.TransformPosition((Min+Max)*.5);
                Direction = Normal[Side] > 0 ? Side+1 : -(Side+1);
                return true;
            }
        }
        return false;
    }

    bool Supports(const FPiece& Lower, const FPiece& Upper)
    {
        FVector Local;
        int32 Direction;
        return Contact(Lower, Upper, Local, Direction);
    }
}
