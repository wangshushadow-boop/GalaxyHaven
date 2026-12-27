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
        Piece.Kind = EPart::Module;
        Piece.Spec.Material = 1;
        Piece.Spec.Shape = EGHShape::Rod4;
        Test.TestEqual(TEXT("整根截面面积"),TopArea(Piece,200.),400.);
        Piece.Spec.EndCm = 200.;
        const auto Mesh = FBuildingView::BodyMesh(Piece);
        Test.TestEqual(TEXT("截短后在新端面完整封口"),TopArea(Piece,100.),400.);
        Test.TestEqual(TEXT("截短后不残留原端面"),TopArea(Piece,200.),0.);
        Test.TestEqual(TEXT("截短方材六面"),Mesh.TriangleCount(),12);
        for (int32 I : Mesh.TriangleIndicesItr())
        {
            FVector A,B,C;
            Mesh.GetTriVertices(I,A,B,C);
            Test.TestTrue(TEXT("端面三角形不能退化"), (B-A).Cross(C-A).SizeSquared() > UE_SMALL_NUMBER);
        }
        int32 Edges = 0;
        FBuildingView::VisitEdges(Piece,[&](FVector,FVector){ ++Edges; });
        Test.TestEqual(TEXT("正式渲染和预览共享十二条边"),Edges,12);
    }
}
