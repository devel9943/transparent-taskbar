# Transparent Taskbar

A small tray app that makes the Windows 11 taskbar fully transparent while it runs. When you exit it, the taskbar goes back to normal.

## Requirements

- Windows 11 (x64) with the standard taskbar
- To build: Visual Studio 2022 Build Tools with the **Desktop development with C++** workload (it includes the Windows SDK)

## Build

Run `build.cmd`. It produces `bin\TransparentTaskbar.exe` and `bin\TransparentTaskbarTAP.dll`. Keep the two files together.

## Use

- Run `TransparentTaskbar.exe`. The taskbar turns transparent within a few seconds.
- To stop, click the tray icon and choose **Exit**. Windows 11 may hide the icon behind the **^** arrow.
- The app adds itself to your startup apps every time it runs. To turn that off, go to Task Manager → Startup apps.

## How it works

The exe loads `TransparentTaskbarTAP.dll` into `explorer.exe` through XAML diagnostics (`InitializeXamlDiagnosticsEx`), which is the same mechanism TranslucentTB and Windhawk use.

The DLL sets the opacity of the taskbar's `BackgroundFill` and `BackgroundStroke` rectangles to 0, which keeps the taskbar clickable. The window previews you get when hovering over a taskbar button use the same rectangles, so the DLL gives them a see-through dark tint (`HoverFlyoutBackground`, light in light mode) to keep their titles readable. Windows won't blur behind these previews, so it's a tint, not frosted glass. It also watches the exe's process: when that process ends for any reason, including a crash or being killed, the DLL restores the rectangles. If Explorer restarts, the exe attaches to the new Explorer.

## Limits

- Windows 10 and ARM64 aren't supported.
- After a run, Explorer keeps the DLL loaded, so you need to restart Explorer before you can rebuild the DLL.
- If a Windows update renames those taskbar elements, the app stops having any effect.

## License

[GPL-3.0](LICENSE)
