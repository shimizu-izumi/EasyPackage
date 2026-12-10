// Copyright (c) 2026 Shimizu Izumi and contributors.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PackagingTask.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Async/Async.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/App.h"
#include "Misc/AsyncTaskNotification.h"
#include "Misc/CoreMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/MonitoredProcess.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "OutputLogModule.h"
#include "Settings/ProjectPackagingSettings.h"
#include "UnrealEdMisc.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY_STATIC(LogEasyPackage, Log, All);

#define LOCTEXT_NAMESPACE "PackagingTask"

namespace PackagingTaskPrivate
{
    bool IsProjectPackage(const FString& PackageName)
    {
        FString Filename;
        if (FPackageName::IsScriptPackage(PackageName) || !FPackageName::TryConvertLongPackageNameToFilename(PackageName, Filename))
        {
            return false;
        }
        return FPaths::IsUnderDirectory(Filename, FPaths::ProjectDir());
    }

    bool IsPackageFile(const FString& Filename)
    {
        const FString Extension = FPaths::GetExtension(Filename, true);
        return Extension == TEXT(".uasset") || Extension == TEXT(".umap") || Extension == TEXT(".uexp")
            || Extension == TEXT(".ubulk") || Extension == TEXT(".uptnl");
    }

    FString Quote(const FString& Path)
    {
        return FString::Printf(TEXT("\"%s\""), *Path);
    }

    FString GetUnrealPakPath()
    {
        return FPaths::ConvertRelativePathToFull(FPlatformProcess::GenerateApplicationPath(TEXT("UnrealPak"), EBuildConfiguration::Development));
    }

    FString GetProjectFilePath()
    {
        return FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
    }

    bool SaveFile(const FString& Content, const FString& Filename)
    {
        if (FFileHelper::SaveStringToFile(Content, *Filename))
        {
            return true;
        }
        UE_LOG(LogEasyPackage, Error, TEXT("Failed to write %s"), *Filename);
        return false;
    }
}

FPackagingTask::FPackagingTask(const TArray<FString>& InPaths, bool bInAreFolders, const FPackagingOptions& InOptions)
    : Paths(InPaths)
    , bAreFolders(bInAreFolders)
    , Options(InOptions)
{
}

FPackagingTask::~FPackagingTask()
{
    FEditorDelegates::OnShutdownPostPackagesSaved.Remove(ShutdownHandle);
}

void FPackagingTask::Start()
{
    check(IsInGameThread());
    if (bRunning)
    {
        return;
    }

    const ITargetPlatform* TargetPlatform = GetTargetPlatformManagerRef().FindTargetPlatform(*Options.TargetPlatform);
    if (!TargetPlatform)
    {
        FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("UnknownPlatform", "Target platform '{0}' is not available."), FText::FromString(Options.TargetPlatform)));
        return;
    }
    IniPlatformName = TargetPlatform->IniPlatformName();

    const TArray<FString> Candidates = GatherPackages();
    if (!SaveDirtyPackages(Candidates))
    {
        UE_LOG(LogEasyPackage, Display, TEXT("Packaging canceled while saving packages."));
        return;
    }

    Packages.Reset();
    for (const FString& PackageName : Candidates)
    {
        if (FPackageName::DoesPackageExist(PackageName))
        {
            Packages.Add(PackageName);
        }
        else
        {
            UE_LOG(LogEasyPackage, Warning, TEXT("Skipping %s, it is not saved to disk."), *PackageName);
        }
    }

    if (Packages.Num() == 0)
    {
        FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("NothingToPackage", "Nothing to package. Only saved assets of this project (Content folder or project plugins) can be packaged."));
        return;
    }

    ReadPackagingSettings();

    bRunning = true;
    bCancelRequested = false;

    FAsyncTaskNotificationConfig NotificationConfig;
    NotificationConfig.TitleText = FText::Format(LOCTEXT("InProgress", "Packaging {0} for {1}..."),
        FText::FromString(FPaths::GetCleanFilename(GetOutputBasePath())), FText::FromString(Options.TargetPlatform));
    NotificationConfig.bKeepOpenOnFailure = true;
    Notification = MakeUnique<FAsyncTaskNotification>(NotificationConfig);

    ShutdownHandle = FEditorDelegates::OnShutdownPostPackagesSaved.AddSP(this, &FPackagingTask::Cancel);

    UE_LOG(LogEasyPackage, Display, TEXT("Packaging %d package(s) for %s into %s:"), Packages.Num(), *Options.TargetPlatform, bUseIoStore ? TEXT("pak + IoStore container") : TEXT("pak"));
    for (const FString& PackageName : Packages)
    {
        UE_LOG(LogEasyPackage, Display, TEXT("    %s"), *PackageName);
    }

    if (Options.bCookBeforePackaging)
    {
        RunCook();
    }
    else
    {
        RunPackaging();
    }
}

