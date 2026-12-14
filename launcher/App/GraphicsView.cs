namespace Quasar.Launcher;

internal sealed partial class LauncherWindow
{
    private readonly Label graphicsStatus = Caption(), requestedDisplay = Caption(), effectiveDisplay = Caption(), displayFallback = Caption();
    private readonly Label frameCapLabel = Caption("Frame cap (0 = game default)");
    private readonly ComboBox displayMode = new() { DropDownStyle = ComboBoxStyle.DropDownList, Width = 155 };
    private readonly CockpitCheckBox experimental = new() { Text = "Enable experimental settings", AutoSize = true };
    private readonly CockpitCheckBox widescreen = new() { Text = "Widescreen (16:9)", AutoSize = true };
    private readonly CockpitCheckBox vsync = new() { Text = "VSync", AutoSize = true };
    private readonly CockpitButton original = new() { Text = "Use Original" };
    private readonly AspectPreview aspectPreview = new();
    private readonly NumericUpDown width = Number(640, 640, 7680), height = Number(480, 480, 4320),
        frameCap = Number(0, 0, 240);

    private void BuildGraphics()
    {
        var panel = Page("Display");
        panel.Controls.Add(PageTitle("Display"));
        var resolution = Caption("640 × 480");
        resolution.Font = new("Segoe UI Semibold", 28);
        resolution.ForeColor = CockpitTheme.Text;
        displayMode.AccessibleName = "Window mode";
        width.AccessibleName = "Output width";
        height.AccessibleName = "Output height";
        frameCap.AccessibleName = "Frame cap";
        var originalText = new FlowLayoutPanel
        {
            AutoSize = true, FlowDirection = FlowDirection.TopDown, WrapContents = false, Margin = new(14, 0, 0, 0)
        };
        resolution.Margin = new(0, 0, 3, 2);
        originalText.Controls.AddRange([resolution, Caption("Original 4:3 picture"), graphicsStatus, original]);
        panel.Controls.Add(Module("Original", Row(aspectPreview, originalText)));
        panel.Controls.Add(Module("When you play", effectiveDisplay, displayFallback, Row(Caption("Window mode"), displayMode)));
        var options = new FlowLayoutPanel
        {
            AutoSize = true, FlowDirection = FlowDirection.TopDown, WrapContents = false
        };
        options.Controls.AddRange([Heading("Saved preferences"), requestedDisplay,
            Caption("Output settings change the picture on your display. The game build controls its own rendering resolution."), experimental,
            Row(Caption("Output width"), width, Caption("Output height"), height), Row(widescreen, vsync, frameCapLabel, frameCap)]);
        options.ClientSizeChanged += (_, _) => FitLabels(options);
        panel.Controls.Add(Advanced("Advanced", options));
        original.Click += (_, _) => Run(() => ChangeSettings(settings with { Graphics = Graphics.Original }));
        displayMode.SelectedIndexChanged += (_, _) => SaveGraphics(value => value with { Mode = ((DisplayMode?)displayMode.SelectedItem)?.Id ?? "windowed" });
        experimental.CheckedChanged += (_, _) => SaveGraphics(value => value with { Experimental = experimental.Checked });
        widescreen.CheckedChanged += (_, _) => SaveGraphics(value => value with { Aspect = widescreen.Checked ? "16:9" : "4:3" });
        vsync.CheckedChanged += (_, _) => SaveGraphics(value => value with { VSync = vsync.Checked });
        width.ValueChanged += (_, _) => SaveGraphics(value => value with { Width = (int)width.Value });
        height.ValueChanged += (_, _) => SaveGraphics(value => value with { Height = (int)height.Value });
        frameCap.ValueChanged += (_, _) => SaveGraphics(value => value with { FrameCap = (int)frameCap.Value });
    }

