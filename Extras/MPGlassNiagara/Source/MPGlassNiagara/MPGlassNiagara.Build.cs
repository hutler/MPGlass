using UnrealBuildTool;

public class MPGlassNiagara : ModuleRules
{
    public MPGlassNiagara(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "MPGlass", "Niagara", "NiagaraCore" });
    }
}
