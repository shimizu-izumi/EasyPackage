# Easy Package

An Unreal Engine editor plugin that packages selected assets or folders into a mod archive, without packaging the whole
project or using a third-party tool.

## Usage

1. Copy the plugin to `<Project>/Plugins`.
2. In the Content Browser, right-click assets or folders and choose **Package**.
3. Set the options and click **Confirm**. Progress is shown in a notification, with details in the Output Log.

The plugin cooks the selected assets for the chosen platform. With **Include Dependencies** checked (the default), it
also cooks the project assets they reference.
It then packs everything into `<Name>_P.pak`, plus `.utoc`/`.ucas` files if the project uses IoStore.
Output goes to `Saved/Mods` unless you pick a different folder. With IoStore, the three files go in a `<Name>` subfolder.

## License

[GPL 3.0 or later](LICENSE)
