using System.ComponentModel;
using System.Diagnostics;
using System.Text.Json;

namespace Quasar.Launcher;

internal sealed partial class LauncherWindow : Form
{
    private readonly string userRoot, settingsFile, profileFile, profileCatalog;
    private readonly Installation? installation;
    private readonly Func<IInputSource> createDevices;
    private readonly Version version = RuntimeManifest.Installed(typeof(LauncherWindow).Assembly);
    private readonly CockpitPages tabs = new();
    private readonly CockpitButton play = new() { Text = "Play", IsPrimary = true };
    private readonly Label status = new()
    {
        Dock = DockStyle.Bottom, Height = 33, Padding = new(22, 0, 22, 0),
        TextAlign = ContentAlignment.MiddleLeft, AutoEllipsis = true, Visible = false,
        BackColor = CockpitTheme.Field, ForeColor = CockpitTheme.Muted, AccessibleName = "Launcher status"
    };
    private readonly CancellationTokenSource closing = new();
    private Settings settings = new();
    private InputProfile profile = InputProfile.Keyboard();
    private ProfileLibrary profiles = ProfileLibrary.Empty(InputProfile.Keyboard());
    private RuntimeManifest? runtime;
    private string? manifestPath;
    private Process? child;
    private string? settingsError, profileError;
    private bool refreshing;
    internal static Size InitialClientSize => new(1010, 670);
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    internal int? FixtureDpi { get; set; }

    public LauncherWindow(string userRoot, Installation? installation, Func<IInputSource>? createDevices = null)
    {
        SuspendLayout();
        this.userRoot = userRoot;
        this.installation = installation;
        this.createDevices = createDevices ?? (() => new Devices());
        settingsFile = Path.Combine(userRoot, "settings.json");
        profileFile = Path.Combine(userRoot, "profiles", "launch.json");
        profileCatalog = Path.Combine(userRoot, "profiles", "library-v2.json");
        Text = "Project Quasar";
        Icon = QuasarMark.LoadIcon();
        Font = new("Segoe UI", 11);
        BackColor = CockpitTheme.Background;
        ForeColor = CockpitTheme.Text;
        ClientSize = InitialClientSize;
        MinimumSize = new(700, 485);
        StartPosition = FormStartPosition.CenterScreen;

        Controls.Add(tabs);
        Controls.Add(status);
        HandleCreated += (_, _) => CockpitTheme.StyleWindowFrame(Handle);
        LoadSettings();
        BuildPlay();
        BuildControls();
        BuildGraphics();
        BuildUpdates();
        CockpitTheme.Skin(this);
        RefreshSetup();
        AutoScaleDimensions = new(96, 96);
        AutoScaleMode = AutoScaleMode.Dpi;
        ResumeLayout(true);
        Shown += async (_, _) =>
        {
            UpdatePreviewState();
            var workArea = Screen.FromControl(this).WorkingArea;
            if (Width > workArea.Width || Height > workArea.Height)
                Size = new(Math.Min(Width, workArea.Width), Math.Min(Height, workArea.Height));
            if (settings.AutomaticChecks && installUpdates.Enabled)
                await CheckUpdates();
        };
        Resize += (_, _) => UpdatePreviewState();
        FormClosing += (_, e) =>
        {
            if (child is { HasExited: false } || updateBusy)
            {
                e.Cancel = true;
                Notify(child is { HasExited: false } ? "Close the runtime before closing the launcher." :
                    "Wait for the update check or installation to finish.");
            }
        };
        FormClosed += (_, _) =>
        {
            closing.Cancel();
            previewTimer.Dispose();
            devices?.Dispose();
            child?.Dispose();
            closing.Dispose();
        };
    }

    protected override void WndProc(ref Message message)
    {
        const int deviceChange = 0x0219;
        if (message.Msg == deviceChange && message.WParam.ToInt64() is 7 or 0x8000 or 0x8004)
            devices?.InvalidateVolatileIdentity();
        base.WndProc(ref message);
        if (message.Msg is 0x001A or 0x0015 or 0x031A && IsHandleCreated && CockpitTheme.ReloadPreferences())
        {
            BackColor = CockpitTheme.Background;
            ForeColor = CockpitTheme.Text;
            status.BackColor = CockpitTheme.Field;
            CockpitTheme.StyleWindowFrame(Handle);
            CockpitTheme.Skin(this, initialize: false);
            Invalidate(true);
        }
    }

    private void LoadSettings()
    {
        try { settings = Settings.Load(settingsFile); }
        catch (Exception error) when (IsUserError(error))
        {
            settingsError = $"Settings could not be read. Use Reset launcher settings to continue. {error.Message}";
        }

        try
        {
            profiles = ProfileLibrary.Load(profileCatalog, Path.Combine(userRoot, "profiles", "active.json"),
                Path.Combine(userRoot, "profiles", "library.json"));
            profile = profiles.Active.Profile;
        }
        catch (Exception error) when (IsUserError(error))
        {
            profileError = $"The active profile could not be read. Import a profile or choose a default. {error.Message}";
        }
    }

