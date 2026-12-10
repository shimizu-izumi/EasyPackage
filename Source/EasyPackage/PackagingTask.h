// Copyright (c) 2026 Shimizu Izumi and contributors.
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "CoreMinimal.h"
#include "PackagingSettings.h"

class FAsyncTaskNotification;
class FMonitoredProcess;

class FPackagingTask : public TSharedFromThis<FPackagingTask>
{
public:
    FPackagingTask(const TArray<FString>& InPaths, bool bInAreFolders, const FPackagingOptions& InOptions);
    ~FPackagingTask();

    void Start();
    void Cancel();
    bool IsRunning() const;

private:
    enum class EResult : uint8
    {
        Succeeded,
        Failed,
        Canceled
    };

    TArray<FString> GatherPackages() const;

    static bool SaveDirtyPackages(const TArray<FString>& PackageNames);

    void ReadPackagingSettings();

    void RunCook();
    void RunPackaging();
    void RunIoStore();
    void RunPak();

    bool WriteResponseFiles();

    void LaunchStep(const FString& Executable, const FString& Params, const FText& StatusText, TFunction<void()> OnSucceeded);
    void OnStepCompleted(const FString& StepName, int32 ReturnCode, const TFunction<void()>& OnSucceeded);
    void Finish(EResult Result);

    FString GetCookedDir() const;
    FString GetWorkDir() const;
    FString GetOutputBasePath() const;

    TArray<FString> Paths;
    bool bAreFolders = false;
    FPackagingOptions Options;

    TArray<FString> Packages;

    FString IniPlatformName;

    bool bUseIoStore = false;
    FString CompressionArgs;

    TSharedPtr<FMonitoredProcess> Process;

    TUniquePtr<FAsyncTaskNotification> Notification;
    FDelegateHandle ShutdownHandle;
    bool bRunning = false;
    bool bCancelRequested = false;
};
