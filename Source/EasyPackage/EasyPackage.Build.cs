// Copyright (c) 2026 Shimizu Izumi and contributors.
// SPDX-License-Identifier: GPL-3.0-or-later

using UnrealBuildTool;

public class EasyPackage : ModuleRules
{
    public EasyPackage(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "AssetRegistry",
                "ContentBrowser",
                "Core",
                "CoreUObject",
                "DeveloperToolSettings",
                "Engine",
                "OutputLog",
                "PropertyEditor",
                "Slate",
                "SlateCore",
                "TargetPlatform",
                "ToolMenus",
                "ToolWidgets",
                "UnrealEd"
            });
    }
}
