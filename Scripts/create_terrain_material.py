"""通过 UE PythonScript 重建星球材质与草丛原型。依赖 GeometryScripting 编辑器插件。"""

import math

import unreal

EDITOR = unreal.MaterialEditingLibrary
PROP = unreal.MaterialProperty
FOLDER = "/Game/GalaxyHaven/Terrain"

# 地形和外壳的组件原点都是星心。世界坐标仅用于对准专服笔刷。
GROUND = """
float rock = saturate(RockWeight);
float grain = clamp(Detail.r * 2 - 1, -1, 1);
float strata = sin(dot(PlanetCm, float3(0.024, 0.013, 0.064)) + 5 * grain);
float contrast = lerp(0.12, 0.31, rock);
return saturate(Albedo.rgb * (1 + contrast * grain + rock * 0.075 * strata));
"""

BRUSH = """
float3 ambient = GroundColor.rgb * float3(.12, .17, .25);
if (BrushRadius <= 0.0) return ambient;
float3 axis = EndCm.rgb - StartCm.rgb;
float3 delta = SurfaceCm.xyz - StartCm.rgb;
float t = saturate(dot(delta,axis) / max(dot(axis,axis), 0.0001));
float d = length(delta - t * axis);
float inset = BrushRadius - d;
float aa = clamp(fwidth(d), 0.24, 3.0);
float mask = smoothstep(-0.5 * aa, 0.5 * aa, inset);
float rim = 1.0 - smoothstep(1.5 * aa, 2.6 * aa, inset);
float keyline = 1.0 - smoothstep(3.0 * aa, 4.5 * aa, inset);
float falloff = saturate(inset / BrushRadius);
float3 tint = BrushTint.rgb * (0.12 + 0.22 * falloff * falloff);
float3 edge = lerp(tint, 0.0, keyline);
return ambient + mask * lerp(edge, BrushTint.rgb * 1.3 + 0.04, rim);
"""


def material(name):
    path = FOLDER + "/" + name
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        mat = unreal.EditorAssetLibrary.load_asset(path)
        # 重建水面时，先解除单层水对专用输出节点的依赖。
        mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
        EDITOR.delete_all_material_expressions(mat)
    else:
        mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, FOLDER, unreal.Material, unreal.MaterialFactoryNew())
    mat.set_editor_property("two_sided", True)
    return mat


def node(mat, cls, x, y, **values):
    expr = EDITOR.create_material_expression(mat, cls, x, y)
    for key, value in values.items():
        expr.set_editor_property(key, value)
    return expr


def link(source, target, pin="", output=""):
    if not EDITOR.connect_material_expressions(source, output, target, pin):
        raise RuntimeError(f"未连接 {output} → {pin}，可用输入 {EDITOR.get_material_expression_input_names(target)}")


def connect(source, prop):
    if not EDITOR.connect_material_property(source, "", prop):
        raise RuntimeError(f"未连接材质属性 {prop}")


def custom(mat, title, shader, x, y, inputs):
    pins = []
    for name in inputs:
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", name)
        pins.append(pin)
    expr = node(mat, unreal.MaterialExpressionCustom, x, y, description=title, code=shader,
                output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT3, inputs=pins)
    for name, source in inputs.items():
        if isinstance(source, tuple):
            link(source[0], expr, name, source[1])
        else:
            link(source, expr, name)
    return expr


def scalar(mat, value, x, y):
    return node(mat, unreal.MaterialExpressionConstant, x, y, r=value)


def vector(mat, rgb, x, y):
    return node(mat, unreal.MaterialExpressionConstant3Vector, x, y, constant=unreal.LinearColor(*rgb, 1))


def save(asset):
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError(f"保存失败 {asset.get_name()}")
    unreal.log(f"GH terrain saved {asset.get_name()}")


def finish(mat):
    errors = EDITOR.recompile_material(mat)
    if errors:
        raise RuntimeError(f"{mat.get_name()} 材质生成失败 {errors}")
    save(mat)


def ground():
    mat = material("M_GHBrushGround")
    vertex = node(mat, unreal.MaterialExpressionVertexColor, -1450, -490)
    position = node(mat, unreal.MaterialExpressionLocalPosition, -1780, -70)
    texture = unreal.load_asset("/Engine/MaterialTemplates/Textures/T_Noise01")
    tex = node(mat, unreal.MaterialExpressionTextureObject, -1780, -550, texture=texture)
    if not texture.get_editor_property("srgb"):
        tex.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    function = unreal.load_asset("/Engine/Functions/Engine_MaterialFunctions01/Texturing/WorldAlignedTexture")
    aligned = EDITOR.create_material_function_call(mat, function, -1430, -160)
    # UE 版本可能在引脚名末尾显示引脚类型。
    names = EDITOR.get_material_expression_input_names(aligned)
    for source, prefix in ((tex, "TextureObject"), (vector(mat, (185, 185, 185), -1780, -275), "TextureSize"),
                           (position, "WorldPosition")):
        link(source, aligned, next(name for name in names if name.startswith(prefix)))
    xyz = next(name for name in EDITOR.get_material_expression_output_names(aligned) if name.startswith("XYZ"))
    color = custom(mat, "土壤与岩层", GROUND, -980, -370,
                   {"Albedo": vertex, "RockWeight": (vertex, "A"), "PlanetCm": position, "Detail": (aligned, xyz)})
    connect(color, PROP.MP_BASE_COLOR)
    roughness = node(mat, unreal.MaterialExpressionLinearInterpolate, -510, -170, const_a=.86, const_b=.63)
    link(vertex, roughness, "Alpha", "A")
    connect(roughness, PROP.MP_ROUGHNESS)
    inputs = {"GroundColor": color, "SurfaceCm": node(mat, unreal.MaterialExpressionWorldPosition, -980, 40)}
    for i, name in enumerate(("StartCm", "EndCm", "BrushTint", "BrushRadius")):
        kind = unreal.MaterialExpressionScalarParameter if name == "BrushRadius" else unreal.MaterialExpressionVectorParameter
        inputs[name] = node(mat, kind, -980, 220 + i * 190, parameter_name=name)
    connect(custom(mat, "地形施工范围", BRUSH, -470, 110, inputs), PROP.MP_EMISSIVE_COLOR)
    finish(mat)