    private string[] ApplicationRoots() => installation is null ? [AppContext.BaseDirectory] : [installation.Root];

    private async Task Launch()
    {
        var info = UpdateSetup();
        if (nextPlayAction != PlayAction.Launch || runtime is null || info is null)
        {
            if (nextPlayAction is PlayAction.Choose or PlayAction.Find)
                Run(ChooseGameData);
            return;
        }
        try
        {
            Directory.CreateDirectory(Path.Combine(userRoot, "Saves"));
            if (runtime.Supports("input-profile-v1"))
                Storage.Write(profileFile, profile.Validate());
            StopPreview();
            using var started = Process.Start(info) ?? throw new IOException("Could not start the runtime.");
            child = started;
            try
            {
                if (!started.HasExited)
                {
                    RuntimeLease.Save(userRoot, started);
                    if (installation is not null)
                        RuntimeLease.Save(installation.Root, started);
                }
            }
            catch (Exception error) when (IsUserError(error))
            {
                ReportError($"Could not record runtime process: {error.Message}",
                    "The runtime process could not be tracked. Close it before trying to launch again.");
                await started.WaitForExitAsync();
                return;
            }
            RefreshSetup();
            Notify("Steel Battalion is running.");
            await started.WaitForExitAsync();
            if (started.ExitCode == 0)
                Notify("Steel Battalion closed.");
            else
                ReportError($"Runtime exited with code {started.ExitCode}.",
                    "The game closed unexpectedly. Check the installed game build before trying again.");
        }
        catch (Exception error) when (IsUserError(error))
        {
            ReportError(error.Message, "The runtime could not start. Recheck game data and runtime setup.");
        }
        finally
        {
            child = null;
            UpdatePreviewState();
            RefreshSetup();
        }
    }

    private void PickImage()
    {
        using var picker = new OpenFileDialog { Filter = "Xbox disc images (*.iso;*.xiso)|*.iso;*.xiso" };
        picker.InitialDirectory = PreviousDirectory(settings.GameData);
        if (picker.ShowDialog(this) == DialogResult.OK)
            SelectData(picker.FileName);
    }

    private void PickFolder()
    {
        using var picker = new FolderBrowserDialog { Description = "Select the extracted game directory.", UseDescriptionForTitle = true };
        picker.SelectedPath = PreviousDirectory(settings.GameData);
        if (picker.ShowDialog(this) == DialogResult.OK)
            SelectData(picker.SelectedPath);
    }

    private void SelectData(string path) => Run(() =>
    {
        GameData.Validate(path);
        Storage.RequireOrdinaryPath(path);
        if (settingsError is not null)
            throw new InvalidOperationException("Reset launcher settings before saving setup changes.");
        if (ApplicationRoots().Any(root => Storage.Under(root, path) || Directory.Exists(path) && Storage.Under(path, root)) ||
            manifestPath is not null && (Storage.Under(Path.GetDirectoryName(manifestPath)!, path) ||
                Directory.Exists(path) && Storage.Under(path, Path.GetDirectoryName(manifestPath)!)))
            throw new InvalidDataException("Choose game data outside the launcher and runtime directories.");
        ChangeSettings(settings with { GameData = path });
        Notify("Steel Battalion game files found.");
    }, "The selected game data could not be saved. Choose a valid Steel Battalion image or extracted folder outside the installation.");

    private void PickRuntime()
    {
        using var picker = new OpenFileDialog { Filter = "Quasar runtime manifest (*.json)|*.json" };
        picker.InitialDirectory = PreviousDirectory(settings.DevelopmentManifest);
        if (picker.ShowDialog(this) != DialogResult.OK)
            return;
        Run(() =>
        {
            RuntimeManifest.Load(picker.FileName, version);
            if (MessageBox.Show(this, "A local development runtime runs with your Windows account. Select only a build you trust.",
                "Use this development runtime?", MessageBoxButtons.OKCancel, MessageBoxIcon.Question) == DialogResult.OK)
                ChangeSettings(settings with { DevelopmentManifest = picker.FileName });
        }, "The selected runtime could not be used. Choose a compatible Quasar runtime.");
    }

    private void Reset()
    {
        if (MessageBox.Show(this, "Reset the game-data and runtime selections, graphics preferences and update preferences?",
            "Reset launcher settings", MessageBoxButtons.OKCancel, MessageBoxIcon.Question) != DialogResult.OK)
            return;
        if (File.Exists(settingsFile))
            File.Copy(settingsFile, settingsFile + "." + Guid.NewGuid().ToString("N") + ".backup");
        SaveSettings(new());
        Notify("Launcher settings reset.");
    }

