using System.Text;

namespace Quasar.Launcher;

internal sealed partial class LauncherWindow
{
    private readonly Label summary = Caption(), issues = Caption(), gameStep = Caption(), runtimeStep = Caption(), controlsStep = Caption(),
        advancedDetails = Caption(), technicalError = Caption();
    private readonly CockpitButton chooseData = new() { Text = "Change game files" };
    private readonly CockpitButton controlsAction = new() { Text = "Test controller" };
    private readonly StatusDot heroDot = new(), gameDot = new(), runtimeDot = new(), controlsDot = new();
    private PlayAction nextPlayAction;
    private enum PlayAction { Launch, Choose, Find, Updates, Controls, Reset, Wait }
    private string dataResult = "Not chosen";
    private string runtimeResult = "Unavailable";
    private string? setupError, latestActionableError;

    private void BuildPlay()
    {
        var page = Page("Play");
        var hero = new ModulePanel { Hero = true, Padding = new(30, 26, 24, 26) };
        var kicker = Caption("NATIVE PC RECOMPILATION");
        kicker.Font = new("Segoe UI Semibold", 9);
        kicker.ForeColor = CockpitTheme.Amber;
        kicker.Margin = new(4, 0, 2, 2);
        var title = PageTitle("Steel Battalion");
        title.Font = new("Segoe UI Semibold", 34);
        title.Margin = new(0, 0, 2, 4);
        issues.Margin = new(4, 6, 3, 0);
        heroDot.Margin = new(0, 10, 0, 0);
        var state = Row(heroDot, issues);
        state.WrapContents = false;
        state.Margin = new(0, 0, 0, 20);
        // Hero text floats over the hangar scene, so it paints the card behind it instead of a flat block.
        foreach (Control control in new Control[] { kicker, title, issues, state })
            control.BackColor = Color.Transparent;
        hero.Controls.AddRange([kicker, title, state, play]);
        AcceptButton = play;
        void FitHeroText()
        {
            int available = hero.ClientSize.Width - hero.Padding.Horizontal;
            var lineWidth = new Size(Math.Max(1, available - hero.ArtworkSpace - 8), 0);
            kicker.MaximumSize = title.MaximumSize = lineWidth;
            state.MaximumSize = lineWidth;
            issues.MaximumSize = new(Math.Max(1, lineWidth.Width - heroDot.Width - 8), 0);
        }
        hero.ClientSizeChanged += (_, _) => FitHeroText();
        hero.BackColorChanged += (_, _) => FitHeroText();
        page.Controls.Add(hero);
        chooseData.Click += (_, _) => Run(ChooseGameData);
        controlsAction.Click += (_, _) => tabs.SelectedIndex = 1;
        page.Controls.Add(Module("Setup", new SetupRows(
            (gameDot, "Game files", gameStep, chooseData), (runtimeDot, "Game build", runtimeStep, null),
            (controlsDot, "Controls", controlsStep, controlsAction))));
        page.Controls.Add(Advanced("Advanced", summary, advancedDetails, technicalError,
            Row(Button("Recheck setup", RefreshSetup), Button("Copy setup summary", CopySetupSummary),
                Button("Copy technical details", CopyTechnicalDetails)),
            Row(Button("Select local runtime…", PickRuntime),
                Button("Use installed runtime", () => ChangeSettings(settings with { DevelopmentManifest = "" })),
                Button("Reset launcher settings…", Reset))));
        play.Click += async (_, _) =>
        {
            switch (nextPlayAction)
            {
                case PlayAction.Launch: await Launch(); break;
                case PlayAction.Choose or PlayAction.Find: Run(ChooseGameData); break;
                case PlayAction.Updates: tabs.SelectedIndex = 3; break;
                case PlayAction.Controls: tabs.SelectedIndex = 1; break;
                case PlayAction.Reset: Run(Reset); break;
            }
        };
    }

    private void RefreshSetup() => UpdateSetup();