def scenery(grass=False):
    mat = material("M_GHGrass" if grass else "M_GHScenery")
    if grass:
        mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
        EDITOR.set_base_material_usage(mat, unreal.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
        fade = node(mat, unreal.MaterialExpressionPerInstanceFadeAmount, -1100, 450)
        dither = EDITOR.create_material_function_call(mat, unreal.load_asset(
            "/Engine/Functions/Engine_MaterialFunctions02/Utility/DitherTemporalAA"), -520, 440)
        link(fade, dither, next(pin for pin in EDITOR.get_material_expression_input_names(dither)
                                if pin.startswith("Alpha")))
        connect(dither, PROP.MP_OPACITY_MASK)
        tint = node(mat, unreal.MaterialExpressionPerInstanceCustomData3Vector, -1190, -220,
                    const_default_value=unreal.LinearColor(.19, .5, .08, 1))
        color = node(mat, unreal.MaterialExpressionVertexInterpolator, -860, -220)
        link(tint, color)
    else:
        color = node(mat, unreal.MaterialExpressionVertexColor, -850, -220)
    connect(color, PROP.MP_BASE_COLOR)
    connect(scalar(mat, .83, -420, -100), PROP.MP_ROUGHNESS)
    ambient = node(mat, unreal.MaterialExpressionMultiply, -410, 130)
    link(color, ambient, "A")
    link(vector(mat, (.12, .17, .25), -850, 135), ambient, "B")
    connect(ambient, PROP.MP_EMISSIVE_COLOR)
    finish(mat)
    return mat


def water():
    mat = material("M_GHWater")
    color = node(mat, unreal.MaterialExpressionVertexColor, -860, -350)
    connect(color, PROP.MP_BASE_COLOR)
    connect(scalar(mat, .18, -380, -175), PROP.MP_ROUGHNESS)
    opacity = node(mat, unreal.MaterialExpressionLinearInterpolate, -395, 80, const_a=.08, const_b=.32)
    link(color, opacity, "Alpha", "A")
    connect(opacity, PROP.MP_OPACITY)
    # 介质系数按每厘米计算，实际水深由场景深度确定。
    terms = ((.002, .006, .008), (.026, .009, .004), .15, (1., 1., 1.))
    # 设置常量会触发编辑器即时更新，先准备所有输入，再创建需要连接的输出。
    inputs = [(scalar if i == 2 else vector)(mat, value, -870, 350 + i * 165)
              for i, value in enumerate(terms)]
    layer = node(mat, unreal.MaterialExpressionSingleLayerWaterMaterialOutput, -360, 490)
    pins = EDITOR.get_material_expression_input_names(layer)
    if len(pins) != len(terms):
        raise RuntimeError(f"单层水输出引脚不匹配 {pins}")
    for source, pin in zip(inputs, pins):
        link(source, layer, pin)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_SINGLE_LAYER_WATER)
    finish(mat)


def grass_mesh(mat):
    # 每片草叶由一段弯曲的窄带和叶尖组成，根部贴合组件原点。
    vertices, uv, triangles = [], [], []
    for i, height in enumerate((26., 30., 22., 27., 24.)):
        angle = math.tau * i / 5
        x, y = math.cos(angle), math.sin(angle)
        base = len(vertices)
        for offset, width, z, u, v in ((2, -2.6, 0, 0, 1), (2, 2.6, 0, 1, 1),
                                      (7, -1.7, .62, 0, .4), (7, 1.7, .62, 1, .4), (17, 0, 1, .5, 0)):
            vertices.append(unreal.Vector(offset*x - width*y, offset*y + width*x, height*z))
            uv.append(unreal.Vector2D(u, v))
        for a, b, c in ((0, 1, 2), (1, 3, 2), (2, 3, 4)):
            triangles.append(unreal.IntVector(base+a, base+b, base+c))
    buffers = unreal.GeometryScriptSimpleMeshBuffers()
    buffers.set_editor_property("vertices", vertices)
    buffers.set_editor_property("uv0", uv)
    buffers.set_editor_property("triangles", triangles)
    mesh = unreal.DynamicMesh()
    unreal.GeometryScript_MeshEdits.append_buffers_to_mesh(mesh, buffers)
    path = FOLDER + "/SM_GHGrass"
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        asset = unreal.EditorAssetLibrary.load_asset(path)
        options = unreal.GeometryScriptCopyMeshToAssetOptions()
        options.set_editor_property("enable_recompute_normals", True)
        options.set_editor_property("enable_recompute_tangents", True)
        _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(
            mesh, asset, options, unreal.GeometryScriptMeshWriteLOD())
    else:
        options = unreal.GeometryScriptCreateNewStaticMeshAssetOptions()
        options.set_editor_property("enable_collision", False)
        options.set_editor_property("enable_recompute_normals", True)
        options.set_editor_property("enable_recompute_tangents", True)
        asset, outcome = unreal.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(mesh, path, options)
    if not asset or outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
        raise RuntimeError(f"生成草丛网格失败 {outcome}")
    asset.set_material(0, mat)
    save(asset)


ground()
water()
scenery()
grass_mesh(scenery(grass=True))
