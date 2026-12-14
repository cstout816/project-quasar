namespace Quasar.Launcher;

internal sealed partial class LauncherWindow
{
    private readonly CockpitCheckBox automaticUpdates = new() { Text = "Check when the launcher opens", AutoSize = true };
    private readonly CockpitButton installUpdates = new() { Text = "Check for updates", IsPrimary = true };
    private readonly CockpitButton stageUpdate = new() { Text = "Download update", IsPrimary = true };
    private readonly CockpitButton restart = new() { Text = "Restart to update", IsPrimary = true };
    private readonly CockpitButton rollback = new() { Text = "Restore previous version" };
    private readonly CockpitButton openReleases = new() { Text = "View releases" };
    private readonly Label updateStatus = Caption(), updateOffer = Caption(), installedVersions = Caption(), recoveryStatus = Caption(),
        availableVersion = Caption(), updateDetails = Caption();
    private readonly ProgressBar transfer = new() { Height = 12, Width = 250, AccessibleName = "Update progress", Visible = false };
    private readonly string? publicKey = Trust.PublicKey;
    private GitHubReleases.Candidate? offer;
    private UpdatePlan? offerPlan;
    private bool updateBusy;
    private bool applyingUpdate;
    private bool checkedCurrent;
    internal bool RestartRequested { get; private set; }