void FPackagingTask::Cancel()
{
    if (!bRunning)
    {
        return;
    }

    bCancelRequested = true;
    if (Process.IsValid())
    {
        Process->Cancel(true);
    }
}

bool FPackagingTask::IsRunning() const
{
    return bRunning;
}

TArray<FString> FPackagingTask::GatherPackages() const
{
    IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();

    TArray<FName> SelectedPackages;
    if (bAreFolders)
    {
        TArray<FName> PackagePaths;
        for (const FString& Path : Paths)
        {
            PackagePaths.Add(FName(*Path));
        }

        TArray<FAssetData> Assets;
        AssetRegistry.GetAssetsByPaths(PackagePaths, Assets, /*bRecursive*/ true);
        for (const FAssetData& Asset : Assets)
        {
            SelectedPackages.AddUnique(Asset.PackageName);
        }
    }
    else
    {
        for (const FString& Path : Paths)
        {
            SelectedPackages.AddUnique(FName(*Path));
        }
    }

    TSet<FName> Result;
    TArray<FName> PendingPackages;
    for (const FName PackageName : SelectedPackages)
    {
        if (PackagingTaskPrivate::IsProjectPackage(PackageName.ToString()))
        {
            Result.Add(PackageName);
            PendingPackages.Add(PackageName);
        }
        else
        {
            UE_LOG(LogEasyPackage, Warning, TEXT("Skipping %s, only content of this project can be packaged."), *PackageName.ToString());
        }
    }

    if (Options.bIncludeDependencies)
    {
        while (PendingPackages.Num() > 0)
        {
            const FName PackageName = PendingPackages.Pop();

            TArray<FName> Dependencies;
            AssetRegistry.GetDependencies(PackageName, Dependencies, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Game);
            for (const FName Dependency : Dependencies)
            {
                if (!Result.Contains(Dependency) && PackagingTaskPrivate::IsProjectPackage(Dependency.ToString()))
                {
                    Result.Add(Dependency);
                    PendingPackages.Add(Dependency);
                }
            }
        }
    }

    TArray<FString> PackageNames;
    PackageNames.Reserve(Result.Num());
    for (const FName PackageName : Result)
    {
        PackageNames.Add(PackageName.ToString());
    }
    PackageNames.Sort();
    return PackageNames;
}

bool FPackagingTask::SaveDirtyPackages(const TArray<FString>& PackageNames)
{
    TArray<UPackage*> DirtyPackages;
    for (const FString& PackageName : PackageNames)
    {
        UPackage* Package = FindPackage(nullptr, *PackageName);
        if (Package && Package->IsDirty())
        {
            DirtyPackages.Add(Package);
        }
    }

    if (DirtyPackages.Num() == 0)
    {
        return true;
    }
    return FEditorFileUtils::PromptForCheckoutAndSave(DirtyPackages, /*bCheckDirty*/ false, /*bPromptToSave*/ true) != FEditorFileUtils::PR_Cancelled;
}

void FPackagingTask::ReadPackagingSettings()
{
    const UProjectPackagingSettings* Settings = GetDefault<UProjectPackagingSettings>();

    bUseIoStore = Settings->UsePakFile && Settings->bUseIoStore;

    CompressionArgs.Reset();
    if (Options.bCompress)
    {
        int32 CompressionLevel = Settings->PackageCompressionLevel_DebugDevelopment;
        if (Settings->ForDistribution)
        {
            CompressionLevel = Settings->PackageCompressionLevel_Distribution;
        }
        else if (Settings->BuildConfiguration == EProjectPackagingBuildConfigurations::PPBC_Test
            || Settings->BuildConfiguration == EProjectPackagingBuildConfigurations::PPBC_Shipping)
        {
            CompressionLevel = Settings->PackageCompressionLevel_TestShipping;
        }

        if (!Settings->PackageCompressionFormat.IsEmpty())
        {
            CompressionArgs += TEXT(" -compressionformats=") + Settings->PackageCompressionFormat;
        }
        if (CompressionLevel != 0)
        {
            CompressionArgs += FString::Printf(TEXT(" -compresslevel=%d"), CompressionLevel);
        }
        if (!Settings->PackageCompressionMethod.IsEmpty())
        {
            CompressionArgs += TEXT(" -compressmethod=") + Settings->PackageCompressionMethod;
        }
        if (!Settings->PackageAdditionalCompressionOptions.IsEmpty())
        {
            CompressionArgs += TEXT(" ") + Settings->PackageAdditionalCompressionOptions;
        }
    }

    if (Settings->bShareMaterialShaderCode)
    {
        UE_LOG(LogEasyPackage, Warning, TEXT("'Share Material Shader Code' is enabled in Project Settings > Packaging. ")
            TEXT("Shaders are then written to a shared shader library instead of the packages and are not part of the mod, so its materials may not render correctly."));
    }
}

