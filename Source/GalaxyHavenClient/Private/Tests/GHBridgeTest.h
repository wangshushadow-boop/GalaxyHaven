#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlueprintComponent.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/Controller.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Building
{
    // 同局首笔施工。后续加建只追加构件，晚加入和重连仍须看到最初的整座桥。
    struct FBridgeTest
    {
        static constexpr int32 Count = 7;
        static constexpr uint8 Material = 5;

        static bool Matches(const AGHGalaxyGameState& Game)
        {
            const auto& Parts = Game.Planet().Structures().Pieces();
            if (!Connected(Parts)) return false;
            for (int32 I = 0; I < Count; ++I)
                if (!Parts[I].Active()) return false;
            return true;
        }

        EPlacement Build(AGHPlanetCharacter& Local, const AGHGalaxyGameState& Game)
        {
            const auto& Scene = Game.Planet().Structures();
            if (!Scene.IsReady()) return EPlacement::Pending;
            if (Operation)
            {
                const auto& Reply = Local.Construction()->GetBuildReply();
                if (Reply.Operation != Operation) return EPlacement::Pending;
                if (Reply.bReplay || Reply.Result != EPlacement::Ready || Reply.Revision != 1 || Reply.PieceId != 1)
                    return EPlacement::Invalid;
                if (!Scene.Revision()) return EPlacement::Pending;
                return Scene.Revision() == 1 && Scene.Pieces().Num() == Count && Matches(Game) ?
                    EPlacement::Ready : EPlacement::Invalid;
            }

            auto* Owner = Local.GetController();
            auto* Book = Owner ? Owner->FindComponentByClass<UGHBlueprintComponent>() : nullptr;
            if (!Book) return EPlacement::Invalid;
            if (!Upload)
            {
                Upload = Book->Register(Design());
                return Upload ? EPlacement::Pending : EPlacement::Invalid;
            }
            if (Book->Completed() != Upload) return EPlacement::Pending;
            if (Book->Result() != EPlacement::Ready || !Book->Handle().IsValid()) return EPlacement::Invalid;

            // 从身后开始选址，给前方厂房留出视线和操作空间。
            const FVector Up = Local.GetActorUpVector();
            const FVector Back = -Local.GetActorForwardVector();
            const FVector Origin = Local.GetActorLocation();
            for (int32 Angle = 0; Angle < 360; Angle += 15)
            for (double Range : {500., 450., 550.})
            for (int32 Turns = 0; Turns < 2; ++Turns)
            {
                FConstructionPlan Plan;
                FGHBuildRequest Request;
                const FVector Eye = Origin + Back.RotateAngleAxis(Angle, Up) * Range + Up * 250;
                if (Book->Preview(Eye, -Up, Turns, false, Plan, Request, {}, {}, FQuat::Identity,
                    EGHBuildPattern::One) != EPlacement::Ready || Plan.bRisk || Plan.Added.Num() != Count ||
                    !Connected(Plan.Added)) continue;
                const FVector Mid = (Plan.Added[0].Pose().GetLocation() + Plan.Added[1].Pose().GetLocation()) * .5;
                const double Distance = FVector::Dist(Origin, Mid);
                if (Distance < 420 || Distance > 600) continue;
                Operation = Local.Construction()->SubmitBuild(Request);
                return Operation ? EPlacement::Pending : EPlacement::Invalid;
            }
            return EPlacement::NeedSupport;
        }

    private:
        int32 Upload = 0, Operation = 0;

        static FBlueprintDesign Design()
        {
            FBlueprintDesign Result;
            const auto Add = [&](FIntVector Center, EGHShape Shape, uint8 Rotation)
            {
                auto& P = Result.Parts.AddDefaulted_GetRef();
                P.Id = Result.Parts.Num();
                P.Kind = EPart::Module;
                P.LocalCm = Center;
                P.Spec.Material = Material;
                P.Spec.Shape = Shape;
                P.Rotation = Rotation;
            };
            // 两道横墩相距 180 cm，五根纵梁并排跨接，桥面下净空 20 cm。
            for (int32 X : {-90, 90}) Add({X, 0, 10}, EGHShape::Rod1, 4);
            for (int32 Y = -40; Y <= 40; Y += 20) Add({0, Y, 30}, EGHShape::Rod2, 2);
            return Result;
        }

        static bool Connected(TConstArrayView<FPiece> Parts)
        {
            if (Parts.Num() < Count) return false;
            for (int32 I = 0; I < Count; ++I)
            {
                const auto& P = Parts[I];
                if (P.Id != I+1 || P.Kind != EPart::Module || P.Spec.Material != Material ||
                    !P.Fixed() || !P.Intact()) return false;
                if (I < 2)
                {
                    if (P.Spec.Shape != EGHShape::Rod1 || !P.Anchored()) return false;
                }
                else if (P.Spec.Shape != EGHShape::Rod2 || P.Contacts || !Parts[0].Supports(P) ||
                    !Parts[1].Supports(P) || (I > 2 && !Parts[I-1].Supports(P))) return false;
            }
            return true;
        }
    };
}
#endif
