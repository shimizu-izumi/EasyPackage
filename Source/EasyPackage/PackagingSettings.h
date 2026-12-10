// Copyright (c) 2026 Shimizu Izumi and contributors.
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"

#include "PackagingSettings.generated.h"

USTRUCT()
struct FPackagingOptions
{
    GENERATED_BODY()

    FPackagingOptions();

    /** Pak file name. The _P suffix makes the game mount it after its own paks. */
    UPROPERTY(EditAnywhere, Transient, Category = "Output", meta = (NoResetToDefault))
    FString FileName;

    /** Folder the pak is written to. With IoStore, the pak and its container go in a subfolder named after the file, without _P. */
    UPROPERTY(EditAnywhere, Category = "Output", meta = (DisplayName = "Output Folder"))
    FDirectoryPath OutputDirectory;

    /** Compress the files in the pak with the project's compression settings */
    UPROPERTY(EditAnywhere, Category = "Output")
    bool bCompress = true;

    /** Open the output folder in Explorer when packaging succeeded */
    UPROPERTY(EditAnywhere, Category = "Output", meta = (DisplayName = "Open Output Folder When Done"))
    bool bOpenFolderWhenDone = true;

    /** Platform the assets are cooked for */
    UPROPERTY(EditAnywhere, Category = "Cook", meta = (GetOptions = "EasyPackage.PackagingSettings.GetTargetPlatformNames"))
    FString TargetPlatform;

    /** Also package the project assets the selection references. Engine content is never included. */
    UPROPERTY(EditAnywhere, Category = "Cook")
    bool bIncludeDependencies = true;

    /** Cook the assets first. If disabled, the files of the last cook are packed. */
    UPROPERTY(EditAnywhere, Category = "Cook")
    bool bCookBeforePackaging = true;

    /** Save the cooked packages without engine version, like a shipping build */
    UPROPERTY(EditAnywhere, Category = "Cook")
    bool bUnversioned = true;
};

UCLASS(Config = EditorPerProjectUserSettings)
class UPackagingSettings : public UObject
{
    GENERATED_BODY()

public:
    UPROPERTY(Config)
    FPackagingOptions Options;

    FPackagingOptions GetOptionsWithDefaults() const;

    UFUNCTION()
    static TArray<FString> GetTargetPlatformNames();
};