    private System.Diagnostics.ProcessStartInfo? UpdateSetup()
    {
        System.Diagnostics.ProcessStartInfo? launch = null;
        runtime = null;
        manifestPath = null;
        bool local = !string.IsNullOrEmpty(settings.DevelopmentManifest);
        bool locateRuntime = false;
        string? runtimeDetail = null, dataDetail = null;
        string? format = null;
        try
        {
            var pair = installation?.RunningPair;
            manifestPath = local ? settings.DevelopmentManifest : pair is null ? null : installation!.RuntimePath(pair);
            if (manifestPath is not null)
            {
                var selected = RuntimeManifest.Load(manifestPath, version);
                if (!local && pair?.MinimumRuntime is string min &&
                    !RuntimeManifest.InRange(Version.Parse(selected.Version), min, pair.MaximumRuntimeExclusive!))
                    throw new InvalidDataException("The installed runtime is outside the launcher compatibility range.");
                runtime = selected;
            }
        }
        catch (Exception error) when (IsUserError(error))
        {
            runtimeDetail = error.Message;
            locateRuntime = local && (error is FileNotFoundException or DirectoryNotFoundException ||
                error is InvalidDataException && error.Message == "Runtime executable or working directory is missing.");
        }

        if (runtime is { } selectedRuntime)
        {
            runtimeResult = $"Compatible {selectedRuntime.Version}";
            runtimeStep.Text = $"Ready · version {selectedRuntime.Version}";
        }
        else
        {
            runtimeResult = locateRuntime ? "Saved runtime missing" : runtimeDetail is null ? "Not installed" : "Incompatible or unreadable";
            runtimeStep.Text = locateRuntime ? "The selected game build has moved. Choose another in Advanced."
                : runtimeDetail is not null ? "The selected game build can’t be used. Check Updates or choose another in Advanced."
                : "Compatible build required.";
        }

        if (string.IsNullOrWhiteSpace(settings.GameData))
        {
            dataResult = "Not chosen";
            gameStep.Text = "No files selected.";
        }
        else
        {
            try
            {
                format = GameData.Validate(settings.GameData);
                Storage.RequireOrdinaryPath(settings.GameData);
                dataResult = format == "xdvdfs" ? "Validated disc image" : "Validated extracted folder";
                gameStep.Text = format == "xdvdfs" ? "Disc image ready" : "Game folder ready";
            }
            catch (Exception error) when (IsUserError(error))
            {
                format = null;
                dataDetail = error.Message;
                bool missing = error is FileNotFoundException or DirectoryNotFoundException ||
                    Path.IsPathFullyQualified(settings.GameData) && !File.Exists(settings.GameData) && !Directory.Exists(settings.GameData);
                dataResult = missing ? "Saved data missing" : "Validation failed";
                gameStep.Text = missing ? "The saved game files have moved or are missing." :
                    "These files couldn’t be verified. Choose a Steel Battalion image or game folder.";
            }
        }
        bool handoffBlocked = false;
        if (format is not null && runtime is not null && manifestPath is not null)
        {
            try
            {
                launch = RuntimeLaunch.Prepare(manifestPath, runtime, settings.GameData, userRoot, profileFile,
                    settings.Graphics ?? Graphics.Original, ApplicationRoots());
            }
            catch (Exception error) when (IsUserError(error))
            {
                dataDetail = error.Message;
                gameStep.Text = runtime.DataFormats.Contains(format)
                    ? "These files can’t be used from this location. See Advanced for details."
                    : "This game build can’t read these files. Choose a different format.";
                handoffBlocked = true;
            }
        }

        RefreshControlsStep();
        (nextPlayAction, play.Text, issues.Text) = settingsError is not null
            ? (PlayAction.Reset, "Reset settings", "Your launcher settings couldn’t be read. Reset them to continue.")
            : child is { HasExited: false } || RuntimeLease.IsRunning(userRoot)
            ? (PlayAction.Wait, "Game running", "Close Steel Battalion before starting it again.")
            : applyingUpdate ? (PlayAction.Wait, "Preparing update", "Wait for the update to finish preparing.")
            : dataResult == "Saved data missing" ? (PlayAction.Find, "Find game files", "Your saved game files are missing. Find them to continue.")
            : format is null || handoffBlocked ? (PlayAction.Choose, "Choose game files", handoffBlocked ? gameStep.Text :
                dataDetail is null ? "Choose your Steel Battalion files to get started." : gameStep.Text)
            : runtime is null ? (PlayAction.Updates, "Get game update", "A compatible game build is missing. You can still test your controller.")
            : runtime.Supports("input-profile-v1") && (profileError is not null || profile.Conflicts().Length > 0)
            ? (PlayAction.Controls, "Fix controls", "Review the active controls profile before playing.")
            : (PlayAction.Launch, "Play", "Ready to play");
        play.Enabled = nextPlayAction != PlayAction.Wait;
        issues.ForeColor = nextPlayAction == PlayAction.Launch ? CockpitTheme.Ready : CockpitTheme.Muted;
        heroDot.Ready = nextPlayAction == PlayAction.Launch;
        gameDot.Ready = format is not null && !handoffBlocked;
        runtimeDot.Ready = runtime is not null;
        chooseData.Visible = format is not null && nextPlayAction != PlayAction.Choose;
        controlsAction.Visible = nextPlayAction != PlayAction.Controls;
        summary.Text = $"Launcher {version} · Game build {runtime?.Version ?? "unavailable"}";
        advancedDetails.Text = string.Join("\n", new[]
        {
            $"Game data: {settings.GameData}",
            $"Runtime manifest: {manifestPath ?? "not selected"}",
            $"Runtime capabilities: {(runtime is null ? "none" : string.Join(", ", runtime.Capabilities))}",
            settingsError, profileError, dataDetail, runtimeDetail
        }.Where(line => !string.IsNullOrEmpty(line)));
        setupError = nextPlayAction == PlayAction.Launch ? null : issues.Text;
        RefreshGraphics();
        RefreshUpdates();
        profileUse.Text = runtime?.Supports("input-profile-v1") == true
            ? "This profile will be used when you play."
            : "You can test your controls before installing a compatible game build.";
        return launch;
    }

