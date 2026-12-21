#pragma once

#include "Building/GHBuildingView.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Misc/AutomationTest.h"

namespace GH::Building::MeshChecks
{
    // 直接核对正式模型顶面三角形，不用碰撞盒重算期望面积。
    inline double TopArea(const FPiece& Piece, double Height)
    {
        const auto Mesh = FBuildingView::BodyMesh(Piece);
        double Area = 0.;
        for (int32 I : Mesh.TriangleIndicesItr())
        {
            FVector A,B,C;
            Mesh.GetTriVertices(I,A,B,C);
            if (A.Z == Height && B.Z == Height && C.Z == Height)
                Area += FMath::Abs(FVector::CrossProduct(B-A,C-A).Z)*.5;
        }
        return Area;
    }

    inline void Check(FAutomationTestBase& Test)
    {
        FPiece Piece;
        Test.TestTrue(TEXT("地基表面不随分缝缩小"), FMath::IsNearlyEqual(TopArea(Piece,20.),160000.,.001));
        Piece.Kind = EPart::Roof;
        Test.TestTrue(TEXT("屋面与边框无缝"), FMath::IsNearlyEqual(TopArea(Piece,10.),160000.,.001));
        Piece.Kind = EPart::Deck;
        Test.TestEqual(TEXT("整楼板铺满 400 × 400"),TopArea(Piece,10.),160000.);
        Piece.Kind = EPart::StairDeck;
        Test.TestEqual(TEXT("梯口板四边足尺且开口为 256 × 216"),TopArea(Piece,10.),160000.-256.*216.);
        Piece.Kind = EPart::Wall;
        Test.TestEqual(TEXT("完好墙体收口到板底"),TopArea(Piece,170.),400.*20.);
        Piece.WallCover = 3u | (uint64(3) << Wall::OriginalColumns);
        for (int32 Side : {-1,1})
        {
            Piece.Rotation = Side < 0 ? 12 : 0;
            const auto Mesh = FBuildingView::BodyMesh(Piece);
            bool bEdge = false, bOut = false, bIn = false;
            for (int32 I : Mesh.VertexIndicesItr())
            {
                const auto P = Mesh.GetVertex(I);
                bEdge |= P.Y == -200. && P.Z == -130.;
                if (P.Y > -175. || P.Z != -115.) continue;
                bOut |= FMath::IsNearlyEqual(Side * P.X, 9.9);
                bIn |= Side * P.X == -10.;
            }
            Test.TestTrue(TEXT("与柱重叠时仅外装饰面让位，转向后仍闭合"), bEdge && bOut && bIn);
        }
        Piece.Rotation = 0;
        Piece.WallCover = (uint64(1)<<40)-1;
        Test.TestEqual(TEXT("已装梁柱区域不重复封口"),TopArea(Piece,170.),0.);
        Piece = {};
        Piece.Kind = EPart::Stairs;
        for (bool bLeft : {false,true})
        {
            Piece.bLeftStairs = bLeft;
            const auto Mesh = FBuildingView::BodyMesh(Piece);
            bool bEntry = false, bExit = false;
            for (int32 I : Mesh.VertexIndicesItr())
            {
                const auto P = Mesh.GetVertex(I);
                if (P.X != -96.) continue;
                bEntry |= P.Y == (bLeft ? 108. : -108.) && P.Z == -160.;
                bExit |= P.Y == (bLeft ? -108. : 108.) && P.Z == 160.;
            }
            Test.TestTrue(TEXT("楼梯首末级位置和镜像两侧"),bEntry && bExit);
        }
        Piece = {};
        Piece.Kind = EPart::Deck;
        Piece.Drill.Remaining = .75f;
        for (double X : {-125.,125.})
            Piece.Drill.Boxes.Add(FBox::BuildAABB(FVector(X,0,0),FVector(75,200,10)));
        Test.TestEqual(TEXT("钻穿楼板时不补回余料之间的空隙"),TopArea(Piece,10.),120000.);
    }
}
