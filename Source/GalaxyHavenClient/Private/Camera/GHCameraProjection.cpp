#include "Camera/GHCameraProjection.h"
#include "Camera/GHCamera.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "SceneView.h"
#include "Widgets/SViewport.h"

FGHCameraProjection FGHCamera::Projection(const FGeometry* PaintGeometry) const
{
    const auto* Local = Active() ? Owner->GetLocalPlayer() : nullptr;
    const auto* Client = Local ? Local->ViewportClient.Get() : nullptr;
    FSceneViewProjectionData Data;
    if (!Client || !Local->GetProjectionData(Client->Viewport, Data)) return {};
    const auto Widget = PaintGeometry ? nullptr : Client->GetGameViewportWidget();
    if (!PaintGeometry && !Widget) return {};
    const auto& Geo = PaintGeometry ? *PaintGeometry : Widget->GetCachedGeometry();
    const FVector2D Size(Geo.GetLocalSize());
    const auto Rect = Data.GetViewRect();
    const auto Lens = Data.GetConstrainedViewRect();
    if (Size.X <= 0 || Size.Y <= 0 || Rect.IsEmpty() || Lens.IsEmpty()) return {};

    // Slate 对应整个视口，UE 的投影矩阵作用于宽高比约束后的矩形。
    FGHCameraProjection View;
    View.Geometry = Geo;
    View.Lens = Lens;
    View.Offset = Rect.Min;
    View.Scale = FVector2D(Rect.Size()) / Size;
    View.Matrix = Data.ComputeViewProjectionMatrix();
    View.Eye = Data.ViewOrigin;
    View.Right = Data.ViewRotationMatrix.GetColumn(0);
    View.Up = Data.ViewRotationMatrix.GetColumn(1);
    View.Forward = Data.ViewRotationMatrix.GetColumn(2);
    View.Focal = .5 * Data.ProjectionMatrix.M[0][0] * Lens.Width() / Rect.Width();
    return View;
}

bool FGHCameraProjection::Project(FVector World, FVector2f& Local) const
{
    FVector2D Pixel;
    if (!*this || !FSceneView::ProjectWorldToScreen(World, Lens, Matrix, Pixel)) return false;
    Local = FVector2f((Pixel - FVector2D(Offset)) / Scale);
    return true;
}

bool FGHCameraProjection::ProjectAbsolute(FVector World, FVector2D& Absolute) const
{
    FVector2f Local;
    if (!Project(World, Local)) return false;
    Absolute = Geometry.LocalToAbsolute(Local);
    return true;
}

bool FGHCameraProjection::Ray(FVector2D Absolute, FVector& Origin, FVector& Direction) const
{
    if (!*this || !Geometry.IsUnderLocation(Absolute)) return false;
    // 与 PlayerController 的浮点像素输入一致，避免缩放误差把整数像素截到上一行。
    const FVector2f Pixel(FVector2D(Offset) + FVector2D(Geometry.AbsoluteToLocal(Absolute)) * Scale);
    if (!Lens.Contains(FIntPoint(FMath::FloorToInt(Pixel.X), FMath::FloorToInt(Pixel.Y)))) return false;
    FSceneView::DeprojectScreenToWorld(FVector2D(Pixel), Lens, Matrix.InverseFast(), Origin, Direction);
    return true;
}
