// Copyright (c) 2026 Shimizu Izumi and contributors.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PackagingSettings.h"

#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/CoreMisc.h"
#include "Misc/Paths.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PackagingSettings)

FPackagingOptions::FPackagingOptions()
    : TargetPlatform(FPlatformProperties::IniPlatformName())
{
    OutputDirectory.Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Mods"));
}

FPackagingOptions UPackagingSettings::GetOptionsWithDefaults() const
{
    FPackagingOptions Result = Options;

    const TArray<FString> PlatformNames = GetTargetPlatformNames();
    if (!PlatformNames.Contains(Result.TargetPlatform))
    {
        const FString DefaultPlatform = FPackagingOptions().TargetPlatform;
        if (PlatformNames.Contains(DefaultPlatform))
        {
            Result.TargetPlatform = DefaultPlatform;
        }
        else
        {
            Result.TargetPlatform = PlatformNames.Num() > 0 ? PlatformNames[0] : FString();
        }
    }

    return Result;
}

TArray<FString> UPackagingSettings::GetTargetPlatformNames()
{
    TArray<FString> PlatformNames;
    for (const ITargetPlatform* Platform : GetTargetPlatformManagerRef().GetTargetPlatforms())
    {
        if (!Platform->HasEditorOnlyData() && !Platform->IsClientOnly() && !Platform->IsServerOnly())
        {
            PlatformNames.Add(Platform->PlatformName());
        }
    }
    PlatformNames.Sort();
    return PlatformNames;
}
