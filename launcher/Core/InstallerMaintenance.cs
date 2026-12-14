using System.Diagnostics;

namespace Quasar;

public static class InstallerMaintenance
{
    public const string MarkerName = "quasar-setup.marker";
    public const string MarkerText = "Project Quasar Setup format 1";

    public static bool IsInstalled(string root)
    {
        var marker = Path.Combine(root, MarkerName);
        Storage.RequireOrdinaryPath(marker);
        return File.Exists(marker) && System.Text.Encoding.UTF8.GetString(Storage.ReadBytes(marker, 128)).Trim() == MarkerText;
    }

    public static Version FileVersion(string path)
    {
        Storage.RequireOrdinaryPath(path);
        if (!File.Exists(path))
            throw new InvalidDataException("A launcher component is missing. Restore it before servicing this installation.");
        var version = FileVersionInfo.GetVersionInfo(path);
        if (version.FileMajorPart < 0 || version.FileMinorPart < 0 || version.FileBuildPart < 0 || string.IsNullOrWhiteSpace(version.FileVersion))
            throw new InvalidDataException("A launcher component has no usable version.");
        return new(version.FileMajorPart, version.FileMinorPart, version.FileBuildPart);
    }

    // Setup holds bootstrap.lock exclusively until installation or uninstallation ends.
    public static bool PreserveBundle(Installation install, Version setupVersion)
    {
        CheckPaths(install);
        if (!IsInstalled(install.Root))
        {
            if (Directory.EnumerateFileSystemEntries(install.Root)
                .Any(path => !Path.GetFileName(path).Equals("bootstrap.lock", StringComparison.OrdinalIgnoreCase)))
                throw new InvalidDataException("Choose an empty folder or an existing Project Quasar Setup installation.");
            return false;
        }

        CheckStopped(install);
        var state = install.Read();
        if (state.Pending is not null || state.Trial is not null)
            throw new InvalidOperationException("A managed update is pending. Open ProjectQuasar.exe, finish the restart, and close it before running Setup.");

        if (setupVersion < install.BootstrapVersion() ||
            setupVersion < FileVersion(Path.ChangeExtension(install.LauncherPath(state.Active), ".dll")) ||
            setupVersion < FileVersion(Path.Combine(install.Root, "bundled", "Quasar.Launcher.dll")))
            throw new InvalidOperationException("This Setup is older than the installed launcher. Use the same or a newer Setup from Project Quasar Releases.");

        // Existing state may reference bundled in Active or Previous. Its payload must keep that identity.
        return File.Exists(Path.Combine(install.Root, "installation.json"));
    }

    public static void CheckUninstall(Installation install)
    {
        if (!IsInstalled(install.Root))
            throw new InvalidDataException("The Project Quasar Setup marker is missing.");
        CheckPaths(install);
        CheckStopped(install);
    }

    public static void RemoveOwnedUpdates(Installation install)
    {
        CheckUninstall(install);
        install.RemoveOwnedVersions();
        File.Delete(Path.Combine(install.Root, "installation.json"));
        File.Delete(Path.Combine(install.Root, "runtime-process.json"));
    }

    private static void CheckPaths(Installation install)
    {
        LauncherPaths.ResolveUserRoot(null, install.Root);
        Storage.RequireOrdinaryPath(install.Root);
        foreach (var name in new[] { "bundled", "maintenance", "receipts", "versions", "installation.json", "bootstrap.lock", "runtime-process.json" })
            Storage.RequireOrdinaryPath(Path.Combine(install.Root, name));
        // Setup writes only flat files inside these directories.
        foreach (var directory in new[] { install.Root, Path.Combine(install.Root, "bundled"), Path.Combine(install.Root, "maintenance") })
            if (Directory.Exists(directory))
                foreach (var file in Directory.EnumerateFiles(directory))
                    Storage.RequireOrdinaryPath(file);
    }

    private static void CheckStopped(Installation install)
    {
        if (RuntimeLease.IsRunning(install.Root))
            throw new InvalidOperationException("Close the game runtime before servicing Project Quasar.");
    }
}
