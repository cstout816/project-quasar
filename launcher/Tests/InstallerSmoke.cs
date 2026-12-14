using System.Diagnostics;
using System.Runtime.Loader;
using Microsoft.Win32;
using Quasar;

internal static class InstallerSmoke
{
    private sealed record Plan(string Root, string Id, string PublicKeyPath, string Baseline, string Update,
        string NextBootstrap, string Player);

    public static async Task Run(string planPath, string stub, byte[] xbe)
    {
        var plan = Storage.Read<Plan>(planPath);
        var root = Path.Combine(plan.Root, "Test install");
        var runtimeRoot = Path.Combine(plan.Root, "Test stub runtime");
        var gameRoot = Path.Combine(plan.Root, "Test game data");
        var installer = new Installation(root);
        var title = $"Project Quasar Fixture {plan.Id}";
        var shortcut = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Programs), title + ".lnk");
        var desktop = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), title + ".lnk");
        var regPath = $@"Software\Microsoft\Windows\CurrentVersion\Uninstall\ProjectQuasar.Fixture.{plan.Id}_is1";
        var publicKey = File.ReadAllText(plan.PublicKeyPath);
        var baseline = SetupPath(plan.Baseline, "0.2.0");
        var latest = SetupPath(plan.NextBootstrap, "0.2.2");
        Directory.CreateDirectory(runtimeRoot);
        Directory.CreateDirectory(gameRoot);
        foreach (var file in Directory.EnumerateFiles(stub))
            File.Copy(file, Path.Combine(runtimeRoot, Path.GetFileName(file)));
        var gameFile = Path.Combine(gameRoot, "default.xbe");
        File.WriteAllBytes(gameFile, xbe);
        var runtime = Path.Combine(runtimeRoot, "quasar-runtime.json");
        Storage.Write(runtime, new RuntimeManifest(1, "1.1.0", "win-x64", "Quasar.Launcher.exe", ".",
            ["extracted"], ["input-profile-v1", "original-640x480"], "0.1.0", "1.0.0"));
        var settings = Path.Combine(plan.Player, "settings.json");
        var saves = Path.Combine(plan.Player, "Saves", "pilot.fixture");
        var profile = Path.Combine(plan.Player, "profiles", "active.json");
        Storage.Write(settings, new Settings(GameData: gameRoot, DevelopmentManifest: runtime));
        Storage.Write(profile, InputProfile.Keyboard());
        Directory.CreateDirectory(Path.GetDirectoryName(saves)!);
        File.WriteAllText(saves, "preserved pilot fixture");

        await RunSetup(baseline, true);
        Require(InstallerMaintenance.IsInstalled(root) && File.Exists(shortcut) && !File.Exists(desktop), "Fresh Setup shortcuts");
        Require(installer.BootstrapVersion() == new Version(0, 2, 0) && Uninstaller() is not null, "Fresh installed version and uninstall entry");
        var oldBundle = Path.Combine(root, "bundled", "Quasar.Launcher.dll");
        CheckEmbeddedKey(Path.Combine(root, "bundled", "Core.dll"), publicKey);
        var bundleBytes = File.ReadAllBytes(oldBundle);
        await LaunchAndCheck(installer.RunningPair, async () =>
        {
            await RunSetup(latest, false);
            await RunUninstaller(false);
        });

        using var nextServer = Feed(plan.NextBootstrap);
        using var next = new GitHubReleases(nextServer);
        var needsSetup = await next.Check(publicKey, CancellationToken.None);
        try
        {
            installer.Plan(needsSetup.Release, new(0, 2, 0), installer.Read().Active);
            throw new InvalidOperationException("A newer bootstrap was not required.");
        }
        catch (BootstrapUpgradeRequiredException) { }

        using var updateServer = Feed(plan.Update);
        using var updates = new GitHubReleases(updateServer);
        var offer = await updates.Check(publicKey, CancellationToken.None);
        var target = await updates.Stage(offer, installer, new(0, 2, 0), publicKey, CancellationToken.None);
        Require(installer.Read().Pending == target, "Signed update staged");
        var beforePending = File.ReadAllBytes(Path.Combine(root, "installation.json"));
        await RunSetup(latest, false);
        Require(File.ReadAllBytes(Path.Combine(root, "installation.json")).SequenceEqual(beforePending), "Setup preserves staged state");

        await LaunchAndCheck(target);
        Require(installer.Read().Active == target && installer.Read().Previous?.Launcher == "bundled", "Signed update activated from installed shortcut");
        await RunSetup(baseline, false);
        Require(installer.Read().Active == target, "Older Setup cannot downgrade managed state");

        await RunSetup(latest, true, desktopShortcut: true);
        Require(File.Exists(desktop) && installer.BootstrapVersion() == new Version(0, 2, 2), "Bootstrap upgraded and optional shortcut created");
        Require(installer.Read().Active == target && File.ReadAllBytes(oldBundle).SequenceEqual(bundleBytes), "Bootstrap Setup preserves active and prior launcher");
        Slots? newTarget = null;
        await LaunchAndCheck(target, stageAtLaunch: async () => newTarget =
            await next.Stage(needsSetup, installer, new(0, 2, 1), publicKey, CancellationToken.None));
        Require(newTarget is not null, "Update was staged while the installed launcher was open");
        Require(installer.Read().Active == newTarget && installer.Read().Previous == target, "Update after bootstrap upgrade");
        installer.QueueRollback();
        await LaunchAndCheck(target);
        Require(installer.Read().Active == target, "Rollback activated from installed shortcut");

        var foreignFile = Path.Combine(root, "user-owned.fixture");
        File.WriteAllText(foreignFile, "foreign file inside install directory");
        await RunUninstaller(true);
        Require(!File.Exists(shortcut) && !File.Exists(desktop) && Uninstaller() is null &&
            !File.Exists(Path.Combine(root, "ProjectQuasar.exe")), "Uninstall removed registered launcher files and shortcuts");
        Require(!File.Exists(installer.LauncherPath(target)) && !File.Exists(installer.LauncherPath(newTarget!)), "Uninstall removed receipted versions");
        Require(File.Exists(foreignFile) && File.Exists(settings) && File.Exists(profile) &&
            File.ReadAllText(saves) == "preserved pilot fixture" && File.ReadAllBytes(gameFile).SequenceEqual(xbe),
            "Uninstall preserved player data and unknown files");
        Console.WriteLine("PASS x64 Setup, installed shortcuts and stub runtime, busy and staged guards, signed upgrades, bootstrap servicing, rollback and uninstall");

        async Task RunSetup(string executable, bool success, bool desktopShortcut = false)
        {
            var args = new List<string> { "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", $"/DIR={root}",
                $"/LOG={Path.Combine(plan.Root, "setup.log")}" };
            if (desktopShortcut)
                args.Add("/TASKS=desktopicon");
            await Run(executable, args, success);
        }

        async Task RunUninstaller(bool success)
        {
            var command = Uninstaller() ?? throw new InvalidDataException("Uninstall entry is missing.");
            Require(command.StartsWith('"') && command.EndsWith('"'), "Uninstaller registry command is quoted");
            var executable = command[1..^1];
            Require(Storage.Under(root, executable), "Uninstaller is inside the fixture installation");
            await Run(executable, ["/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", $"/LOG={Path.Combine(plan.Root, "uninstall.log")}"], success);
            if (success)
                await WaitUntil(() => !File.Exists(Path.Combine(root, "unins000.exe")), "uninstaller finished removing itself");
        }

        string? Uninstaller()
        {
            using var entry = Registry.CurrentUser.OpenSubKey(regPath);
            return entry?.GetValue("UninstallString") as string;
        }

        async Task LaunchAndCheck(Slots pair, Func<Task>? whileOpen = null, Func<Task<Slots>>? stageAtLaunch = null)
        {
            var result = Path.Combine(runtimeRoot, "launch-proof.json");
            File.Delete(result);
            using var bootstrap = Process.Start(new ProcessStartInfo(shortcut) { UseShellExecute = true })
                ?? throw new InvalidOperationException("The installed Start menu shortcut did not return a process.");
            try
            {
                using var app = await PackagedSmoke.FindChild(installer.LauncherPath(pair), bootstrap);
                await WaitUntil(() => installer.Read().Trial is null && installer.Read().Active == pair, "installed launcher completed startup");
                if (whileOpen is not null)
                    await whileOpen();
                var staged = stageAtLaunch is null ? null : await stageAtLaunch();
                PackagedSmoke.ClickLaunch(app);
                await WaitUntil(() => File.Exists(result), "stub launch proof");
                var proof = Storage.Read<LaunchProof>(result);
                Require(proof.WorkingDirectory == runtimeRoot && proof.Arguments.Contains(gameRoot) &&
                    proof.Arguments.Contains(Path.Combine(plan.Player, "Saves")) &&
                    proof.Arguments.Contains(Path.Combine(plan.Player, "profiles", "launch.json")) &&
                    proof.InheritedDiagnostic is null, "Installed launcher passed only fixture data to the stub");
                await WaitUntil(() => !RuntimeLease.IsRunning(root), "stub exited");
                if (staged is not null)
                {
                    PackagedSmoke.ClickButton(app, "Updates");
                    PackagedSmoke.ClickButton(app, "Restart to update");
                }
                using var restarted = staged is null ? null : await PackagedSmoke.FindChild(installer.LauncherPath(staged), bootstrap);
                if (staged is not null)
                    await WaitUntil(() => installer.Read().Trial is null && installer.Read().Active == staged, "restart promoted the staged version");
                // Closing twice is harmless if the launcher is still processing the child's exit.
                for (int attempt = 0; attempt < 20 && !bootstrap.HasExited; attempt++)
                {
                    PackagedSmoke.CloseWindow(restarted ?? app);
                    await Task.Delay(100);
                }
                await bootstrap.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(8));
                Require(bootstrap.ExitCode == 0, "Bootstrap exited normally");
            }
            finally
            {
                if (!bootstrap.HasExited)
                {
                    bootstrap.Kill(entireProcessTree: true);
                    await bootstrap.WaitForExitAsync();
                }
            }
        }
    }

    private static string SetupPath(string root, string version) => Path.Combine(root, $"quasar-setup-{version}-win-x64.exe");

    private static FixtureReleases Feed(string directory) => new(Directory.EnumerateFiles(directory)
        .ToDictionary(path => Path.GetFileName(path)!, path => File.ReadAllBytes(path)));

    private static void CheckEmbeddedKey(string path, string expected)
    {
        var context = new AssemblyLoadContext("quasar-installed-trust-fixture", isCollectible: true);
        try
        {
            using var dll = File.OpenRead(path);
            var assembly = context.LoadFromStream(dll);
            using var key = new StreamReader(assembly.GetManifestResourceStream("Quasar.ReleasePublicKey.pem")!);
            Require(key.ReadToEnd() == expected, "Installed launcher has the fixture's trusted public key");
        }
        finally { context.Unload(); }
    }

    private static async Task Run(string exe, IEnumerable<string> arguments, bool expected)
    {
        var info = new ProcessStartInfo(exe) { UseShellExecute = false, WindowStyle = ProcessWindowStyle.Hidden };
        foreach (var argument in arguments)
            info.ArgumentList.Add(argument);
        using var process = Process.Start(info) ?? throw new InvalidOperationException("Could not start Setup.");
        try { await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(25)); }
        finally
        {
            if (!process.HasExited)
            {
                process.Kill(entireProcessTree: true);
                await process.WaitForExitAsync();
            }
        }
        Require((process.ExitCode == 0) == expected, $"{Path.GetFileName(exe)} expected success={expected}, exit={process.ExitCode}");
    }

    private static async Task WaitUntil(Func<bool> condition, string operation)
    {
        for (int attempt = 0; attempt < 160; attempt++)
        {
            if (condition()) return;
            await Task.Delay(50);
        }
        throw new TimeoutException($"Timed out waiting for {operation}.");
    }

    private static void Require(bool value, string operation)
    {
        if (!value) throw new InvalidOperationException(operation);
    }
}