    private void RefreshGraphics()
    {
        refreshing = true;
        try
        {
            bool Supported(string feature) => runtime?.Supports(feature) == true && settingsError is null;
            var supported = Supported("original-640x480");
            var requested = settings.Graphics ?? Graphics.Original;
            var effective = supported
                ? RuntimeLaunch.SupportedGraphics(runtime!, requested) : Graphics.Original;
            requestedDisplay.Text = DisplaySummary(requested);
            effectiveDisplay.Text = supported ? $"{new DisplayMode(effective.Mode)} · {effective.Width} × {effective.Height} · {effective.Aspect}" +
                (Supported("vsync") && effective.VSync ? " · VSync on" : "") +
                (Supported("frame-cap") && effective.FrameCap != 0 ? $" · {effective.FrameCap} FPS" : "")
                : runtime is null ? "No game build selected." : "The game build will use its own defaults.";
            var reasons = new List<string>();
            if (supported && requested.Mode != effective.Mode)
                reasons.Add($"{new DisplayMode(requested.Mode)} is saved. This build only supports the modes listed below.");
            if (supported && (requested.Width != effective.Width || requested.Height != effective.Height ||
                requested.Aspect != effective.Aspect || requested.VSync != effective.VSync || requested.FrameCap != effective.FrameCap))
                reasons.Add(requested.Experimental ? "This build can’t use some of your saved options. You can review them in Advanced."
                    : "Some saved options require experimental settings. Enable supported options in Advanced.");
            displayFallback.Text = string.Join("\n", reasons);
            displayFallback.Visible = reasons.Count > 0;
            effectiveDisplay.ForeColor = supported ? CockpitTheme.Ready : CockpitTheme.Muted;
            aspectPreview.Aspect = effective.Aspect;
            graphicsStatus.Text = supported ? "Supported by your game build."
                : runtime is null ? "Install a compatible game build to change display settings."
                : "This game build uses its own display settings.";
            List<DisplayMode> available = [new("windowed")];
            if (Supported("borderless")) available.Add(new("borderless"));
            if (Supported("fullscreen")) available.Add(new("fullscreen"));
            if (!displayMode.Items.Cast<DisplayMode>().SequenceEqual(available))
            {
                displayMode.Items.Clear();
                displayMode.Items.AddRange(available.ToArray());
            }
            displayMode.SelectedItem = new DisplayMode(effective.Mode);
            displayMode.Enabled = supported;
            displayMode.Parent!.Visible = supported;
            original.Enabled = supported;
            original.Visible = supported;
            experimental.Enabled = supported && RuntimeManifest.Features.Skip(4).Any(Supported);
            experimental.Checked = requested.Experimental;
            width.Enabled = height.Enabled = effective.Experimental && Supported("output-resolution");
            widescreen.Enabled = effective.Experimental && Supported("widescreen");
            vsync.Enabled = effective.Experimental && Supported("vsync");
            frameCap.Enabled = effective.Experimental && Supported("frame-cap");
            width.Parent!.Visible = Supported("output-resolution");
            widescreen.Visible = Supported("widescreen");
            vsync.Visible = Supported("vsync");
            frameCapLabel.Visible = frameCap.Visible = Supported("frame-cap");
            frameCap.Parent!.Visible = Supported("widescreen") || Supported("vsync") || Supported("frame-cap");
            width.Value = Math.Clamp(requested.Width, width.Minimum, width.Maximum);
            height.Value = Math.Clamp(requested.Height, height.Minimum, height.Maximum);
            widescreen.Checked = requested.Aspect == "16:9";
            vsync.Checked = requested.VSync;
            frameCap.Value = Math.Clamp(requested.FrameCap, frameCap.Minimum, frameCap.Maximum);
        }
        finally { refreshing = false; }
    }

    private static string DisplaySummary(Graphics value) =>
        $"{new DisplayMode(value.Mode)} · {value.Width} × {value.Height} · {value.Aspect}\n" +
        $"VSync {(value.VSync ? "on" : "off")} · Frame cap {(value.FrameCap == 0 ? "game default" : $"{value.FrameCap} FPS")}";

    private sealed record DisplayMode(string Id)
    {
        public override string ToString() => Id switch
        {
            "borderless" => "Borderless", "fullscreen" => "Fullscreen", _ => "Windowed"
        };
    }

