#include "UI/GHUIDrawing.h"
#include "Engine/Texture2D.h"

UTexture2D* GH::UI::MakeTexture(FIntPoint Size, TConstArrayView<FColor> Pixels)
{
    // 传入完整像素时，CreateTransient 会初始化单级纹理并更新渲染资源。
    const auto Bytes = MakeArrayView64(reinterpret_cast<const uint8*>(Pixels.GetData()), Pixels.NumBytes());
    return UTexture2D::CreateTransient(Size.X, Size.Y, PF_B8G8R8A8, NAME_None, Bytes);
}
