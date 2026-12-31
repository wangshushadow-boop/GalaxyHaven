#include "Mount/GHMountView.h"
#include "Mount/GHMountComponent.h"
#include "Galaxy/GHShipComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/MaterialInterface.h"

namespace GH::Mount
{
    using namespace UE::Geometry;

    namespace
    {
        const FColor Rubber(23,32,47), Edge(51,73,92), Steel(151,187,198), Ivory(231,230,199);
        const FColor Turquoise(25,158,167), Signal(84,255,226), Amber(250,154,41);

        // 局部 +X 沿行驶方向，轮轴沿 +Y。车架与轮组各合并成一个网格。
        struct FModel
        {
            FDynamicMesh3 Mesh;

            FModel()
            {
                Mesh.EnableAttributes();
                Mesh.Attributes()->EnablePrimaryColors();
            }

            void Quad(FVector A, FVector B, FVector C, FVector D, FColor Tint)
            {
                const auto N = ((C - A) ^ (B - A)).GetSafeNormal();
                const FLinearColor Color = FLinearColor(Tint) * float(.77 + .21*N.Z + .14*N.X - .13*N.Y);
                auto* Colors = Mesh.Attributes()->PrimaryColors();
                const int32 I = Mesh.VertexCount();
                for (const auto& P : {A,B,C,D})
                {
                    Mesh.AppendVertex(P);
                    Colors->AppendElement(FVector4f(Color.R,Color.G,Color.B,1));
                }
                for (const auto& T : {FIndex3i(I,I+1,I+2), FIndex3i(I,I+2,I+3)})
                    Colors->SetTriangle(Mesh.AppendTriangle(T),T);
            }

            void Beam(FVector A, FVector B, double Width, double Height, FColor Color, double Scale = 1.)
            {
                const FVector X = (B - A).GetSafeNormal();
                const FVector Normal = FMath::Abs(X.Y) < .99 ? FVector::RightVector : FVector::ForwardVector;
                const FVector Y = FVector::VectorPlaneProject(Normal,X).GetSafeNormal() * Width;
                const FVector Z = (X ^ Y.GetSafeNormal()) * Height;
                const FVector Corners[] = {-Y-Z,Y-Z,Y+Z,-Y+Z};
                for (int32 I = 0; I < 4; ++I)
                {
                    const FVector L = Corners[I], R = Corners[(I+1) % 4];
                    Quad(A+L,B+L*Scale,B+R*Scale,A+R,Color);
                }
                Quad(A-Y-Z,A+Y-Z,A+Y+Z,A-Y+Z,Color);
                Quad(B-(Y+Z)*Scale,B-(Y-Z)*Scale,B+(Y+Z)*Scale,B+(Y-Z)*Scale,Color);
            }

            void Ring(double Inner, double Outer, double HalfWidth, FColor Color)
            {
                const FVector Side(0, HalfWidth, 0);
                constexpr int32 Segments = 36;
                for (int32 I = 0; I < Segments; ++I)
                {
                    const auto Radius = [](double Angle){ return FVector(FMath::Cos(Angle),0,FMath::Sin(Angle)); };
                    const FVector A = Radius(2.*UE_PI*I/Segments);
                    const FVector B = Radius(2.*UE_PI*(I+1)/Segments);
                    Quad(A*Inner-Side,B*Inner-Side,B*Outer-Side,A*Outer-Side,Color);
                    Quad(A*Outer-Side,B*Outer-Side,B*Outer+Side,A*Outer+Side,Color);
                    Quad(A*Outer+Side,B*Outer+Side,B*Inner+Side,A*Inner+Side,Color);
                    Quad(A*Inner+Side,B*Inner+Side,B*Inner-Side,A*Inner-Side,Color);
                }
            }
        };

        FDynamicMesh3 Wheel()
        {
            FModel M;
            M.Ring(21,27.6,8.8,Rubber);
            M.Ring(19,21,9,Steel);
            M.Ring(18,19,8,Signal);
            M.Ring(4,9,10,Edge);
            for (int32 I = 0; I < 24; ++I)
            {
                const FQuat Rotation(FVector::RightVector,I*UE_PI/12.);
                const FVector Radial = Rotation.GetAxisX();
                const FVector Tangent = Rotation.GetAxisZ();
                M.Beam(Radial*28-Tangent*2.5,Radial*28+Tangent*2.5,8,1,Edge,.91);
                if (I % 4 == 0)
                    M.Beam(Radial*7, Radial*18+Tangent*5, 5.5, 3, I ? Turquoise : Amber,.55);
            }
            return MoveTemp(M.Mesh);
        }

        // 独轮车和单人飞船共用座椅、操纵杆及驾驶姿态。
        void Seat(FModel& M)
        {
            M.Beam({-18,0,64},{18,0,64},9,4,Edge,.7);
            M.Beam({-20,0,68},{8,0,68},10,2,Amber,.84);
            M.Beam({-20,0,71},{9,0,71},10,2,Rubber,.72);
            // 前灯、仪表盘与横把。
            M.Beam({14,0,62},{24,0,108},3,3,Steel,.64);
            M.Beam({17,0,70},{24,0,94},6,5,Turquoise,.74);
            M.Beam({25,0,87},{29,0,94},4.2,1.8,Signal,.86);
            M.Beam({22,0,103},{25,0,109},7,3,Edge);
            M.Beam({20,0,105},{22,0,110},5,1.2,Signal);
            M.Beam({25,-21,108},{25,21,108},1.8,1.8,Rubber);
            for (double S : {-1.,1.})
                M.Beam({25,20*S,108},{25,22*S,108},2.1,2.1,Amber);
        }