    private void BuildUpdates()
    {
        var panel = Page("Updates");
        panel.Controls.Add(PageTitle("Updates"));
        panel.Controls.Add(Module("Launcher and game build", installedVersions, availableVersion, updateStatus,
            updateOffer, transfer, Row(restart, installUpdates, stageUpdate, openReleases)));
        panel.Controls.Add(Module("Update preferences", automaticUpdates));
        panel.Controls.Add(Module("Recovery", recoveryStatus, Row(rollback)));
        panel.Controls.Add(Advanced("Advanced", updateDetails));
        installUpdates.Click += async (_, _) => await CheckUpdates();
        stageUpdate.Click += async (_, _) => await StageUpdate();
        openReleases.Click += (_, _) => Run(() => System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(
            "https://github.com/cstout816/project-quasar/releases") { UseShellExecute = true }));
        restart.Click += (_, _) =>
        {
            RestartRequested = true;
            Close();
        };
        rollback.Click += (_, _) => Run(() =>
        {
            installation!.QueueRollback();
            offer = null;
            offerPlan = null;
            updateOffer.Text = "Previous version ready to restore.";
            RefreshUpdates();
        });
        automaticUpdates.CheckedChanged += (_, _) =>
        {
            if (!refreshing)
                Run(() => ChangeSettings(settings with { AutomaticChecks = automaticUpdates.Checked }));
        };
    }

    private void RefreshUpdates()
    {
        refreshing = true;
        try
        {
            var state = installation?.Read();
            string RuntimeVersion(Slots? pair)
            {
                var path = pair is null ? null : installation!.RuntimePath(pair);
                if (path is null) return "Not installed";
                try { return Storage.Read<RuntimeManifest>(path).Version; }
                catch (Exception error) when (IsUserError(error)) { return "Can’t read version"; }
            }
            var bootstrapVersion = installation is null ? "Not installed" : installation.BootstrapVersion().ToString(3);
            installedVersions.Text = $"Installed launcher {version}    ·    Game build {RuntimeVersion(state?.Active)}";
            bool canUpdate = publicKey is not null && state is not null;
            bool busy = updateBusy || state?.Trial is not null || state?.Pending is not null;
            bool playing = child is { HasExited: false } || RuntimeLease.IsRunning(userRoot);
            recoveryStatus.Text = state?.Pending is { } pending
                ? (pending == state.Previous ? "Rollback staged." : "Update staged.") +
                    (playing ? " Close the game to restart." : " Restart the launcher to apply it.")
                : state?.Trial is not null ? "Verifying startup of the staged version."
                : state?.Previous is not null ? "A previous working version is available."
                : "A previous version will be available after the first successful update.";
            if (!updateBusy)
                transfer.Visible = false;
            availableVersion.Text = state?.Pending is { } ready
                ? $"Ready after restart · Launcher {Installation.ExpectedLauncherVersion(ready) ?? "bundled"} · Game build {RuntimeVersion(ready)}"
                : offerPlan is { } proposed
                ? $"Available · Launcher {proposed.LauncherVersion} · Game build {proposed.RuntimeVersion?.ToString() ?? "Not installed"}"
                : checkedCurrent ? "You’re up to date." : canUpdate ? "No update check yet." : "";
            updateStatus.Text = state?.Pending is { } pendingPair
                ? playing ? "Close Steel Battalion before restarting." : pendingPair == state.Previous
                    ? "Restart to restore the previous version." : "Update ready. Restart to finish installing it."
                : installation is null ? "Open ProjectQuasar.exe to check for updates."
                : publicKey is null ? "This copy can’t download updates. View releases to check for a newer build."
                : offer is not null ? "Update available" : checkedCurrent ? "" : "Check for a newer launcher or game build.";
            updateDetails.Text = $"Bootstrap {bootstrapVersion}\n" + (installation is not null && InstallerMaintenance.IsInstalled(installation.Root)
                ? "Run a newer Setup to update the bootstrap."
                : "Use a new portable package to update the bootstrap.");
            automaticUpdates.Checked = settings.AutomaticChecks;
            automaticUpdates.Enabled = canUpdate && settingsError is null;
            installUpdates.Enabled = canUpdate && !busy;
            installUpdates.Visible = canUpdate && state?.Pending is null && offer is null;
            stageUpdate.Enabled = canUpdate && !busy && !playing && offer is not null;
            stageUpdate.Visible = offer is not null && state?.Pending is null;
            restart.Enabled = state?.Pending is not null && !updateBusy && !playing;
            restart.Visible = state?.Pending is not null;
            restart.Text = state?.Pending == state?.Previous && state?.Pending is not null ? "Restart to restore" : "Restart to update";
            rollback.Enabled = state?.Previous is not null && !busy && !playing;
            rollback.Visible = state?.Previous is not null && state.Pending is null;
            openReleases.Visible = state?.Pending is null && offer is null;
            openReleases.IsPrimary = !canUpdate;
        }
        finally { refreshing = false; }
    }

    private async Task CheckUpdates()
    {
        if (!installUpdates.Enabled)
            return;
        updateBusy = true;
        offer = null;
        offerPlan = null;
        checkedCurrent = false;
        ShowProgress(new("Checking for updates…"));
        RefreshUpdates();
        try
        {
            using var releases = new GitHubReleases();
            var candidate = await releases.Check(publicKey, closing.Token);
            offerPlan = installation!.Plan(candidate.Release, version, installation.RunningPair);
            offer = candidate;
            var patch = installation.SelectRuntimePatch(candidate.Release, candidate.Assets.ContainsKey);
            var download = patch is null ? "" : $" A runtime patch is available ({FormatSize(patch.Size)} of {FormatSize(candidate.Release.Runtime!.Size)}).";
            updateOffer.Text = download.Trim();
        }
        catch (InvalidDataException error) when (error.Message == "The installed versions are already current.")
        {
            checkedCurrent = true;
            updateOffer.Text = "";
        }
        catch (BootstrapUpgradeRequiredException error)
        {
            updateOffer.Text = "This update needs a newer Setup or portable package. Open View releases to get it.";
            ReportError(error.Message, "Get the required Setup or portable package from Project Quasar Releases.");
        }
        catch (Exception error) when (IsUserError(error))
        {
            updateOffer.Text = error.Message == "No published stable Project Quasar release is available yet."
                ? "There is no published update yet." : "Couldn’t check for updates. Check your connection and try again.";
            ReportError(error.Message, updateOffer.Text);
        }
        finally { updateBusy = false; RefreshUpdates(); }
    }

    private async Task StageUpdate()
    {
        if (offer is null || !stageUpdate.Enabled)
            return;
        updateBusy = true;
        applyingUpdate = true;
        ShowProgress(new("Preparing update…"));
        RefreshSetup();
        try
        {
            using var releases = new GitHubReleases();
            await releases.Stage(offer, installation!, version, publicKey, closing.Token,
                new Progress<UpdateProgress>(ShowProgress));
            offer = null;
            offerPlan = null;
            updateOffer.Text = "";
        }
        catch (Exception error) when (IsUserError(error))
        {
            updateOffer.Text = "The update couldn’t be prepared. Try downloading it again.";
            ReportError(error.Message, updateOffer.Text);
        }
        finally
        {
            applyingUpdate = updateBusy = false;
            RefreshSetup();
        }
    }

    private void ShowProgress(UpdateProgress update)
    {
        if (!updateBusy)
            return;
        transfer.Visible = true;
        if (update.Received is long received && update.Total is long total && total > 0)
        {
            transfer.Style = ProgressBarStyle.Continuous;
            transfer.Value = (int)(100 * received / total);
            updateOffer.Text = $"{update.Message} · {transfer.Value}% ({FormatSize(received)} / {FormatSize(total)})";
        }
        else
        {
            transfer.Style = ProgressBarStyle.Marquee;
            updateOffer.Text = update.Message;
        }
    }

    private static string FormatSize(long bytes) => bytes < 1024 * 1024
        ? $"{bytes / 1024.0:0.#} KiB" : $"{bytes / (1024.0 * 1024):0.0} MiB";
}
