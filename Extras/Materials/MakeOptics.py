"""Build the three optional pane/flight pairs. Preserve both original materials."""
import runpy
from pathlib import Path
import unreal as u
folder = Path(__file__).parent
for mode in ("Sky","Probe","Far"):
    name="M_Pane_"+mode
    path="/MPGlass/"+name
    mat=(u.EditorAssetLibrary.load_asset(path) if u.EditorAssetLibrary.does_asset_exist(path)
         else u.AssetToolsHelpers.get_asset_tools().create_asset(name,"/MPGlass",u.Material,u.MaterialFactoryNew()))
    u.MaterialEditingLibrary.delete_all_material_expressions(mat)
    runpy.run_path(str(folder/"MakeGlass.py"),init_globals={"pane_material":mat,"variant":mode})
    runpy.run_path(str(folder/"MakeFlight.py"),init_globals={"variant":mode})
    u.log("MPOptics saved "+mode)