    private void SaveGraphics(Func<Graphics, Graphics> change)
    {
        if (refreshing)
            return;
        Run(() => ChangeSettings(settings with { Graphics = change(settings.Graphics ?? Graphics.Original) }));
    }
}

/// <summary>A small monitor showing the picture shape the game will present, using the hangar illustration as the image.</summary>
internal sealed class AspectPreview : Control
{
    private string aspect = "4:3";

    public AspectPreview()
    {
        SetStyle(ControlStyles.OptimizedDoubleBuffer | ControlStyles.AllPaintingInWmPaint | ControlStyles.UserPaint |
            ControlStyles.ResizeRedraw, true);
        Size = new(196, 136);
        Margin = new(3, 4, 3, 4);
        TabStop = false;
        AccessibleRole = AccessibleRole.Graphic;
        AccessibleName = "Picture shape preview, 4:3";
    }

    [System.ComponentModel.DesignerSerializationVisibility(System.ComponentModel.DesignerSerializationVisibility.Hidden)]
    internal string Aspect
    {
        get => aspect;
        set
        {
            if (aspect == value)
                return;
            aspect = value;
            AccessibleName = $"Picture shape preview, {value}";
            Invalidate();
        }
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        var surface = Parent?.BackColor ?? CockpitTheme.Panel;
        e.Graphics.Clear(surface);
        if (Width < 20 || Height < 20)
            return;
        e.Graphics.SmoothingMode = System.Drawing.Drawing2D.SmoothingMode.AntiAlias;
        var bezel = new Rectangle(0, 0, Width - 1, Height - 1);
        bool plain = CockpitTheme.HighContrast;
        using (var frame = CockpitTheme.Rounded(bezel, CockpitTheme.Logical(this, 8)))
        {
            using var fill = new SolidBrush(plain ? SystemColors.Window : Color.FromArgb(14, 16, 19));
            using var edge = new Pen(plain ? SystemColors.WindowText : Color.FromArgb(70, 76, 86));
            e.Graphics.FillPath(fill, frame);
            e.Graphics.DrawPath(edge, frame);
        }
        int pad = CockpitTheme.Logical(this, 8);
        var inner = Rectangle.Inflate(bezel, -pad, -pad);
        float ratio = aspect == "16:9" ? 16f / 9 : 4f / 3;
        int width = Math.Min(inner.Width, (int)(inner.Height * ratio));
        int height = (int)(width / ratio);
        var screen = new Rectangle(inner.X + (inner.Width - width) / 2, inner.Y + (inner.Height - height) / 2, width, height);
        if (plain)
        {
            using var outline = new Pen(SystemColors.WindowText);
            e.Graphics.DrawRectangle(outline, screen);
        }
        else
        {
            CockpitTheme.DrawCover(e.Graphics, CockpitTheme.Artwork, screen, focusX: 0.55f);
            using var glare = new System.Drawing.Drawing2D.LinearGradientBrush(screen, Color.FromArgb(28, Color.White),
                Color.FromArgb(0, Color.White), 60f);
            e.Graphics.FillRectangle(glare, screen);
        }
        var badgeText = aspect;
        using var badgeFont = new Font("Segoe UI Semibold", 8.5f);
        var size = TextRenderer.MeasureText(badgeText, badgeFont);
        var badge = new Rectangle(screen.Right - size.Width - CockpitTheme.Logical(this, 6), screen.Bottom - size.Height - CockpitTheme.Logical(this, 4),
            size.Width + CockpitTheme.Logical(this, 2), size.Height);
        if (!plain)
        {
            using var backing = CockpitTheme.Rounded(badge, CockpitTheme.Logical(this, 4));
            using var tint = new SolidBrush(Color.FromArgb(190, 19, 21, 25));
            e.Graphics.FillPath(tint, backing);
        }
        TextRenderer.DrawText(e.Graphics, badgeText, badgeFont, badge, plain ? SystemColors.WindowText : CockpitTheme.Amber,
            TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
    }
}
