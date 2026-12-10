// Copyright (c) 2026 Shimizu Izumi and contributors.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ContentBrowserMenuContexts.h"
#include "Dialog/SCustomDialog.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IStructureDetailsView.h"
#include "Misc/MessageDialog.h"
#include "Modules/ModuleManager.h"
#include "PackagingSettings.h"
#include "PackagingTask.h"
#include "PropertyEditorModule.h"
#include "ToolMenus.h"
#include "UObject/StructOnScope.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "FEasyPackageModule"

class FEasyPackageModule : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FEasyPackageModule::RegisterMenus));
    }

    virtual void ShutdownModule() override
    {
        UToolMenus::UnRegisterStartupCallback(this);
        UToolMenus::UnregisterOwner(this);

        if (ActiveTask.IsValid())
        {
            ActiveTask->Cancel();
            ActiveTask.Reset();
        }
    }

private:
    void RegisterMenus()
    {
        FToolMenuOwnerScoped OwnerScoped(this);

        if (UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("ContentBrowser.AssetContextMenu"))
        {
            FToolMenuSection& Section = Menu->FindOrAddSection("CommonAssetActions");

            FToolUIAction Action;
            Action.ExecuteAction = FToolMenuExecuteAction::CreateRaw(this, &FEasyPackageModule::OnPackageAssets);

            FToolMenuEntry& Entry = Section.AddMenuEntry("Package_Assets",
                LOCTEXT("Package", "Package"),
                LOCTEXT("PackageTip", "Package the selected assets as a mod."),
                FSlateIcon(),
                Action);
            Entry.InsertPosition = FToolMenuInsert(NAME_None, EToolMenuInsertType::First);
        }

        if (UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("ContentBrowser.FolderContextMenu"))
        {
            FToolMenuSection& Section = Menu->FindOrAddSection("Section");

            FToolUIAction Action;
            Action.ExecuteAction = FToolMenuExecuteAction::CreateRaw(this, &FEasyPackageModule::OnPackageFolders);

            FToolMenuEntry& Entry = Section.AddMenuEntry("Package_Folders",
                LOCTEXT("Package", "Package"),
                LOCTEXT("PackageFolderTip", "Package the selected folders as a mod."),
                FSlateIcon(),
                Action);
            Entry.InsertPosition = FToolMenuInsert("FolderContext", EToolMenuInsertType::After);
        }
    }

    void OnPackageAssets(const FToolMenuContext& MenuContext)
    {
        if (const UContentBrowserAssetContextMenuContext* AssetContext = MenuContext.FindContext<UContentBrowserAssetContextMenuContext>())
        {
            TArray<FString> PackageNames;
            for (const FAssetData& Asset : AssetContext->SelectedAssets)
            {
                PackageNames.Add(Asset.PackageName.ToString());
            }
            ShowDialog(PackageNames, /*bAreFolders*/ false);
        }
    }

    void OnPackageFolders(const FToolMenuContext& MenuContext)
    {
        if (const UContentBrowserFolderContext* FolderContext = MenuContext.FindContext<UContentBrowserFolderContext>())
        {
            ShowDialog(FolderContext->GetSelectedPackagePaths(), /*bAreFolders*/ true);
        }
    }

    void ShowDialog(const TArray<FString>& Paths, bool bAreFolders)
    {
        if (Paths.Num() == 0)
        {
            return;
        }

        UPackagingSettings* Settings = GetMutableDefault<UPackagingSettings>();
        FPackagingOptions Options = Settings->GetOptionsWithDefaults();
        Options.FileName = FPaths::GetBaseFilename(Paths[0]) + TEXT("_P.pak");

        FDetailsViewArgs DetailsViewArgs;
        DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
        DetailsViewArgs.bAllowSearch = false;
        DetailsViewArgs.bHideSelectionTip = true;

        FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
        TSharedRef<IStructureDetailsView> DetailsView = PropertyEditorModule.CreateStructureDetailView(DetailsViewArgs, FStructureDetailsViewArgs(),
            MakeShared<FStructOnScope>(FPackagingOptions::StaticStruct(), reinterpret_cast<uint8*>(&Options)));

        bool bConfirmed = false;
        TSharedPtr<SCustomDialog> Dialog;
        Dialog = SNew(SCustomDialog)
            .Title(LOCTEXT("DialogTitle", "Package"))
            .UseScrollBox(false)
            .AutoCloseOnButtonPress(false)
            .Content()
            [
                SNew(SBox)
                .WidthOverride(450.0f)
                [
                    DetailsView->GetWidget().ToSharedRef()
                ]
            ]
            .Buttons(
            {
                SCustomDialog::FButton(LOCTEXT("Confirm", "Confirm"), FSimpleDelegate::CreateLambda([&Dialog, &Options, &bConfirmed]()
                {
                    if (Options.FileName.TrimStartAndEnd().IsEmpty() || Options.OutputDirectory.Path.TrimStartAndEnd().IsEmpty() || Options.TargetPlatform.IsEmpty())
                    {
                        FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("MissingOptions", "File Name, Output Folder and Target Platform must be set."));
                        return;
                    }
                    bConfirmed = true;
                    Dialog->RequestDestroyWindow();
                })).SetPrimary(true),
                SCustomDialog::FButton(LOCTEXT("Cancel", "Cancel"), FSimpleDelegate::CreateLambda([&Dialog]()
                {
                    Dialog->RequestDestroyWindow();
                }))
            });
        Dialog->ShowModal();

        if (bConfirmed)
        {
            Settings->Options = Options;
            Settings->SaveConfig();
            StartPackaging(Paths, bAreFolders, Options);
        }
    }

    void StartPackaging(const TArray<FString>& Paths, bool bAreFolders, const FPackagingOptions& Options)
    {
        if (ActiveTask.IsValid() && ActiveTask->IsRunning())
        {
            FNotificationInfo Info(LOCTEXT("AlreadyRunning", "Packaging is already in progress."));
            Info.ExpireDuration = 3.0f;
            FSlateNotificationManager::Get().AddNotification(Info);
            return;
        }

        ActiveTask = MakeShared<FPackagingTask>(Paths, bAreFolders, Options);
        ActiveTask->Start();
    }

    TSharedPtr<FPackagingTask> ActiveTask;
};

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FEasyPackageModule, EasyPackage)