    private void RefreshControlsStep()
    {
        bool conflict = profile.Conflicts().Length > 0;
        bool missing = devices is not null && MissingDevices().Any();
        controlsStep.Text = profileError is not null ? "The active profile could not be loaded. Choose a preset or import a profile."
            : conflict ? "The active profile has conflicting bindings. Review them in Controls."
            : missing ? "A controller in the active profile is unavailable. Reconnect it or reassign it in Controls."
            : $"{profile.Name} profile ready.";
        controlsDot.Ready = profileError is null && !conflict && !missing;
        controlsAction.Text = runtime is not null && (profileError is not null || conflict || missing) ? "Review controls" : "Test controller";
    }

    private void ChooseGameData()
    {
        using var dialog = SmallDialog("Choose game files", 490, 225);
        var layout = new SurfacePanel
        {
            Dock = DockStyle.Fill, FlowDirection = FlowDirection.TopDown, WrapContents = false, Padding = new(20), AutoScroll = true
        };
        var image = new CockpitButton { Text = "Disc image (.iso or .xiso)", DialogResult = DialogResult.Yes };
        var folder = new CockpitButton { Text = "Extracted game folder", DialogResult = DialogResult.No };
        var cancel = new CockpitButton { Text = "Cancel", DialogResult = DialogResult.Cancel };
        layout.Controls.AddRange([Heading("Where are your game files?"), Caption("Select a disc image or a folder containing the extracted game."),
            Row(image, folder), Row(cancel)]);
        layout.ClientSizeChanged += (_, _) => FitLabels(layout);
        dialog.Controls.Add(layout);
        dialog.AcceptButton = image;
        dialog.CancelButton = cancel;
        CockpitTheme.Skin(dialog);
        var result = dialog.ShowDialog(this);
        if (result == DialogResult.Yes)
            PickImage();
        else if (result == DialogResult.No)
            PickFolder();
    }

    private static string PreviousDirectory(string selection)
    {
        if (!Path.IsPathFullyQualified(selection))
            return "";
        for (string? candidate = selection; candidate is not null; candidate = Path.GetDirectoryName(candidate))
            if (Directory.Exists(candidate))
                return candidate;
        return "";
    }

    private Form SmallDialog(string title, int width, int height)
    {
        var dialog = new Form
        {
            Text = title, ClientSize = new(width, height), Font = Font, BackColor = CockpitTheme.Background, ForeColor = CockpitTheme.Text,
            StartPosition = FormStartPosition.CenterParent, FormBorderStyle = FormBorderStyle.Sizable,
            AutoScaleDimensions = new(96, 96), AutoScaleMode = AutoScaleMode.Dpi,
            MinimizeBox = false, MaximizeBox = false, ShowInTaskbar = false
        };
        dialog.HandleCreated += (_, _) => CockpitTheme.StyleWindowFrame(dialog.Handle, dialog: true);
        return dialog;
    }