void FPackagingTask::RunCook()
{
    const FString CommandLineFile = GetWorkDir() / TEXT("CookPackages.txt");
    TArray<FString> PackageArgs;
    PackageArgs.Reserve(Packages.Num());
    for (const FString& PackageName : Packages)
    {
        PackageArgs.Add(TEXT("-PACKAGE=") + PackageName);
    }
    if (!PackagingTaskPrivate::SaveFile(FString::Join(PackageArgs, TEXT(" ")), CommandLineFile))
    {
        Finish(EResult::Failed);
        return;
    }

    FString Params = FString::Printf(TEXT("%s -run=cook -targetplatform=%s -cooksinglepackagenorefs -OutputDir=%s -SkipZenStore")
        TEXT(" -unattended -nop4 -NoLogTimes -UTF8Output -stdout -FullStdOutLogOutput -CrashForUAT -CmdLineFile=%s"),
        *PackagingTaskPrivate::Quote(PackagingTaskPrivate::GetProjectFilePath()),
        *Options.TargetPlatform,
        *PackagingTaskPrivate::Quote(GetCookedDir()),
        *PackagingTaskPrivate::Quote(CommandLineFile));
    if (Options.bUnversioned)
    {
        Params += TEXT(" -unversioned");
    }

    LaunchStep(FUnrealEdMisc::Get().GetExecutableForCommandlets(), Params,
        FText::Format(LOCTEXT("Cooking", "Cooking content for {0}..."), FText::FromString(Options.TargetPlatform)),
        [this]() { RunPackaging(); });
}

void FPackagingTask::RunPackaging()
{
    if (!WriteResponseFiles())
    {
        Finish(EResult::Failed);
        return;
    }

    if (!FPaths::FileExists(PackagingTaskPrivate::GetUnrealPakPath()))
    {
        UE_LOG(LogEasyPackage, Error, TEXT("UnrealPak not found at %s. On a source build, build the UnrealPak target first."), *PackagingTaskPrivate::GetUnrealPakPath());
        Finish(EResult::Failed);
        return;
    }

    if (bUseIoStore)
    {
        RunIoStore();
    }
    else
    {
        RunPak();
    }
}

bool FPackagingTask::WriteResponseFiles()
{
    const FString CookedDir = GetCookedDir();
    const FString CookedProjectDir = CookedDir / FApp::GetProjectName();

    const TCHAR* LineOptions = Options.bCompress ? TEXT(" -compress") : TEXT("");
    TArray<FString> PakLines;
    TArray<FString> IoStoreLines;
    TArray<FString> MissingPackages;
    for (const FString& PackageName : Packages)
    {
        FString SourcePath;
        FPackageName::TryConvertLongPackageNameToFilename(PackageName, SourcePath);
        FPaths::MakePathRelativeTo(SourcePath, *FPaths::ProjectDir());

        const FString CookedBase = CookedProjectDir / SourcePath;
        const FString CookedFolder = FPaths::GetPath(CookedBase);
        TArray<FString> FoundFiles;
        IFileManager::Get().FindFiles(FoundFiles, *(CookedBase + TEXT(".*")), true, false);
        if (FoundFiles.Num() == 0)
        {
            MissingPackages.Add(PackageName);
            continue;
        }

        for (const FString& FoundFile : FoundFiles)
        {
            const FString CookedFile = CookedFolder / FoundFile;
            const FString MountPath = TEXT("../../../") + CookedFile.RightChop(CookedDir.Len() + 1);
            const FString Line = FString::Printf(TEXT("%s %s%s"), *PackagingTaskPrivate::Quote(CookedFile), *PackagingTaskPrivate::Quote(MountPath), LineOptions);
            if (bUseIoStore && PackagingTaskPrivate::IsPackageFile(FoundFile))
            {
                IoStoreLines.Add(Line);
            }
            else
            {
                PakLines.Add(Line);
            }
        }
    }

    for (const FString& PackageName : MissingPackages)
    {
        UE_LOG(LogEasyPackage, Warning, TEXT("No cooked files for %s, it is editor-only or was not cooked. Skipped."), *PackageName);
    }

    if (PakLines.Num() + IoStoreLines.Num() == 0)
    {
        UE_LOG(LogEasyPackage, Error, TEXT("No cooked files found in %s. Enable 'Cook before packaging' and try again."), *CookedDir);
        return false;
    }

    const FString OutputBase = GetOutputBasePath();
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(OutputBase), true);
    for (const TCHAR* Extension : { TEXT(".pak"), TEXT(".utoc"), TEXT(".ucas") })
    {
        IFileManager::Get().Delete(*(OutputBase + Extension), false, true, true);
    }

    if (!PackagingTaskPrivate::SaveFile(FString::Join(PakLines, LINE_TERMINATOR), GetWorkDir() / TEXT("PakList.txt"))
        || (bUseIoStore && !PackagingTaskPrivate::SaveFile(FString::Join(IoStoreLines, LINE_TERMINATOR), GetWorkDir() / TEXT("IoStoreList.txt"))))
    {
        return false;
    }

    UE_LOG(LogEasyPackage, Display, TEXT("Packing %d file(s)."), PakLines.Num() + IoStoreLines.Num());
    return true;
}

