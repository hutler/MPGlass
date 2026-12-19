"""Rebuild the plugin's optical material in the Unreal 5.8 editor."""
import unreal as u
from pathlib import Path

ed = u.MaterialEditingLibrary
assets = u.EditorAssetLibrary
flight = "flight_material" in globals()
variant = globals().get("variant", "Default")
mat = flight_material if flight else globals().get("pane_material") or assets.load_asset("/MPGlass/M_Pane")
# The default pane is referenced by the native class. Rewire its outputs in place.
mat.set_editor_property("blend_mode", u.BlendMode.BLEND_TRANSLUCENT)
mat.set_editor_property("shading_model", u.MaterialShadingModel.MSM_UNLIT)
mat.set_editor_property("two_sided", True)
if variant != "Far":
    mat.set_editor_property("refraction_method", u.RefractionMode.RM_2D_OFFSET)
else:
    mat.set_editor_property("refraction_method", u.RefractionMode.RM_NONE)

def expr(name, x, y, **kwargs):
    e = ed.create_material_expression(mat, getattr(u, "MaterialExpression"+name), x, y)
    for k, v in kwargs.items():
        e.set_editor_property(k, v)
    return e

def connect(a, output, b, slot):
    assert ed.connect_material_expressions(a, output, b, slot), slot

def custom(name, x, y, output, code, sources):
    inputs = []
    for key in sources:
        item = u.CustomInput()
        item.set_editor_property("input_name", key)
        inputs.append(item)
    e = expr("Custom",x,y,description=name,inputs=inputs,output_type=output,code=code)
    for key, (node, pin) in sources.items():
        connect(node, pin, e, key)
    return e

color = expr("VertexColor",-1280,0)
eye = expr("CameraVectorWS",-1280,260)
if flight:
    position = expr("WorldPosition",-1900,420)
    normal = custom("Rotated shard face",-1560,410,u.CustomMaterialOutputType.CMOT_FLOAT3,
                    "return normalize(cross(ddy(Pos),ddx(Pos)));",dict(Pos=(position,"")))
else:
    normal = expr("PixelNormalWS",-1280,440)
probe = expr("TextureSampleParameterCube",-1250,-365,parameter_name="GlassEnvironment",
             texture=assets.load_asset("/Engine/EngineResources/DefaultTextureCube"))
direction = expr("ReflectionVectorWS",-1550,-350)
if flight:
    direction = custom("Flight reflection",-1530,-520,u.CustomMaterialOutputType.CMOT_FLOAT3,
        "return reflect(-normalize(V),N);",dict(V=(eye,""),N=(normal,"")))
connect(direction, "", probe, "UVs")
def scalar(name, value, y):
    return expr("ScalarParameter",-1250,y,parameter_name=name,default_value=value)
strength = scalar("ReflectionGain",1.0,620)
ior = scalar("IOR",1.52,840)
use_probe = scalar("HasEnvironment",0,1050)
code = (Path(__file__).parent / "ThinGlass.hlsl").read_text(encoding="utf-8")
params = dict(Tint=(color,""),Density=(color,"A"),EyeDir=(eye,""),SurfaceNormal=(normal,""),
              Gain=(strength,""),IOR=(ior,""))
if variant in ("Probe","Far"):
    code = code[:code.index("float3 r =")] + "float3 env = Environment;\n" + code[code.index("// Convert absorption"):]
    params["Environment"] = (probe,"RGB")
elif variant == "Sky":
    code = code.replace("lerp(sky + strip * 1.9, Environment, saturate(UseProbe))","sky + strip * 1.9")
else:
    params.update(Environment=(probe,"RGB"),UseProbe=(use_probe,""))
surface = custom("Thin glass | reflection and transmission",-765,-130,
                 u.CustomMaterialOutputType.CMOT_FLOAT4,code,params)
for y, alpha, prop in [(0,False,u.MaterialProperty.MP_EMISSIVE_COLOR),(210,True,u.MaterialProperty.MP_OPACITY)]:
    mask = expr("ComponentMask",-310,y,r=not alpha,g=not alpha,b=not alpha,a=alpha)
    connect(surface,"",mask,"")
    assert ed.connect_material_property(mask,"",prop)
bend = scalar("Distortion",.0012,1290)
offset = custom("Thin slab | screen offset",-750,725,u.CustomMaterialOutputType.CMOT_FLOAT2,
    """float3 n = normalize(SurfaceNormal);
float3 v = normalize(EyeDir);
n *= sign(dot(v,n));
float3 lateral = n - dot(v,n) * v;
float2 viewXY = mul(lateral,(float3x3)ResolvedView.TranslatedWorldToView).xy;
return viewXY * float2(1,-1) * Strength;""",
    dict(SurfaceNormal=(normal,""),EyeDir=(eye,""),Strength=(bend,"")))
if variant != "Far":
    assert ed.connect_material_property(offset,"",u.MaterialProperty.MP_REFRACTION)
if not flight:
    ed.recompile_material(mat)
    assert assets.save_loaded_asset(mat,False)
    u.log("MPGlass optical material saved")