    private void ChangeSettings(Settings next)
    {
        if (settingsError is not null)
        {
            Notify("Reset launcher settings before saving setup changes.");
            return;
        }
        SaveSettings(next);
    }

    private void SaveSettings(Settings next)
    {
        Storage.Write(settingsFile, next);
        settings = next;
        settingsError = null;
        RefreshSetup();
    }

    private void Run(Action action, string guidance = "The launcher could not complete that action. Check the status message and try again.")
    {
        try { action(); }
        catch (Exception error) when (IsUserError(error)) { ReportError(error.Message, guidance); }
    }

    private static bool IsUserError(Exception e) =>
        e is IOException or InvalidDataException or UnauthorizedAccessException or JsonException or ArgumentException or InvalidOperationException
        or KeyNotFoundException or Win32Exception or BadImageFormatException or System.Security.Cryptography.CryptographicException
        or System.Net.Http.HttpRequestException or OperationCanceledException;

    private void Notify(string message)
    {
        status.Text = message;
        status.AccessibleDescription = message;
        status.Visible = message.Length > 0;
    }

    private FlowLayoutPanel Page(string name)
    {
        var panel = new FlowLayoutPanel
        {
            Dock = DockStyle.Fill, FlowDirection = FlowDirection.TopDown, WrapContents = false,
            AutoScroll = true, Padding = new(25, 25, 22, 13), BackColor = CockpitTheme.Background
        };
        int widthApplied = -1, scaleApplied = -1;
        panel.ControlAdded += (_, _) => widthApplied = -1;
        panel.Layout += (_, _) =>
        {
            int scale = CockpitTheme.Logical(panel, 18);
            int width = Math.Max(1, panel.ClientSize.Width - panel.Padding.Horizontal - scale);
            if (widthApplied == width && scaleApplied == scale)
                return;
            widthApplied = width;
            scaleApplied = scale;
            foreach (var child in panel.Controls.Cast<Control>().Where(child => child is ModulePanel or ResponsiveSplit))
            {
                if (child is ResponsiveSplit split)
                    split.Arrange(width);
                child.MinimumSize = new(width, 0);
                child.MaximumSize = new(width, 0);
                if (child is not ModulePanel { Hero: true })
                    FitLabels(child);
            }
        };
        tabs.Add(name, panel, name switch
        {
            "Play" => "\uE768",
            "Controls" => "\uE7FC",
            "Display" => "\uE7F4",
            "Updates" => "\uE895",
            _ => null
        });
        return panel;
    }

    private static Label Caption(string text = "") => new()
    {
        Text = text, AutoSize = true, MaximumSize = new(760, 0), Margin = new(3, 4, 3, 4),
        ForeColor = CockpitTheme.Muted, UseMnemonic = false
    };

    private static Label Heading(string text) => new()
    {
        Text = text, AutoSize = true, Font = new("Segoe UI Semibold", 14),
        ForeColor = CockpitTheme.Text, Margin = new(3, 0, 3, 6), UseMnemonic = false
    };

    private static Label PageTitle(string text) => new()
    {
        Text = text, AutoSize = true, Font = new("Segoe UI Semibold", 25),
        ForeColor = CockpitTheme.Text, Margin = new(2, 0, 2, 14), UseMnemonic = false,
        AccessibleRole = AccessibleRole.StaticText
    };

    private CockpitButton Button(string text, Action action)
    {
        var button = new CockpitButton { Text = text, AutoSize = true };
        button.Click += (_, _) => Run(action);
        return button;
    }

    private static FlowLayoutPanel Row(params Control[] controls)
    {
        var panel = new FlowLayoutPanel { AutoSize = true, WrapContents = true };
        panel.Controls.AddRange(controls);
        return panel;
    }

    private static ModulePanel Module(string title, params Control[] controls)
    {
        var module = new ModulePanel();
        module.Controls.Add(Heading(title));
        module.Controls.AddRange(controls);
        module.ClientSizeChanged += (_, _) => FitLabels(module);
        return module;
    }

    private static ResponsiveSplit Split(float leftShare, Control left, Control right, int inlineWidth = 770) =>
        new(leftShare, left, right, inlineWidth);

    private static void FitLabels(Control container)
    {
        if (container.Width <= container.Padding.Horizontal + 20)
            return;
        foreach (var control in container.Controls.Cast<Control>().Where(control => control is Label or FlowLayoutPanel or SetupRows))
        {
            var size = new Size(Math.Max(1, container.Width - container.Padding.Horizontal - control.Margin.Horizontal - 4), 0);
            control.MaximumSize = size;
            if (control is SetupRows)
                control.MinimumSize = size;
        }
    }
}