void FPackagingTask::RunIoStore()
{
    const FString WorkDir = GetWorkDir();
    const FString MetadataDir = GetCookedDir() / FApp::GetProjectName() / TEXT("Metadata");
    const FString OutputBase = GetOutputBasePath();

    const FString CommandsFile = WorkDir / TEXT("IoStoreCommands.txt");
    const FString Command = FString::Printf(TEXT("-Output=%s -ContainerName=%s -ResponseFile=%s"),
        *PackagingTaskPrivate::Quote(OutputBase + TEXT(".utoc")),
        *PackagingTaskPrivate::Quote(FPaths::GetCleanFilename(OutputBase)),
        *PackagingTaskPrivate::Quote(WorkDir / TEXT("IoStoreList.txt")));
    if (!PackagingTaskPrivate::SaveFile(Command, CommandsFile))
    {
        Finish(EResult::Failed);
        return;
    }

    IFileManager::Get().MakeDirectory(*(WorkDir / TEXT("Staging")), true);
    const FString Params = FString::Printf(TEXT("%s -CreateGlobalContainer=%s -CookedDirectory=%s -PackageStoreManifest=%s -ScriptObjects=%s -Commands=%s")
        TEXT(" -platform=%s -unattended -UTF8Output%s"),
        *PackagingTaskPrivate::Quote(PackagingTaskPrivate::GetProjectFilePath()),
        *PackagingTaskPrivate::Quote(WorkDir / TEXT("Staging/global.utoc")),
        *PackagingTaskPrivate::Quote(GetCookedDir()),
        *PackagingTaskPrivate::Quote(MetadataDir / TEXT("packagestore.manifest")),
        *PackagingTaskPrivate::Quote(MetadataDir / TEXT("scriptobjects.bin")),
        *PackagingTaskPrivate::Quote(CommandsFile),
        *IniPlatformName,
        *CompressionArgs);

    LaunchStep(PackagingTaskPrivate::GetUnrealPakPath(), Params,
        FText::Format(LOCTEXT("CreatingIoStore", "Creating IoStore container for {0}..."), FText::FromString(Options.TargetPlatform)),
        [this]() { RunPak(); });
}

void FPackagingTask::RunPak()
{
    const FString Params = FString::Printf(TEXT("%s %s -create=%s -platform=%s -multiprocess -unattended -UTF8Output%s"),
        *PackagingTaskPrivate::Quote(PackagingTaskPrivate::GetProjectFilePath()),
        *PackagingTaskPrivate::Quote(GetOutputBasePath() + TEXT(".pak")),
        *PackagingTaskPrivate::Quote(GetWorkDir() / TEXT("PakList.txt")),
        *IniPlatformName,
        *CompressionArgs);

    LaunchStep(PackagingTaskPrivate::GetUnrealPakPath(), Params,
        FText::Format(LOCTEXT("CreatingPak", "Creating pak file for {0}..."), FText::FromString(Options.TargetPlatform)),
        [this]() { Finish(EResult::Succeeded); });
}

