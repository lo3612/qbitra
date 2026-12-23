# Using Qbitra

## Connections

Enable Web UI on your qBittorrent server and check that you can sign in through
a browser. In Qbitra, enter the host, port, HTTPS setting and WebUI path
separately. Use the server's username and password, or an API key when supported.

Use **More actions** or right-click a saved connection to edit it, set it as the
default or delete it. Click the connection name in the main window's connection
bar to open its panel, then choose **Manage connections…** to open the manager.
Use **Switch…** to choose another saved server. If the connection bar is hidden,
choose **File → Connection** to open the same panel. Save paths, watched folders
and torrent creation refer to the server. Interface preferences are local to
Qbitra.

## Adding torrents

Open a torrent file, paste a magnet link or select a server search result.
Choose the save path, category and files before adding. Existing tags can be
selected on WebAPI 2.6.2 and later; custom names can also be entered.

On WebAPI 2.14.0 and later, preview one torrent and press **F2** on a file or
folder to change its name. Qbitra adds the torrent stopped, confirms its
identity, renames and verifies the paths, then applies the selected start state.
The info-hash is preserved. Completed operations are not rolled back after a
failure; inspect the server before retrying.

## Downloading server files

On WebAPI 2.16.0 or later, select completed files in **Content**, then choose
**Download to this computer…**.
Disconnecting or switching servers clears this local download queue. Resuming a
partial download receives its existing prefix again for verification; it does
not save bandwidth through HTTP Range. Allow temporary disk space for atomic
saving. See [workflow details](upstream-parity.md) for partial-file behavior.

## Language and appearance

Open **Tools → Options → Appearance** to select the language and appearance.
Number and date format can follow the system locale or the interface language;
the latter uses the language currently loaded and Latin digits. The choice
applies to displayed values and to numbers and dates entered in spin boxes and
date fields. Choose **Apply** or **OK** to save a language selection, then restart
Qbitra to apply it. With **Interface language** selected for number and date
format, formatting follows the language actually loaded after the restart;
**System locale** formatting is independent of the interface language. Changing
the format mode itself takes effect when saved, without a restart. Saving
unrelated options never changes formatting to a language pack that failed to
load. Finish open add dialogs and local downloads before restarting. Additional
compiled `qbitra_<locale>.qm` catalogs belong in the `translations` directory beside the
executable; `qtbase_<locale>.qm` translates Qt's standard dialogs.

**Customize UI Theme** edits light and dark colors and icons. Unset palette
entries inherit the Qt style. Use the preview before saving. The editor only
returns a draft: **OK** passes the checked edits back to Options without writing
or applying them, while **Cancel** discards that editor session. Options keeps
the draft until **Apply** or **OK** writes it; leaving Options without applying
discards unsaved theme edits. **Apply** keeps the window open and establishes a
new baseline. Saves replace the default theme as a checked collection and are
recoverable after interruption. **Reload theme** immediately reloads the current
external theme and is not rolled back by closing Options.

For an external theme, select a `.qbtheme` bundle, a theme directory or its
`config.json`. The `colors` object applies to both modes; `colors.light` and
`colors.dark` supply mode-specific overrides. Append `Inactive` or `Disabled`
to a palette role to target that group, such as `Palette.TextDisabled`.
Unsuffixed keys target the active group; tooltip roles apply to all groups by
default.

```json
{
  "colors": {
    "TransferList.Error": "#c24b47"
  },
  "colors.dark": {
    "Palette.Base": "#20262e",
    "Palette.Text": "#e1e8ef",
    "Palette.TextDisabled": "#8998a9"
  }
}
```

`stylesheet.qss` is shared. `stylesheet.light.qss` or `stylesheet.dark.qss`, if
present, is appended for that mode. Use `:/uitheme/` for assets relative to the
theme root. Files in `icons/light/` and `icons/dark/` override matching icons
in `icons/`. Choose **Reload theme** after editing external theme files.

## Available server operations

**Help → Server capabilities…** shows requirements for the current connection.
Availability depends on the server's WebAPI version, settings, permissions and
plugins. Opening the panel does not run those operations.
