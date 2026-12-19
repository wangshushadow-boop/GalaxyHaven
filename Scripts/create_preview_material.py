"""用 UE PythonScript 命令生成可调透明度的施工预览材质。"""

import unreal

name = "M_GHBuildPreview"
folder = "/Game/GalaxyHaven/Terrain"
editor = unreal.MaterialEditingLibrary
path = f"{folder}/{name}"
if unreal.EditorAssetLibrary.does_asset_exist(path):
    mat = unreal.EditorAssetLibrary.load_asset(path)
    editor.delete_all_material_expressions(mat)
else:
    mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, folder, unreal.Material, unreal.MaterialFactoryNew())
mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
mat.set_editor_property("two_sided", True)
color = editor.create_material_expression(mat, unreal.MaterialExpressionVertexColor, -380, 0)
opacity = editor.create_material_expression(mat, unreal.MaterialExpressionScalarParameter, -380, 200)
opacity.set_editor_property("parameter_name", "PreviewOpacity")
opacity.set_editor_property("default_value", 1.0)
for node, prop in [(color, unreal.MaterialProperty.MP_EMISSIVE_COLOR),
                   (opacity, unreal.MaterialProperty.MP_OPACITY)]:
    if not editor.connect_material_property(node, "", prop):
        raise RuntimeError(f"未连接材质输入 {prop}")
editor.recompile_material(mat)
if not unreal.EditorAssetLibrary.save_loaded_asset(mat):
    raise RuntimeError("保存施工预览材质失败")
