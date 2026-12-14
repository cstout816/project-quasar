using Quasar;

if (args is not [var command, var directory, var version, var errorPath])
    return 2;

try
{
    var install = new Installation(directory);
    switch (command)
    {
        case "install":
            return InstallerMaintenance.PreserveBundle(install, Version.Parse(version)) ? 10 : 0;
        case "check-uninstall":
            InstallerMaintenance.CheckUninstall(install);
            return 0;
        case "uninstall":
            InstallerMaintenance.RemoveOwnedUpdates(install);
            return 0;
        default:
            return 2;
    }
}
catch (Exception error)
{
    File.WriteAllText(errorPath, error.Message, new System.Text.UTF8Encoding(encoderShouldEmitUTF8Identifier: true));
    return 3;
}