void FPackagingTask::LaunchStep(const FString& Executable, const FString& Params, const FText& StatusText, TFunction<void()> OnSucceeded)
{
    Notification->SetProgressText(StatusText);
    UE_LOG(LogEasyPackage, Display, TEXT("Running %s %s"), *PackagingTaskPrivate::Quote(Executable), *Params);

    Process = MakeShared<FMonitoredProcess>(Executable, Params, /*InHidden*/ true);

    Process->OnOutput().BindLambda([](FString Line)
    {
        UE_LOG(LogEasyPackage, Log, TEXT("%s"), *Line);
    });

    TWeakPtr<FPackagingTask> WeakTask = AsShared();
    const FString StepName = FPaths::GetBaseFilename(Executable);
    Process->OnCompleted().BindLambda([WeakTask, StepName, OnSucceeded = MoveTemp(OnSucceeded)](int32 ReturnCode)
    {
        AsyncTask(ENamedThreads::GameThread, [WeakTask, StepName, OnSucceeded, ReturnCode]()
        {
            if (TSharedPtr<FPackagingTask> This = WeakTask.Pin())
            {
                This->OnStepCompleted(StepName, ReturnCode, OnSucceeded);
            }
        });
    });
    Process->OnCanceled().BindLambda([WeakTask]()
    {
        AsyncTask(ENamedThreads::GameThread, [WeakTask]()
        {
            if (TSharedPtr<FPackagingTask> This = WeakTask.Pin())
            {
                This->Finish(EResult::Canceled);
            }
        });
    });

    if (!Process->Launch())
    {
        UE_LOG(LogEasyPackage, Error, TEXT("Failed to launch %s"), *Executable);
        Finish(EResult::Failed);
    }
}

void FPackagingTask::OnStepCompleted(const FString& StepName, int32 ReturnCode, const TFunction<void()>& OnSucceeded)
{
    if (bCancelRequested)
    {
        Finish(EResult::Canceled);
        return;
    }

    if (ReturnCode != 0)
    {
        UE_LOG(LogEasyPackage, Error, TEXT("%s failed with exit code %d."), *StepName, ReturnCode);
        Finish(EResult::Failed);
        return;
    }

    OnSucceeded();
}

void FPackagingTask::Finish(EResult Result)
{
    if (!bRunning)
    {
        return;
    }
    bRunning = false;

    FEditorDelegates::OnShutdownPostPackagesSaved.Remove(ShutdownHandle);
    ShutdownHandle.Reset();

    const FString PakPath = GetOutputBasePath() + TEXT(".pak");
    switch (Result)
    {
    case EResult::Succeeded:
        UE_LOG(LogEasyPackage, Display, TEXT("Packaging complete: %s"), *PakPath);
        if (bUseIoStore)
        {
            UE_LOG(LogEasyPackage, Display, TEXT("IoStore container: %s.utoc/.ucas"), *GetOutputBasePath());
        }
        Notification->SetComplete(LOCTEXT("Succeeded", "Packaging complete!"), FText(), /*bSuccess*/ true);
        if (Options.bOpenFolderWhenDone)
        {
            FPlatformProcess::ExploreFolder(*PakPath);
        }
        break;

    case EResult::Failed:
        UE_LOG(LogEasyPackage, Error, TEXT("Packaging failed."));
        Notification->SetHyperlink(FSimpleDelegate::CreateLambda([]() { FOutputLogModule::Get().FocusOutputLog(); }), LOCTEXT("ShowOutputLog", "Show Output Log"));
        Notification->SetComplete(LOCTEXT("Failed", "Packaging failed!"), FText(), /*bSuccess*/ false);
        break;

    case EResult::Canceled:
        UE_LOG(LogEasyPackage, Warning, TEXT("Packaging canceled."));
        Notification->SetComplete(LOCTEXT("Canceled", "Packaging canceled!"), FText(), /*bSuccess*/ false);
        break;
    }
}

FString FPackagingTask::GetCookedDir() const
{
    return GetWorkDir() / TEXT("Cooked") / Options.TargetPlatform;
}

FString FPackagingTask::GetWorkDir() const
{
    return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EasyPackage"));
}

FString FPackagingTask::GetOutputBasePath() const
{
    const FString BaseName = FPaths::GetBaseFilename(Options.FileName.TrimStartAndEnd());
    FString OutputDir = Options.OutputDirectory.Path.TrimStartAndEnd();

    // IoStore writes three files (.pak, .utoc, .ucas), so keep them together in a folder named after the mod
    if (bUseIoStore)
    {
        FString FolderName = BaseName;
        if (FolderName.EndsWith(TEXT("_P")) && FolderName.Len() > 2)
        {
            FolderName.LeftChopInline(2);
        }
        OutputDir /= FolderName;
    }

    return FPaths::ConvertRelativePathToFull(OutputDir / BaseName);
}

#undef LOCTEXT_NAMESPACE
