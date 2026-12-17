using UnrealBuildTool;

public class AshenOath : ModuleRules
{
	public AshenOath(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"InputCore",
				"EnhancedInput",
				"GameplayAbilities",
				"GameplayTags",
				"AshenOathCombat",
				"UMG"
			}
		);


		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AIModule",
				"CascadeRuntime",
				"GameplayTasks",
				"StateTreeModule",
				"GameplayStateTreeModule",
				"LevelSequence",
				"MovieScene",
				"Niagara"
			}
		);
	}
}