    private ModulePanel Advanced(string title, params Control[] contents)
    {
        var toggle = new CockpitButton { Text = "Show " + title.ToLowerInvariant() };
        var module = new ModulePanel { Padding = new(12, 6, 12, 6) };
        module.Controls.Add(toggle);
        module.ClientSizeChanged += (_, _) => FitLabels(module);
        module.Controls.AddRange(contents);
        foreach (var control in contents)
            control.Hide();
        bool expanded = false;
        toggle.Click += (_, _) =>
        {
            expanded = !expanded;
            toggle.Text = (expanded ? "Hide " : "Show ") + title.ToLowerInvariant();
            foreach (var control in contents)
                control.Visible = expanded;
        };
        return module;
    }

    private void ReportError(string detail, string safeGuidance)
    {
        latestActionableError = safeGuidance;
        technicalError.Text = detail;
        Notify(safeGuidance);
    }

    private void CopyTechnicalDetails()
    {
        try
        {
            Clipboard.SetText(string.Join(Environment.NewLine, summary.Text, advancedDetails.Text, technicalError.Text));
            Notify("Technical details copied. They may include local file paths.");
        }
        catch (System.Runtime.InteropServices.ExternalException)
        {
            Notify("The clipboard is busy. Try copying again.");
        }
    }

    internal string SetupSummary()
    {
        var report = new StringBuilder();
        report.AppendLine($"Project Quasar launcher {version}");
        report.AppendLine($"Runtime: {runtimeResult}");
        report.AppendLine($"Game data: {dataResult}");
        report.AppendLine($"Devices: {SafeDeviceSummary()}");
        report.AppendLine($"Updates: {updateStatus.Text} {recoveryStatus.Text}".TrimEnd());
        report.Append($"Latest actionable issue: {latestActionableError ?? setupError ?? "None"}");
        return report.ToString();
    }

    private void CopySetupSummary()
    {
        RefreshSetup();
        RefreshDeviceSnapshot();
        try { Clipboard.SetText(SetupSummary()); }
        catch (System.Runtime.InteropServices.ExternalException)
        {
            ReportError("The clipboard is busy. Try copying again.", "The clipboard is busy. Try copying again.");
            return;
        }
        Notify("Setup summary copied without personal paths.");
    }

    private sealed class SetupRows : TableLayoutPanel
    {
        public SetupRows(params (StatusDot Dot, string Title, Label Description, Control? Action)[] rows)
        {
            AutoSize = true;
            AutoSizeMode = AutoSizeMode.GrowAndShrink;
            Margin = Padding.Empty;
            ColumnCount = 3;
            RowCount = rows.Length;
            DoubleBuffered = true;
            ColumnStyles.Add(new(SizeType.AutoSize));
            ColumnStyles.Add(new(SizeType.Percent, 100));
            ColumnStyles.Add(new(SizeType.AutoSize));
            for (int index = 0; index < rows.Length; index++)
            {
                var (dot, title, description, action) = rows[index];
                RowStyles.Add(new(SizeType.AutoSize));
                int top = index == 0 ? 2 : 12;
                dot.Margin = new(2, top + 7, 12, 0);
                dot.Anchor = AnchorStyles.Top | AnchorStyles.Left;
                Controls.Add(dot, 0, index);
                var label = Caption(title);
                label.Font = new("Segoe UI Semibold", 11);
                label.ForeColor = CockpitTheme.Text;
                label.Margin = new(0, top, 3, 0);
                description.Margin = new(0, 1, 8, 10);
                var stack = new FlowLayoutPanel
                {
                    AutoSize = true, WrapContents = false, FlowDirection = FlowDirection.TopDown,
                    Margin = Padding.Empty, Dock = DockStyle.Fill, BackColor = Color.Transparent
                };
                stack.Controls.AddRange([label, description]);
                Controls.Add(stack, 1, index);
                if (action is not null)
                {
                    action.Anchor = AnchorStyles.Right;
                    Controls.Add(action, 2, index);
                }
                stack.SizeChanged += (_, _) => FitLabels(stack);
            }
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            if (CockpitTheme.HighContrast || RowCount < 2)
                return;
            // Hairlines between steps keep the checklist scannable without boxing each row.
            using var rule = new Pen(Color.FromArgb(50, 56, 64));
            int y = 0;
            var heights = GetRowHeights();
            for (int index = 0; index < heights.Length - 1; index++)
            {
                y += heights[index];
                e.Graphics.DrawLine(rule, 0, y, Width, y);
            }
        }
    }
}