        FDynamicMesh3 Ship()
        {
            FModel M;
            // 低位踏舱，前部挡风板和收尖的机鼻。
            M.Beam({-72,0,15},{48,0,14},34,6,Edge,.85);
            M.Beam({-3,0,18},{-3,0,64},10,14,Turquoise,.76);
            M.Beam({-67,0,44},{-26,0,44},25,26,Steel);
            M.Beam({-63,0,79},{-29,0,79},21,9,Amber);
            M.Beam({-65,0,79},{-27,0,79},4,10,Rubber);
            M.Beam({46,0,35},{120,0,57},29,23,Ivory,.32);
            M.Beam({46,0,61},{109,0,66},11,4,Turquoise,.25);
            M.Beam({51,0,55},{36,0,104},21,5,Edge,.78);
            M.Beam({47,0,82},{39,0,102},18,5,Turquoise,.8);
            M.Beam({118,0,58},{123,0,58},8,3,Signal,.7);
            for (double S : {-1.,1.})
            {
                // 短翼连接两侧推进舱。尾喷口与垂直尾翼在追尾视角可见。
                M.Beam({12,22*S,31},{-40,66*S,36},25,6,Turquoise,.62);
                M.Beam({-91,54*S,47},{52,54*S,46},16,18,Steel,.66);
                M.Beam({-64,54*S,55},{65,54*S,47},15,13,Ivory,.35);
                M.Beam({-80,70*S,50},{30,65*S,47},1.6,3,Amber,.65);
                M.Beam({-54,54*S,60},{-92,54*S,94},3,13,Turquoise,.52);
                M.Beam({-91,54*S,47},{-104,54*S,47},15,15,Rubber,.72);
                M.Beam({-104,54*S,47},{-107,54*S,47},9,9,Signal,.84);
            }
            Seat(M);
            return MoveTemp(M.Mesh);
        }

        FDynamicMesh3 Frame()
        {
            FModel M;
            // 轮叉、脚踏和独立侧护板，留出膝盖与小腿活动空间。
            M.Beam({0,-15,29},{0,15,29},4,4,Steel);
            for (double S : {-1.,1.})
            {
                M.Beam({0,12*S,29},{-8,9*S,64},1.7,4,Edge);
                M.Beam({-5,13*S,37},{0,11*S,57},1.4,6,Turquoise,.76);
                M.Beam({0,14*S,29},{0,16*S,29},5,5,Amber,.8);
                M.Beam({-1,12*S,29},{2,15*S,18},1.6,2.5,Steel);
                M.Beam({-4,20*S,18},{14,20*S,18},6,1.6,Edge);
                M.Beam({-3,26*S,18},{9,26*S,18},.5,.8,Signal);
            }
            // 后部尾灯和电池组，鞍座上缘高 73 厘米。
            M.Beam({-28,0,49},{-14,0,65},9,4,Turquoise,1.25);
            M.Beam({-26,0,53},{-14,0,66},7,3,Ivory);
            M.Beam({-29,0,53},{-27,0,53},6,1.5,FColor(255,62,34));
            Seat(M);
            return MoveTemp(M.Mesh);
        }

        void Show(AGHPlanetCharacter& Player, bool bMounted, bool bShip)
        {
            const FName FrameTag(bShip ? TEXT("ShipFrame") : TEXT("MountFrame"));
            auto* Body = Player.FindComponentByTag<UDynamicMeshComponent>(FrameTag);
            if (bMounted && !Body)
            {
                auto* Material = LoadObject<UMaterialInterface>(nullptr,
                    TEXT("/Engine/EngineDebugMaterials/VertexColorViewMode_ColorOnly.VertexColorViewMode_ColorOnly"));
                const auto Part = [&](FName Tag, USceneComponent* Parent, FDynamicMesh3 Mesh, FTransform Offset)
                {
                    auto* Piece = NewObject<UDynamicMeshComponent>(&Player);
                    Piece->SetupAttachment(Parent);
                    Piece->ComponentTags.Add(Tag);
                    Piece->SetRelativeTransform(Offset);
                    Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                    Piece->SetCanEverAffectNavigation(false);
                    Piece->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
                    Piece->SetMaterial(0,Material);
                    Piece->SetMesh(MoveTemp(Mesh));
                    Piece->RegisterComponent();
                    return Piece;
                };
                // 直接跟随网格上的网络平滑，避免远端骑手和车辆在修正位置时短暂分离。
                Body = Part(FrameTag,Player.GetMesh(),bShip ? Ship() : Frame(),FTransform(FRotator(0,90,0)));
                if (!bShip) Part(TEXT("MountWheel"),Body,Wheel(),FTransform(FVector(0,0,29)));
            }
            if (Body) Body->SetVisibility(bMounted,true);
        }

        FDelegateHandle MountListener, ShipListener;
    }

    void Startup()
    {
        if (!MountListener.IsValid()) MountListener = UGHMountComponent::Changed.AddStatic(&Show, false);
        if (!ShipListener.IsValid()) ShipListener = UGHShipComponent::Changed.AddStatic(&Show, true);
    }

    void Shutdown()
    {
        UGHMountComponent::Changed.Remove(MountListener);
        UGHShipComponent::Changed.Remove(ShipListener);
        MountListener.Reset();
        ShipListener.Reset();
    }
}
